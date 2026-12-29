// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include "ui/theme.h"
#include <QEvent>
#include <QStyle>
#include <QFontMetrics>
#include <QFrame>
#include <QSplitter>
#include <QScrollArea>
#include <QMenu>
#include <QShortcut>
#include <QItemSelectionModel>
#include <QAction>
#include <QKeySequence>
#include <QSizePolicy>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QSpinBox>
#include <QTableWidget>
#include <QStackedWidget>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QMessageBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QTextOption>
#include <QDir>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QStyledItemDelegate>
#include <QRegularExpressionValidator>
#include <QLocale>
#include <cmath>
#include <atomic>
#include <QVariant>
#include <QJsonArray>
#include <utility>

namespace rd {
namespace {
// Separate GUI attempts from persisted row keys, even when two views share a hub.
quint64 physicalAttemptOwner() {
    static std::atomic<quint64> next{quint64(1) << 63};
    return next.fetch_add(1, std::memory_order_relaxed);
}
const QString demoDbc = QStringLiteral("VERSION \"RadarDesk synthetic demo\"\n"
                                       "NS_ :\nBS_:\nBU_: Demo\n"
                                       "BO_ 801 Demo_Status: 12 Demo\n"
                                       " SG_ DemoLevel : 0|8@1+ (0.5,0) [0|100] \"%\" Demo\n"
                                       " SG_ Mode : 8|8@1+ (1,0) [0|2] \"\" Demo\n"
                                       " SG_ DemoValue : 23|16@0+ (1,0) [0|65535] \"\" Demo\n"
                                       "VAL_ 801 Mode 0 \"IDLE\" 1 \"ACTIVE\" 2 \"TEST\" ;\n");
// Project files may refer to an absent definition. Resolve only an
// explicitly configured, lexically local path (never a same-name search).
// Reject network/device/resource/URI shapes before normalizing or accessing.
QString configuredLocalDbc(const QString &input, const QString &projectDirectory) {
    const auto safeShape = [](const QString &value) {
        if (value.isEmpty() || value.size() > 2048 || value.trimmed().isEmpty())
            return false;
        for (const QChar c : value)
            if (c.category() == QChar::Other_Control)
                return false;
        QString shape = value;
        shape.replace('\\', '/');
        if (shape.startsWith("//") || shape.startsWith(":/") || shape.contains("://"))
            return false;
#ifdef Q_OS_WIN
        static const QRegularExpression drive(QStringLiteral("^[A-Za-z]:/"));
        if (shape.contains(':') && (!drive.match(shape).hasMatch() || shape.mid(2).contains(':')))
            return false;
        static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)"),
                                                QRegularExpression::CaseInsensitiveOption);
        const auto parts = shape.split('/', Qt::SkipEmptyParts);
        for (const auto &part : parts)
            if (part != "." && part != ".." &&
                (reserved.match(part).hasMatch() || part.endsWith('.') || part.endsWith(' ')))
                return false;
#else
        if (shape.contains(':'))
            return false;
#endif
        return true;
    };
    if (!safeShape(input))
        return {};
    const auto native = QDir::fromNativeSeparators(input);
    const auto base = projectDirectory.isEmpty() ? QDir::current() : QDir(projectDirectory);
    const auto resolved = QDir::cleanPath(QDir::isAbsolutePath(native) ? native : base.absoluteFilePath(native));
    if (!safeShape(resolved) || !QDir::isAbsolutePath(resolved))
        return {};
#ifdef Q_OS_WIN
    // Root-relative and drive-relative references are not stable identities.
    static const QRegularExpression absoluteDrive(QStringLiteral("^[A-Za-z]:/"));
    if (!absoluteDrive.match(resolved).hasMatch())
        return {};
#else
    for (const auto &root : {QStringLiteral("/dev"), QStringLiteral("/proc"), QStringLiteral("/sys")})
        if (resolved == root || resolved.startsWith(root + '/'))
            return {};
#endif
    return resolved;
}
QLabel *caption(const QString &label, QWidget *parent = nullptr,
                const QString &role = QStringLiteral("muted")) {
    auto *title = new QLabel(label, parent);
    theme::setRole(title, role);
    return title;
}
void annotate(QPushButton *b, const QString &glyph, theme::Tone tone = theme::Tone::Neutral,
              bool compact = false, const QString &role = {}) {
    b->setProperty("txGlyph", glyph);
    b->setProperty("txTone", int(tone));
    b->setIcon(theme::icon(glyph, tone));
    b->setIconSize(QSize(16, 16));
    if (!role.isEmpty())
        theme::setRole(b, role);
    if (compact) {
        const QString label = b->text();
        b->setAccessibleName(label);
        b->setToolTip(label);
        b->setText({});
        b->setFlat(true);
        b->setFixedSize(24, 25);
        b->setStyleSheet(QStringLiteral("QPushButton{padding:1px;border:1px solid transparent}"));
    }
}
QPushButton *button(const QString &title, const QString &objectName, QWidget *parent) {
    auto *b = new QPushButton(title, parent);
    b->setObjectName(objectName);
    return b;
}
QFrame *separator(QWidget *parent) {
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    line->setObjectName(QStringLiteral("txDivider"));
    line->setFixedHeight(1);
    return line;
}
QString durationText(bool period, int interval, bool sequence = false, int offset = 0) {
    return sequence ? QStringLiteral("序列 +%1ms").arg(offset)
           : period ? QStringLiteral("周期 %1 ms").arg(interval)
                    : QStringLiteral("单次");
}
QString frameDescription(const CanPacket &p) {
    return (p.extended ? QStringLiteral("扩展") : QStringLiteral("标准")) +
           (p.fd ? (p.brs ? QStringLiteral(" FD+BRS") : QStringLiteral(" FD")) : QStringLiteral(" CAN"));
}

// The text editor is the single source of truth. Pasting continuous HEX and
// editing a byte in the grid both go through the same frame validation.
bool parsePayload(const QString &text, QByteArray &data) {
    data.clear();
    static const QRegularExpression groups(QStringLiteral("^(?:[0-9A-Fa-f]{2})+$"));
    const auto parts = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (const auto &part : parts) {
        if (!groups.match(part).hasMatch())
            return false;
        data += QByteArray::fromHex(part.toLatin1());
    }
    return true;
}

// The HEX column fills spare space but never shrinks below a legible heading
// and a few bytes. When space is tight the table scrolls horizontally instead.
class TxJobsTable final : public QTableWidget {
  public:
    explicit TxJobsTable(QWidget *parent) : QTableWidget(0, 10, parent) {}
    void enablePayloadSizing() {
        auto *header = horizontalHeader();
        header->setSectionResizeMode(9, QHeaderView::Fixed);
        connect(header, &QHeaderView::sectionResized, this, [this](int column, int, int) {
            if (column != 9) scheduleFit();
        });
        connect(header, &QHeaderView::geometriesChanged, this, [this] { scheduleFit(); });
        ready_ = true;
        scheduleFit();
    }
  protected:
    void resizeEvent(QResizeEvent *event) override {
        QTableWidget::resizeEvent(event);
        scheduleFit();
    }
    void changeEvent(QEvent *event) override {
        QTableWidget::changeEvent(event);
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange)
            scheduleFit();
    }
  private:
    void scheduleFit() {
        if (!ready_ || pending_) return;
        pending_ = true;
        QTimer::singleShot(0,this,[this] {
            pending_ = false;
            auto *header = horizontalHeader();
            QFont font = header->font();
            font.setWeight(QFont::DemiBold);
            const QFontMetrics metrics(font);
            const int padding = 2*qMax(4,header->style()->pixelMetric(QStyle::PM_HeaderMargin))+8;
            const int minimum = qMax(metrics.horizontalAdvance(horizontalHeaderItem(9)->text()),
                                     fontMetrics().horizontalAdvance(QStringLiteral("00 00 00 00"))) + padding;
            int remaining = viewport()->width();
            for (int c=0; c<columnCount(); ++c)
                if (c!=9 && !isColumnHidden(c)) remaining -= columnWidth(c);
            const int width = qMax(minimum,remaining);
            if (columnWidth(9)!=width) header->resizeSection(9,width);
        });
    }
    bool ready_ = false, pending_ = false;
};

class TxSummaryLabel final : public QLabel {
  public:
    void showCounts(const QString &full, const QString &compact, const QString &count) {
        full_ = full; compact_ = compact; count_ = count;
        setAccessibleName(full);
        fit();
    }
  protected:
    void resizeEvent(QResizeEvent *event) override { QLabel::resizeEvent(event); fit(); }
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type()==QEvent::FontChange || event->type()==QEvent::StyleChange) fit();
    }
  private:
    void fit() {
        if (count_.isEmpty()) return;
        const auto fm=fontMetrics();
        const int available=contentsRect().width();
        const int usefulMin=fm.horizontalAdvance(count_)+2;
        if (minimumWidth()!=usefulMin) setMinimumWidth(usefulMin);
        const QString display = fm.horizontalAdvance(full_)<=available ? full_
            : fm.horizontalAdvance(compact_)<=available ? compact_ : count_;
        if (text()!=display) setText(display);
    }
    QString full_, compact_, count_;
};

class HexByteDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override {
        auto *field = new QLineEdit(parent);
        field->setAlignment(Qt::AlignCenter);
        field->setMaxLength(2);
        field->setValidator(new QRegularExpressionValidator(
            QRegularExpression(QStringLiteral("[0-9A-Fa-f]{2}")),field));
        return field;
    }
};

// Only explicit length changes can append zeroes or truncate. Invalid FD
// lengths typed in the text field remain visible and never become sendable.
class PayloadEditor final : public QWidget {
  public:
    PayloadEditor(QLineEdit *text, QComboBox *format) : text_(text), format_(format) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        auto *fields = new QHBoxLayout;
        fields->setSpacing(5);
        length_ = new QComboBox(this);
        length_->setObjectName("txLength");
        length_->setMinimumContentsLength(4);
        length_->setToolTip(QStringLiteral("调整长度会在末尾补 00 或截去多余字节。手动输入时按原始长度校验。"));
        fields->addWidget(caption(QStringLiteral("长度"), this));
        fields->addWidget(length_);
        fields->addWidget(caption(QStringLiteral("数据 HEX"), this));
        text_->setPlaceholderText(QStringLiteral("粘贴或输入 HEX，如 12 34 AB CD"));
        theme::setRole(text_, "mono");
        fields->addWidget(text_, 1);
        layout->addLayout(fields);

