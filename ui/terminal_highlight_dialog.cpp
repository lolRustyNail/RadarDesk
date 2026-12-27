// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight_dialog.h"
#include "ui/theme.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QVBoxLayout>
#include <array>
#include <utility>

namespace rd {
namespace {
QString safeTip(const QString &text) {
    return QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped());
}
QLabel *label(const QString &text, QWidget *parent, bool wrap=false) {
    auto *out=new QLabel(text,parent);
    out->setTextFormat(Qt::PlainText);
    out->setWordWrap(wrap);
    if(wrap) {
        auto policy=out->sizePolicy();policy.setHeightForWidth(true);out->setSizePolicy(policy);
        out->setMinimumWidth(0);
    }
    return out;
}
QPushButton *button(const QString &text,const char *name,QWidget *parent,const QString &icon={}) {
    auto *out=new QPushButton(text,parent);
    out->setObjectName(QString::fromLatin1(name));
    if(!icon.isEmpty()) out->setIcon(theme::icon(icon));
    out->setIconSize(QSize(16,16));
    return out;
}
QCheckBox *checkBox(const QString &text,const char *name,QWidget *parent) {
    auto *out=new QCheckBox(text,parent);out->setObjectName(QString::fromLatin1(name));return out;
}
QIcon swatch(const QColor &color) {
    QPixmap pix(36,18);pix.fill(Qt::transparent);
    QPainter p(&pix);p.setPen(theme::tokens().line);
    p.setBrush(color.isValid()?color:theme::tokens().surface);
    p.drawRect(QRect(0,0,35,17));
    if(!color.isValid()) {p.setPen(theme::tokens().muted);p.drawLine(2,15,33,2);}
    return QIcon(pix);
}
QString colorName(const QColor &color) {
    return color.isValid()?color.name(QColor::HexRgb).toUpper():QStringLiteral("默认");
}
} // namespace

struct TerminalHighlightDialog::Impl {
    TerminalHighlightDialog *dialog;
    HighlightRules draft, committed;
    TerminalHighlightEngine engine;
    QTableWidget *table=nullptr;
    QGroupBox *editor=nullptr;
    QLineEdit *pattern=nullptr,*previewInput=nullptr;
    QCheckBox *enabled=nullptr,*regex=nullptr,*caseSensitive=nullptr,*wholeWord=nullptr,*wholeLine=nullptr,*bold=nullptr;
    QComboBox *previewTheme=nullptr;
    QTextEdit *preview=nullptr;
    QLabel *error=nullptr,*counter=nullptr;
    QPushButton *add=nullptr,*remove=nullptr,*up=nullptr,*down=nullptr,*defaults=nullptr;
    QDialogButtonBox *box=nullptr;
    std::array<QPushButton*,4> colorButtons{},noneButtons{};
    bool loading=false;
    int row=-1;

