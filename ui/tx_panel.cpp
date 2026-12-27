// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include "ui/theme.h"
#include <QEvent>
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
#include <QDir>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <cmath>
#include <QVariant>
#include <QJsonArray>
#include <utility>

namespace rd {
namespace {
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
// Capture authorization/context through a modal dialog. If the hub changes state
// during the nested event loop, require another explicit confirmation.
bool confirmPhysical(QWidget *parent, EventHub *hub, const QString &channel, const CanPacket &packet) {
    if (!hub->externalCanTxMode() || !hub->txArmed() || !hub->externalCanChannels().contains(channel))
        return false;
    QMessageBox box(
        QMessageBox::Warning, QStringLiteral("确认真实 CAN 单次发送"),
        QStringLiteral("独立调试台 · %1 / %2 · %3 · %4%5\n实际 %6 B / DLC %7\nHEX: %8\n确认向真实 CAN "
                       "设备提交一次请求？SDK 接受不等于总线 ACK；已交付请求不可撤回。")
            .arg(channel, formatId(packet.id),
                 packet.extended ? QStringLiteral("扩展帧") : QStringLiteral("标准帧"),
                 packet.fd ? QStringLiteral("CAN FD") : QStringLiteral("Classic CAN"),
                 packet.brs ? QStringLiteral(" / BRS") : QString())
            .arg(packet.data.size())
            .arg(dlcForLen(packet.data.size()))
            .arg(packet.data.isEmpty() ? QStringLiteral("(0 字节)") : hexBytes(packet.data)),
        QMessageBox::Yes | QMessageBox::No, parent);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::No);
    box.setEscapeButton(QMessageBox::No);
    bool changed = false;
    QObject::connect(hub, &EventHub::stateChanged, &box, [&changed] { changed = true; });
    return box.exec() == QMessageBox::Yes && !changed && hub->externalCanTxMode() && hub->txArmed() &&
           hub->externalCanChannels().contains(channel);
}
} // namespace
TxPanel::TxPanel(EventHub *hub, QWidget *parent, bool demoExamples)
    : QWidget(parent), hub_(hub), demoExamples_(demoExamples), managedBinding_(!demoExamples) {
    Q_ASSERT(hub_);
    setObjectName(QStringLiteral("canTxPanel"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(9, 7, 9, 7);
    root->setSpacing(4);
    auto *bar = new QHBoxLayout;
    auto *badge = caption(QStringLiteral("CAN TX"), this, QStringLiteral("section"));
    gate_ = new QLabel;
    gate_->setObjectName(QStringLiteral("txGateState"));
    gate_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    gate_->setMinimumWidth(0);
    arm_ = button(QStringLiteral("授权仿真"), QStringLiteral("txArm"), this);
    stop_ = button(QStringLiteral("全部停止"), QStringLiteral("txStopAll"), this);
    annotate(arm_, QStringLiteral("lock"), theme::Tone::Neutral, false, QStringLiteral("primary"));
    annotate(stop_, QStringLiteral("stop"), theme::Tone::Danger, false, QStringLiteral("danger"));
    sequenceRun_ = button(QStringLiteral("启动序列…"), QStringLiteral("txRunSequence"), this);
    sequenceStop_ = button(QStringLiteral("停止序列"), QStringLiteral("txStopSequence"), this);
    bar->addWidget(badge);
    bar->addWidget(gate_);
    bar->addStretch();
    annotate(sequenceRun_, QStringLiteral("play"), theme::Tone::Success);
    annotate(sequenceStop_, QStringLiteral("stop"), theme::Tone::Danger);
    bar->addWidget(arm_);
    bar->addWidget(stop_);
    root->addLayout(bar);
    root->addWidget(separator(this));
    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setObjectName(QStringLiteral("txWorkbenchSplit"));
    splitter->setChildrenCollapsible(false);
    auto *plan = new QWidget(splitter);
    auto *planLayout = new QVBoxLayout(plan);
    planLayout->setContentsMargins(0, 0, 0, 0);
    planLayout->setSpacing(4);
    auto *planBar = new QHBoxLayout;
    planBar->addWidget(caption(QStringLiteral("任务计划"), plan, QStringLiteral("section")));
    summary_ = new QLabel;
    summary_->setObjectName(QStringLiteral("txPlanSummary"));
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(summary_, QStringLiteral("muted"));
    planBar->addWidget(summary_, 1);
    auto *newDraft = button(QStringLiteral("新草稿"), QStringLiteral("txNewDraft"), plan);
    annotate(newDraft, QStringLiteral("plus"), theme::Tone::Primary);
    planBar->addWidget(sequenceRun_);
    planBar->addWidget(sequenceStop_);
    planBar->addWidget(newDraft);
    planLayout->addLayout(planBar);
    jobsTable_ = new QTableWidget(0, 8, plan);
    jobsTable_->setObjectName(QStringLiteral("txJobs"));
    jobsTable_->setHorizontalHeaderLabels({QStringLiteral("任务"), QStringLiteral("通道"),
                                           QStringLiteral("ID"), QStringLiteral("字节/DLC"),
                                           QStringLiteral("计划"), QStringLiteral("接受/发布"),
                                           QStringLiteral("状态"), QStringLiteral("操作")});
    jobsTable_->verticalHeader()->hide();
    jobsTable_->setAlternatingRowColors(true);
    jobsTable_->setShowGrid(false);
    jobsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    jobsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    jobsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    jobsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    jobsTable_->horizontalHeader()->setStretchLastSection(false);
    jobsTable_->setMinimumHeight(85);
    jobsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    jobsTable_->verticalHeader()->setDefaultSectionSize(28);
    jobsTable_->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Fixed);
    jobsTable_->setColumnWidth(7, 132);
    jobsTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    jobsTable_->setContextMenuPolicy(Qt::CustomContextMenu);
    planLayout->addWidget(jobsTable_, 1);
    auto *selectedBar = new QHBoxLayout;
    selection_ = new QLabel;
    selection_->setObjectName(QStringLiteral("txSelectedTask"));
    selection_->setTextFormat(Qt::PlainText);
    selection_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(selection_, QStringLiteral("muted"));
    selectedBar->addWidget(selection_, 1);
    selectedStart_ = button(QStringLiteral("启动所选…"), QStringLiteral("txStartSelected"), plan);
    selectedStop_ = button(QStringLiteral("停止所选"), QStringLiteral("txStopSelected"), plan);
    selectedEdit_ = button(QStringLiteral("编辑"), QStringLiteral("txEditSelected"), plan);
    selectedCopy_ = button(QStringLiteral("复制"), QStringLiteral("txCopySelected"), plan);
    selectedDelete_ = button(QStringLiteral("删除"), QStringLiteral("txDeleteSelected"), plan);
    annotate(selectedStart_, QStringLiteral("play"), theme::Tone::Success);
    annotate(selectedStop_, QStringLiteral("stop"), theme::Tone::Danger);
    annotate(selectedEdit_, QStringLiteral("edit"), theme::Tone::Neutral);
    annotate(selectedCopy_, QStringLiteral("copy"), theme::Tone::Neutral);
    annotate(selectedDelete_, QStringLiteral("trash"), theme::Tone::Danger);
    for (auto *b : {selectedStart_, selectedStop_, selectedEdit_, selectedCopy_, selectedDelete_})
        selectedBar->addWidget(b);
    planLayout->addLayout(selectedBar);
    auto *editorScroll = new QScrollArea(splitter);
    editorScroll->setObjectName(QStringLiteral("txDraftScroll"));
    editorScroll->setFrameShape(QFrame::NoFrame);
    editorScroll->setWidgetResizable(true);
    editorScroll->setMinimumHeight(200);
    splitter->addWidget(plan);
    splitter->addWidget(editorScroll);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    root->addWidget(splitter, 1);
    auto *editor = new QWidget(editorScroll);
    auto *editLayout = new QVBoxLayout(editor);
    editLayout->setContentsMargins(0, 2, 3, 2);
    editLayout->setSpacing(4);
    auto *editorTitle = new QHBoxLayout;
    editorTitle->addWidget(caption(QStringLiteral("报文草稿"), editor, QStringLiteral("section")));
    editorTitle->addWidget(caption(QStringLiteral("保存仅加入计划，不发送"), editor), 1);
    editLayout->addLayout(editorTitle);
    auto *nameBar = new QHBoxLayout;
    nameBar->setSpacing(5);
    nameBar->addWidget(caption(QStringLiteral("名称"), editor));
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("txJobName"));
    name_->setPlaceholderText(QStringLiteral("未填写时使用报文名"));
    name_->setMaxLength(120);
    nameBar->addWidget(name_, 1);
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
    nameBar->addWidget(caption(QStringLiteral("编码"), editor));
    nameBar->addWidget(mode_);
    nameBar->addWidget(caption(QStringLiteral("通道"), editor));
    nameBar->addWidget(channel_);
    editLayout->addLayout(nameBar);
    id_->setMaximumWidth(105);
    idFormat_->setMaximumWidth(130);
    frame_->setMaximumWidth(115);
    frameBar->addWidget(caption(QStringLiteral("ID"), editor));
    frameBar->addWidget(id_);
    frameBar->addWidget(idFormat_);
    frameBar->addWidget(frame_);
    frameBar->addWidget(brs_);
    frameBar->addSpacing(6);
    frameBar->addWidget(caption(QStringLiteral("计划"), editor));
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
    annotate(import, QStringLiteral("import"), theme::Tone::Neutral);
    dbBar->addWidget(import);
    dbcLayout->addLayout(dbBar);
    signalTable_ = new QTableWidget(0, 5, dbcPage);
    signalTable_->setObjectName(QStringLiteral("txSignals"));
    signalTable_->setHorizontalHeaderLabels({QStringLiteral("信号/单位"), QStringLiteral("物理值"),
                                             QStringLiteral("范围"), QStringLiteral("比例/偏移"),
                                             QStringLiteral("格式")});
    signalTable_->verticalHeader()->hide();
    signalTable_->setAlternatingRowColors(true);
    signalTable_->setShowGrid(false);
    signalTable_->verticalHeader()->setDefaultSectionSize(28);
    signalTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    signalTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    signalTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    signalTable_->horizontalHeader()->setStretchLastSection(false);
    signalTable_->setMinimumHeight(116);
    signalTable_->setMaximumHeight(170);
    dbcLayout->addWidget(signalTable_);
    auto *rawPage = new QWidget;
    auto *rawLayout = new QVBoxLayout(rawPage);
    rawLayout->setContentsMargins(0, 0, 0, 0);
    rawLayout->addWidget(
        new QLabel(QStringLiteral("HEX 字节（空格分隔，不自动补齐；实际字节数由输入决定）")));
    rawHex_ = new QLineEdit(demoExamples_ ? QStringLiteral("32 01 03 E8 00 00 00 00 00 00 00 00") : QString());
    rawHex_->setObjectName(QStringLiteral("txRawHex"));
    rawHex_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    rawHex_->setMaxLength(256);
    rawLayout->addWidget(rawHex_);
    rawLayout->addStretch();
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
    root->addWidget(validation_);
    root->addWidget(preview_);
    auto *actions = new QHBoxLayout;
    add_ = button(QStringLiteral("保存到任务表"), QStringLiteral("txAddJob"), editor);
    annotate(add_, QStringLiteral("save"), theme::Tone::OnDark, false, QStringLiteral("primary"));
    single_ = button(QStringLiteral("仿真单发…"), QStringLiteral("txSendOnce"), editor);
    annotate(single_, QStringLiteral("send"), theme::Tone::Primary);
    auto *policy = new QLabel(QStringLiteral("不计算未知 CRC / E2E"));
    theme::setRole(policy, QStringLiteral("muted"));
    cancelEdit_ = button(QStringLiteral("取消编辑"), QStringLiteral("txCancelEdit"), editor);
    annotate(cancelEdit_, QStringLiteral("close"), theme::Tone::Neutral);
    cancelEdit_->hide();
    actions->addWidget(add_);
    actions->addWidget(cancelEdit_);
    actions->addWidget(single_);
    actions->addStretch();
    actions->addWidget(policy);
    root->addLayout(actions);
    editorScroll->setWidget(editor);
    splitter->setSizes({208, 248});
    notice_ = new QLabel(
        QStringLiteral("原始报文与 Console 经同一发送队列；真实设备须单独授权，回放始终禁止发送。"));
    notice_->setObjectName(QStringLiteral("txNotice"));
    notice_->setTextFormat(Qt::PlainText);
    notice_->setWordWrap(true);
    theme::setRole(notice_, QStringLiteral("muted"));
    root->addWidget(notice_);
    connect(newDraft, &QPushButton::clicked, this, [this] {
        clearEditing();
        jobsTable_->clearSelection();
        jobsTable_->setCurrentCell(-1, -1);
        notice_->setText(QStringLiteral("新草稿模式：可沿用编辑器参数，保存后才加入任务表。"));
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
        bind(QStringLiteral("编辑草稿 (F2)"), selectedEdit_);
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
    connect(arm_, &QPushButton::clicked, this, [this] {
        if (gateEnabled()) {
            stopAll();
            return;
        }
        if (managedBinding_ || !hub_->mockAllowed() || !hub_->isMockRunning() || hub_->replayMode() || hub_->externalCanActive())
            return;
        if (QMessageBox::question(
                this, QStringLiteral("授权模拟发送"),
                QStringLiteral("授权仅在当前模拟会话生效，不会访问真实硬件。每条任务仍需主动启动。继续？")) ==
            QMessageBox::Yes)
            hub_->setTxArmed(true);
    });
    connect(stop_, &QPushButton::clicked, this, &TxPanel::stopAll);
    connect(sequenceRun_, &QPushButton::clicked, this, &TxPanel::runSequence);
    connect(sequenceStop_, &QPushButton::clicked, this, &TxPanel::cancelSequence);
    connect(cancelEdit_, &QPushButton::clicked, this, &TxPanel::clearEditing);
    connect(add_, &QPushButton::clicked, this, &TxPanel::addJob);
    connect(single_, &QPushButton::clicked, this, [this] {
        CanPacket p;
        QString c, n, e;
        if (!readDraft(p, c, n, e) || !canTransmitChannel(c))
            return;
        const auto revision = bindingRevision_;
        const bool physical = hub_->externalCanTxMode();
        if (physical ? !confirmPhysical(this, hub_, c, p)
                     : QMessageBox::question(this, QStringLiteral("确认模拟单发"),
                                             QStringLiteral("%1 / %2 · %3 B\n%4\n仅模拟。确认入队？")
                                                 .arg(c, formatId(p.id))
                                                 .arg(p.data.size())
                                                 .arg(hexBytes(p.data))) != QMessageBox::Yes)
            return;
        if (revision != bindingRevision_ || !canTransmitChannel(c) || physical != hub_->externalCanTxMode())
            return;
        if (conflicts(c, p)) {
            notice_->setText(QStringLiteral("此通道/ID 有活动任务，请先停止"));
            return;
        }
        if (hub_->enqueueCan(c, p, &e))
            notice_->setText(physical
                                 ? QStringLiteral("真实单次请求已入中央队列，待 SDK 结果；不代表总线 ACK")
                                 : QStringLiteral("仿真帧已入队，不代表设备确认"));
        else
            notice_->setText(e);
    });
    connect(hub_, &EventHub::stateChanged, this, &TxPanel::refreshGate);
    connect(hub_, &EventHub::eventBatch, this, [this](const QVector<RawEvent> &events) {
        if (hub_->replayMode())
            return;
        bool changed = false;
        for (const auto &e : events)
            if (e.tx && e.txOwner) {
                if (auto *j = findJob(e.txOwner)) {
                    ++j->published;
                    changed = true;
                    if (!j->periodic && j->status == QStringLiteral("已入队")) {
                        j->status = e.sourceKey.startsWith(QStringLiteral("physical/"))
                                        ? QStringLiteral("SDK 已接受")
                                        : QStringLiteral("已发布(模拟)");
                        changed = true;
                    }
                }
            }
        if (changed)
            refreshJobs();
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
    if (!draftChannelAllowed(channel) || !hub_->txArmed() || hub_->replayMode())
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
           hub_->txArmed() && !hub_->replayMode() && !hub_->externalCanActive();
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
    // Binding changes invalidate all outstanding work and the old arm. Never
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
        clearEditing();
        mode_->setCurrentIndex(1);
        id_->clear();
        rawHex_->clear();
        trigger_->setCurrentIndex(0);
        brs_->setChecked(false);
        refreshMessages();
        message_->setCurrentIndex(-1);
        rebuildSignalEditors();
    } else {
        // Preserve offline editor/drafts for the same configured endpoint.
        refreshPreview();
    }
    refreshGate();
    notice_->setText(channel.isEmpty() ? QStringLiteral("未绑定 CAN；只能查看已有草稿")
                                      : online ? QStringLiteral("已绑定 %1；发送须在设备页单独授权").arg(channel)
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
    stopAll();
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
    // Explicit configuration loading always stops timers, discards pending mock
    // sends, and disarms the hub. Runtime authorization/status is never saved.
    stopAll();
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
                !row.value("periodic").isBool() || !row.value("interval").isDouble()) {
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
    refreshGate();
    QString msg = QStringLiteral("项目草稿已载入（未授权，未运行），%1 条有效").arg(jobs_.size());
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

    // This is a fresh editor context, never an edit of a persisted task.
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
    notice_->setText(QStringLiteral("DBC 草稿已准备（未保存、未发送）；仍需主动保存或确认单次发送。"));
    if (outPacket)
        *outPacket = actual;
    return true;
}
void TxPanel::refreshMessages() {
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
void TxPanel::setMode() {
    const bool dbc = mode_->currentIndex() == 0;
    page_->setCurrentIndex(dbc ? 0 : 1);
    id_->setReadOnly(dbc);
    idFormat_->setEnabled(!dbc);
    if (dbc)
        rebuildSignalEditors();
    refreshPreview();
}
void TxPanel::rebuildSignalEditors() {
    signalEditors_.clear();
    signalTable_->setRowCount(0);
    const auto idx = message_->currentIndex();
    if (idx < 0 || idx >= databases_[currentDbIndex()].messages().size())
        return;
    const DbcMessage &m = databases_[currentDbIndex()].messages().at(idx);
    if (mode_->currentIndex() == 0) {
        const QSignalBlocker bi(id_), bf(idFormat_), bt(frame_);
        id_->setText(formatId(m.id));
        idFormat_->setCurrentIndex(m.extended ? 1 : 0);
        if (m.length > 8)
            frame_->setCurrentIndex(0);
        brs_->setEnabled(frame_->currentIndex() == 0);
    }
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
        if (!s.choices.isEmpty()) {
            auto *field = new QComboBox;
            field->setObjectName(QStringLiteral("signal_") + s.name);
            for (auto e = s.choices.cbegin(); e != s.choices.cend(); ++e)
                field->addItem(e.value(), double(e.key()) * s.factor + s.offset);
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
        const QString raw = rawHex_->text().trimmed();
        if (!raw.isEmpty()) {
            const auto parts = raw.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            for (const auto &part : parts) {
                if (!QRegularExpression(QStringLiteral("^[0-9A-Fa-f]{2}$")).match(part).hasMatch()) {
                    error = QStringLiteral("HEX 必须由两位字节组成，如 02 A0");
                    return false;
                }
                p.data.append(char(part.toUInt(nullptr, 16)));
            }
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
void TxPanel::refreshPreview() {
    refreshMuxEditors();
    CanPacket p;
    QString c, n, e;
    bool valid = readDraft(p, c, n, e);
    const bool emptyRaw = managedBinding_ && !valid && mode_->currentIndex()==1 && id_->text().trimmed().isEmpty() && rawHex_->text().trimmed().isEmpty();
    validation_->setText(valid ? QStringLiteral("%1  •  %2  •  实际 %3 B / DLC %4  •  校验通过")
                                     .arg(c, formatId(p.id))
                                     .arg(p.data.size())
                                     .arg(dlcForLen(p.data.size()))
                               : emptyRaw ? QStringLiteral("输入 CAN ID 与可选 HEX 字节，预览实际长度与 DLC") : e);
    theme::setState(validation_, valid ? QStringLiteral("success") : emptyRaw ? QStringLiteral("muted") : QStringLiteral("error"));
    preview_->setText(valid ? (p.data.isEmpty() ? QStringLiteral("（0 字节）") : hexBytes(p.data))
                            : emptyRaw ? QStringLiteral("等待草稿") : QStringLiteral("不可发送"));
    add_->setEnabled(
        valid && (editingKey_ ? findJob(editingKey_) && !active(*findJob(editingKey_)) : jobs_.size() < 64));
    single_->setEnabled(valid && canTransmitChannel(c));
}
void TxPanel::refreshGate() {
    const bool enabled = gateEnabled();
    if (!enabled)
        cancelTimers();
    const bool physical = hub_->externalCanTxMode();
    const QString mode = hub_->replayMode() ? QStringLiteral("回放")
        : managedBinding_ && bindingChannel_.isEmpty() ? QStringLiteral("未绑定 CAN")
        : managedBinding_ && (!bindingOnline_ || bindingGeneration_ != hub_->externalCanGeneration() || !hub_->externalCanChannels().contains(bindingChannel_))
            ? QStringLiteral("%1 · 设备离线").arg(bindingChannel_)
        : physical ? QStringLiteral("ZLG 真实台架 · 单次")
        : hub_->externalCanActive() ? QStringLiteral("ZLG RX-only")
        : hub_->isMockRunning() && hub_->mockAllowed() ? QStringLiteral("模拟在线")
        : hub_->mockAllowed() ? QStringLiteral("模拟停止") : QStringLiteral("设备离线");
    single_->setText(physical || managedBinding_ ? QStringLiteral("真实单发…") : QStringLiteral("仿真单发…"));
    trigger_->setToolTip(
        physical || managedBinding_ ? QStringLiteral("可保存任务草稿；真实台架仅允许单次发送，周期和序列不运行。") : QString());
    gate_->setText(mode + QStringLiteral(" · ") +
                   (hub_->recording() ? QStringLiteral("录制中") : QStringLiteral("未录制")) +
                   QStringLiteral(" · ") +
                   (enabled ? QStringLiteral("TX 已授权") : QStringLiteral("TX 锁定")));
    gate_->setToolTip(gate_->text());
    theme::setState(gate_, enabled ? QStringLiteral("success") : QStringLiteral("warning"));
    arm_->setText(enabled                     ? QStringLiteral("撤销许可")
                  : managedBinding_ || hub_->externalCanActive() ? QStringLiteral("设备页授权")
                                              : QStringLiteral("授权仿真"));
    arm_->setProperty("txGlyph", enabled ? QStringLiteral("unlock") : QStringLiteral("lock"));
    arm_->setIcon(theme::icon(arm_->property("txGlyph").toString(), theme::Tone::OnDark));
    arm_->setProperty("txTone", int(theme::Tone::OnDark));
    arm_->setEnabled(!hub_->replayMode() && (managedBinding_ || hub_->externalCanActive() ? enabled : hub_->mockAllowed() && hub_->isMockRunning()));
    refreshPreview();
    refreshJobs();
}
void TxPanel::cancelTimers() {
    for (auto &j : jobs_) {
        if (active(j)) {
            if (j.timer) {
                j.timer->stop();
                j.timer->deleteLater();
                j.timer = nullptr;
            }
            hub_->cancelTxOwner(j.key);
            j.status = QStringLiteral("停止");
        }
    }
}
void TxPanel::stopAll() {
    cancelTimers();
    hub_->stopAllTx();
    refreshGate();
    notice_->setText(hub_->externalCanActive()
                         ? QStringLiteral("待发真实请求已取消，应用发送许可已撤销；已交付请求不可撤回")
                         : managedBinding_ ? QStringLiteral("待发任务已停止，发送许可已撤销")
                                           : QStringLiteral("所有模拟任务已停止，发送许可已撤销"));
}
void TxPanel::clearWorkspaceDrafts() {
    // A nested confirmation must not approve a draft that was removed while
    // its dialog was open. Never reuse previous owner keys.
    ++bindingRevision_;
    stopAll();
    jobs_.clear();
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
    refreshGate();
    notice_->setText(QStringLiteral("已清空发送控件草稿并撤销许可；工程 DBC 映射保留。"));
}
TxPanel::Job *TxPanel::findJob(quint64 key) {
    for (auto &j : jobs_)
        if (j.key == key)
            return &j;
    return nullptr;
}
void TxPanel::clearEditing() {
    editingKey_ = 0;
    name_->clear();
    add_->setText(QStringLiteral("保存到任务表"));
    cancelEdit_->hide();
    refreshPreview();
}
void TxPanel::editJob(quint64 key) {
    auto *j = findJob(key);
    if (!j || active(*j) || !draftChannelAllowed(j->channel))
        return;
    editingKey_ = key;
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
        QString error;
        if (msg && msg->sendable && db.decode(*msg, j->packet.data, &values, &error)) {
            int idx = -1;
            for (int i = 0; i < db.messages().size(); ++i)
                if (&db.messages().at(i) == msg) {
                    idx = i;
                    break;
                }
            if (idx >= 0) {
                mode_->setCurrentIndex(0);
                message_->setCurrentIndex(idx);
                for (auto it = values.cbegin(); it != values.cend(); ++it) {
                    QWidget *field = signalEditors_.value(it.key(), nullptr);
                    if (auto *line = qobject_cast<QLineEdit *>(field))
                        line->setText(QString::number(it.value(), 'g', 15));
                    else if (auto *box = qobject_cast<QComboBox *>(field)) {
                        for (int k = 0; k < box->count(); ++k) {
                            if (std::abs(box->itemData(k).toDouble() - it.value()) < 1e-8) {
                                box->setCurrentIndex(k);
                                break;
                            }
                        }
                    }
                }
                CanPacket check;
                QString c, n, e;
                decoded = readDraft(check, c, n, e) && check.data == j->packet.data;
                if (!decoded) {
                    mode_->setCurrentIndex(1);
                    id_->setText(formatId(j->packet.id));
                }
            }
        }
    }
    notice_->setText(decoded
                         ? QStringLiteral("编辑原 DBC 物理值；已重新校验完整字节。未发送。")
                         : QStringLiteral("编辑已保存的 HEX 快照；映射可用时切换 DBC 重新编码。未发送。"));
    refreshPreview();
}
void TxPanel::copyJob(quint64 key) {
    auto *found = findJob(key);
    if (!found || jobs_.size() >= 64 || !draftChannelAllowed(found->channel))
        return;
    Job j = *found;
    j.key = nextKey_++;
    j.name += QStringLiteral(" 副本");
    j.timer = nullptr;
    j.queued = 0;
    j.published = 0;
    j.status = QStringLiteral("待命");
    jobs_.append(j);
    refreshJobs();
    refreshPreview();
    notice_->setText(QStringLiteral("已复制草稿，未发送"));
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
        hub_->cancelTxOwner(existing->key);
        *existing = j;
    } else
        jobs_.append(j);
    clearEditing();
    refreshJobs();
    refreshPreview();
    notice_->setText(QStringLiteral("任务草稿已保存，未发送"));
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
    if (!mockSequenceAllowed())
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
    auto *j = findJob(key);
    const bool physical = hub_->externalCanTxMode();
    if (!j || active(*j) || j->sequence || !dbcReady(*j) || !canTransmitChannel(j->channel) ||
        ((physical || managedBinding_) && j->periodic))
        return;
    if (conflicts(j->channel, j->packet, key)) {
        notice_->setText(QStringLiteral("此通道/ID 有活动任务，请先停止"));
        return;
    }
    const QString detail = QStringLiteral("%1 / %2  %3\n%4\n确认仅模拟启动？")
                               .arg(j->channel, formatId(j->packet.id),
                                    durationText(j->periodic, j->interval), hexBytes(j->packet.data));
    const auto originalPacket = j->packet;
    const auto originalChannel = j->channel;
    const auto revision = bindingRevision_;
    if (physical ? !confirmPhysical(this, hub_, originalChannel, originalPacket)
                 : QMessageBox::question(this, QStringLiteral("启动任务"), detail) != QMessageBox::Yes)
        return;
    if (revision != bindingRevision_ || !canTransmitChannel(originalChannel) || physical != hub_->externalCanTxMode())
        return;
    j = findJob(key);
    if (!j || active(*j) || !dbcReady(*j) || j->sequence || j->channel != originalChannel ||
        j->packet.id != originalPacket.id || j->packet.fd != originalPacket.fd ||
        j->packet.extended != originalPacket.extended || j->packet.brs != originalPacket.brs ||
        j->packet.esi != originalPacket.esi || j->packet.data != originalPacket.data ||
        ((physical || managedBinding_) && j->periodic))
        return;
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
    if (hub_->enqueueCanOwned(channel, packet, key, &e)) {
        j = findJob(key);
        if (j) {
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
    hub_->cancelTxOwner(key);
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
            hub_->cancelTxOwner(key);
            jobs_.removeAt(i);
            if (editingKey_ == key)
                clearEditing();
            break;
        }
    }
    refreshJobs();
    refreshPreview();
}
void TxPanel::refreshJobs() {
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
            dbcReady(j) ? j.status : QStringLiteral("DBC 待复核")};
        for (int c = 0; c < cells.size(); ++c) {
            if (!jobsTable_->item(i, c))
                jobsTable_->setItem(i, c, new QTableWidgetItem);
            jobsTable_->item(i, c)->setText(cells[c]);
            if (c == 5)
                jobsTable_->item(i, c)->setToolTip(
                    QStringLiteral("中央队列接受数 / UI 已观测结果数；真实台架结果仅表示 SDK 接受，不是 CAN "
                                   "ACK；显示丢失时可能小于接受数"));
            if (c == 6) {
                jobsTable_->item(i, c)->setForeground(QBrush(
                    theme::color(!dbcReady(j) || j.status == QStringLiteral("失败") ? theme::Tone::Danger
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
            auto *go = button(QStringLiteral("启动"), QStringLiteral("txStartJob"), w);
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
            annotate(go, QStringLiteral("play"), theme::Tone::Success, true);
            annotate(halt, QStringLiteral("stop"), theme::Tone::Danger, true);
            annotate(edit, QStringLiteral("edit"), theme::Tone::Neutral, true);
            annotate(copy, QStringLiteral("copy"), theme::Tone::Neutral, true);
            annotate(del, QStringLiteral("trash"), theme::Tone::Danger, true);
            for (auto *b : {go, halt, edit, copy, del})
                l->addWidget(b);
            jobsTable_->setCellWidget(i, 7, w);
        }
        w->findChild<QPushButton *>(QStringLiteral("txStartJob"))
            ->setEnabled(enabled && canTransmitChannel(j.channel) && !active(j) && !j.sequence && dbcReady(j) &&
                         (!physical || !j.periodic) && !conflicts(j.channel, j.packet, j.key));
        w->findChild<QPushButton *>(QStringLiteral("txStartJob"))
            ->setToolTip(!draftChannelAllowed(j.channel) ? QStringLiteral("任务通道未绑定")
                         : physical && (j.periodic || j.sequence) ? QStringLiteral("真实台架仅允许单次发送")
                         : j.sequence                           ? QStringLiteral("序列任务从全局序列控制启动")
                         : !dbcReady(j)                         ? QStringLiteral("DBC 草稿待复核")
                         : conflicts(j.channel, j.packet, j.key) ? QStringLiteral("相同通道/ID 有活动任务")
                         : physical                              ? QStringLiteral("确认真实单次发送")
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
    summary_->setText(QStringLiteral("%1 条 · 运行 %2 · 序列 %3 · 待复核 %4  |  累计接受 %5 / 发布 %6")
                          .arg(jobs_.size())
                          .arg(activeCount)
                          .arg(sequenceCount)
                          .arg(invalid)
                          .arg(queued)
                          .arg(published));
    summary_->setToolTip(
        summary_->text() +
        QStringLiteral(
            "\n任务计数为中央队列接受及 UI 观测结果；真实台架仅表示 SDK 接受，不表示实际 CAN ACK。"));
}
void TxPanel::refreshSelection() {
    auto *j = findJob(selectedKey());
    const bool enabled = gateEnabled();
    selection_->setText(j ? QStringLiteral("%1 · %2/%3 · %4")
                                .arg(j->name, j->channel, formatId(j->packet.id),
                                     dbcReady(*j) ? j->status : QStringLiteral("DBC 待复核"))
                          : QStringLiteral("选择任务后操作"));
    selection_->setToolTip(
        j ? selection_->text() + QStringLiteral("\n") +
                durationText(j->periodic, j->interval, j->sequence, j->offset) +
                (j->sequence ? QStringLiteral("\n序列任务由全局序列命令统一调度。") : QString())
          : QString());

    selectedStart_->setEnabled(
        j && enabled && canTransmitChannel(j->channel) && !active(*j) && !j->sequence && dbcReady(*j) &&
        (!(hub_->externalCanActive() || managedBinding_) || !j->periodic) &&
        !conflicts(j->channel, j->packet, j->key));
    selectedStop_->setEnabled(j && active(*j));
    selectedEdit_->setEnabled(j && !active(*j) && draftChannelAllowed(j->channel));
    selectedCopy_->setEnabled(j && jobs_.size() < 64 && draftChannelAllowed(j->channel));
    selectedDelete_->setEnabled(j && !active(*j));
}
} // namespace rd