        grid_ = new QTableWidget(0, 8, this);
        grid_->setObjectName("txByteGrid");
        grid_->setAccessibleName(QStringLiteral("报文字节编辑器"));
        grid_->setItemDelegate(new HexByteDelegate(grid_));
        grid_->setSelectionMode(QAbstractItemView::SingleSelection);
        grid_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                               QAbstractItemView::AnyKeyPressed);
        grid_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        grid_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        grid_->setAlternatingRowColors(true);
        grid_->setFont(text_->font());
        grid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        grid_->horizontalHeader()->setMinimumSectionSize(26);
        grid_->verticalHeader()->setMinimumWidth(38);
        grid_->verticalHeader()->setDefaultSectionSize(26);
        grid_->setLocale(QLocale::c());
        QStringList headings;
        for (int col = 0; col < 8; ++col)
            headings.append(QStringLiteral("%1").arg(col,2,16,QLatin1Char('0')));
        grid_->setHorizontalHeaderLabels(headings);
        layout->addWidget(grid_);
        layout->addStretch();
        connect(length_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
            QByteArray bytes;
            if (index < 0 || !parsePayload(text_->text(), bytes))
                return;
            const int len = length_->itemData(index).toInt();
            bytes = bytes.left(len).leftJustified(len, '\0');
            text_->setText(hexBytes(bytes));
        });
        connect(grid_, &QTableWidget::cellChanged, this, [this](int row, int col) {
            QByteArray bytes;
            const int offset = row * 8 + col;
            bool ok = false;
            const QString value = grid_->item(row, col)->text();
            const int byte = value.toInt(&ok, 16);
            if (!ok || value.size()!=2 || byte < 0 || byte > 255 || !parsePayload(text_->text(),bytes) ||
                offset < 0 || offset >= bytes.size()) {
                sync();
                return;
            }
            bytes[offset] = char(byte);
            text_->setText(hexBytes(bytes));
            sync();
        });
        connect(text_, &QLineEdit::textChanged, this, [this] { sync(); });
        connect(format_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { sync(); });
        sync();
    }
  private:
    void sync() {
        const QSignalBlocker block(grid_);
        QByteArray bytes;
        const bool parsed = parsePayload(text_->text(),bytes);
        if (!parsed) bytes.clear();
        const int cap = format_->currentIndex() == 0 ? 64 : 8;
        if (length_->count()==0 || length_->itemData(length_->count()-1).toInt()!=cap) {
            length_->clear();
            for (int n=0;n<=cap;++n)
                if (dlcForLen(n)>=0) length_->addItem(QString::number(n)+QStringLiteral(" B"),n);
        }
        length_->setEnabled(parsed && bytes.size() <= 64);
        length_->setCurrentIndex(parsed ? length_->findData(int(bytes.size())) : -1);
        const int count = qMin(64,int(bytes.size()));
        const int rows = qMax(1,(count+7)/8);
        grid_->setRowCount(rows);
        for (int row=0;row<rows;++row) {
            if (!grid_->verticalHeaderItem(row))
                grid_->setVerticalHeaderItem(row,new QTableWidgetItem(QStringLiteral("%1").arg(8*row,2,16,QLatin1Char('0')).toUpper()));
            for (int col=0;col<8;++col) {
                const int pos=row*8+col;
                auto *cell=grid_->item(row,col);
                if (!cell) {
                    cell=new QTableWidgetItem;
                    cell->setTextAlignment(Qt::AlignCenter);
                    grid_->setItem(row,col,cell);
                }
                const bool used=pos<count;
                cell->setFlags(used ? Qt::ItemIsEditable | Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags);
                cell->setText(used ? QStringLiteral("%1").arg(quint8(bytes[pos]),2,16,QLatin1Char('0')).toUpper()
                                   : QStringLiteral("·"));
                cell->setToolTip(used ? QStringLiteral("Byte %1 · 双击编辑").arg(pos) : QString());
            }
        }
        grid_->setFixedHeight(grid_->horizontalHeader()->sizeHint().height()+
                              grid_->verticalHeader()->length()+2*grid_->frameWidth()+2);
    }
    QLineEdit *text_;
    QComboBox *format_, *length_;
    QTableWidget *grid_;
};
} // namespace
TxPanel::TxPanel(EventHub *hub, QWidget *parent, bool demoExamples)
    : QWidget(parent), hub_(hub), demoExamples_(demoExamples), managedBinding_(!demoExamples) {
    Q_ASSERT(hub_);
    setObjectName(QStringLiteral("canTxPanel"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 3, 4, 3);
    root->setSpacing(4);
    gate_ = new QLabel;
    gate_->setObjectName(QStringLiteral("txGateState"));
    gate_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    gate_->setMinimumWidth(0);
    stop_ = button(QStringLiteral("停止发送"), QStringLiteral("txStopAll"), this);
    annotate(stop_, QStringLiteral("stop"), theme::Tone::Danger, false, QStringLiteral("danger"));
    sequenceRun_ = button(QStringLiteral("启动序列…"), QStringLiteral("txRunSequence"), this);
    sequenceStop_ = button(QStringLiteral("停止序列"), QStringLiteral("txStopSequence"), this);
    annotate(sequenceRun_, QStringLiteral("play"), theme::Tone::Success);
    annotate(sequenceStop_, QStringLiteral("stop"), theme::Tone::Danger);
    if (demoExamples_) {
        auto *bar = new QHBoxLayout;
        bar->addWidget(gate_);
        bar->addStretch();
        bar->addWidget(stop_);
        root->addLayout(bar);
    }
    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setObjectName(QStringLiteral("txWorkbenchSplit"));
    splitter->setChildrenCollapsible(false);
    auto *plan = new QWidget(splitter);
    auto *planLayout = new QVBoxLayout(plan);
    planLayout->setContentsMargins(0, 0, 0, 0);
    planLayout->setSpacing(2);
    auto *planBar = new QHBoxLayout;
    planBar->setSpacing(3);
    planBar->addWidget(caption(QStringLiteral("报文发送"), plan, QStringLiteral("section")));
    summary_ = new TxSummaryLabel;
    summary_->setObjectName(QStringLiteral("txPlanSummary"));
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(summary_, QStringLiteral("muted"));
    planBar->addWidget(summary_, 1);
    auto *newDraft = button(QStringLiteral("新建"), QStringLiteral("txNewDraft"), plan);
    annotate(newDraft, QStringLiteral("plus"), theme::Tone::Primary, !demoExamples_);
    if (demoExamples_) {
        planBar->addWidget(sequenceRun_);
        planBar->addWidget(sequenceStop_);
    } else {
        sequenceRun_->hide();
        sequenceStop_->hide();
    }
    planBar->addWidget(newDraft);
    auto *exchange=button(QStringLiteral("草稿文件"),QStringLiteral("txDraftExchange"),plan);
    exchange->setAccessibleName(QStringLiteral("发送草稿文件交换"));
    exchange->setToolTip(QStringLiteral("交换离线草稿文件，不连接设备、不发送"));
    exchange->setAutoDefault(false);
    auto *exchangeMenu=new QMenu(exchange);
    exchangeMenu->setObjectName(QStringLiteral("txDraftExchangeMenu"));
    exchangeMenu->setToolTipsVisible(true);
    importDrafts_=exchangeMenu->addAction(QStringLiteral("导入草稿文件…"),this,[this]{importDraftFile();});
    importDrafts_->setObjectName(QStringLiteral("txImportDrafts"));
    exchangeMenu->addSeparator();
    exportSelectedDraft_=exchangeMenu->addAction(QStringLiteral("导出所选草稿…"),this,[this]{exportDraftFile(true);});
    exportSelectedDraft_->setObjectName(QStringLiteral("txExportSelectedDraft"));
    exportAllDrafts_=exchangeMenu->addAction(QStringLiteral("导出全部草稿…"),this,[this]{exportDraftFile(false);});
    exportAllDrafts_->setObjectName(QStringLiteral("txExportAllDrafts"));
    exchange->setMenu(exchangeMenu);
    connect(exchangeMenu,&QMenu::aboutToShow,this,&TxPanel::refreshDraftExchange);
    annotate(exchange, QStringLiteral("folder"), theme::Tone::Neutral, !demoExamples_);
    exchange->setToolTip(QStringLiteral("导入 / 导出草稿"));
    if (!demoExamples_) exchange->setFixedWidth(36);
    planBar->addWidget(exchange);
    planLayout->addLayout(planBar);
    jobsTable_ = new TxJobsTable(plan);
    jobsTable_->setObjectName(QStringLiteral("txJobs"));
    jobsTable_->setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("通道"),
                                          QStringLiteral("ID (HEX)"), QStringLiteral("长度/DLC"),
                                          QStringLiteral("触发"), QStringLiteral("入队/结果"),
                                          QStringLiteral("状态"), QStringLiteral("执行"),
                                          QStringLiteral("类型"), QStringLiteral("数据 HEX")});
    // Keep stable logical columns for project and automation users.
    const int order[] = {7,0,2,1,8,3,4,5,6,9};
    auto *columns = jobsTable_->horizontalHeader();
    for (int pos=0; pos<10; ++pos)
        columns->moveSection(columns->visualIndex(order[pos]),pos);
    columns->setMinimumSectionSize(42);
    columns->setSectionResizeMode(QHeaderView::Interactive);
    for (int c : {1,2,3,4,5,6,8}) columns->setSectionResizeMode(c,QHeaderView::ResizeToContents);
    static_cast<TxJobsTable *>(jobsTable_)->enablePayloadSizing();
    jobsTable_->setColumnWidth(0,92);
    jobsTable_->setColumnHidden(4,!demoExamples_);
    auto *emptyLayout = new QVBoxLayout(jobsTable_->viewport());
    emptyList_ = new QLabel(QStringLiteral("列表为空，在下方编辑报文后点击「加入列表」"),jobsTable_->viewport());
    emptyList_->setObjectName("txEmptyList");
    emptyList_->setAlignment(Qt::AlignCenter);
    emptyList_->setAttribute(Qt::WA_TransparentForMouseEvents);
    theme::setRole(emptyList_,"muted");
    emptyLayout->addWidget(emptyList_);
    jobsTable_->verticalHeader()->setVisible(!demoExamples_);
    jobsTable_->verticalHeader()->setMinimumSectionSize(24);
    jobsTable_->verticalHeader()->setMinimumWidth(26);
    jobsTable_->setAlternatingRowColors(true);
    jobsTable_->setWordWrap(false);
    jobsTable_->setTextElideMode(Qt::ElideRight);
    jobsTable_->setShowGrid(false);
    jobsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    jobsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    jobsTable_->horizontalHeader()->setStretchLastSection(false);
    jobsTable_->setMinimumHeight(77);
    jobsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    jobsTable_->verticalHeader()->setDefaultSectionSize(demoExamples_ ? 32 : 28);
    jobsTable_->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Fixed);
    jobsTable_->setColumnWidth(7, demoExamples_ ? 132 : 70);
    jobsTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    jobsTable_->setContextMenuPolicy(Qt::CustomContextMenu);
    planLayout->addWidget(jobsTable_, 1);
    auto *selectedBar = demoExamples_ ? new QHBoxLayout : planBar;
    selection_ = new QLabel;
    selection_->setObjectName(QStringLiteral("txSelectedTask"));
    selection_->setTextFormat(Qt::PlainText);
    selection_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(selection_, QStringLiteral("muted"));
    if (demoExamples_) {
        selectedBar->addWidget(selection_, 1);
    } else {
        // Preview the selected saved row without replacing an unfinished editor draft.
        planLayout->addWidget(selection_);
        selection_->setAccessibleName(QStringLiteral("所选报文快照"));
    }
    selectedStart_ = button(QStringLiteral("发送所选"), QStringLiteral("txStartSelected"), plan);
    selectedStop_ = button(QStringLiteral("停止所选"), QStringLiteral("txStopSelected"), plan);
    selectedEdit_ = button(QStringLiteral("编辑"), QStringLiteral("txEditSelected"), plan);
    selectedCopy_ = button(QStringLiteral("复制"), QStringLiteral("txCopySelected"), plan);
    selectedDelete_ = button(QStringLiteral("删除"), QStringLiteral("txDeleteSelected"), plan);
    annotate(selectedStart_, QStringLiteral("play"), theme::Tone::Success);
    annotate(selectedStop_, QStringLiteral("stop"), theme::Tone::Danger);
    annotate(selectedEdit_, QStringLiteral("edit"), theme::Tone::Neutral, !demoExamples_);
    annotate(selectedCopy_, QStringLiteral("copy"), theme::Tone::Neutral, !demoExamples_);
    annotate(selectedDelete_, QStringLiteral("trash"), theme::Tone::Danger, !demoExamples_);
    if (demoExamples_) {
        selectedBar->addWidget(selectedStart_);
        selectedBar->addWidget(selectedStop_);
        planLayout->addLayout(selectedBar);
    } else {
        selectedStart_->hide();
        selectedStop_->hide();
    }
    for (auto *b : {selectedEdit_, selectedCopy_, selectedDelete_})
        selectedBar->addWidget(b);
    moveUp_ = button(QStringLiteral("上移"), "txMoveUp", plan);
    moveDown_ = button(QStringLiteral("下移"), "txMoveDown", plan);
    annotate(moveUp_, "moveUp", theme::Tone::Neutral, true);
    annotate(moveDown_, "moveDown", theme::Tone::Neutral, true);
    connect(moveUp_, &QPushButton::clicked, this, [this] { moveSelected(-1); });
    connect(moveDown_, &QPushButton::clicked, this, [this] { moveSelected(1); });
    if (!demoExamples_) {
        planBar->addWidget(moveUp_);
        planBar->addWidget(moveDown_);
        planBar->addSpacing(4);
        planBar->addWidget(stop_);
    } else {
        moveUp_->hide();
        moveDown_->hide();
    }
    auto *editorScroll = new QScrollArea(splitter);
    editorScroll->setObjectName(QStringLiteral("txDraftScroll"));
    editorScroll->setFrameShape(QFrame::NoFrame);
    editorScroll->setWidgetResizable(true);
    editorScroll->setMinimumHeight(158);
    splitter->addWidget(plan);
    splitter->addWidget(editorScroll);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    root->addWidget(splitter, 1);
    auto *editor = new QWidget(editorScroll);
    auto *editLayout = new QVBoxLayout(editor);
    editLayout->setContentsMargins(0, 2, 3, 2);
    editLayout->setSpacing(4);
    auto *nameBar = new QHBoxLayout;
    nameBar->setSpacing(6);
    nameBar->addWidget(caption(QStringLiteral("报文"), editor, QStringLiteral("section")));
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("txJobName"));
    name_->setPlaceholderText(QStringLiteral("未填写时使用报文名"));
    name_->setMaxLength(120);
    name_->setMinimumWidth(60);
    auto *frameBar = new QHBoxLayout;
    frameBar->setSpacing(5);
    mode_ = new QComboBox;
    mode_->setObjectName(QStringLiteral("txMode"));
    mode_->addItems({QStringLiteral("DBC 信号"), QStringLiteral("原始 HEX")});
    channel_ = new QComboBox;
    channel_->setObjectName(QStringLiteral("txChannel"));
    if (demoExamples_)
        channel_->addItems({QStringLiteral("CAN0"), QStringLiteral("CAN1")});
    else {
        channel_->addItem(QStringLiteral("未绑定 CAN"));
        channel_->setEnabled(false);
    }
    id_ = new QLineEdit(demoExamples_ ? QStringLiteral("0x321") : QString());
    id_->setObjectName(QStringLiteral("txId"));
    id_->setMaxLength(10);
    idFormat_ = new QComboBox;
    idFormat_->setObjectName(QStringLiteral("txIdFormat"));
    idFormat_->addItems({QStringLiteral("标准 11 位"), QStringLiteral("扩展 29 位")});
    frame_ = new QComboBox;
    frame_->setObjectName(QStringLiteral("txFrameFormat"));
    frame_->addItems({QStringLiteral("CAN FD"), QStringLiteral("Classic CAN")});
    brs_ = new QCheckBox(QStringLiteral("BRS"));
    brs_->setChecked(demoExamples_);
    brs_->setObjectName(QStringLiteral("txBrs"));
    trigger_ = new QComboBox;
    trigger_->setObjectName(QStringLiteral("txTrigger"));
    trigger_->addItems({QStringLiteral("单次"), QStringLiteral("周期"), QStringLiteral("序列单次")});
    interval_ = new QSpinBox;
    interval_->setObjectName(QStringLiteral("txIntervalMs"));
    interval_->setRange(50, 600000);
    interval_->setValue(100);
    interval_->setSuffix(QStringLiteral(" ms"));
    interval_->setEnabled(false);
    offset_ = new QSpinBox;
    offset_->setObjectName(QStringLiteral("txSequenceOffsetMs"));
    offset_->setRange(0, 600000);
    offset_->setValue(50);
    offset_->setSuffix(QStringLiteral(" ms"));
    offset_->setEnabled(false);
    nameBar->addWidget(mode_);
    nameBar->addWidget(caption(QStringLiteral("名称"),editor));
    nameBar->addWidget(name_,1);
    if (demoExamples_) {
        nameBar->addWidget(caption(QStringLiteral("通道"),editor));
        nameBar->addWidget(channel_);
    } else {
        channel_->setParent(editor);
        channel_->hide(); // the workspace already owns the source selector
    }
    id_->setPlaceholderText("0x000");
    theme::setRole(id_,"mono");
    for (auto *spin : {interval_, offset_}) spin->setLocale(QLocale::c());
    editLayout->addLayout(nameBar);
    id_->setMaximumWidth(105);
    idFormat_->setMaximumWidth(130);
    frame_->setMaximumWidth(115);
    frameBar->addWidget(caption(QStringLiteral("ID (HEX)"), editor));
    frameBar->addWidget(id_);
    frameBar->addWidget(idFormat_);
    frameBar->addWidget(frame_);
    frameBar->addWidget(brs_);
    frameBar->addSpacing(6);
    triggerLabel_=caption(QStringLiteral("触发"),editor);
    frameBar->addWidget(triggerLabel_);
    frameBar->addWidget(trigger_);
    interval_->setMaximumWidth(100);
    offset_->setMaximumWidth(100);
    interval_->setVisible(false);
    offset_->setVisible(false);
    interval_->setToolTip(QStringLiteral("周期：50–600000 ms"));
    offset_->setToolTip(QStringLiteral("序列相对偏移：0–600000 ms"));
    frameBar->addWidget(interval_);
    frameBar->addWidget(offset_);
    frameBar->addStretch();
    editLayout->addLayout(frameBar);
    editLayout->addWidget(separator(editor));
    page_ = new QStackedWidget(editor);
    auto *dbcPage = new QWidget;
    auto *dbcLayout = new QVBoxLayout(dbcPage);
    dbcLayout->setContentsMargins(0, 0, 0, 0);
    dbcLayout->setSpacing(3);
    auto *dbBar = new QHBoxLayout;
    dbInfo_ = new QLabel;
    dbInfo_->setObjectName(QStringLiteral("txDbInfo"));
    dbInfo_->setTextFormat(Qt::PlainText);
    dbInfo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(dbInfo_, QStringLiteral("muted"));
    auto *import = button(QStringLiteral("导入 DBC…"), QStringLiteral("txImportDbc"), dbcPage);
    message_ = new QComboBox;
    message_->setObjectName(QStringLiteral("txDbcMessage"));
    message_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    message_->setMinimumContentsLength(12);
    dbBar->addWidget(caption(QStringLiteral("DBC"), dbcPage, QStringLiteral("section")));
    dbBar->addWidget(dbInfo_, 1);
    dbBar->addWidget(message_, 3);
    annotate(import, QStringLiteral("import"), theme::Tone::Neutral, !demoExamples_);
    dbBar->addWidget(import);
    dbcLayout->addLayout(dbBar);
    dbcLayout->addWidget(caption(QStringLiteral("数据字节 (HEX)"), dbcPage, "section"));
    encodedBytes_ = new QTableWidget(1, 8, dbcPage);
    encodedBytes_->setObjectName("txEncodedBytes");
    encodedBytes_->setAccessibleName(QStringLiteral("DBC 编码后的字节，只读"));
    encodedBytes_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    encodedBytes_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    encodedBytes_->verticalHeader()->setDefaultSectionSize(24);
    encodedBytes_->verticalHeader()->setMinimumWidth(36);
    encodedBytes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    encodedBytes_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    for (int col=0; col<8; ++col)
        encodedBytes_->setHorizontalHeaderItem(col, new QTableWidgetItem(QStringLiteral("%1").arg(col,2,16,QLatin1Char('0'))));
    dbcLayout->addWidget(encodedBytes_);
    dbcLayout->addWidget(caption(QStringLiteral("信号"),dbcPage,"section"));
    signalTable_ = new QTableWidget(0, 8, dbcPage);
    signalTable_->setObjectName(QStringLiteral("txSignals"));
    signalTable_->setHorizontalHeaderLabels({QStringLiteral("信号名"), QStringLiteral("物理值"),
                                             QStringLiteral("范围"), QStringLiteral("比例/偏移"),
                                             QStringLiteral("格式"), QStringLiteral("原始值"),
                                             QStringLiteral("起始位"), QStringLiteral("位长")});
    const int signalOrder[] = {0,1,5,6,7,2,3,4};
    for (int i=0; i<8; ++i) {
        auto *header = signalTable_->horizontalHeader();
        header->moveSection(header->visualIndex(signalOrder[i]),i);
    }
    signalTable_->verticalHeader()->hide();
    signalTable_->setAlternatingRowColors(true);
    signalTable_->setShowGrid(false);
    signalTable_->verticalHeader()->setDefaultSectionSize(28);
    signalTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    signalTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    signalTable_->horizontalHeader()->setMinimumSectionSize(52);
    signalTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    signalTable_->setColumnWidth(0,172);
    signalTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    signalTable_->horizontalHeader()->setStretchLastSection(false);
    signalTable_->setMinimumHeight(116);
    signalTable_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    dbcLayout->addWidget(signalTable_);
    rawHex_ = new QLineEdit(demoExamples_ ? QStringLiteral("32 01 03 E8 00 00 00 00 00 00 00 00") : QString());
    rawHex_->setObjectName(QStringLiteral("txRawHex"));
    auto *rawPage = new PayloadEditor(rawHex_, frame_);
    decodedSignals_ = new QTableWidget(0, 6, rawPage);
    decodedSignals_->setObjectName("txDecodedSignals");
    decodedSignals_->setAccessibleName(QStringLiteral("当前 HEX 草稿的 DBC 信号，只读"));
    decodedSignals_->setHorizontalHeaderLabels({QStringLiteral("信号名"),QStringLiteral("物理值"),
        QStringLiteral("原始值"),QStringLiteral("单位"),QStringLiteral("起始位"),QStringLiteral("位长")});
    decodedSignals_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    decodedSignals_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    decodedSignals_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    decodedSignals_->horizontalHeader()->setMinimumSectionSize(66);
    decodedSignals_->verticalHeader()->hide();
    decodedSignals_->verticalHeader()->setDefaultSectionSize(24);
    decodedSignals_->setAlternatingRowColors(true);
    decodedSignals_->setShowGrid(false);
    decodedSignals_->setMinimumHeight(110);
    decodedSignals_->hide();
    auto *rawLayout = static_cast<QVBoxLayout *>(rawPage->layout());
    rawLayout->insertWidget(rawLayout->count()-1, decodedSignals_, 1);
    page_->addWidget(dbcPage);
    page_->addWidget(rawPage);
    editLayout->addWidget(page_);
    root->addWidget(separator(this));
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    validation_->setObjectName(QStringLiteral("txValidation"));
    preview_ = new QLabel;
    preview_->setWordWrap(true);
    preview_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    preview_->setObjectName(QStringLiteral("txHexPreview"));
    preview_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    theme::setRole(preview_, QStringLiteral("mono"));
    // Pin validation and encoded payload outside the scrollable signal editor.
    auto *stateRow = new QHBoxLayout;
    stateRow->addWidget(validation_,1);
    if (!demoExamples_) stateRow->addWidget(gate_);
    root->addLayout(stateRow);
    // The byte grids are the persistent wire preview. Keep the full
    // selectable text for the separate simulation workflow.
    root->addWidget(preview_);
    preview_->setVisible(demoExamples_);
    auto *actions = new QHBoxLayout;
    add_ = button(QStringLiteral("加入列表"), QStringLiteral("txAddJob"), editor);
    annotate(add_, QStringLiteral("save"), theme::Tone::Neutral);
    single_ = button(QStringLiteral("仿真单发"), QStringLiteral("txSendOnce"), editor);
    annotate(single_, QStringLiteral("send"), theme::Tone::OnDark, false, QStringLiteral("primary"));
    single_->setMinimumWidth(104);
    single_->setToolTip(QStringLiteral("发送当前编辑的报文一次，不修改列表"));
    single_->setAutoDefault(false);
    add_->setToolTip(QStringLiteral("仅保存编辑内容，不发送"));
    cancelEdit_ = button(QStringLiteral("取消编辑"), QStringLiteral("txCancelEdit"), editor);
    annotate(cancelEdit_, QStringLiteral("close"), theme::Tone::Neutral);
    cancelEdit_->hide();
    notice_ = new QLabel;
    notice_->setObjectName(QStringLiteral("txNotice"));
    notice_->setTextFormat(Qt::PlainText);
    notice_->setWordWrap(true);
    notice_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    theme::setRole(notice_, QStringLiteral("muted"));
    actions->addWidget(notice_,1);
    actions->addWidget(cancelEdit_);
    actions->addWidget(add_);
    actions->addWidget(single_);
    root->addLayout(actions);
    editorScroll->setWidget(editor);
    splitter->setSizes({175, 275});
    connect(newDraft, &QPushButton::clicked, this, [this] {
        resetEditor();
        id_->setFocus();
        jobsTable_->clearSelection();
        jobsTable_->setCurrentCell(-1, -1);
        notice_->setText(QStringLiteral("正在新建报文，加入列表仅保存。"));
        refreshSelection();
    });
    connect(jobsTable_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this] { refreshSelection(); });
    connect(jobsTable_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < jobs_.size())
            editJob(jobs_.at(row).key);
    });
    connect(selectedStart_, &QPushButton::clicked, this, [this] { startJob(selectedKey()); });
    connect(selectedStop_, &QPushButton::clicked, this, [this] { stopJob(selectedKey()); });
    connect(selectedEdit_, &QPushButton::clicked, this, [this] { editJob(selectedKey()); });
    connect(selectedCopy_, &QPushButton::clicked, this, [this] { copyJob(selectedKey()); });
    connect(selectedDelete_, &QPushButton::clicked, this, [this] { removeJob(selectedKey()); });
    connect(jobsTable_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        const auto index = jobsTable_->indexAt(point);
        if (!index.isValid())
            return;
        jobsTable_->setCurrentCell(index.row(), 0);
        QMenu menu(this);
        auto bind = [&menu](const QString &name, QPushButton *b) {
            auto *a = menu.addAction(name);
            a->setEnabled(b->isEnabled());
            QObject::connect(a, &QAction::triggered, b, &QPushButton::click);
        };
        bind(QStringLiteral("发送所选报文"), selectedStart_);
        menu.addSeparator();
        bind(QStringLiteral("编辑报文 (F2)"), selectedEdit_);
        bind(QStringLiteral("复制草稿 (Ctrl+D)"), selectedCopy_);
        bind(QStringLiteral("停止任务 (Esc)"), selectedStop_);
        bind(QStringLiteral("删除草稿"), selectedDelete_);
        menu.exec(jobsTable_->viewport()->mapToGlobal(point));
    });
    auto shortcut = [this](const QKeySequence &key, QPushButton *target) {
        auto *s = new QShortcut(key, jobsTable_);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, [target] {
            if (target->isEnabled())
                target->click();
        });
    };
    shortcut(QKeySequence(Qt::Key_F2), selectedEdit_);
    shortcut(QKeySequence(QStringLiteral("Ctrl+D")), selectedCopy_);
    shortcut(QKeySequence(Qt::Key_Escape), selectedStop_);
    connect(mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { setMode(); });
    connect(channel_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refreshMessages(); });
    connect(idFormat_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refreshPreview(); });
    connect(frame_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (frame_->currentIndex() == 1)
            brs_->setChecked(false);
        brs_->setEnabled(frame_->currentIndex() == 0);
        refreshPreview();
    });
    connect(brs_, &QCheckBox::toggled, this, [this] { refreshPreview(); });
    connect(id_, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(rawHex_, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(trigger_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        interval_->setEnabled(trigger_->currentIndex() == 1);
        offset_->setEnabled(trigger_->currentIndex() == 2);
        interval_->setVisible(trigger_->currentIndex() == 1);
        offset_->setVisible(trigger_->currentIndex() == 2);
        refreshPreview();
    });
    connect(message_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        rebuildSignalEditors();
        refreshPreview();
    });
    connect(import, &QPushButton::clicked, this, [this] {
        if (!draftChannelAllowed(channel_->currentText()))
            return;
        const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("导入 DBC"), {},
                                                       QStringLiteral("DBC (*.dbc);;所有文件 (*)"));
        if (path.isEmpty())
            return;
        QString error;
        if (!loadDbc(channel_->currentText(), path, &error))
            QMessageBox::warning(this, QStringLiteral("DBC 导入失败"), error);
    });
    connect(stop_, &QPushButton::clicked, this, &TxPanel::stopAll);
    connect(sequenceRun_, &QPushButton::clicked, this, &TxPanel::runSequence);
    connect(sequenceStop_, &QPushButton::clicked, this, &TxPanel::cancelSequence);
    connect(cancelEdit_, &QPushButton::clicked, this, [this] {
        resetEditor();
        notice_->setText(QStringLiteral("已取消编辑；列表中的原报文未更改。"));
    });
    connect(add_, &QPushButton::clicked, this, &TxPanel::addJob);
    connect(single_, &QPushButton::clicked, this, [this] {
        if (!canTransmitChannel(channel_->currentText()) || !hub_->prepareManualCanTx()) return;
        CanPacket p;
        QString c, n, e;
        if (dbcEdit_ == DbcEdit::Review || !readDraft(p, c, n, e) || !canTransmitChannel(c))
            return;
        const bool physical = hub_->externalCanTxMode();
        if (conflicts(c, p)) {
            notice_->setText(QStringLiteral("此通道/ID 有活动任务，请先停止"));
            return;
        }
        const quint64 owner = physical ? physicalAttemptOwner() : nextKey_++;
        if (hub_->enqueueCanOwned(c, p, owner, &e)) {
            lastSingleKey_ = owner;
            notice_->setText(QStringLiteral("%1 · %2 · %3 B · %4")
                .arg(c, formatId(p.id)).arg(p.data.size())
                .arg(physical ? QStringLiteral("已入队，等待 SDK 结果") : QStringLiteral("仿真已入队")));
        } else {
            notice_->setText(e);
        }
    });
    connect(hub_, &EventHub::stateChanged, this, &TxPanel::refreshGate);
    // Stop applies to every sender sharing this hub. The connection can stay
    // available, so a readiness change alone cannot retire the queued rows.
    connect(hub_, &EventHub::physicalTxStopRequested, this, [this] {
        cancelTimers();
        refreshJobs();
    });
    connect(hub_, &EventHub::physicalCanTxReceipt, this, &TxPanel::onPhysicalReceipt);
    connect(hub_, &EventHub::eventBatch, this, [this](const QVector<RawEvent> &events) {
        if (hub_->replayMode())
            return;
        bool changed = false;
        for (const auto &e : events)
            if (e.tx && e.txOwner && !e.sourceKey.startsWith(QStringLiteral("physical/"))) {
                if (e.txOwner == lastSingleKey_) {
                    lastSingleKey_ = 0;
                    notice_->setText(QStringLiteral("%1 · %2 · %3 B · %4")
                        .arg(e.channel,formatId(e.can.id)).arg(e.can.data.size())
                        .arg(QStringLiteral("仿真已发布")));
                }
                if (auto *j = findJob(e.txOwner)) {
                    ++j->published;
                    changed = true;
                    if (!j->periodic && j->status == QStringLiteral("已入队")) {
                        j->status = QStringLiteral("已发布(模拟)");
                        changed = true;
                    }
                }
            }
        if (changed) {
            refreshJobs();
            refreshPreview();
        }
    });
    labels_[0] = labels_[1] = QStringLiteral("未映射 DBC");
    if (demoExamples_) {
        QString error;
        if (databases_[0].loadText(demoDbc, &error))
            labels_[0] = QStringLiteral("Demo_Radar · 合成");
        else
            labels_[0] = QStringLiteral("DBC 示例加载失败：") + error;
        labels_[1] = QStringLiteral("未映射 DBC");
        refreshMessages();
        setMode();
        // Initial task drafts only: nothing is queued or authorized on construction.
        Job example;
        example.key = nextKey_++;
        example.channel = QStringLiteral("CAN0");
        example.name = QStringLiteral("RAW demo once");
        example.packet.id = 0x210;
        example.packet.fd = true;
        example.packet.brs = true;
        example.packet.data = QByteArray::fromHex("10A700040000075C");
        jobs_.append(example);
        CanPacket p;
        QString c, n, e;
        if (readDraft(p, c, n, e)) {
            Job dbc;
            dbc.key = nextKey_++;
            dbc.channel = c;
            dbc.name = n;
            dbc.packet = p;
            dbc.dbcDraft = true;
            dbc.dbcRevision = database(c).fingerprint();
            dbc.dbcSnapshotValid = true;
            dbc.periodic = true;
            dbc.interval = 100;
            jobs_.append(dbc);
        }
        Job a = example;
        a.key = nextKey_++;
        a.name = QStringLiteral("序列 A");
        a.sequence = true;
        a.offset = 0;
        jobs_.append(a);
        Job b = example;
        b.key = nextKey_++;
        b.name = QStringLiteral("序列 B");
        b.channel = QStringLiteral("CAN1");
        b.sequence = true;
        b.offset = 50;
        jobs_.append(b);
    } else {
        mode_->setCurrentIndex(1);
        refreshMessages();
        setMode();
        notice_->setText(QStringLiteral("先在设备工作区绑定 CAN 端点，再编辑或保存草稿。"));
    }
    refreshGate();
    themeReady_ = true;
    refreshTheme();
}
int TxPanel::heightForWidth(int width) const {
    // The list and editor already scroll independently. The surrounding
    // workspace only needs room for their minima and the wrapped footer.
    return layout()->minimumHeightForWidth(width);
}
void TxPanel::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (themeReady_ &&
        (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange))
        refreshTheme();
}
void TxPanel::refreshTheme() {
    if (!themeReady_ || refreshingTheme_)
        return;
    refreshingTheme_ = true;
    const auto &t = theme::tokens();
    for (auto *line : findChildren<QFrame *>(QStringLiteral("txDivider")))
        line->setStyleSheet(QStringLiteral("QFrame{background:%1;border:0}").arg(t.line.name()));
    preview_->setStyleSheet(
        QStringLiteral("QLabel{padding:5px 8px;background:%1;border:1px solid %2;color:%3;border-radius:4px}")
            .arg(t.surfaceAlt.name(), t.line.name(), t.text.name()));
    for (auto *b : findChildren<QPushButton *>()) {
        const auto glyph = b->property("txGlyph").toString();
        if (!glyph.isEmpty())
            b->setIcon(theme::icon(glyph, static_cast<theme::Tone>(b->property("txTone").toInt())));
    }
    const bool enabled = gateEnabled();
    theme::setState(gate_, enabled ? QStringLiteral("success") : QStringLiteral("warning"));
    refreshPreview();
    refreshJobs();
    refreshingTheme_ = false;
}
TxPanel::~TxPanel() {
    for (auto &j : jobs_)
        if (j.timer)
            j.timer->stop();
}
bool TxPanel::draftChannelAllowed(const QString &channel) const {
    return (channel == QStringLiteral("CAN0") || channel == QStringLiteral("CAN1")) &&
           (!managedBinding_ || channel == bindingChannel_);
}
bool TxPanel::canTransmitChannel(const QString &channel) const {
    if (!draftChannelAllowed(channel) || !hub_->canStartCanTx())
        return false;
    if (managedBinding_)
        return bindingOnline_ && bindingGeneration_ != 0 && bindingGeneration_ == hub_->externalCanGeneration() &&
               hub_->externalCanTxMode() && hub_->externalCanChannels().contains(channel);
    if (hub_->externalCanActive())
        return hub_->externalCanTxMode() && hub_->externalCanChannels().contains(channel);
    return hub_->mockAllowed() && hub_->isMockRunning();
}
TxInspectorBinding TxPanel::inspectorBinding() const {
    TxInspectorBinding out;
    out.managed = managedBinding_;
    out.channel = managedBinding_ ? bindingChannel_ : channel_->currentText();
    if (!hub_->replayMode() && draftChannelAllowed(out.channel)) {
        if (managedBinding_)
            out.sourceAvailable = bindingOnline_ && bindingGeneration_ != 0 &&
                                  bindingGeneration_ == hub_->externalCanGeneration() &&
                                  hub_->externalCanChannels().contains(out.channel);
        else if (hub_->externalCanActive())
            out.sourceAvailable = hub_->externalCanChannels().contains(out.channel);
        else
            out.sourceAvailable = hub_->mockAllowed() && hub_->isMockRunning();
    }
    out.channelAuthorized = canTransmitChannel(out.channel);
    return out;
}
bool TxPanel::gateEnabled() const {
    if (managedBinding_)
        return canTransmitChannel(bindingChannel_);
    return canTransmitChannel(QStringLiteral("CAN0")) || canTransmitChannel(QStringLiteral("CAN1"));
}
bool TxPanel::mockSequenceAllowed() const {
    return !managedBinding_ && hub_->mockAllowed() && hub_->isMockRunning() &&
           !hub_->replayMode() && !hub_->externalCanActive();
}
void TxPanel::setWorkspaceBinding(const QString &requested, bool online, quint64 generation) {
    const QString channel = requested == QStringLiteral("CAN0") || requested == QStringLiteral("CAN1")
                                ? requested : QString();
    if (channel.isEmpty() || !online || generation == 0) {
        online = false;
        generation = 0;
    }
    if (managedBinding_ && bindingChannel_ == channel && bindingOnline_ == online && bindingGeneration_ == generation)
        return;
    const bool changedChannel = !managedBinding_ || bindingChannel_ != channel;
    managedBinding_ = true;
    bindingChannel_ = channel;
    bindingOnline_ = online;
    bindingGeneration_ = generation;
    ++bindingRevision_;
    lastSingleKey_ = 0;
    // Rebinding cancels pending work. Never
    // reinterpret an old unmanaged/demo draft or editor as a new physical alias.
    cancelTimers();
    hub_->stopAllTx();
    {
        const QSignalBlocker lock(channel_);
        channel_->clear();
        channel_->addItem(channel.isEmpty() ? QStringLiteral("未绑定 CAN") : channel);
        channel_->setEnabled(false);
    }
    if (changedChannel) {
        resetEditor();
        refreshMessages();
        message_->setCurrentIndex(-1);
        rebuildSignalEditors();
    } else {
        // Preserve offline editor/drafts for the same configured endpoint.
        refreshPreview();
    }
    refreshGate();
    notice_->setText(channel.isEmpty() ? QStringLiteral("未绑定 CAN；只能查看已有草稿")
                                      : online ? (hub_->externalCanTxMode() ? QStringLiteral("已绑定 %1，主动台架支持手动单发")
                                                                             : QStringLiteral("已绑定 %1，当前只听")).arg(channel)
                                               : QStringLiteral("%1 未连接；可编辑草稿，不能发送").arg(channel));
}
int TxPanel::currentDbIndex() const {
    return channel_->currentText() == QStringLiteral("CAN1") ? 1 : 0;
}
bool TxPanel::active(const Job &j) const {
    return j.timer || j.status == QStringLiteral("已入队");
}
bool TxPanel::dbcReady(const Job &j) const {
    if (!j.dbcDraft)
        return true;
    const auto *db = databaseForChannel(j.channel);
    return j.dbcSnapshotValid && db && !j.dbcRevision.isEmpty() && j.dbcRevision == db->fingerprint();
}
bool TxPanel::checkDbcSnapshot(const Job &j) const {
    const auto *db = databaseForChannel(j.channel);
    const auto *msg = db ? db->find(j.packet.id, j.packet.extended) : nullptr;
    QMap<QString, double> values;
    QByteArray exact;
    return msg && msg->sendable && j.dbcRevision == db->fingerprint() &&
           db->decode(*msg, j.packet.data, &values) && db->encode(*msg, values, &exact) &&
           exact == j.packet.data;
}
bool TxPanel::conflicts(const QString &c, const CanPacket &p, quint64 ignore) const {
    for (const auto &j : jobs_)
        if (j.key != ignore && active(j) && j.channel == c && j.packet.id == p.id &&
            j.packet.extended == p.extended)
            return true;
    return false;
}
bool TxPanel::loadDbc(const QString &path, QString *error) {
    return loadDbc(channel_->currentText(), path, error);
}
bool TxPanel::loadDbc(const QString &channel, const QString &path, QString *error) {
    if (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1")) {
        if (error)
            *error = QStringLiteral("无效通道");
        return false;
    }
    const int idx = channel == QStringLiteral("CAN1") ? 1 : 0;
    DbcDatabase candidate;
    if (!candidate.loadFile(path, error))
        return false;
    ++draftRevision_;
    stopAll();
    // Replacing an active DBC source must not leave its former preview as a fresh RAW draft.
    if (dbcEdit_ != DbcEdit::None)
        resetEditor();
    else
        clearEditing();
    databases_[idx] = std::move(candidate);
    paths_[idx] = QFileInfo(path).absoluteFilePath();
    unresolvedPaths_[idx].clear();
    loadErrors_[idx].clear();
    labels_[idx] = QFileInfo(path).fileName();
    if (currentDbIndex() == idx)
        refreshMessages();
    refreshGate();
    emit dbcMappingChanged(channel, paths_[idx]);
    if (idx == 0)
        emit dbcChanged(paths_[idx]);
    return true;
}
QString TxPanel::configuredDbcPath(const QString &channel) const {
    if (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1"))
        return {};
    const int idx = channel == QStringLiteral("CAN1") ? 1 : 0;
    return paths_[idx].isEmpty() ? unresolvedPaths_[idx] : paths_[idx];
}
QString TxPanel::dbcLoadError(const QString &channel) const {
    if (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1"))
        return {};
    return loadErrors_[channel == QStringLiteral("CAN1") ? 1 : 0];
}
QJsonObject TxPanel::config() const {
    QJsonArray rows;
    for (const auto &j : jobs_) {
        rows.append(QJsonObject{{"name", j.name},
                                {"channel", j.channel},
                                {"id", formatId(j.packet.id)},
                                {"fd", j.packet.fd},
                                {"extended", j.packet.extended},
                                {"brs", j.packet.brs},
                                {"data", hexBytes(j.packet.data)},
                                {"periodic", j.periodic},
                                {"interval", j.interval},
                                {"sequence", j.sequence},
                                {"offset", j.offset},
                                {"dbcDraft", j.dbcDraft},
                                {"dbcRevision", QString::fromLatin1(j.dbcRevision.toHex())}});
    }
    const auto primary = configuredDbcPath(QStringLiteral("CAN0"));
    return QJsonObject{{"dbcPath", primary},
                       {"dbcPaths", QJsonObject{{"CAN0", primary}, {"CAN1", configuredDbcPath(QStringLiteral("CAN1"))}}},
                       {"jobs", rows}};
}
void TxPanel::applyConfig(const QJsonObject &cfg, const QString &projectDirectory) {
    ++draftRevision_; // modal preview may outlive a project replacement, even identical rows
    // Explicit configuration loading always stops timers, discards pending mock
    // sends, and disarms the hub. Runtime authorization/status is never saved.
    stopAll();
    if (dbcEdit_ != DbcEdit::None)
        resetEditor();
    else
        clearEditing();
    QString dbcError;
    const auto mappings = cfg.value("dbcPaths").toObject();
    for (int i = 0; i < 2; ++i) {
        const QString channel = QStringLiteral("CAN%1").arg(i);
        const auto value = mappings.contains(channel) ? mappings.value(channel)
                                                      : (i == 0 ? cfg.value("dbcPath") : QJsonValue(QJsonValue::Undefined));
        if (value.isUndefined() && demoExamples_)
            continue; // Legacy direct demo configuration without a mapping field.
        const auto path = value.toString();
        const bool empty = value.isUndefined() || (value.isString() && path.isEmpty());
        const auto resolved = empty ? QString() : configuredLocalDbc(path, projectDirectory);
        QString err;
        if (!empty && resolved.isEmpty())
            err = QStringLiteral("DBC 路径必须为普通本地文件，不能是网络、设备或资源路径");
        if (!resolved.isEmpty() && loadDbc(channel, resolved, &err))
            continue;

        // Neither an absent definition nor a rejected path represents a loaded
        // database. Never leave the previous channel's data or approval active.
        databases_[i] = DbcDatabase();
        paths_[i].clear();
        unresolvedPaths_[i] = resolved; // empty for unsafe/malformed or explicitly cleared references
        loadErrors_[i].clear();
        labels_[i] = QStringLiteral("未映射 DBC");
        if (empty) {
            if (demoExamples_ && i == 0 && databases_[0].loadText(demoDbc, &err))
                labels_[0] = QStringLiteral("Demo_Radar · 合成");
        } else {
            loadErrors_[i] = err.isEmpty() ? QStringLiteral("DBC 无法加载") : err;
            labels_[i] = QStringLiteral("映射加载失败");
            if (!resolved.isEmpty())
                labels_[i] += QStringLiteral(" · ") + QFileInfo(resolved).fileName();
            dbcError += channel + QStringLiteral(": ") + loadErrors_[i] + QStringLiteral(" ");
        }
        emit dbcMappingChanged(channel, {});
        if (i == 0)
            emit dbcChanged({});
    }
    refreshMessages();
    int rejected = 0;
    if (cfg.value("jobs").isArray() || !demoExamples_) {
        jobs_.clear();
        const auto rows = cfg.value("jobs").toArray();
        for (int i = 0; i < rows.size(); ++i) {
            if (jobs_.size() >= 64) {
                rejected += rows.size() - i;
                break;
            }
            if (!rows[i].isObject()) {
                ++rejected;
                continue;
            }
            const auto row = rows[i].toObject();
            if (!row.value("name").isString() || !row.value("channel").isString() ||
                !row.value("id").isString() || !row.value("data").isString() || !row.value("fd").isBool() ||
                !row.value("extended").isBool() || !row.value("brs").isBool() ||
                !row.value("periodic").isBool() || !row.value("interval").isDouble() ||
                (row.contains("sequence") && !row.value("sequence").isBool()) ||
                (row.contains("offset") && !row.value("offset").isDouble()) ||
                (row.contains("dbcDraft") && !row.value("dbcDraft").isBool()) ||
                (row.contains("dbcRevision") && !row.value("dbcRevision").isString()) ||
                (!row.value("dbcDraft").toBool() && !row.value("dbcRevision").toString().isEmpty())) {
                // Older rows may omit optional fields, but malformed typed values
                // must not turn a scheduled or DBC-checked row into a raw single.
                ++rejected;
                continue;
            }
            Job j;
            j.channel = row.value("channel").toString();
            j.name = row.value("name").toString().left(120);
            if (j.channel != QStringLiteral("CAN0") && j.channel != QStringLiteral("CAN1")) {
                ++rejected;
                continue;
            }
            QString sid = row.value("id").toString().trimmed();
            if (sid.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
                sid.remove(0, 2);
            bool idOk = false;
            j.packet.id = sid.toUInt(&idOk, 16);
            if (!idOk || !QRegularExpression(QStringLiteral("^[0-9A-Fa-f]+$")).match(sid).hasMatch()) {
                ++rejected;
                continue;
            }
            j.packet.fd = row.value("fd").toBool();
            j.packet.extended = row.value("extended").toBool();
            j.packet.brs = row.value("brs").toBool();
            const QString hex = row.value("data").toString().trimmed();
            bool dataOk = hex.size() <= 256;
            if (dataOk && !hex.isEmpty()) {
                const auto parts = hex.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                for (const auto &part : parts) {
                    if (!QRegularExpression(QStringLiteral("^[0-9A-Fa-f]{2}$")).match(part).hasMatch()) {
                        dataOk = false;
                        break;
                    }
                    j.packet.data.append(char(part.toUInt(nullptr, 16)));
                }
            }
            j.periodic = row.value("periodic").toBool();
            j.sequence = row.value("sequence").toBool(false);
            j.dbcDraft = row.value("dbcDraft").toBool(false);
            const QByteArray revision = row.value("dbcRevision").toString().toLatin1();
            if (revision.size() == 64 && QRegularExpression(QStringLiteral("^[0-9a-fA-F]{64}$"))
                                             .match(QString::fromLatin1(revision))
                                             .hasMatch())
                j.dbcRevision = QByteArray::fromHex(revision);
            const double off = row.value("offset").toDouble(0);
            if (!std::isfinite(off) || off < 0 || off > 600000 || std::floor(off) != off ||
                (j.periodic && j.sequence)) {
                ++rejected;
                continue;
            }
            j.offset = int(off);
            const double iv = row.value("interval").toDouble();
            if (!std::isfinite(iv) || iv < 50 || iv > 600000 || std::floor(iv) != iv) {
                ++rejected;
                continue;
            }
            j.interval = int(iv);
            QString error;
            if (!dataOk || !validateCan(j.packet, &error)) {
                ++rejected;
                continue;
            }
            j.dbcSnapshotValid = !j.dbcDraft || checkDbcSnapshot(j);
            j.key = nextKey_++;
            j.queued = 0;
            j.published = 0;
            j.status = QStringLiteral("待命");
            j.timer = nullptr;
            jobs_.append(j);
        }
    }
    // Opening a project never brings back unsaved state from either source,
    // including when the next project uses the same endpoint or the demo workspace.
    resetEditor();
    jobsTable_->clearSelection();
    jobsTable_->setCurrentCell(-1, -1);
    refreshGate();
    QString msg = QStringLiteral("项目草稿已载入（未运行），%1 条有效").arg(jobs_.size());
    if (rejected)
        msg += QStringLiteral("，忽略 %1 条无效或超限记录").arg(rejected);
    if (!dbcError.isEmpty())
        msg += QStringLiteral("；DBC：") + dbcError;
    notice_->setText(msg);
}
bool TxPanel::prepareDbcDraft(const QString &channel, quint32 id, bool extended, bool fd, bool brs,
                              const QMap<QString, double> &values, const QString &name, QString *error,
                              CanPacket *outPacket) {
    if (error)
        error->clear();
    if (outPacket)
        *outPacket = CanPacket{};
    auto fail = [this, error](const QString &why) {
        if (error)
            *error = why;
        notice_->setText(QStringLiteral("DBC 草稿未准备：") + why);
        return false;
    };
    if (!draftChannelAllowed(channel))
        return fail(QStringLiteral("请先绑定对应 CAN 端点"));
    const auto *db = databaseForChannel(channel);
    if (!db)
        return fail(QStringLiteral("通道未映射有效 DBC：") + channel);
    const auto *msg = db->find(id, extended);
    if (!msg)
        return fail(QStringLiteral("通道 DBC 无对应报文：") + formatId(id));
    if (!msg->sendable)
        return fail(msg->issue.isEmpty() ? QStringLiteral("报文不可编码") : msg->issue);

    // Validate entirely before changing any editor or existing task state.
    CanPacket expected;
    expected.id = id;
    expected.extended = extended;
    expected.fd = fd;
    expected.brs = brs;
    QString why;
    if (!db->encode(*msg, values, &expected.data, &why) || !validateCan(expected, &why))
        return fail(why);
    QStringList activeNames;
    if (!db->activeFields(*msg, values, &activeNames, &why))
        return fail(why);
    QMap<QString, double> decodedValues;
    QMap<QString, qint64> rawValues;
    if (!db->decode(*msg, expected.data, &decodedValues, &why, &rawValues))
        return fail(why);
    QMap<QString, int> enumIndices;
    for (const auto &field : msg->fields) {
        if (!activeNames.contains(field.name))
            continue;
        if (field.name.contains(QRegularExpression(QStringLiteral("crc|e2e|alive.?counter|rolling.?counter"),
                                                   QRegularExpression::CaseInsensitiveOption)))
            return fail(QStringLiteral("报文含待核实完整性/计数字段：") + field.name);
        if (!values.contains(field.name) || !std::isfinite(values.value(field.name)))
            return fail(QStringLiteral("缺少有效物理值：") + field.name);
        if (!field.choices.isEmpty()) {
            int chosen = -1, index = 0;
            for (auto it = field.choices.cbegin(); it != field.choices.cend(); ++it, ++index)
                if (rawValues.contains(field.name) && it.key() == rawValues.value(field.name)) {
                    chosen = index;
                    break;
                }
            if (chosen < 0)
                return fail(QStringLiteral("信号值不在枚举选项中：") + field.name);
            enumIndices.insert(field.name, chosen);
        }
    }
    int messageIndex = -1;
    for (int i = 0; i < db->messages().size(); ++i)
        if (&db->messages().at(i) == msg) {
            messageIndex = i;
            break;
        }
    if (messageIndex < 0)
        return fail(QStringLiteral("DBC 报文索引无效"));

    // This is a fresh DBC editor, not a conversion of an unrelated RAW frame.
    if (!editingKey_ && displayedMode_ == 1 && channel_->currentText() == channel)
        rememberSource(1);
    else if (editingKey_ || channel_->currentText() != channel)
        discardSourceMemory();
    sourceMemory_[0] = {};
    const QScopedValueRollback<bool> internal(internalSourceUpdate_, true);
    clearEditing();
    jobsTable_->clearSelection();
    jobsTable_->setCurrentCell(-1, -1);
    channel_->setCurrentText(channel);
    mode_->setCurrentIndex(0);
    message_->setCurrentIndex(messageIndex);
    // Rebuild even when channel/message was already selected; clear stale physical values.
    rebuildSignalEditors();
    frame_->setCurrentIndex(fd ? 0 : 1);
    brs_->setChecked(brs);
    trigger_->setCurrentIndex(0);
    name_->setText(name.isEmpty() ? msg->name : name.left(120));
    bool editorOkay = true;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        auto *widget = signalEditors_.value(it.key(), nullptr);
        if (auto *line = qobject_cast<QLineEdit *>(widget)) {
            QSignalBlocker blocker(line);
            line->setText(QString::number(it.value(), 'g', 17));
        } else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
            QSignalBlocker blocker(combo);
            const int index = enumIndices.value(it.key(), -1);
            if (index < 0 || index >= combo->count()) {
                editorOkay = false;
                break;
            }
            combo->setCurrentIndex(index);
        } else {
            editorOkay = false;
            break;
        }
    }
    CanPacket actual;
    QString actualChannel, actualName, actualError;
    const bool valid = editorOkay && readDraft(actual, actualChannel, actualName, actualError) &&
                       actualChannel == channel && actual.id == expected.id &&
                       actual.extended == expected.extended && actual.fd == expected.fd &&
                       actual.brs == expected.brs && actual.data == expected.data;
    if (!valid) {
        // Post-population failure: invalidate the editor instead of leaving a possibly sendable draft.
        message_->setCurrentIndex(-1);
        rebuildSignalEditors();
        name_->clear();
        refreshPreview();
        refreshSelection();
        return fail(actualError.isEmpty() ? QStringLiteral("编辑器编码与预检结果不一致") : actualError);
    }
    refreshPreview();
    refreshSelection();
    notice_->setText(QStringLiteral("DBC 草稿已准备（未保存、未发送）；仍需点击保存或单发。"));
    if (outPacket)
        *outPacket = actual;
    return true;
}
void TxPanel::refreshMessages() {
    sourceMemory_[0] = {}; // new mapping/channel: its previous DBC fields no longer exist
    {
        QSignalBlocker b(message_);
        message_->clear();
        if (draftChannelAllowed(channel_->currentText()))
            for (const auto &m : databases_[currentDbIndex()].messages())
                message_->addItem(m.name + QStringLiteral("  ") + formatId(m.id));
    }
    const bool bound = draftChannelAllowed(channel_->currentText());
    dbInfo_->setText(bound ? labels_[currentDbIndex()] : QStringLiteral("未绑定 CAN 端点"));
    const int index = currentDbIndex();
    if (bound && !loadErrors_[index].isEmpty()) {
        const QString problem = unresolvedPaths_[index] + QStringLiteral("\n") + loadErrors_[index];
        dbInfo_->setToolTip(QStringLiteral("<qt>") + problem.toHtmlEscaped().replace('\n', QStringLiteral("<br/>")) +
                            QStringLiteral("</qt>"));
    } else {
        dbInfo_->setToolTip(bound ? databases_[index].warnings().join(QStringLiteral("\n")) : QString());
    }
    rebuildSignalEditors();
    refreshPreview();
}
void TxPanel::discardSourceMemory() {
    sourceMemory_[0] = {}; sourceMemory_[1] = {};
}
void TxPanel::rememberSource(int mode) {
    if (mode < 0 || mode > 1) return;
    auto &d=sourceMemory_[mode];
    d.channel=channel_->currentText(); d.id=id_->text(); d.name=name_->text();
    d.hex=mode==1 ? rawHex_->text() : QString(); d.ide=idFormat_->currentIndex();
    d.frame=frame_->currentIndex(); d.brs=brs_->isChecked(); d.trigger=trigger_->currentIndex();
    d.interval=interval_->value(); d.offset=offset_->value(); d.present=true;
}
void TxPanel::restoreSource(int mode) {
    const auto &d=sourceMemory_[mode];
    const bool known=d.present && d.channel==channel_->currentText();
    name_->setText(known ? d.name : QString());
    frame_->setCurrentIndex(known ? d.frame : 0);
    brs_->setChecked(known && d.brs && frame_->currentIndex()==0);
    trigger_->setCurrentIndex(known ? d.trigger : 0);
    interval_->setValue(known ? d.interval : 100);
    offset_->setValue(known ? d.offset : 50);
    if (mode==1) {
        idFormat_->setCurrentIndex(known ? d.ide : 0);
        id_->setText(known ? d.id : QString());
        rawHex_->setText(known ? d.hex : QString());
    } else {
        // RAW controls must never supply any part of a DBC frame. Its selected
        // message and all in-progress physical field edits live in the DBC page.
        syncDbcIdentity();
    }
}
void TxPanel::setMode() {
    const int target=mode_->currentIndex();
    const bool switched=displayedMode_>=0 && displayedMode_!=target;
    if (switched && editingKey_ && !internalSourceUpdate_) {
        const QSignalBlocker lock(mode_);
        mode_->setCurrentIndex(displayedMode_);
        return; // change source via New, not by relabelling a saved row
    }
    const bool restore=switched && !internalSourceUpdate_;
    if (restore) rememberSource(displayedMode_);
    displayedMode_=target;
    const bool dbc = target == 0;
    page_->setCurrentIndex(dbc ? 0 : 1);
    for (int i=0; i<page_->count(); ++i)
        page_->widget(i)->setSizePolicy(QSizePolicy::Expanding,
            i==page_->currentIndex() ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    page_->updateGeometry();
    id_->setReadOnly(dbc);
    idFormat_->setEnabled(!dbc);
    if (restore)
        restoreSource(target);
    else if (dbc)
        rebuildSignalEditors();
    refreshPreview();
}
void TxPanel::syncDbcIdentity() {
    const auto &messages=databases_[currentDbIndex()].messages();
    const int idx=message_->currentIndex();
    const QSignalBlocker bi(id_), bf(idFormat_);
    if (idx<0 || idx>=messages.size()) {
        id_->clear(); idFormat_->setCurrentIndex(0);
        return;
    }
    const auto &m=messages.at(idx);
    id_->setText(formatId(m.id)); idFormat_->setCurrentIndex(m.extended ? 1 : 0);
    if (m.length>8) frame_->setCurrentIndex(0);
    brs_->setEnabled(frame_->currentIndex()==0);
}
void TxPanel::rebuildSignalEditors() {
    signalEditors_.clear();
    signalTable_->setRowCount(0);
    const auto idx = message_->currentIndex();
    if (idx < 0 || idx >= databases_[currentDbIndex()].messages().size())
        return;
    const DbcMessage &m = databases_[currentDbIndex()].messages().at(idx);
    if (mode_->currentIndex() == 0)
        syncDbcIdentity();
    signalTable_->setRowCount(m.fields.size());
    const bool demo = labels_[currentDbIndex()] == QStringLiteral("Demo_Radar · 合成");
    for (int i = 0; i < m.fields.size(); ++i) {
        const auto &s = m.fields.at(i);
        signalTable_->setItem(
            i, 0,
            new QTableWidgetItem(s.name + (s.unit.isEmpty()
                                               ? QString()
                                               : QStringLiteral(" (") + s.unit + QStringLiteral(")"))));
        signalTable_->setItem(i, 2,
                              new QTableWidgetItem(QStringLiteral("%1…%2").arg(s.minimum).arg(s.maximum)));
        signalTable_->setItem(i, 3,
                              new QTableWidgetItem(QStringLiteral("%1 / %2").arg(s.factor).arg(s.offset)));
        signalTable_->setItem(
            i, 4,
            new QTableWidgetItem(QStringLiteral("%1 / %2%3")
                                     .arg(s.intel ? QStringLiteral("Intel") : QStringLiteral("Motorola"),
                                          s.isSigned ? QStringLiteral("S") : QStringLiteral("U"))
                                     .arg(s.bitLength)));
        signalTable_->setItem(i, 5, new QTableWidgetItem(QStringLiteral("—")));
        signalTable_->setItem(i, 6, new QTableWidgetItem(QString::number(s.startBit)));
        signalTable_->setItem(i, 7, new QTableWidgetItem(QString::number(s.bitLength)));
        if (!s.choices.isEmpty()) {
            auto *field = new QComboBox;
            field->setObjectName(QStringLiteral("signal_") + s.name);
            for (auto e = s.choices.cbegin(); e != s.choices.cend(); ++e) {
                field->addItem(e.value(), double(e.key()) * s.factor + s.offset);
                field->setItemData(field->count()-1, QVariant::fromValue(e.key()), Qt::UserRole+1);
            }
            if (demo && s.name == QStringLiteral("Mode")) {
                const int j = field->findData(1.0);
                if (j >= 0)
                    field->setCurrentIndex(j);
            }
            signalEditors_.insert(s.name, field);
            signalTable_->setCellWidget(i, 1, field);
            connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this,
                    [this] { refreshPreview(); });
        } else {
            auto *field = new QLineEdit;
            field->setObjectName(QStringLiteral("signal_") + s.name);
            if (demo) {
                if (s.name == QStringLiteral("DemoLevel"))
                    field->setText(QStringLiteral("25"));
                else if (s.name == QStringLiteral("DemoValue"))
                    field->setText(QStringLiteral("1000"));
            } else
                field->setPlaceholderText(QStringLiteral("输入物理值"));
            signalEditors_.insert(s.name, field);
            signalTable_->setCellWidget(i, 1, field);
            connect(field, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
        }
    }
}
bool TxPanel::readDraft(CanPacket &p, QString &channel, QString &name, QString &error) const {
    channel = channel_->currentText();
    if (dbcEdit_ == DbcEdit::Unresolved || (dbcEdit_ != DbcEdit::None && mode_->currentIndex() != 0)) {
        error = QStringLiteral("原 DBC 快照不能被当前映射逐字节还原；仅供查看，不能保存或发送");
        return false;
    }
    if (!draftChannelAllowed(channel)) {
        error = QStringLiteral("未绑定 CAN 端点");
        return false;
    }
    p.fd = frame_->currentIndex() == 0;
    p.extended = idFormat_->currentIndex() == 1;
    p.brs = brs_->isChecked();
    p.data.clear();
    if (mode_->currentIndex() == 0) {
        const int idx = message_->currentIndex();
        if (idx < 0 || idx >= databases_[currentDbIndex()].messages().size()) {
            error = QStringLiteral("未选择 DBC 报文");
            return false;
        }
        const auto &m = databases_[currentDbIndex()].messages().at(idx);
        p.id = m.id;
        p.extended = m.extended;
        name = m.name;
        if (!m.sendable) {
            error = m.issue;
            return false;
        }
        QMap<QString, double> values;
        for (const auto &s : m.fields)
            if (s.mux == QStringLiteral("M")) {
                double value;
                if (!fieldValue(s.name, value)) {
                    error = QStringLiteral("请输入有效复用选择值：") + s.name;
                    return false;
                }
                values.insert(s.name, value);
            }
        QStringList activeNames;
        if (!databases_[currentDbIndex()].activeFields(m, values, &activeNames, &error))
            return false;
        for (const auto &s : m.fields) {
            if (!activeNames.contains(s.name))
                continue;
            if (s.name.contains(QRegularExpression(QStringLiteral("crc|e2e|alive.?counter|rolling.?counter"),
                                                   QRegularExpression::CaseInsensitiveOption))) {
                error = QStringLiteral("报文含待核实完整性/计数字段；不会猜测算法：") + s.name;
                return false;
            }
            double val;
            if (!fieldValue(s.name, val)) {
                error = QStringLiteral("请输入有效物理值：") + s.name;
                return false;
            }
            values.insert(s.name, val);
        }
        if (!databases_[currentDbIndex()].encode(m, values, &p.data, &error))
            return false;
    } else {
        name = QStringLiteral("RAW");
        QString text = id_->text().trimmed();
        if (text.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
            text.remove(0, 2);
        bool ok = false;
        const auto v = text.toUInt(&ok, 16);
        if (!ok || !QRegularExpression(QStringLiteral("^[0-9A-Fa-f]+$")).match(text).hasMatch()) {
            error = QStringLiteral("CAN ID 必须是十六进制");
            return false;
        }
        p.id = v;
        if (!parsePayload(rawHex_->text(), p.data)) {
            error = QStringLiteral("HEX 须为完整字节，例如 12 34 AB CD 或 1234ABCD");
            return false;
        }
        if (p.id > (p.extended ? 0x1fffffffu : 0x7ffu)) {
            error = p.extended ? QStringLiteral("扩展 ID 最大为 0x1FFFFFFF") : QStringLiteral("标准 ID 最大为 0x7FF");
            return false;
        }
        if (dlcForLen(p.data.size()) < 0 || (!p.fd && p.data.size() > 8)) {
            error = p.fd ? QStringLiteral("当前 %1 B，CAN FD 支持 0–8、12、16、20、24、32、48 或 64 B").arg(p.data.size())
                         : QStringLiteral("经典 CAN 最多 8 字节");
            return false;
        }
    }
    if (!validateCan(p, &error))
        return false;
    return true;
}
bool TxPanel::fieldValue(const QString &name, double &val) const {
    QWidget *ed = signalEditors_.value(name, nullptr);
    bool ok = false;
    val = 0;
    if (auto *combo = qobject_cast<QComboBox *>(ed))
        val = combo->currentData().toDouble(&ok);
    else if (auto *line = qobject_cast<QLineEdit *>(ed))
        val = line->text().trimmed().toDouble(&ok);
    return ok && std::isfinite(val);
}
void TxPanel::refreshMuxEditors() {
    if (mode_->currentIndex() != 0)
        return;
    const int idx = message_->currentIndex();
    const auto &db = databases_[currentDbIndex()];
    if (idx < 0 || idx >= db.messages().size())
        return;
    const auto &m = db.messages().at(idx);
    QMap<QString, double> values;
    for (const auto &f : m.fields)
        if (f.mux == QStringLiteral("M")) {
            double val;
            if (fieldValue(f.name, val))
                values.insert(f.name, val);
        }
    QStringList names;
    QString error;
    const bool known = db.activeFields(m, values, &names, &error);
    for (const auto &f : m.fields)
        if (auto *ed = signalEditors_.value(f.name, nullptr)) {
            ed->setEnabled(known ? names.contains(f.name)
                                 : (f.mux.isEmpty() || f.mux == QStringLiteral("M")));
            ed->setToolTip(ed->isEnabled() ? QString() : QStringLiteral("非当前复用分支"));
        }
}
void TxPanel::refreshWireTables(const CanPacket *packet) {
    // Never feed the display decode back into the draft. In particular, an
    // unbound channel, wrong length or invalid mux cannot reuse stale values.
    const bool dbc = mode_->currentIndex() == 0;
    const auto &db = databases_[currentDbIndex()];
    const auto *msg = packet ? db.find(packet->id, packet->extended) : nullptr;
    QMap<QString,double> values;
    QMap<QString,qint64> raw;
    const bool decoded = msg && msg->decodable && msg->length == packet->data.size() &&
                         db.decode(*msg, packet->data, &values, nullptr, &raw);
    const auto cell = [](QTableWidget *table, int row, int col, const QString &text) {
        auto *item = table->item(row,col);
        if (!item) {
            item = new QTableWidgetItem;
            item->setTextAlignment(Qt::AlignCenter);
            table->setItem(row,col,item);
        }
        if (item->text() != text) item->setText(text);
    };
    if (!dbc) {
        int row = 0;
        if (decoded) {
            for (const auto &field : msg->fields) {
                if (!values.contains(field.name) || !raw.contains(field.name)) continue;
                if (row >= decodedSignals_->rowCount()) decodedSignals_->insertRow(row);
                cell(decodedSignals_,row,0,field.name);
                cell(decodedSignals_,row,1,QString::number(values.value(field.name),'g',12));
                cell(decodedSignals_,row,2,QString::number(raw.value(field.name)));
                cell(decodedSignals_,row,3,field.unit);
                cell(decodedSignals_,row,4,QString::number(field.startBit));
                cell(decodedSignals_,row,5,QString::number(field.bitLength));
                ++row;
            }
        }
        decodedSignals_->setRowCount(row);
        decodedSignals_->setVisible(row > 0);
        return;
    }
    const int size = packet ? int(packet->data.size()) : 0;
    const int rows = qMax(1,(size+7)/8);
    encodedBytes_->setRowCount(rows);
    for (int row=0; row<rows; ++row) {
        if (!encodedBytes_->verticalHeaderItem(row))
            encodedBytes_->setVerticalHeaderItem(row, new QTableWidgetItem(
                QStringLiteral("%1").arg(8*row,2,16,QLatin1Char('0')).toUpper()));
        for (int col=0; col<8; ++col) {
            const int offset = row*8+col;
            cell(encodedBytes_,row,col,offset < size
                 ? QStringLiteral("%1").arg(quint8(packet->data.at(offset)),2,16,QLatin1Char('0')).toUpper()
                 : QStringLiteral("·"));
        }
    }
    // Keep signals reachable on 64-byte FD messages.
    encodedBytes_->setFixedHeight(encodedBytes_->horizontalHeader()->sizeHint().height() +
        qMin(rows,3)*encodedBytes_->verticalHeader()->defaultSectionSize() + 2*encodedBytes_->frameWidth()+2);
    for (int row=0; row<signalTable_->rowCount(); ++row) {
        const auto name = decoded && row < msg->fields.size() ? msg->fields.at(row).name : QString();
        cell(signalTable_,row,5,decoded && raw.contains(name) ? QString::number(raw.value(name)) : QStringLiteral("—"));
    }
}
void TxPanel::refreshPreview() {
    const bool showTrigger = (!managedBinding_ && !hub_->externalCanActive()) || trigger_->currentIndex() != 0;
    triggerLabel_->setVisible(showTrigger);
    trigger_->setVisible(showTrigger);
    refreshMuxEditors();
    CanPacket p;
    QString c, n, e;
    bool valid = readDraft(p, c, n, e);
    refreshWireTables(valid ? &p : nullptr);
    const bool emptyRaw = managedBinding_ && !valid && mode_->currentIndex()==1 && id_->text().trimmed().isEmpty() && rawHex_->text().trimmed().isEmpty();
    validation_->setText(valid ? QStringLiteral("%1  ·  %2  ·  %3  ·  %4 B  /  DLC %5")
                                     .arg(c, formatId(p.id), frameDescription(p))
                                     .arg(p.data.size())
                                     .arg(dlcForLen(p.data.size()))
                               : emptyRaw ? QStringLiteral("输入 CAN ID 与可选 HEX 字节，预览实际长度与 DLC") : e);
    theme::setState(validation_, valid ? QStringLiteral("success") : emptyRaw ? QStringLiteral("muted") : QStringLiteral("error"));
    preview_->setText(valid ? (p.data.isEmpty() ? QStringLiteral("（0 字节）") : hexBytes(p.data))
                            : emptyRaw ? QStringLiteral("等待草稿") : QStringLiteral("不可发送"));
    add_->setEnabled(
        valid && (editingKey_ ? findJob(editingKey_) && !active(*findJob(editingKey_)) : jobs_.size() < 64));
    validation_->setToolTip(preview_->text());
    single_->setEnabled(valid && dbcEdit_ != DbcEdit::Review && canTransmitChannel(c));
}
void TxPanel::refreshGate() {
    const bool enabled = gateEnabled();
    if (!enabled || !hub_->txArmed())
        cancelTimers();
    const bool physical = hub_->externalCanTxMode();
    const QString mode = hub_->replayMode() ? QStringLiteral("回放")
        : managedBinding_ && bindingChannel_.isEmpty() ? QStringLiteral("未绑定 CAN")
        : managedBinding_ && (!bindingOnline_ || bindingGeneration_ != hub_->externalCanGeneration() || !hub_->externalCanChannels().contains(bindingChannel_))
            ? QStringLiteral("%1 · 设备离线").arg(bindingChannel_)
        : physical ? QStringLiteral("ZLG 真实台架 · 手动单发")
        : hub_->externalCanActive() ? QStringLiteral("ZLG RX-only")
        : hub_->isMockRunning() && hub_->mockAllowed() ? QStringLiteral("模拟在线")
        : hub_->mockAllowed() ? QStringLiteral("模拟停止") : QStringLiteral("设备离线");
    single_->setText(physical || managedBinding_ ? QStringLiteral("发送一次") : QStringLiteral("仿真单发"));
    trigger_->setToolTip(QStringLiteral("周期和序列仅支持独立仿真，真实 CAN 只支持手动单发。"));
    gate_->setText(mode + (hub_->recording() ? QStringLiteral(" · 录制中") : QString()));
    gate_->setToolTip(gate_->text());
    theme::setState(gate_, enabled ? QStringLiteral("success") : QStringLiteral("warning"));
    refreshPreview();
    refreshJobs();
}
void TxPanel::onPhysicalReceipt(quint64 request, quint64 owner, quint64 generation, const QString &channel,
                                const CanPacket &packet, bool accepted, const QString &detail) {
    if (!request || request <= lastReceiptRequest_ || !generation || generation != hub_->externalCanGeneration() ||
        hub_->replayMode() || (managedBinding_ && (bindingGeneration_ != generation || bindingChannel_ != channel)))
        return;
    lastReceiptRequest_ = request;
    const bool editor = owner && owner == lastSingleKey_;
    bool matched = false;
    for (auto &j : jobs_) {
        const bool latest = owner && owner == j.physicalOwner;
        const bool retired = owner && owner == j.retiredOwner && request == j.retiredRequest;
        if ((!latest && !retired) || channel != j.channel || packet.id != j.packet.id ||
            packet.extended != j.packet.extended || packet.fd != j.packet.fd || packet.brs != j.packet.brs ||
            packet.data != j.packet.data)
            continue;
        matched = true;
        if (accepted) ++j.published;
        if (latest) {
            j.physicalOwner = 0;
            if (!accepted) j.status = QStringLiteral("未确认");
            else if (j.status == QStringLiteral("已入队")) j.status = QStringLiteral("SDK 已接受");
        }
        if (retired) { j.retiredOwner=0; j.retiredRequest=0; }
        break;
    }
    if (editor && accepted) {
        lastSingleKey_=0;
        notice_->setText(QStringLiteral("%1 · %2 · %3 B · SDK 已接受，未验证总线 ACK")
                             .arg(channel,formatId(packet.id)).arg(packet.data.size()));
    } else if (!accepted && (matched || lastSingleKey_)) {
        // The hub already stopped the queue, including any newer editor request.
        lastSingleKey_=0;
        notice_->setText(QStringLiteral("%1 / %2 发送未确认；队列已停止。%3")
                             .arg(channel,formatId(packet.id),detail.left(240)));
    }
    if (matched) { refreshJobs(); refreshPreview(); }
}
void TxPanel::cancelQueuedFor(const Job &j) {
    hub_->cancelTxOwner(j.key); // mock jobs use a stable row owner
    if (j.physicalOwner) hub_->cancelTxOwner(j.physicalOwner);
}
void TxPanel::cancelTimers() {
    for (auto &j : jobs_) {
        if (active(j)) {
            if (j.timer) {
                j.timer->stop();
                j.timer->deleteLater();
                j.timer = nullptr;
            }
            cancelQueuedFor(j);
            j.status = QStringLiteral("停止");
        }
    }
}
void TxPanel::stopAll() {
    lastSingleKey_ = 0;
    cancelTimers();
    hub_->stopAllTx();
    refreshGate();
    notice_->setText(hub_->externalCanActive()
                         ? QStringLiteral("待发帧已取消；已交给驱动的请求不可撤回")
                         : managedBinding_ ? QStringLiteral("待发任务已停止")
                                           : QStringLiteral("所有模拟任务已停止"));
}
void TxPanel::clearWorkspaceDrafts() {
    // Invalidate the old generation and never reuse previous draft owner keys.
    ++bindingRevision_;
    ++draftRevision_;
    stopAll();
    jobs_.clear();
    resetEditor();
    refreshGate();
    notice_->setText(QStringLiteral("已清空发送控件草稿；工程 DBC 映射保留。"));
}
void TxPanel::resetEditor() {
    const QScopedValueRollback<bool> internal(internalSourceUpdate_,true);
    discardSourceMemory();
    clearEditing();
    mode_->setCurrentIndex(1);
    idFormat_->setCurrentIndex(0);
    frame_->setCurrentIndex(0);
    id_->clear();
    rawHex_->clear();
    brs_->setChecked(false);
    trigger_->setCurrentIndex(0);
    interval_->setValue(100);
    offset_->setValue(50);
    message_->setCurrentIndex(-1);
    rebuildSignalEditors();
    refreshPreview();
}
TxPanel::Job *TxPanel::findJob(quint64 key) {
    for (auto &j : jobs_)
        if (j.key == key)
            return &j;
    return nullptr;
}
void TxPanel::updateEditorConstraints() {
    const bool protectedSource = dbcEdit_ != DbcEdit::None;
    const bool resolved = dbcEdit_ != DbcEdit::Unresolved;
    mode_->setEnabled(!editingKey_);
    channel_->setEnabled(!managedBinding_ && !protectedSource);
    message_->setEnabled(!protectedSource);
    page_->setEnabled(resolved);
    name_->setEnabled(resolved);
    id_->setEnabled(resolved);
    frame_->setEnabled(resolved);
    idFormat_->setEnabled(resolved && mode_->currentIndex() != 0);
    brs_->setEnabled(resolved && frame_->currentIndex() == 0);
}
void TxPanel::clearEditing() {
    const bool wasEditing = editingKey_ != 0;
    editingKey_ = 0;
    dbcEdit_ = DbcEdit::None;
    updateEditorConstraints();
    name_->clear();
    add_->setText(QStringLiteral("加入列表"));
    cancelEdit_->hide();
    refreshPreview();
    if (wasEditing)
        refreshJobs();
}
void TxPanel::editJob(quint64 key) {
    auto *j = findJob(key);
    if (!j || active(*j) || !draftChannelAllowed(j->channel))
        return;
    const QScopedValueRollback<bool> internal(internalSourceUpdate_,true);
    discardSourceMemory();
    editingKey_ = key;
    dbcEdit_ = DbcEdit::None;
    updateEditorConstraints();
    name_->setText(j->name);
    mode_->setCurrentIndex(1);
    channel_->setCurrentText(j->channel);
    id_->setText(formatId(j->packet.id));
    idFormat_->setCurrentIndex(j->packet.extended ? 1 : 0);
    frame_->setCurrentIndex(j->packet.fd ? 0 : 1);
    brs_->setChecked(j->packet.brs);
    rawHex_->setText(hexBytes(j->packet.data));
    trigger_->setCurrentIndex(j->sequence ? 2 : j->periodic ? 1 : 0);
    interval_->setValue(j->interval);
    offset_->setValue(j->offset);
    add_->setText(QStringLiteral("保存修改"));
    cancelEdit_->show();
    bool decoded = false;
    if (j->dbcDraft) {
        const auto &db = database(j->channel);
        const auto *msg = db.find(j->packet.id, j->packet.extended);
        QMap<QString, double> values;
        QMap<QString, qint64> raw;
        QString error;
        if (msg && msg->sendable && db.decode(*msg, j->packet.data, &values, &error, &raw)) {
            int idx = -1;
            for (int i = 0; i < db.messages().size(); ++i)
                if (&db.messages().at(i) == msg) {
                    idx = i;
                    break;
                }
            if (idx >= 0) {
                mode_->setCurrentIndex(0);
                message_->setCurrentIndex(idx);
                bool fieldsExact = true;
                for (auto it = values.cbegin(); it != values.cend(); ++it) {
                    QWidget *field = signalEditors_.value(it.key(), nullptr);
                    if (auto *line = qobject_cast<QLineEdit *>(field)) {
                        line->setText(QString::number(it.value(), 'g', 17));
                    } else if (auto *box = qobject_cast<QComboBox *>(field)) {
                        const auto code = raw.constFind(it.key());
                        const int index = code == raw.cend() ? -1
                            : box->findData(QVariant::fromValue(code.value()), Qt::UserRole+1);
                        box->setCurrentIndex(index);
                        fieldsExact &= index >= 0;
                    } else {
                        fieldsExact = false;
                    }
                }
                CanPacket check;
                QString c, n, e;
                decoded = fieldsExact && readDraft(check, c, n, e) && c == j->channel &&
                    check.id == j->packet.id && check.extended == j->packet.extended &&
                    check.fd == j->packet.fd && check.brs == j->packet.brs && check.data == j->packet.data;
            }
        }
    }
    if (j->dbcDraft) {
        dbcEdit_ = !decoded ? DbcEdit::Unresolved : dbcReady(*j) ? DbcEdit::Ready : DbcEdit::Review;
        if (!decoded) {
            // Show the actual stored frame, never a guessed re-encoding or a sendable RAW fallback.
            mode_->setCurrentIndex(1);
            id_->setText(formatId(j->packet.id));
            idFormat_->setCurrentIndex(j->packet.extended ? 1 : 0);
            frame_->setCurrentIndex(j->packet.fd ? 0 : 1);
            brs_->setChecked(j->packet.brs);
            rawHex_->setText(hexBytes(j->packet.data));
        } else if (dbcEdit_ == DbcEdit::Review) {
            add_->setText(QStringLiteral("复核并保存"));
        }
    }
    updateEditorConstraints();
    notice_->setText(dbcEdit_ == DbcEdit::Unresolved
        ? QStringLiteral("DBC 快照无法按当前映射完整还原；保留原报文为只读，请恢复对应 DBC 后重新编辑。")
        : dbcEdit_ == DbcEdit::Review
        ? QStringLiteral("DBC 映射已变化；现映射可还原原字节。核对物理值后点击“复核并保存”，此前不能发送。")
        : decoded ? QStringLiteral("编辑原 DBC 物理值；已重新校验完整字节。未发送。")
                  : QStringLiteral("编辑已保存的 HEX 快照。未发送。"));
    refreshPreview();
    refreshJobs();
}
void TxPanel::copyJob(quint64 key) {
    auto *found = findJob(key);
    if (!found || jobs_.size() >= 64 || !draftChannelAllowed(found->channel))
        return;
    Job j = *found;
    j.key = nextKey_++;
    const auto suffix = QStringLiteral(" 副本");
    j.name = j.name.left(120 - suffix.size()) + suffix;
    j.timer = nullptr;
    j.queued = 0;
    j.published = 0;
    j.physicalOwner=j.retiredOwner=j.retiredRequest=0;
    j.status = QStringLiteral("待命");
    jobs_.append(j);
    ++draftRevision_;
    refreshJobs();
    refreshPreview();
    jobsTable_->setCurrentCell(jobs_.size() - 1, 0);
    jobsTable_->scrollToItem(jobsTable_->currentItem());
    notice_->setText(QStringLiteral("已选中副本；原报文未更改，未发送。"));
}
bool TxPanel::draftExchangeIdle() const {
    if (hub_->externalCanActive() || hub_->externalSerialActive() || hub_->isMockRunning() ||
        hub_->recording() || hub_->replayMode() || hub_->txArmed() || bindingOnline_)
        return false;
    const auto health=hub_->health();
    if (health.txDepth || health.ingressDepth || health.recordDepth)
        return false;
    for (const auto &job : jobs_)
        if (active(job)) return false;
    return true;
}
void TxPanel::refreshDraftExchange() {
    if (!importDrafts_) return;
    const bool idle=draftExchangeIdle();
    importDrafts_->setEnabled(idle && jobs_.size()<txdraft::MaxRows);
    exportSelectedDraft_->setEnabled(idle && selectedKey()!=0);
    exportAllDrafts_->setEnabled(idle && !jobs_.isEmpty());
    const auto why=idle?QStringLiteral("仅处理离线草稿文件；不改变连接"):
        QStringLiteral("请先断开设备并停止模拟、录制、回放及发送，再交换草稿");
    for (auto *action : {importDrafts_,exportSelectedDraft_,exportAllDrafts_})
        action->setToolTip(why);
}
txdraft::Record TxPanel::exchangeRecord(const Job &j) const {
    txdraft::Record r;
    r.name=j.name;r.channel=j.channel;r.packet=j.packet;
    r.periodic=j.periodic;r.sequence=j.sequence;r.dbc=j.dbcDraft;
    r.interval=j.interval;r.offset=j.offset;r.dbcRevision=j.dbcRevision;
    return r;
}
bool TxPanel::exchangeCandidates(const QVector<txdraft::Record> &rows,QVector<Job> *out,QString *error) const {
    out->clear();
    auto fail=[error](const QString &why) {
        if (error) *error=why;
        return false;
    };
    if (!draftExchangeIdle())
        return fail(QStringLiteral("工作台不再离线；未添加任何草稿。"));
    if (rows.isEmpty() || rows.size()>txdraft::MaxRows-jobs_.size())
        return fail(QStringLiteral("草稿列表最多 64 条；本次会超出容量。所有原任务保持不变。"));
    QVector<Job> complete;
    complete.reserve(rows.size());
    for (int i=0;i<rows.size();++i) {
        const auto &r=rows[i];
        for (const auto &existing : jobs_)
            if (txdraft::sameRecord(r,exchangeRecord(existing)))
                return fail(QStringLiteral("第 %1 条与现有草稿完全重复；整批未添加。").arg(i+1));
        Job j;
        j.name=r.name;j.channel=r.channel;j.packet=r.packet;
        j.periodic=r.periodic;j.sequence=r.sequence;j.interval=r.interval;j.offset=r.offset;
        j.dbcDraft=r.dbc;j.dbcRevision=r.dbcRevision;
        if (j.dbcDraft) {
            const auto *db=databaseForChannel(j.channel);
            if (!db || db->fingerprint()!=j.dbcRevision)
                return fail(QStringLiteral("第 %1 条：%2 的当前 DBC 映射缺失或指纹不同；请先手动关联原 DBC。整批未添加。")
                                .arg(i+1).arg(j.channel));
            if (!checkDbcSnapshot(j))
                return fail(QStringLiteral("第 %1 条：DBC 原始字节不能精确重建；整批未添加。").arg(i+1));
            j.dbcSnapshotValid=true;
        }
        complete.append(std::move(j));
    }
    *out=std::move(complete);
    return true;
}
void TxPanel::exchangeFailed(const QString &why) {
    notice_->setText(QStringLiteral("草稿文件：")+why);
    QMessageBox::warning(this,QStringLiteral("草稿文件未完成"),why);
}
void TxPanel::importDraftFile(const QString &sourcePath) {
    if (!draftExchangeIdle()) {
        exchangeFailed(QStringLiteral("仅在设备、模拟、录制、回放和发送均停止时导入离线草稿。"));
        return;
    }
    const quint64 revision=draftRevision_, binding=bindingRevision_;
    const auto path=sourcePath.isEmpty()?QFileDialog::getOpenFileName(this,QStringLiteral("导入发送草稿"),{},
                                QStringLiteral("RadarDesk 草稿 (*.rdtx.json);;JSON (*.json)")):sourcePath;
    if (path.isEmpty()) return;
    if (revision!=draftRevision_ || binding!=bindingRevision_ || !draftExchangeIdle()) {
        exchangeFailed(QStringLiteral("工程或工作台状态已变化；未读取或添加草稿。"));
        return;
    }
    // Apply the existing lexical local-file path restrictions. File contents
    // never supply another path to resolve or open.
    const QString local=configuredLocalDbc(path,{});
    if (local.isEmpty()) {
        exchangeFailed(QStringLiteral("请选择普通本地草稿文件；不支持设备、资源或网络路径。"));
        return;
    }
    const QFileInfo info(local);
    if (!info.isFile() || info.isSymLink() || info.size()<1 || info.size()>txdraft::MaxBytes) {
        exchangeFailed(QStringLiteral("只支持非空、大小不超过 64 KiB 的普通草稿文件。"));
        return;
    }
    QFile file(local);
    if (!file.open(QIODevice::ReadOnly)) {
        exchangeFailed(QStringLiteral("无法读取草稿文件。"));
        return;
    }
    const QByteArray bytes=file.read(txdraft::MaxBytes+1);
    const bool readOk=file.error()==QFileDevice::NoError && file.atEnd();
    file.close();
    QVector<txdraft::Record> rows;
    QVector<Job> candidates;
    QString why;
    if (!readOk) {
        exchangeFailed(QStringLiteral("读取失败或草稿文件超过 64 KiB。"));
        return;
    }
    if (!txdraft::decode(bytes,&rows,&why) || !exchangeCandidates(rows,&candidates,&why)) {
        exchangeFailed(why);
        return;
    }

    QDialog preview(this);
    preview.setObjectName(QStringLiteral("txDraftImportPreview"));
    preview.setWindowTitle(QStringLiteral("导入草稿 · 确认预览"));
    preview.resize(qMin(870,qMax(520,window()->width()-24)),430);
    auto *body=new QVBoxLayout(&preview);
    auto *description=new QLabel(&preview);
    description->setTextFormat(Qt::PlainText);
    description->setWordWrap(true);
    int unbound=0;
    for (const auto &record : rows)
        if (!draftChannelAllowed(record.channel)) ++unbound;
    description->setText(QStringLiteral("将添加 %1 条离线草稿。已有任务及编辑器保持不变；不改变绑定、不加载 DBC、不授权、不发送。添加后需保存工程。")
                         .arg(rows.size())+
                         (unbound?QStringLiteral("\n%1 条不属于当前 CAN 绑定，仍不能发送。").arg(unbound):QString()));
    body->addWidget(description);
    auto *table=new QTableWidget(int(rows.size()),7,&preview);
    table->setObjectName(QStringLiteral("txDraftPreviewRows"));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setHorizontalHeaderLabels({QStringLiteral("名称"),QStringLiteral("通道"),QStringLiteral("CAN ID"),
        QStringLiteral("帧格式"),QStringLiteral("字节/DLC"),QStringLiteral("触发 / 来源"),QStringLiteral("数据 HEX")});
    auto *headers=table->horizontalHeader();
    headers->setMinimumSectionSize(qMax(55,headers->fontMetrics().horizontalAdvance(QStringLiteral("数据 HEX"))+16));
    headers->setSectionResizeMode(QHeaderView::Interactive);
    table->setColumnWidth(0,110);
    // Never elide short safety-relevant fields such as EXT/FD/BRS or DLC.
    // At smaller widths the table scrolls; the selected detail below always
    // displays the complete original bytes and DBC fingerprint.
    for (int c=1;c<6;++c) headers->setSectionResizeMode(c,QHeaderView::ResizeToContents);
    headers->setSectionResizeMode(6,QHeaderView::Stretch);
    for (int i=0;i<rows.size();++i) {
        const auto &r=rows[i];
        const QString source=r.dbc?QStringLiteral("DBC"):QStringLiteral("RAW");
        const QStringList cells={r.name,r.channel,txdraft::idText(r.packet),frameDescription(r.packet),
            QStringLiteral("%1 / %2").arg(r.packet.data.size()).arg(dlcForLen(r.packet.data.size())),
            durationText(r.periodic,r.interval,r.sequence,r.offset)+QStringLiteral(" · ")+source,
            r.packet.data.isEmpty()?QStringLiteral("（空）"):hexBytes(r.packet.data)};
        for (int c=0;c<cells.size();++c) {
            auto *item=new QTableWidgetItem(cells[c]);
            const QString tail=c==5 && r.dbc?QStringLiteral("<br/>SHA-256: ")+QString::fromLatin1(r.dbcRevision.toHex()):QString();
            item->setToolTip(QStringLiteral("<qt>%1%2</qt>").arg(cells[c].toHtmlEscaped(),tail));
            table->setItem(i,c,item);
        }
    }
    body->addWidget(table,1);
    auto *detail=new QPlainTextEdit(&preview);
    detail->setObjectName(QStringLiteral("txDraftPreviewDetail"));
    detail->setAccessibleName(QStringLiteral("所选草稿完整字节与来源"));
    detail->setReadOnly(true);
    detail->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    detail->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    detail->setMaximumHeight(104);
    detail->setMinimumHeight(76);
    body->addWidget(detail);
    const auto showDetail=[&rows,detail](int index) {
        if(index<0||index>=rows.size()){detail->clear();return;}
        const auto &record=rows[index];
        detail->setPlainText(QStringLiteral("%1 · %2 / %3 · %4\nHEX (%5 B / DLC %6): %7\n来源：%8")
            .arg(record.name,record.channel,txdraft::idText(record.packet),frameDescription(record.packet))
            .arg(record.packet.data.size()).arg(dlcForLen(record.packet.data.size()))
            .arg(record.packet.data.isEmpty()?QStringLiteral("（空）"):hexBytes(record.packet.data))
            .arg(record.dbc?QStringLiteral("DBC SHA-256 ")+QString::fromLatin1(record.dbcRevision.toHex()):QStringLiteral("RAW")));
    };
    connect(table,&QTableWidget::currentCellChanged,&preview,[showDetail](int row,int,int,int){showDetail(row);});
    table->setCurrentCell(0,0);
    showDetail(0);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Cancel,&preview);
    auto *confirm=buttons->addButton(QStringLiteral("添加 %1 条草稿").arg(rows.size()),QDialogButtonBox::AcceptRole);
    confirm->setObjectName(QStringLiteral("txConfirmImportDrafts"));
    confirm->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setObjectName(QStringLiteral("txCancelImportDrafts"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setFocus();
    connect(buttons,&QDialogButtonBox::accepted,&preview,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&preview,&QDialog::reject);
    body->addWidget(buttons);
    if (preview.exec()!=QDialog::Accepted) {
        notice_->setText(QStringLiteral("取消导入；未添加任何草稿。"));
        return;
    }
    // Recheck state, exact project identity and DBC snapshots after the
    // modal interaction. Only allocate fresh row keys when committing all.
    if (revision!=draftRevision_ || binding!=bindingRevision_ || !draftExchangeIdle() ||
        !exchangeCandidates(rows,&candidates,&why)) {
        exchangeFailed(why.isEmpty()?QStringLiteral("工程或工作台状态已变化；整批未添加。"):why);
        return;
    }
    const int selectedRow=jobsTable_->currentRow();
    for (auto &candidate : candidates) {
        candidate.key=nextKey_++;
        jobs_.append(std::move(candidate));
    }
    ++draftRevision_;
    refreshJobs();
    refreshPreview();
    jobsTable_->setCurrentCell(selectedRow,selectedRow>=0?0:-1);
    if (selectedRow<0) jobsTable_->clearSelection();
    refreshSelection();
    notice_->setText(QStringLiteral("已添加 %1 条未运行草稿，原任务未更改；未发送，需保存工程。").arg(rows.size()));
}
void TxPanel::exportDraftFile(bool selected,const QString &destinationPath) {
    if (!draftExchangeIdle()) {
        exchangeFailed(QStringLiteral("仅在设备、模拟、录制、回放和发送均停止时导出离线草稿。"));
        return;
    }
    const quint64 revision=draftRevision_,binding=bindingRevision_;
    const quint64 key=selected?selectedKey():0;
    QVector<txdraft::Record> rows;
    for (const auto &j : jobs_) {
        if (selected && j.key!=key) continue;
        if (j.dbcDraft && (!dbcReady(j) || !checkDbcSnapshot(j))) {
            exchangeFailed(QStringLiteral("DBC 草稿 %1 尚未精确复核，未导出。请恢复匹配定义并重新保存。").arg(txdraft::idText(j.packet)));
            return;
        }
        rows.append(exchangeRecord(j));
    }
    QByteArray bytes;
    QString why;
    if (!txdraft::encode(rows,&bytes,&why)) {
        exchangeFailed(why);
        return;
    }
    auto path=destinationPath.isEmpty()?QFileDialog::getSaveFileName(this,QStringLiteral("导出为新草稿文件"),
                    QStringLiteral("RadarDesk-TX.rdtx.json"),QStringLiteral("RadarDesk 草稿 (*.rdtx.json)"),
                    nullptr,QFileDialog::DontConfirmOverwrite):destinationPath;
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".rdtx.json"),Qt::CaseInsensitive)) path+=QStringLiteral(".rdtx.json");
    if (revision!=draftRevision_ || binding!=bindingRevision_ || !draftExchangeIdle() ||
        (selected && selectedKey()!=key)) {
        exchangeFailed(QStringLiteral("工程、所选项或工作台状态已变化；未导出。"));
        return;
    }
    const QString local=configuredLocalDbc(path,{});
    if (local.isEmpty()) {
        exchangeFailed(QStringLiteral("请选择普通本地新文件；不支持设备、资源或网络路径。"));
        return;
    }
    const QFileInfo destination(local);
    if (destination.exists() || destination.isSymLink()) {
        exchangeFailed(QStringLiteral("目标文件已存在；草稿导出不会覆盖文件，请选择新文件名。"));
        return;
    }
    // Publish a complete temporary file only to an absent path. QFile's
    // rename refuses an existing target; no QSaveFile overwrite or project
    // write is performed. A failed attempt removes just our temporary file.
    QTemporaryFile staging(destination.dir().filePath(QStringLiteral(".radardesk-tx-XXXXXX")));
    if (!staging.open() || staging.write(bytes)!=bytes.size() || !staging.flush()) {
        exchangeFailed(QStringLiteral("无法完整写入新草稿文件，未覆盖现有文件。"));
        return;
    }
    staging.close();
    if (!staging.rename(destination.absoluteFilePath())) {
        exchangeFailed(QStringLiteral("无法发布新草稿文件（目标可能已存在），未覆盖现有文件。"));
        return;
    }
    staging.setAutoRemove(false);
    notice_->setText(QStringLiteral("已导出 %1 条离线草稿至新文件，未发送。").arg(rows.size()));
}
void TxPanel::addJob() {
    if (jobs_.size() >= 64 && !editingKey_)
        return;
    CanPacket p;
    QString c, n, e;
    if (!readDraft(p, c, n, e))
        return;
    Job *existing = editingKey_ ? findJob(editingKey_) : nullptr;
    if (existing && (active(*existing) || !draftChannelAllowed(existing->channel)))
        return;
    Job j;
    j.key = existing ? existing->key : nextKey_++;
    j.channel = c;
    j.name = name_->text().trimmed().isEmpty() ? (existing && mode_->currentIndex() == 1 ? existing->name : n)
                                               : name_->text().trimmed();
    j.packet = p;
    j.periodic = trigger_->currentIndex() == 1;
    j.sequence = trigger_->currentIndex() == 2;
    j.dbcDraft = mode_->currentIndex() == 0;
    if (j.dbcDraft) {
        j.dbcRevision = database(c).fingerprint();
        j.dbcSnapshotValid = true;
    }
    j.interval = interval_->value();
    j.offset = offset_->value();
    if (existing) {
        cancelQueuedFor(*existing);
        *existing = j;
    } else
        jobs_.append(j);
    ++draftRevision_;
    clearEditing();
    refreshJobs();
    refreshPreview();
    for (int row=0; row<jobs_.size(); ++row) {
        if (jobs_[row].key != j.key) continue;
        jobsTable_->setCurrentCell(row,0);
        jobsTable_->scrollToItem(jobsTable_->item(row,0));
        break;
    }
    notice_->setText(QStringLiteral("已保存 %1 · %2，未发送").arg(c,formatId(p.id)));
}
void TxPanel::cancelSequence() {
    for (auto &j : jobs_)
        if (j.sequence && active(j)) {
            if (j.timer) {
                j.timer->stop();
                j.timer->deleteLater();
                j.timer = nullptr;
            }
            hub_->cancelTxOwner(j.key);
            j.status = QStringLiteral("停止");
        }
    refreshJobs();
    notice_->setText(QStringLiteral("序列待发任务已取消；已发布帧不可撤回"));
}
void TxPanel::runSequence() {
    if (!mockSequenceAllowed())
        return;
    QVector<quint64> keys;
    QStringList summary;
    for (const auto &j : jobs_)
        if (j.sequence) {
            if (!dbcReady(j)) {
                notice_->setText(QStringLiteral("DBC 已变化或草稿未经复核：请编辑、校验并重新保存。") +
                                 j.name);
                return;
            }
            if (active(j) || conflicts(j.channel, j.packet, j.key)) {
                notice_->setText(QStringLiteral("序列任务有活动冲突，请先停止：") + j.name);
                return;
            }
            for (auto key : keys) {
                const auto *prior = findJob(key);
                if (prior && prior->channel == j.channel && prior->packet.id == j.packet.id &&
                    prior->packet.extended == j.packet.extended && prior->offset == j.offset) {
                    notice_->setText(QStringLiteral("同一通道/ID 的序列偏移重复"));
                    return;
                }
            }
            keys.append(j.key);
            summary.append(QStringLiteral("+%1 ms  %2 / %3  %4")
                               .arg(j.offset)
                               .arg(j.channel, formatId(j.packet.id), j.name));
        }
    if (keys.isEmpty())
        return;
    if (QMessageBox::question(
            this, QStringLiteral("确认启动仿真序列"),
            summary.join(QStringLiteral("\n")) +
                QStringLiteral("\n仅模拟，按相对偏移提交中央 FIFO；不保证硬实时。继续？")) !=
        QMessageBox::Yes)
        return;
    if (!mockSequenceAllowed() || !hub_->prepareManualCanTx() || managedBinding_)
        return;
    for (auto key : keys)
        if (auto *j = findJob(key)) {
            j->status = QStringLiteral("等待 +%1ms").arg(j->offset);
            /* Counters accumulate for this draft until it is edited/restored. */
            auto *t = new QTimer(this);
            t->setSingleShot(true);
            t->setTimerType(Qt::PreciseTimer);
            j->timer = t;
            connect(t, &QTimer::timeout, this, [this, key] {
                if (auto *task = findJob(key)) {
                    if (task->timer) {
                        task->timer->deleteLater();
                        task->timer = nullptr;
                    }
                    queueJob(key);
                }
            });
            t->start(j->offset);
        }
    refreshJobs();
    notice_->setText(QStringLiteral("序列已计划；等待任务可逐行或整体停止"));
}
void TxPanel::startJob(quint64 key) {
    const auto *selected = findJob(key);
    if (!selected || !canTransmitChannel(selected->channel) || !hub_->prepareManualCanTx()) return;
    auto *j = findJob(key);
    const bool physical = hub_->externalCanTxMode();
    if (!j || editingKey_ == key || active(*j) || j->sequence || !dbcReady(*j) || !canTransmitChannel(j->channel) ||
        ((physical || managedBinding_) && j->periodic))
        return;
    if (conflicts(j->channel, j->packet, key)) {
        notice_->setText(QStringLiteral("此通道/ID 有活动任务，请先停止"));
        return;
    }
    if (j->periodic) {
        // Only simulation supports a repeating job. Its dialog can re-enter the UI.
        const auto originalPacket = j->packet;
        const auto originalChannel = j->channel;
        const auto interval = j->interval;
        const auto revision = bindingRevision_;
        const QString detail = QStringLiteral("%1 / %2  %3\n%4\n确认启动模拟周期任务？")
            .arg(originalChannel,formatId(originalPacket.id),durationText(true,interval),hexBytes(originalPacket.data));
        if (QMessageBox::question(this, QStringLiteral("启动周期任务"), detail) != QMessageBox::Yes)
            return;
        j = findJob(key);
        if (revision != bindingRevision_ || !mockSequenceAllowed() || !canTransmitChannel(originalChannel) ||
            !j || !j->periodic || active(*j) || !dbcReady(*j) || j->sequence || j->channel != originalChannel ||
            j->interval != interval || j->packet.id != originalPacket.id || j->packet.fd != originalPacket.fd ||
            j->packet.extended != originalPacket.extended || j->packet.brs != originalPacket.brs ||
            j->packet.esi != originalPacket.esi || j->packet.data != originalPacket.data ||
            conflicts(originalChannel, originalPacket, key))
            return;
    }
    /* Counters accumulate for this draft until it is edited/restored. */
    j->status = j->periodic ? QStringLiteral("运行") : QStringLiteral("待发送");
    if (j->periodic) {
        auto *t = new QTimer(this);
        t->setTimerType(Qt::PreciseTimer);
        t->setInterval(j->interval);
        j->timer = t;
        connect(t, &QTimer::timeout, this, [this, key] { queueJob(key); });
        t->start();
    }
    queueJob(key);
}
void TxPanel::queueJob(quint64 key) {
    auto *j = findJob(key);
    if (!j)
        return;
    if (!canTransmitChannel(j->channel) || !dbcReady(*j) ||
        ((hub_->externalCanActive() || managedBinding_) && (j->periodic || j->sequence))) {
        stopJob(key);
        return;
    }
    QString e;
    const QString channel = j->channel;
    const CanPacket packet = j->packet;
    const bool physical=hub_->externalCanTxMode();
    const quint64 owner=physical ? physicalAttemptOwner() : key;
    if (hub_->enqueueCanOwned(channel, packet, owner, &e)) {
        j = findJob(key);
        if (j) {
            if (physical) {
                // A user may stop a row after its first request reached the SDK
                // and submit it again. Count the earlier result without letting
                // it release or overwrite the newer attempt.
                if (const auto token=hub_->pendingPhysicalRequestForOwner(j->physicalOwner)) {
                    j->retiredOwner=j->physicalOwner; j->retiredRequest=token;
                }
                j->physicalOwner=owner;
            }
            ++j->queued;
            if (!j->periodic)
                j->status = QStringLiteral("已入队");
        }
    } else {
        stopJob(key);
        j = findJob(key);
        if (j)
            j->status = QStringLiteral("失败");
        notice_->setText(e);
    }
    refreshJobs();
}
void TxPanel::stopJob(quint64 key) {
    auto *j = findJob(key);
    if (!j)
        return;
    if (j->timer) {
        j->timer->stop();
        j->timer->deleteLater();
        j->timer = nullptr;
    }
    cancelQueuedFor(*j);
    j->status = QStringLiteral("停止");
    if (hub_->externalCanActive())
        notice_->setText(QStringLiteral("已取消此行待发请求；已经交付给 SDK 的请求不可撤回。"));
    refreshJobs();
}
void TxPanel::removeJob(quint64 key) {
    for (int i = 0; i < jobs_.size(); ++i) {
        if (jobs_[i].key == key) {
            if (active(jobs_[i]))
                return;
            cancelQueuedFor(jobs_[i]);
            jobs_.removeAt(i);
            ++draftRevision_;
            if (editingKey_ == key)
                resetEditor();
            break;
        }
    }
    refreshJobs();
    refreshPreview();
}
void TxPanel::refreshJobs() {
    emptyList_->setVisible(jobs_.isEmpty());
    bool schedules = demoExamples_;
    for (const auto &j : jobs_) schedules |= j.periodic || j.sequence;
    jobsTable_->setColumnHidden(4,!schedules);
    // Reuse cells/buttons to avoid rebuilding controls at every periodic tick.
    if (jobsTable_->rowCount() != jobs_.size()) {
        jobsTable_->setRowCount(jobs_.size());
        for (int i = 0; i < jobs_.size(); ++i) {
            for (int c = 0; c < 7; ++c)
                if (!jobsTable_->item(i, c))
                    jobsTable_->setItem(i, c, new QTableWidgetItem);
        }
    }
    const bool enabled = gateEnabled();
    const bool physical = hub_->externalCanActive() || managedBinding_;
    for (int i = 0; i < jobs_.size(); ++i) {
        const auto &j = jobs_[i];
        const QStringList cells = {
            j.name,
            j.channel,
            formatId(j.packet.id),
            QStringLiteral("%1 / %2").arg(j.packet.data.size()).arg(dlcForLen(j.packet.data.size())),
            durationText(j.periodic, j.interval, j.sequence, j.offset),
            QStringLiteral("%1 / %2").arg(j.queued).arg(j.published),
            !dbcReady(j) ? QStringLiteral("DBC 待复核") :
                j.key == editingKey_ ? QStringLiteral("编辑中") : j.status, {},
            frameDescription(j.packet), j.packet.data.isEmpty() ? QStringLiteral("—") : hexBytes(j.packet.data)};
        for (int c = 0; c < cells.size(); ++c) {
            if (c == 7) continue;
            if (!jobsTable_->item(i, c))
                jobsTable_->setItem(i, c, new QTableWidgetItem);
            auto *item=jobsTable_->item(i,c);
            item->setText(cells[c]);
            if (c==0) item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(cells[c].toHtmlEscaped()));
            if (c==9) item->setToolTip(cells[c]);
            if (c==2 || c==9) item->setFont(preview_->font());
            if (c!=0 && c!=9) item->setTextAlignment(Qt::AlignCenter);
            if (c == 5)
                jobsTable_->item(i, c)->setToolTip(
                    QStringLiteral("入队数 / 结果数；真实设备按独立 SDK 接受回执计数，不代表总线 ACK；仿真按界面观测计数。"));
            if (c == 6) {
                jobsTable_->item(i, c)->setForeground(QBrush(
                    theme::color(!dbcReady(j) || j.status == QStringLiteral("失败") || j.status == QStringLiteral("未确认") ? theme::Tone::Danger
                                 : active(j)                                        ? theme::Tone::Success
                                                                                    : theme::Tone::Muted)));
            }
            if (c == 2)
                jobsTable_->item(i, c)->setToolTip(j.packet.extended ? QStringLiteral("29-bit 扩展帧")
                                                                     : QStringLiteral("11-bit 标准帧"));
        }
        QWidget *w = jobsTable_->cellWidget(i, 7);
        if (!w || w->property("jobKey").toULongLong() != j.key) {
            w = new QWidget(jobsTable_);
            w->setProperty("jobKey", QVariant::fromValue(j.key));
            auto *l = new QHBoxLayout(w);
            l->setContentsMargins(2, 1, 2, 1);
            l->setSpacing(2);
            auto *go = button(demoExamples_ ? QStringLiteral("启动") : QStringLiteral("发送"), QStringLiteral("txStartJob"), w);
            auto *halt = button(QStringLiteral("停止"), QStringLiteral("txStopJob"), w);
            auto *edit = button(QStringLiteral("编辑"), QStringLiteral("txEditJob"), w);
            auto *copy = button(QStringLiteral("复制"), QStringLiteral("txCopyJob"), w);
            auto *del = button(QStringLiteral("删除"), QStringLiteral("txDeleteJob"), w);
            const auto k = j.key;
            connect(go, &QPushButton::clicked, this, [this, k] { startJob(k); });
            connect(halt, &QPushButton::clicked, this, [this, k] { stopJob(k); });
            connect(del, &QPushButton::clicked, this, [this, k] { removeJob(k); });
            connect(edit, &QPushButton::clicked, this, [this, k] { editJob(k); });
            connect(copy, &QPushButton::clicked, this, [this, k] { copyJob(k); });
            annotate(go, QStringLiteral("play"), theme::Tone::Success, demoExamples_);
            go->setAutoDefault(false);
            annotate(halt, QStringLiteral("stop"), theme::Tone::Danger, true);
            annotate(edit, QStringLiteral("edit"), theme::Tone::Neutral, true);
            annotate(copy, QStringLiteral("copy"), theme::Tone::Neutral, true);
            annotate(del, QStringLiteral("trash"), theme::Tone::Danger, true);
            l->addWidget(go);
            for (auto *b : {halt, edit, copy, del}) {
                if (demoExamples_) l->addWidget(b);
                else b->hide();
            }
            jobsTable_->setCellWidget(i, 7, w);
        }
        w->findChild<QPushButton *>(QStringLiteral("txStartJob"))
            ->setEnabled(j.key != editingKey_ && enabled && canTransmitChannel(j.channel) && !active(j) && !j.sequence && dbcReady(j) &&
                         (!physical || !j.periodic) && !conflicts(j.channel, j.packet, j.key));
        w->findChild<QPushButton *>(QStringLiteral("txStartJob"))
            ->setToolTip(j.key == editingKey_ ? QStringLiteral("正在编辑此行；请先保存或取消。编辑器中的“发送一次”使用当前草稿。")
                         : !draftChannelAllowed(j.channel) ? QStringLiteral("任务通道未绑定")
                         : physical && (j.periodic || j.sequence) ? QStringLiteral("真实台架仅允许单次发送")
                         : j.sequence                           ? QStringLiteral("序列任务从全局序列控制启动")
                         : !dbcReady(j)                         ? QStringLiteral("DBC 草稿待复核")
                         : conflicts(j.channel, j.packet, j.key) ? QStringLiteral("相同通道/ID 有活动任务")
                         : physical                              ? QStringLiteral("发送这一行已保存的报文一次")
                                                                 : QStringLiteral("启动当前模拟任务"));
        w->findChild<QPushButton *>(QStringLiteral("txStopJob"))->setEnabled(active(j));
        w->findChild<QPushButton *>(QStringLiteral("txDeleteJob"))->setEnabled(!active(j));
        w->findChild<QPushButton *>(QStringLiteral("txEditJob"))->setEnabled(!active(j) && draftChannelAllowed(j.channel));
        w->findChild<QPushButton *>(QStringLiteral("txCopyJob"))->setEnabled(jobs_.size() < 64 && draftChannelAllowed(j.channel));
    }
    bool any = false, running = false, ready = true;
    for (const auto &j : jobs_)
        if (j.sequence) {
            any = true;
            running |= active(j);
            ready &= dbcReady(j);
        }
    sequenceRun_->setEnabled(mockSequenceAllowed() && any && !running && ready);
    sequenceRun_->setToolTip(physical ? QStringLiteral("真实台架暂不支持序列发送") : QString());
    sequenceStop_->setEnabled(running);
    refreshSummary();
    refreshSelection();
}
quint64 TxPanel::selectedKey() const {
    const int row = jobsTable_->currentRow();
    return row >= 0 && row < jobs_.size() ? jobs_.at(row).key : 0;
}
void TxPanel::refreshSummary() {
    int activeCount = 0, sequenceCount = 0, invalid = 0;
    quint64 queued = 0, published = 0;
    for (const auto &j : jobs_) {
        activeCount += active(j);
        sequenceCount += j.sequence;
        invalid += !dbcReady(j);
        queued += j.queued;
        published += j.published;
    }
    const QString full = !demoExamples_ ? QStringLiteral("%1 条  ·  入队 %2  /  SDK 接受 %3").arg(jobs_.size()).arg(queued).arg(published)
                          : QStringLiteral("%1 条 · 运行 %2 · 序列 %3 · 待复核 %4  |  累计接受 %5 / 发布 %6")
                          .arg(jobs_.size())
                          .arg(activeCount)
                          .arg(sequenceCount)
                          .arg(invalid)
                          .arg(queued)
                          .arg(published);
    const QString count=QStringLiteral("%1 条").arg(jobs_.size());
    static_cast<TxSummaryLabel *>(summary_)->showCounts(full,
        QStringLiteral("%1 · %2/%3").arg(count).arg(queued).arg(published),count);
    summary_->setToolTip(
        full +
        QStringLiteral(
            "\n入队/结果：真实设备按独立 SDK 回执计数，不代表总线 ACK；仿真按界面观测计数。"));
}
void TxPanel::moveSelected(int delta) {
    const int from = jobsTable_->currentRow(), to = from + delta;
    if (demoExamples_ || from < 0 || from >= jobs_.size() || to < 0 || to >= jobs_.size() ||
        active(jobs_.at(from)) || active(jobs_.at(to))) return;
    jobs_.move(from,to);
    ++draftRevision_;
    refreshJobs();
    jobsTable_->setCurrentCell(to,0);
}