    explicit Impl(TerminalHighlightDialog *owner,const HighlightRules &input):dialog(owner),draft(input),committed(input) {
        auto *root=new QVBoxLayout(dialog);root->setContentsMargins(9,8,9,8);root->setSpacing(6);
        auto *intro=label(QStringLiteral("只调整终端显示。规则自上而下按优先级匹配；不会修改原始日志、筛选、发送权限或记录。"),dialog,true);
        theme::setRole(intro,"muted");root->addWidget(intro);
        auto *split=new QSplitter(Qt::Horizontal,dialog);split->setChildrenCollapsible(false);split->setObjectName("highlightSplit");
        auto *left=new QWidget(split);auto *ll=new QVBoxLayout(left);ll->setContentsMargins(0,0,0,0);ll->setSpacing(4);
        table=new QTableWidget(left);table->setObjectName("highlightRuleTable");table->setColumnCount(7);
        table->setHorizontalHeaderLabels({QStringLiteral("优先级"),QStringLiteral("启用"),QStringLiteral("匹配表达式"),QStringLiteral("类型"),QStringLiteral("范围"),QStringLiteral("浅色"),QStringLiteral("深色")});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setAlternatingRowColors(true);
        table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(25);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
        table->setColumnWidth(0,52);table->setColumnWidth(1,42);table->setColumnWidth(2,148);
        table->setColumnWidth(3,59);table->setColumnWidth(4,58);table->setColumnWidth(5,52);table->setColumnWidth(6,52);
        table->setMinimumWidth(230);table->setToolTip(QStringLiteral("上方规则优先。选择一行编辑；可直接勾选启用。"));
        ll->addWidget(table,1);
        auto *tools=new QGridLayout;tools->setSpacing(4);
        add=button(QStringLiteral("新增"),"highlightAdd",left,"add");remove=button(QStringLiteral("删除"),"highlightDelete",left,"trash");
        up=button(QStringLiteral("上移"),"highlightUp",left);down=button(QStringLiteral("下移"),"highlightDown",left);
        defaults=button(QStringLiteral("恢复默认"),"highlightDefaults",left,"reset");
        tools->addWidget(add,0,0);tools->addWidget(remove,0,1);tools->addWidget(up,0,2);tools->addWidget(down,0,3);
        tools->addWidget(defaults,1,0,1,2);
        counter=label({},left);counter->setAlignment(Qt::AlignRight|Qt::AlignVCenter);theme::setRole(counter,"muted");tools->addWidget(counter,1,2,1,2);
        ll->addLayout(tools);
        split->addWidget(left);
        auto *rightScroll=new QScrollArea(split);rightScroll->setObjectName("highlightEditorScroll");
        rightScroll->setWidgetResizable(true);rightScroll->setFrameShape(QFrame::NoFrame);
        auto *right=new QWidget(rightScroll);auto *rl=new QVBoxLayout(right);rl->setContentsMargins(0,0,3,0);rl->setSpacing(6);
        editor=new QGroupBox(QStringLiteral("所选规则"),right);auto *el=new QVBoxLayout(editor);el->setContentsMargins(7,8,7,7);el->setSpacing(5);
        auto *form=new QFormLayout;form->setContentsMargins(0,0,0,0);form->setSpacing(4);
        pattern=new QLineEdit(editor);pattern->setObjectName("highlightPattern");pattern->setPlaceholderText(QStringLiteral("输入关键字或正则表达式"));
        pattern->setToolTip(QStringLiteral("匹配文本仅限日志消息内容。表达式最多 %1 字符。输入无效时禁止确认。").arg(TerminalHighlightEngine::MaxPattern));
        form->addRow(QStringLiteral("表达式"),pattern);el->addLayout(form);
        auto *flags=new QGridLayout;flags->setSpacing(3);
        enabled=checkBox(QStringLiteral("启用"),"highlightEnabled",editor);
        regex=checkBox(QStringLiteral("正则表达式"),"highlightRegex",editor);
        caseSensitive=checkBox(QStringLiteral("区分大小写"),"highlightCaseSensitive",editor);
        wholeWord=checkBox(QStringLiteral("整词匹配"),"highlightWholeWord",editor);
        wholeLine=checkBox(QStringLiteral("整行高亮"),"highlightWholeLine",editor);
        bold=checkBox(QStringLiteral("加粗"),"highlightBold",editor);
        flags->addWidget(enabled,0,0);flags->addWidget(regex,0,1);flags->addWidget(caseSensitive,1,0);
        flags->addWidget(wholeWord,1,1);flags->addWidget(wholeLine,2,0);flags->addWidget(bold,2,1);
        wholeLine->setToolTip(QStringLiteral("匹配时给该行应用样式；取消后仅高亮匹配的文字。"));
        el->addLayout(flags);
        auto *colors=new QGridLayout;colors->setSpacing(4);
        colors->addWidget(label(QStringLiteral("前景色"),editor),0,1,1,2);colors->addWidget(label(QStringLiteral("背景色"),editor),0,3,1,2);
        const char *names[]={"highlightForegroundLight","highlightBackgroundLight","highlightForegroundDark","highlightBackgroundDark"};
        for(int i=0;i<4;++i){
            const int r=1+i/2,c=1+2*(i%2);
            if(i%2==0)colors->addWidget(label(i==0?QStringLiteral("浅色主题"):QStringLiteral("深色主题"),editor),r,0);
            colorButtons[i]=button({},names[i],editor);colorButtons[i]->setIconSize(QSize(23,13));
            colorButtons[i]->setMinimumWidth(74);colorButtons[i]->setSizePolicy(QSizePolicy::MinimumExpanding,QSizePolicy::Fixed);
            noneButtons[i]=button(QStringLiteral("清除"),"",editor);noneButtons[i]->setObjectName(QString::fromLatin1(names[i])+QStringLiteral("None"));
            noneButtons[i]->setToolTip(QStringLiteral("取消覆盖，使用终端默认颜色"));
            colors->addWidget(colorButtons[i],r,c);colors->addWidget(noneButtons[i],r,c+1);
            QObject::connect(colorButtons[i],&QPushButton::clicked,dialog,[this,i]{chooseColor(i);});
            QObject::connect(noneButtons[i],&QPushButton::clicked,dialog,[this,i]{if(validRow()){color(draft[row],i)=QColor();refreshSelected();}});
        }
        el->addLayout(colors);rl->addWidget(editor);
        auto *pg=new QGroupBox(QStringLiteral("实时试样"),right);auto *pl=new QVBoxLayout(pg);pl->setContentsMargins(7,8,7,7);pl->setSpacing(4);
        auto *pr=new QHBoxLayout;pr->setSpacing(4);auto *previewLabel=label(QStringLiteral("预览主题"),pg);pr->addWidget(previewLabel);
        previewTheme=new QComboBox(pg);previewTheme->setObjectName("highlightPreviewTheme");previewTheme->addItems({QStringLiteral("浅色"),QStringLiteral("深色")});
        previewTheme->setCurrentIndex(theme::currentAppearance()==theme::Appearance::Dark?1:0);previewLabel->setBuddy(previewTheme);pr->addWidget(previewTheme);
        pr->addStretch(1);pl->addLayout(pr);
        previewInput=new QLineEdit(pg);previewInput->setObjectName("highlightPreviewInput");previewInput->setMaxLength(TerminalHighlightEngine::MaxSubject);previewInput->setPlaceholderText(QStringLiteral("可输入自定义试样（不会发送）"));
        previewInput->setMaxLength(TerminalHighlightEngine::MaxSubject);pl->addWidget(previewInput);
        preview=new QTextEdit(pg);preview->setObjectName("highlightPreview");preview->setReadOnly(true);preview->setAcceptRichText(false);
        QFont mono=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        const auto families=QFontDatabase::families();
        for(const auto &candidate:{QStringLiteral("Cascadia Mono"),QStringLiteral("Consolas"),QStringLiteral("DejaVu Sans Mono"),QStringLiteral("Courier New")})
            if(families.contains(candidate)){mono.setFamily(candidate);break;}
        mono.setPointSizeF(dialog->font().pointSizeF());preview->setFont(mono);
        preview->setMinimumHeight(110);preview->setLineWrapMode(QTextEdit::NoWrap);
        pl->addWidget(preview,1);rl->addWidget(pg,1);
        rightScroll->setWidget(right);split->addWidget(rightScroll);split->setStretchFactor(0,5);split->setStretchFactor(1,4);split->setSizes({455,395});
        root->addWidget(split,1);
        error=label({},dialog,true);error->setObjectName("highlightError");theme::setRole(error,"muted");root->addWidget(error);
        box=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);box->setObjectName("highlightButtons");
        box->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));box->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        QObject::connect(box,&QDialogButtonBox::accepted,dialog,&TerminalHighlightDialog::accept);
        QObject::connect(box,&QDialogButtonBox::rejected,dialog,&QDialog::reject);root->addWidget(box);
        QObject::connect(table,&QTableWidget::currentCellChanged,dialog,[this](int current,int,int,int){if(!loading)select(current);});
        QObject::connect(table,&QTableWidget::itemChanged,dialog,[this](QTableWidgetItem *item){
            if(loading || item->column()!=1 || item->row()<0 || item->row()>=draft.size())return;
            draft[item->row()].enabled=item->checkState()==Qt::Checked;
            if(item->row()==row) {QSignalBlocker block(enabled);enabled->setChecked(draft[row].enabled);}
            updateRow(item->row());validate();
        });
        QObject::connect(pattern,&QLineEdit::textChanged,dialog,[this]{editRule();});
        for(auto *flag:{enabled,regex,caseSensitive,wholeWord,wholeLine,bold})QObject::connect(flag,&QCheckBox::toggled,dialog,[this]{editRule();});
        QObject::connect(add,&QPushButton::clicked,dialog,[this]{
            if(draft.size()>=TerminalHighlightEngine::MaxRules)return;
            HighlightRule rule;rule.pattern=QStringLiteral("DEBUG");rule.foregroundLight=theme::tokens().accent;rule.foregroundDark=QColor("#8CC8FF");
            draft.append(rule);reload(draft.size()-1);pattern->setFocus();pattern->selectAll();
        });
        QObject::connect(remove,&QPushButton::clicked,dialog,[this]{if(validRow()){const int at=row;draft.removeAt(at);reload(qMin(at,int(draft.size())-1));}});
        QObject::connect(up,&QPushButton::clicked,dialog,[this]{move(-1);});QObject::connect(down,&QPushButton::clicked,dialog,[this]{move(1);});
        QObject::connect(defaults,&QPushButton::clicked,dialog,[this]{draft=TerminalHighlightEngine::defaults();reload(draft.isEmpty()?-1:0);});
        QObject::connect(previewTheme,qOverload<int>(&QComboBox::currentIndexChanged),dialog,[this]{validate();});
        QObject::connect(previewInput,&QLineEdit::textChanged,dialog,[this]{validate();});
        reload(draft.isEmpty()?-1:0);
    }
    bool validRow()const{return row>=0&&row<draft.size();}
    static QColor &color(HighlightRule &r,int i) {
        switch(i){case 0:return r.foregroundLight;case 1:return r.backgroundLight;case 2:return r.foregroundDark;default:return r.backgroundDark;}
    }
    void chooseColor(int index) {
        if(!validRow())return;
        const int selected=row;
        const auto initial=color(draft[row],index);
        const QColor next=QColorDialog::getColor(initial.isValid()?initial:theme::tokens().text,dialog,QStringLiteral("选择文字高亮颜色"));
        if(next.isValid()&&selected==row&&validRow()){color(draft[row],index)=next;refreshSelected();}
    }
    void move(int delta) {if(!validRow()||row+delta<0||row+delta>=draft.size())return;const int next=row+delta;draft.swapItemsAt(row,next);reload(next);}
    void reload(int selected) {
        loading=true;QSignalBlocker block(table);table->setRowCount(int(draft.size()));
        for(int i=0;i<draft.size();++i)updateRow(i);
        if(selected>=0&&selected<draft.size()){table->setCurrentCell(selected,2);table->selectRow(selected);}else table->clearSelection();
        loading=false;select(selected);
    }
    QTableWidgetItem *cell(int r,int c,const QString &text) {
        auto *item=table->item(r,c);if(!item){item=new QTableWidgetItem;table->setItem(r,c,item);}
        item->setText(text);item->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);return item;
    }
    void updateRow(int i) {
        if(i<0||i>=draft.size())return;
        QSignalBlocker block(table);const auto &rule=draft[i];
        cell(i,0,QString::number(i+1))->setTextAlignment(Qt::AlignCenter);
        auto *active=cell(i,1,{});active->setFlags(active->flags()|Qt::ItemIsUserCheckable);active->setCheckState(rule.enabled?Qt::Checked:Qt::Unchecked);
        auto *expression=cell(i,2,rule.pattern);expression->setToolTip(safeTip(rule.pattern));
        cell(i,3,rule.regex?QStringLiteral("正则"):QStringLiteral("文本"));
        cell(i,4,rule.wholeLine?QStringLiteral("整行"):QStringLiteral("片段"));
        for(int mode=0;mode<2;++mode){
            const auto fg=mode?rule.foregroundDark:rule.foregroundLight;const auto bg=mode?rule.backgroundDark:rule.backgroundLight;
            auto *item=cell(i,5+mode,QStringLiteral("Aa"));item->setTextAlignment(Qt::AlignCenter);
            item->setForeground(fg.isValid()?QBrush(fg):QBrush(mode?QColor("#E2E8EF"):QColor("#252A31")));
            item->setBackground(bg.isValid()?QBrush(bg):QBrush(mode?QColor("#252A31"):QColor("#FFFFFF")));
            auto font=item->font();font.setBold(rule.bold);item->setFont(font);
            item->setToolTip(QStringLiteral("前景：%1；背景：%2").arg(colorName(fg),colorName(bg)));
        }
    }
    void select(int selected) {row=selected>=0&&selected<draft.size()?selected:-1;refreshSelected();}
    void refreshSelected() {
        loading=true;editor->setEnabled(validRow());
        if(validRow()){
            const auto &rule=draft[row];pattern->setText(rule.pattern);enabled->setChecked(rule.enabled);regex->setChecked(rule.regex);caseSensitive->setChecked(rule.caseSensitive);
            wholeWord->setChecked(rule.wholeWord);wholeLine->setChecked(rule.wholeLine);bold->setChecked(rule.bold);
            for(int i=0;i<4;++i){const auto shade=color(draft[row],i);colorButtons[i]->setText(colorName(shade));colorButtons[i]->setIcon(swatch(shade));
                colorButtons[i]->setAccessibleName(QStringLiteral("%1 %2 %3").arg(i<2?QStringLiteral("浅色"):QStringLiteral("深色"),i%2?QStringLiteral("背景色"):QStringLiteral("前景色"),colorName(shade)));
                noneButtons[i]->setEnabled(shade.isValid());}
            updateRow(row);
        }else pattern->clear();
        loading=false;remove->setEnabled(validRow());up->setEnabled(validRow()&&row>0);down->setEnabled(validRow()&&row+1<draft.size());
        add->setEnabled(draft.size()<TerminalHighlightEngine::MaxRules);counter->setText(QStringLiteral("%1 / %2 条").arg(draft.size()).arg(TerminalHighlightEngine::MaxRules));validate();
    }
    void editRule() {
        if(loading||!validRow())return;
        auto &r=draft[row];r.pattern=pattern->text();r.enabled=enabled->isChecked();r.regex=regex->isChecked();r.caseSensitive=caseSensitive->isChecked();
        r.wholeWord=wholeWord->isChecked();r.wholeLine=wholeLine->isChecked();r.bold=bold->isChecked();updateRow(row);validate();
    }
    bool validate() {
        QString why;const bool ok=engine.setRules(draft,&why);box->button(QDialogButtonBox::Ok)->setEnabled(ok);
        error->setText(ok?QStringLiteral("规则有效；点击确定应用于该终端。取消将保留原设置。"):
                       QStringLiteral("规则无效：%1").arg(why));theme::setState(error,ok?"muted":"error");
        renderPreview(ok);return ok;
    }
    void renderPreview(bool valid) {
        const bool dark=previewTheme->currentIndex()==1;
        const QColor bg=dark?QColor("#1B2027"):QColor("#FFFFFF");const QColor fg=dark?QColor("#DCE4EE"):QColor("#252A31");
        preview->setStyleSheet(QStringLiteral("QTextEdit { background:%1; color:%2; }").arg(bg.name(),fg.name()));
        QString sample=QStringLiteral("[FATAL] failure | [ERROR] RX timeout\n[WARN] cycle deadline missed\n[INFO] Device ready\n[DEBUG] value=0x1234 | [TRACE] packet\nOK; PASS; FAIL; reset complete");
        if(!previewInput->text().isEmpty())sample+=QLatin1Char('\n')+previewInput->text();
        preview->setPlainText(sample);
        if(!valid)return;
        int offset=0;
        bool limited=false;
        for(const auto &line:sample.split(QLatin1Char('\n'))){
            const auto result=engine.match(line);
            limited |= result.limited;
            for(const auto &span:result.spans){
                if(span.ruleIndex<0||span.ruleIndex>=draft.size()||span.start<0||span.length<=0||span.start+span.length>line.size())continue;
                const auto &rule=draft[span.ruleIndex];QTextCharFormat format;
                const auto foreground=dark?rule.foregroundDark:rule.foregroundLight;
                const auto background=dark?rule.backgroundDark:rule.backgroundLight;
                if (foreground.isValid()) {
                    format.setForeground(foreground);
                }
                if (background.isValid()) {
                    format.setBackground(background);
                }
                if(rule.bold)format.setFontWeight(QFont::Bold);
                QTextCursor cursor(preview->document());cursor.setPosition(offset+span.start);cursor.setPosition(offset+span.start+span.length,QTextCursor::KeepAnchor);cursor.mergeCharFormat(format);
            }
            offset+=int(line.size())+1;
        }
        if (limited) {
            error->setText(QStringLiteral("规则有效；试样达到匹配安全上限，部分高亮未计算。原文不会改变。"));
            theme::setState(error,"warning");
        }
    }
};

TerminalHighlightDialog::TerminalHighlightDialog(const HighlightRules &rules,QWidget *parent)
    :QDialog(parent) {
    setObjectName("terminalHighlightDialog");setWindowTitle(QStringLiteral("终端高亮规则"));setModal(true);
    resize(850,540);setMinimumSize(610,420);
    d_=std::make_unique<Impl>(this,rules);
}
TerminalHighlightDialog::~TerminalHighlightDialog(){
    // QWidget child teardown may emit layout/selection signals after the C++
    // dialog members are gone. Disconnect child callbacks while d_ is alive.
    for(auto *child:findChildren<QObject *>())QObject::disconnect(child,nullptr,this,nullptr);
}
HighlightRules TerminalHighlightDialog::rules()const{return d_->committed;}
void TerminalHighlightDialog::accept(){if(d_->validate()){d_->committed=d_->draft;QDialog::accept();}}
} // namespace rd


