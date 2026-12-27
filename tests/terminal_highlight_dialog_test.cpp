// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight_dialog.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTextCursor>
#include <QTextEdit>
#include <QLabel>
#include <QDir>
#include <cstdio>
using namespace rd;
namespace {
int checks=0, failures=0;
void check(bool ok,const char *name){++checks;if(!ok){++failures;std::fprintf(stderr,"FAIL %s\n",name);std::fflush(stderr);}}
void settle(){for(int i=0;i<4;++i)QApplication::processEvents();}
template<class T>T *find(QWidget &w,const char *name){return w.findChild<T *>(QString::fromLatin1(name));}
bool contained(QWidget *w,QWidget *parent){return w&&w->isVisible()&&parent->rect().contains(QRect(w->mapTo(parent,QPoint()),w->size()));}
QTextCharFormat formatAt(QTextEdit *text,const QString &needle){const auto at=text->toPlainText().indexOf(needle);if(at<0)return {};QTextCursor c(text->document());c.setPosition(at);c.movePosition(QTextCursor::Right,QTextCursor::KeepAnchor);return c.charFormat();}
}
int main(int argc,char **argv){
    QApplication app(argc,argv);theme::apply(app);auto font=app.font();font.setPointSize(11);app.setFont(font);
    HighlightRule warn;warn.pattern=QStringLiteral("WARN");warn.foregroundLight=QColor("#8D4200");warn.foregroundDark=QColor("#FFC85A");warn.bold=true;
    HighlightRule info;info.pattern=QStringLiteral("INFO");info.foregroundLight=QColor("#054B83");info.foregroundDark=QColor("#8CC8FF");
    HighlightRules initial{warn,info};
    {
        TerminalHighlightDialog dialog(initial);dialog.resize(850,540);dialog.show();settle();
        auto *table=find<QTableWidget>(dialog,"highlightRuleTable");auto *pattern=find<QLineEdit>(dialog,"highlightPattern");
        auto *regex=find<QCheckBox>(dialog,"highlightRegex");auto *preview=find<QTextEdit>(dialog,"highlightPreview");
        auto *themeBox=find<QComboBox>(dialog,"highlightPreviewTheme");auto *buttons=find<QDialogButtonBox>(dialog,"highlightButtons");
        check(table&&pattern&&regex&&preview&&themeBox&&buttons,"native editor controls exist");
        if(!table||!pattern||!regex||!preview||!themeBox||!buttons)return 1;
        check(dialog.width()==850&&dialog.height()==540&&contained(table,&dialog)&&contained(buttons,&dialog),"compact native dialog and fixed footer contained");
        check(table->rowCount()==2&&table->currentRow()==0&&pattern->text()=="WARN","ordered initial selection");
        check(preview->toPlainText().contains("[WARN]")&&formatAt(preview,"WARN").foreground().color()==warn.foregroundLight && formatAt(preview,"WARN").fontWeight()==QFont::Bold,"actual engine preview applies light foreground and bold to match span");
        themeBox->setCurrentIndex(1);settle();check(formatAt(preview,"WARN").foreground().color()==warn.foregroundDark,"preview dark uses same rule with dark color");
        regex->setChecked(true);pattern->setText("[");settle();check(!buttons->button(QDialogButtonBox::Ok)->isEnabled()&&find<QLabel>(dialog,"highlightError")->text().contains(QStringLiteral("无效")),"invalid regex blocks OK and displays error");
        dialog.accept();check(dialog.result()!=QDialog::Accepted&&dialog.rules().first().pattern=="WARN","invalid programmatic accept blocked and no mutation");
        regex->setChecked(false);pattern->setText("WARN");settle();check(buttons->button(QDialogButtonBox::Ok)->isEnabled(),"valid literal enables OK");
        table->item(0,1)->setCheckState(Qt::Unchecked);settle();check(!find<QCheckBox>(dialog,"highlightEnabled")->isChecked(),"table enabled state updates selected editor");
        find<QCheckBox>(dialog,"highlightEnabled")->setChecked(true);settle();check(table->item(0,1)->checkState()==Qt::Checked,"editor enabled state updates table");
        find<QPushButton>(dialog,"highlightAdd")->click();settle();check(table->rowCount()==3&&table->currentRow()==2,"add selects new independent rule");
        pattern->setText("CUSTOM");find<QPushButton>(dialog,"highlightUp")->click();settle();check(table->currentRow()==1&&table->item(1,2)->text()=="CUSTOM","priority up preserves selected draft");
        find<QPushButton>(dialog,"highlightDown")->click();settle();check(table->currentRow()==2,"priority down restores order");
        find<QPushButton>(dialog,"highlightDelete")->click();settle();check(table->rowCount()==2,"delete selected draft");
        find<QPushButton>(dialog,"highlightDefaults")->click();settle();check(table->rowCount()==TerminalHighlightEngine::defaults().size(),"restore defaults in draft only");
        dialog.reject();check(dialog.rules().size()==2&&dialog.rules().first().pattern=="WARN"&&dialog.rules().last().pattern=="INFO","cancel returns original rules unchanged");
    }
    {
        TerminalHighlightDialog dialog(initial);dialog.resize(850,540);dialog.show();settle();
        auto *pattern=find<QLineEdit>(dialog,"highlightPattern");auto *preview=find<QTextEdit>(dialog,"highlightPreview");
        pattern->setText("CUSTOM");find<QLineEdit>(dialog,"highlightPreviewInput")->setText("CUSTOM unique_trial_text");
        find<QCheckBox>(dialog,"highlightWholeLine")->setChecked(true);settle();
        check(formatAt(preview,"unique_trial_text").foreground().color()==warn.foregroundLight,"custom test text whole-line preview uses actual engine");
        find<QPushButton>(dialog,"highlightForegroundLightNone")->click();settle();
        check(!formatAt(preview,"CUSTOM").foreground().color().isValid() || formatAt(preview,"CUSTOM").foreground().color()!=warn.foregroundLight,"clear color override updates preview");
        dialog.accept();const auto saved=dialog.rules();
        check(dialog.result()==QDialog::Accepted&&saved.size()==2&&saved.first().pattern=="CUSTOM"&&saved.first().wholeLine&&!saved.first().foregroundLight.isValid(),"valid OK commits only customized rule copy");
    }
    check(initial.first().pattern=="WARN"&&initial.first().foregroundLight==warn.foregroundLight,"caller source vector unchanged");
    for(int i=0;i<30;++i){TerminalHighlightDialog dialog(initial);dialog.resize(720,480);dialog.show();settle();find<QPushButton>(dialog,"highlightAdd")->click();dialog.reject();}
    check(true,"30 native dialog create/edit/reject/destroy cycles");
    if(qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI")){
        TerminalHighlightDialog dialog(initial);dialog.show();settle();check(dialog.devicePixelRatioF()>1,"actual high-DPI scaling");
    }
    if(argc>1){
        const QDir output(QString::fromLocal8Bit(argv[1]));
        TerminalHighlightDialog dialog(TerminalHighlightEngine::defaults());dialog.resize(850,540);dialog.show();settle();
        check(dialog.grab().save(output.filePath("highlight-dialog-light.png")),"capture actual light default-rule editor");
        dialog.hide();theme::setAppearance(app,theme::Appearance::Dark);app.setFont(font);
        TerminalHighlightDialog dark(TerminalHighlightEngine::defaults());dark.resize(850,540);dark.show();settle();
        check(dark.grab().save(output.filePath("highlight-dialog-dark.png")),"capture actual dark default-rule editor");
    }
    std::fprintf(stderr,"terminal highlight dialog: %d checks, %d failures\n",checks,failures);return failures?1:0;
}