void TxPanel::refreshSelection() {
    auto *j = findJob(selectedKey());
    const bool enabled = gateEnabled();
    const QString payload = j && !j->packet.data.isEmpty() ? hexBytes(j->packet.data) : QStringLiteral("（空）");
    const QString status = !j ? QString() : !dbcReady(*j) ? QStringLiteral("DBC 待复核")
                          : j->key == editingKey_ ? QStringLiteral("编辑中") : j->status;
    if (demoExamples_) {
        selection_->setText(j ? QStringLiteral("%1 · %2/%3 · %4").arg(j->name, j->channel, formatId(j->packet.id), status)
                              : QStringLiteral("选择任务后操作"));
    } else {
        const QString sample = j && j->packet.data.size() > 8
            ? hexBytes(j->packet.data.left(8)) + QStringLiteral(" …") : payload;
        selection_->setText(j ? QStringLiteral("所选快照  %1 / %2  ·  %3 B  ·  %4")
                                    .arg(j->channel, formatId(j->packet.id)).arg(j->packet.data.size()).arg(sample)
                              : QString());
        selection_->setVisible(j != nullptr);
    }
    selection_->setToolTip(j ? QStringLiteral("<qt>%1<br/>%2 / %3 · %4<br/>%5<br/>%6</qt>")
        .arg(j->name.toHtmlEscaped(), j->channel, formatId(j->packet.id), frameDescription(j->packet),
             payload, durationText(j->periodic, j->interval, j->sequence, j->offset)) : QString());

    selectedStart_->setEnabled(
        j && j->key != editingKey_ && enabled && canTransmitChannel(j->channel) && !active(*j) && !j->sequence && dbcReady(*j) &&
        (!(hub_->externalCanActive() || managedBinding_) || !j->periodic) &&
        !conflicts(j->channel, j->packet, j->key));
    selectedStart_->setToolTip(j && j->key == editingKey_
        ? QStringLiteral("正在编辑此行；请先保存或取消，再发送列表中的报文。")
        : QStringLiteral("发送所选列表行，不使用编辑器中未保存的数据。"));
    selectedStop_->setEnabled(j && active(*j));
    selectedEdit_->setEnabled(j && !active(*j) && draftChannelAllowed(j->channel));
    selectedCopy_->setEnabled(j && jobs_.size() < 64 && draftChannelAllowed(j->channel));
    selectedDelete_->setEnabled(j && !active(*j));
    const int row = jobsTable_->currentRow();
    moveUp_->setEnabled(j && !active(*j) && row>0 && !active(jobs_.at(row-1)));
    moveDown_->setEnabled(j && !active(*j) && row+1<jobs_.size() && !active(jobs_.at(row+1)));
}
} // namespace rd
