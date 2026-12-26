// SPDX-License-Identifier: MIT
#include "ui/demo_story_panel.h"
#include "ui/theme.h"
#include <QEvent>
#include <QCoreApplication>
#include <QShowEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QPainterPath>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QSizePolicy>
#include <QStyle>
#include <QStringList>
#include <QVBoxLayout>
#include <QVariant>
#include <cmath>

namespace rd {
namespace {
struct Definition {
    const char *key;
    const char *title;
    const char *hint;
    const char *button;
};
const Definition definitions[] = {
    {"uart", "01  UART 告警", "定位 WARN 的准确串口来源与原始事件。", "定位"},
    {"can0", "02  CAN0 附近帧", "仅按主机时刻比对；相近不代表因果。", "定位"},
    {"can1", "03  CAN1 同 ID", "同 ID 在另一通道仍是独立原始帧。", "定位"},
    {"log", "04  CAN Log", "检查 RX 0x100 独立只读分片和文本。", "打开"},
    {"console", "05  CAN Console", "检查 RX 0x580 分片；不发送指令。", "打开"},
    {"scope", "06  双路 Scope", "显示两路真实夹具样本及独立通道。", "查看"},
    {"dbc", "07  DBC 草稿", "CAN1 · 0x321 · 12 B / DLC 9，仅预览。", "查看"},
    {"bookmark", "08  书签 / 保存", "定位被选择的事件，保存本地验收产物。", "保存"},
    {"reopen", "09  重开 / 回放", "验证工作区及只读记录恢复，不恢复 TX 权限。", "重开"},
};
constexpr int EvidenceSteps = 9;
QString u(const char *s) {
    return QString::fromUtf8(s);
}
QString fileBasename(QString path) {
    // Both path separators, independent of the host platform. No stat/read.
    path.replace(QLatin1Char(92), QLatin1Char('/'));
    const auto name = path.section(QLatin1Char('/'), -1);
    QString out;
    for (const QChar c : name)
        out += c.category() == QChar::Other_Control ? QChar(' ') : c;
    out = out.trimmed();
    if (out.size() > 160)
        out = out.left(157) + QStringLiteral("…");
    return out;
}
QString boundedText(QString s, int limit = 700) {
    // Keep newlines for evidence; drop other embedded control characters.
    QString out;
    for (const auto c : s) {
        if (out.size() >= limit) {
            out += QStringLiteral("…");
            break;
        }
        if (c.category() == QChar::Other_Control && c != '\n' && c != '\t')
            out += ' ';
        else
            out += c;
    }
    return out.trimmed();
}
QString statusText(DemoGuideStatus status) {
    switch (status) {
    case DemoGuideStatus::Pending:
        return QStringLiteral("待验证");
    case DemoGuideStatus::Running:
        return QStringLiteral("查验中");
    case DemoGuideStatus::Pass:
        return QStringLiteral("通过");
    case DemoGuideStatus::Fail:
        return QStringLiteral("失败");
    }
    return QStringLiteral("待验证");
}
QString tone(DemoGuideStatus status) {
    switch (status) {
    case DemoGuideStatus::Pending:
        return QStringLiteral("pending");
    case DemoGuideStatus::Running:
        return QStringLiteral("running");
    case DemoGuideStatus::Pass:
        return QStringLiteral("pass");
    case DemoGuideStatus::Fail:
        return QStringLiteral("fail");
    }
    return QStringLiteral("pending");
}
void stateProperty(QWidget *w, const QString &value) {
    if (!w || w->property("storyState").toString() == value)
        return;
    w->setProperty("storyState", value);
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}
QLabel *plainLabel(const QString &text, QWidget *parent, bool wrap = true) {
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(wrap);
    label->setMinimumWidth(0);
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    policy.setHeightForWidth(wrap);
    label->setSizePolicy(policy);
    return label;
}
class StepMarker final : public QWidget {
  public:
    StepMarker(int number, bool first, bool last, QWidget *parent)
        : QWidget(parent), number_(number), first_(first), last_(last) {
        setFixedWidth(18);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        const auto &t = theme::tokens();
        const auto state = property("storyState").toString();
        const bool current = property("storyCurrent").toBool();
        const QPointF center(width() / 2.0, 13);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(t.line, 1));
        if (!first_)
            p.drawLine(QPointF(center.x(), 0), center);
        if (!last_)
            p.drawLine(center, QPointF(center.x(), height()));
        const QColor color = state == "pass"                   ? t.teal
                             : state == "fail"                 ? t.danger
                             : (state == "running" || current) ? t.accent
                                                               : t.muted;
        p.setPen(QPen(color, 1.3));
        p.setBrush(state == "pass" || state == "fail" ? color : t.surface);
        p.drawEllipse(center, 7, 7);
        if (state == "pass" || state == "fail") {
            const QColor on = t.foregroundOnAccent;
            p.setPen(QPen(on, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (state == "pass") {
                QPainterPath check;
                check.moveTo(center + QPointF(-3, 0));
                check.lineTo(center + QPointF(-1, 2.5));
                check.lineTo(center + QPointF(3.4, -2.8));
                p.drawPath(check);
            } else {
                p.drawLine(center + QPointF(-2.4, -2.4), center + QPointF(2.4, 2.4));
                p.drawLine(center + QPointF(-2.4, 2.4), center + QPointF(2.4, -2.4));
            }
        } else {
            if (current || state == "running") {
                p.setBrush(color);
                p.setPen(Qt::NoPen);
                p.drawEllipse(center, 3.3, 3.3);
            } else {
                QFont f = p.font();
                f.setPointSizeF(7.2);
                p.setFont(f);
                p.drawText(QRectF(center - QPointF(7, 7), QSizeF(14, 14)), Qt::AlignCenter,
                           QString::number(number_));
            }
        }
    }

  private:
    int number_;
    bool first_, last_;
};
void currentProperty(QWidget *w, bool current) {
    if (!w || w->property("storyCurrent").toBool() == current)
        return;
    w->setProperty("storyCurrent", current);
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}
QString deltaText(qint64 ns) {
    const double magnitude = std::abs(double(ns));
    const auto sign = ns < 0 ? QStringLiteral("−") : QStringLiteral("+");
    if (magnitude < 1000.0)
        return sign + QString::number(magnitude, 'f', 0) + QStringLiteral(" ns");
    return sign + QString::number(magnitude / 1e6, 'f', 3) + QStringLiteral(" ms");
}
} // namespace
DemoStoryPanel::DemoStoryPanel(QWidget *parent) : QWidget(parent) {
    setObjectName("demoStoryPanel");
    setMinimumWidth(250);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    refreshTheme();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(9, 8, 9, 8);
    root->setSpacing(5);
    auto *eyebrow = plainLabel(QStringLiteral("BENCH ACCEPTANCE  /  5 MIN"), this, false);
    eyebrow->setProperty("storyRole", "eyebrow");
    root->addWidget(eyebrow);
    auto *title = plainLabel(QStringLiteral("联合调试验收"), this);
    title->setProperty("storyRole", "heading");
    root->addWidget(title);
    auto *boundary = plainLabel(QStringLiteral("合成夹具 · 无真实发送\n时间邻近 ≠ 因果 / 设备同步"), this);
    boundary->setProperty("storyRole", "boundary");
    root->addWidget(boundary);
    m_summary = plainLabel(QStringLiteral("尚未开始。请选择输出目录，运行独立验收。"), this);
    m_summary->setObjectName("storySummary");
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(m_summary);
    // Start and stop remain visible at narrow or short desktop heights.
    auto *startRow = new QHBoxLayout;
    startRow->setSpacing(6);
    auto *start = new QPushButton(QStringLiteral("运行验收 / 选择目录"), this);
    start->setProperty("storyAction", "primary");
    start->setObjectName("storyAction_start");
    start->setAccessibleName(QStringLiteral("开始独立验收，选择输出目录"));
    start->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *startBadge = plainLabel(QStringLiteral("待验证"), this, false);
    startBadge->setProperty("storyRole", "badge");
    startBadge->setObjectName("storyBadge_start");
    startRow->addWidget(start, 1);
    startRow->addWidget(startBadge);
    root->addLayout(startRow);
    auto *startDetail = plainLabel({}, this);
    startDetail->setObjectName("storyDetail_start");
    startDetail->setProperty("storyRole", "note");
    root->addWidget(startDetail);
    auto *startProvenance = plainLabel({}, this);
    startProvenance->setObjectName("storyProvenance_start");
    startProvenance->setProperty("storyRole", "evidence");
    root->addWidget(startProvenance);
    StepControls startControl;
    startControl.state.key = QStringLiteral("start");
    startControl.state.enabled = true;
    startControl.badge = startBadge;
    startControl.detail = startDetail;
    startControl.provenance = startProvenance;
    startControl.action = start;
    m_steps.insert(startControl.state.key, startControl);
    connect(start, &QPushButton::clicked, this, [this] { request("start"); });
    m_progressText = plainLabel({}, this, true);
    m_progressText->setObjectName("storyProgressText");
    m_progressText->setProperty("storyRole", "title");
    m_progress = new QProgressBar(this);
    m_progress->setObjectName("storyProgress");
    m_progress->setRange(0, EvidenceSteps);
    m_progress->setTextVisible(false);
    root->addWidget(m_progressText);
    root->addWidget(m_progress);
    auto *scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->setObjectName("storyScroll");
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    // A deliberate scroll gesture takes precedence over a queued guide move.
    connect(scroll->verticalScrollBar(), &QScrollBar::sliderPressed, this, &DemoStoryPanel::cancelFollow);
    connect(scroll->verticalScrollBar(), &QScrollBar::actionTriggered, this, [this](int) { cancelFollow(); });
    auto *content = new QWidget(scroll);
    content->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Minimum);
    auto *list = new QVBoxLayout(content);
    list->setContentsMargins(0, 1, 1, 1);
    list->setSpacing(0);
    int index = 0;
    for (const auto &def : definitions) {
        if (index == 0 || index == 3 || index == 7) {
            auto *group = plainLabel(index == 0   ? QStringLiteral("定位证据")
                                     : index == 3 ? QStringLiteral("分析 / 校验")
                                                  : QStringLiteral("保存 / 回放"),
                                     content, false);
            group->setProperty("storyRole", "group");
            list->addWidget(group);
        }
        const QString key = u(def.key);
        auto *card = new QFrame(content);
        card->setProperty("storyRow", true);
        card->setObjectName("storyCard_" + key);
        auto *outer = new QHBoxLayout(card);
        outer->setContentsMargins(4, 0, 4, 0);
        outer->setSpacing(5);
        auto *marker = new StepMarker(index + 1, index == 0 || index == 3 || index == 7,
                                      index == 2 || index == 6 || index == 8, card);
        marker->setObjectName("storyMarker_" + key);
        outer->addWidget(marker);
        auto *row = new QVBoxLayout;
        row->setContentsMargins(0, 4, 0, 4);
        row->setSpacing(2);
        outer->addLayout(row, 1);
        auto *top = new QHBoxLayout;
        top->setSpacing(4);
        auto *stepTitle = plainLabel(u(def.title).mid(4), card);
        stepTitle->setProperty("storyRole", "title");
        auto *badge = plainLabel(QStringLiteral("待验证"), card, false);
        badge->setProperty("storyRole", "badge");
        badge->setObjectName("storyBadge_" + key);
        badge->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        auto *action = new QPushButton(u(def.button), card);
        action->setProperty("storyAction", "true");
        action->setObjectName("storyAction_" + key);
        action->setAccessibleName(u(def.title) + QStringLiteral("，") + u(def.button));
        action->setMinimumWidth(36);
        action->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        top->addWidget(stepTitle, 1);
        top->addWidget(badge);
        top->addWidget(action);
        auto *detail = plainLabel(u(def.hint), card);
        detail->setProperty("storyRole", "note");
        detail->setObjectName("storyDetail_" + key);
        detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *provenance = plainLabel({}, card);
        provenance->setProperty("storyRole", "evidence");
        provenance->setObjectName("storyProvenance_" + key);
        provenance->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row->addLayout(top);
        row->addWidget(detail);
        row->addWidget(provenance);
        list->addWidget(card);
        StepControls control;
        control.state.key = key;
        control.hint = u(def.hint);
        control.card = card;
        control.marker = marker;
        control.badge = badge;
        control.detail = detail;
        control.provenance = provenance;
        control.action = action;
        m_steps.insert(key, control);
        connect(action, &QPushButton::clicked, this, [this, key] { request(key); });
        ++index;
    }
    list->addStretch();
    scroll->setWidget(content);
    root->addWidget(scroll, 1);
    auto *artifact = new QFrame(this);
    artifact->setProperty("storyArtifact", true);
    auto *files = new QVBoxLayout(artifact);
    files->setContentsMargins(2, 6, 2, 2);
    files->setSpacing(2);
    auto *fileRow = new QHBoxLayout;
    fileRow->setSpacing(6);
    auto *fileTitle = plainLabel(QStringLiteral("本地产物"), artifact, false);
    fileTitle->setProperty("storyRole", "title");
    m_folder = new QPushButton(QStringLiteral("打开目录"), artifact);
    m_folder->setProperty("storyAction", "true");
    m_folder->setObjectName("storyAction_folder");
    fileRow->addWidget(fileTitle, 1);
    fileRow->addWidget(m_folder);
    files->addLayout(fileRow);
    m_recordFile = plainLabel(QStringLiteral("记录：—"), artifact);
    m_recordFile->setObjectName("storyRecordFile");
    m_recordFile->setProperty("storyRole", "note");
    m_workspaceFile = plainLabel(QStringLiteral("工作区：—"), artifact);
    m_workspaceFile->setObjectName("storyWorkspaceFile");
    m_workspaceFile->setProperty("storyRole", "note");
    m_recordFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_workspaceFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
    files->addWidget(m_recordFile);
    files->addWidget(m_workspaceFile);
    root->addWidget(artifact);
    connect(m_folder, &QPushButton::clicked, this, [this] {
        if (m_folder->isEnabled())
            emit actionRequested("folder");
    });
    auto *stopRow = new QHBoxLayout;
    stopRow->setSpacing(6);
    auto *stop = new QPushButton(QStringLiteral("锁定 / 停止验收"), this);
    stop->setProperty("storyAction", "danger");
    stop->setObjectName("storyAction_stop");
    stop->setAccessibleName(QStringLiteral("锁定并停止独立验收"));
    stop->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *stopBadge = plainLabel(QStringLiteral("待验证"), this, false);
    stopBadge->setProperty("storyRole", "badge");
    stopBadge->setObjectName("storyBadge_stop");
    stopRow->addWidget(stop, 1);
    stopRow->addWidget(stopBadge);
    root->addLayout(stopRow);
    auto *stopDetail = plainLabel({}, this);
    stopDetail->setObjectName("storyDetail_stop");
    stopDetail->setProperty("storyRole", "note");
    root->addWidget(stopDetail);
    auto *stopProvenance = plainLabel({}, this);
    stopProvenance->setObjectName("storyProvenance_stop");
    stopProvenance->setProperty("storyRole", "evidence");
    root->addWidget(stopProvenance);
    StepControls stopControl;
    stopControl.state.key = "stop";
    stopControl.badge = stopBadge;
    stopControl.detail = stopDetail;
    stopControl.provenance = stopProvenance;
    stopControl.action = stop;
    m_steps.insert("stop", stopControl);
    connect(stop, &QPushButton::clicked, this, [this] { request("stop"); });
    for (auto it = m_steps.begin(); it != m_steps.end(); ++it)
        render(it.value());
    setArtifacts({}, {}, false);
    updateProgress();
}
void DemoStoryPanel::refreshTheme() {
    if (m_refreshingTheme)
        return;
    m_refreshingTheme = true;
    const auto &t = theme::tokens();
    const QColor accentText = t.foregroundOnAccent;
    QString q = QStringLiteral(R"QSS(
QWidget#demoStoryPanel { background:@surface@; color:@text@; }
QFrame[storyRow="true"] { background:transparent; border:none; border-radius:5px; }
QFrame[storyRow="true"][storyCurrent="true"] { background:@accentWash@; }
QFrame[storyArtifact="true"] { background:transparent; border:none; border-top:1px solid @line@; }
QLabel[storyRole="eyebrow"] { color:@muted@; font-size:9pt; font-weight:600; background:transparent; }
QLabel[storyRole="heading"] { color:@text@; font-size:15pt; font-weight:700; background:transparent; }
QLabel[storyRole="title"] { color:@text@; font-weight:600; background:transparent; }
QLabel[storyRole="group"] { color:@muted@; font-size:9pt; font-weight:600; padding:7px 4px 3px; background:transparent; }
QLabel[storyRole="note"] { color:@secondary@; font-size:9pt; background:transparent; }
QLabel[storyRole="evidence"] { color:@accent@; font-size:9pt; font-weight:600; background:transparent; }
QLabel[storyRole="badge"] { color:@muted@; border:none; padding:1px 1px; font-size:9pt; background:transparent; }
QLabel[storyRole="badge"][storyState="running"] { color:@accent@; font-weight:600; }
QLabel[storyRole="badge"][storyState="pass"] { color:@teal@; font-weight:600; }
QLabel[storyRole="badge"][storyState="fail"] { color:@danger@; font-weight:600; }
QLabel[storyRole="boundary"] { color:@warning@; border:none; border-left:2px solid @warning@; padding:1px 0 1px 6px; font-size:9pt; background:transparent; }
QPushButton[storyAction="true"] { padding:3px 4px; border:1px solid transparent; border-radius:4px; background:transparent; color:@accent@; }
QPushButton[storyAction="true"]:hover { background:@accentWash@; border-color:@line@; }
QPushButton[storyAction="true"]:disabled { background:transparent; border-color:transparent; color:@disabledText@; }
QPushButton[storyAction="true"]:focus { border-color:@focus@; }
QPushButton[storyAction="primary"] { background:@accent@; color:@accentText@; border:1px solid @accent@; border-radius:5px; padding:6px 5px; font-weight:600; }
QPushButton[storyAction="primary"]:hover { border-color:@focus@; }
QPushButton[storyAction="primary"]:disabled { background:@surfaceAlt@; color:@disabledText@; border-color:@line@; }
QPushButton[storyAction="danger"] { color:@danger@; background:transparent; border:1px solid @line@; border-radius:5px; padding:5px 5px; font-weight:600; }
QPushButton[storyAction="danger"]:hover { background:@chrome@; border-color:@danger@; }
QPushButton[storyAction="danger"]:disabled { background:@surfaceAlt@; color:@disabledText@; border-color:@line@; }
QProgressBar#storyProgress { min-height:4px; max-height:4px; border:0; border-radius:2px; background:@line@; }
QProgressBar#storyProgress::chunk { border-radius:2px; background:@teal@; }
QScrollArea#storyScroll { border:none; background:transparent; }
)QSS");
    const QPair<QString, QColor> substitutions[] = {
        {"@surface@", t.surface},     {"@chrome@", t.chrome},         {"@text@", t.text},
        {"@secondary@", t.secondary}, {"@muted@", t.muted},           {"@line@", t.line},
        {"@accent@", t.accent},       {"@accentWash@", t.accentWash}, {"@accentText@", accentText},
        {"@teal@", t.teal},           {"@warning@", t.warning},       {"@danger@", t.danger},
        {"@focus@", t.focus},         {"@surfaceAlt@", t.surfaceAlt}, {"@disabledText@", t.disabledText}};
    for (const auto &pair : substitutions)
        q.replace(pair.first, pair.second.name());
    setStyleSheet(q);
    for (auto it = m_steps.begin(); it != m_steps.end(); ++it)
        if (it->marker)
            it->marker->update();
    m_refreshingTheme = false;
}
void DemoStoryPanel::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange)
        refreshTheme();
}
void DemoStoryPanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    queueFollow();
}
void DemoStoryPanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    queueFollow();
}
void DemoStoryPanel::render(StepControls &c) {
    const auto &state = c.state;
    c.badge->setText(statusText(state.status));
    stateProperty(c.badge, tone(state.status));
    stateProperty(c.card, tone(state.status));
    stateProperty(c.marker, tone(state.status));
    const auto fullDetail = boundedText(state.detail);
    const auto detail = c.card ? fullDetail : boundedText(state.detail, 160);
    const QString text = detail.isEmpty() ? c.hint : detail;
    c.detail->setText(text);
    c.detail->setToolTip(fullDetail);
    c.detail->setVisible(!text.isEmpty() && (!c.card || !detail.isEmpty() || state.key == m_nextActionKey));
    QStringList fields;
    if (state.seq)
        fields << QStringLiteral("事件 #%1").arg(state.seq);
    if (state.hostDeltaNs)
        fields << QStringLiteral("PC Δ %1（非因果）").arg(deltaText(*state.hostDeltaNs));
    const auto provenance = fields.join(QStringLiteral(" · "));
    c.provenance->setText(provenance);
    c.provenance->setVisible(!provenance.isEmpty());
    c.provenance->setToolTip(state.hostDeltaNs
                                 ? QStringLiteral("有符号主机到达时间差：%1 ns；不证明因果或设备时钟同步。")
                                       .arg(*state.hostDeltaNs)
                                 : QString());
    c.action->setEnabled(state.enabled && state.status != DemoGuideStatus::Running);
    c.action->setAccessibleDescription(statusText(state.status) + QStringLiteral("。") + text);
    c.action->setToolTip(text);
}
void DemoStoryPanel::request(const QString &key) {
    auto it = m_steps.find(key);
    if (it == m_steps.end() || !it->action->isEnabled())
        return;
    // Debounce repeated UI clicks; the parent decides the next state and whether
    // navigation can be repeated. Never mark a pending/running/pass result here.
    it->action->setEnabled(false);
    emit actionRequested(key);
}
void DemoStoryPanel::applySnapshot(const DemoGuideSnapshot &snapshot) {
    for (auto it = m_steps.begin(); it != m_steps.end(); ++it) {
        DemoGuideStep empty;
        empty.key = it.key();
        it->state = empty;
    }
    for (const auto &step : snapshot.steps) {
        auto it = m_steps.find(step.key);
        if (it != m_steps.end())
            it->state = step;
    }
    for (auto it = m_steps.begin(); it != m_steps.end(); ++it)
        render(it.value());
    setSummary(snapshot.summary);
    setArtifacts(snapshot.recordFile, snapshot.workspaceFile, snapshot.folderEnabled);
    updateProgress();
    guideNextAction();
}
void DemoStoryPanel::setStepState(const DemoGuideStep &step) {
    auto it = m_steps.find(step.key);
    if (it == m_steps.end())
        return;
    it->state = step;
    render(it.value());
    updateProgress();
    guideNextAction();
}
void DemoStoryPanel::setSummary(const QString &summary) {
    const auto text = boundedText(summary, 160);
    m_summary->setToolTip(boundedText(summary));
    m_summary->setText(text.isEmpty() ? QStringLiteral("等待验收状态。") : text);
}
void DemoStoryPanel::setArtifacts(const QString &recordFile, const QString &workspaceFile,
                                  bool folderEnabled) {
    const auto record = fileBasename(recordFile), workspace = fileBasename(workspaceFile);
    m_recordFile->setText(QStringLiteral("记录：") + (record.isEmpty() ? QStringLiteral("—") : record));
    m_workspaceFile->setText(QStringLiteral("工作区：") +
                             (workspace.isEmpty() ? QStringLiteral("—") : workspace));
    m_folder->setEnabled(folderEnabled);
    m_folder->setVisible(folderEnabled);
}
void DemoStoryPanel::guideNextAction() {
    QString next;
    for (const auto &def : definitions) {
        const auto it = m_steps.constFind(u(def.key));
        if (it != m_steps.cend() && it->state.enabled &&
            (it->state.status == DemoGuideStatus::Pending || it->state.status == DemoGuideStatus::Fail)) {
            next = it.key();
            break;
        }
    }
    if (next == m_nextActionKey)
        return;
    const QString previous = m_nextActionKey;
    ++m_followGeneration;
    m_pendingFollowKey.clear();
    m_nextActionKey = next;
    for (const auto &k : {previous, next})
        if (!k.isEmpty()) {
            auto it = m_steps.find(k);
            if (it != m_steps.end()) {
                currentProperty(it->card, k == next);
                currentProperty(it->marker, k == next);
                render(it.value());
            }
        }
    if (next.isEmpty()) {
        const auto start = m_steps.constFind("start");
        if (start != m_steps.cend() && start->state.enabled &&
            start->state.status == DemoGuideStatus::Pending)
            m_scroll->verticalScrollBar()->setValue(0);
        return;
    }
    // Follow only a newly available action; render() may have changed card,
    // footer, and summary heights. Qt versions differ in when scroll-area
    // layout requests are delivered, so measure after the layout settles.
    m_pendingFollowKey = next;
    queueFollow();
}
void DemoStoryPanel::cancelFollow() {
    if (m_pendingFollowKey.isEmpty())
        return;
    m_pendingFollowKey.clear();
    ++m_followGeneration;
}
void DemoStoryPanel::queueFollow() {
    if (m_pendingFollowKey.isEmpty() || m_followQueued || !m_scroll || !isVisible())
        return;
    m_followQueued = true;
    const quint64 generation = m_followGeneration;
    QTimer::singleShot(0, this, [this, generation] {
        if (generation != m_followGeneration || m_pendingFollowKey.isEmpty()) {
            m_followQueued = false;
            queueFollow();
            return;
        }
        // Settle root and scroll-content geometry before the next event turn.
        // Sending only the content's pending layout event avoids unrelated
        // application callbacks and lets QScrollArea recalculate its range.
        if (layout())
            layout()->activate();
        if (auto *content = m_scroll->widget()) {
            if (content->layout())
                content->layout()->activate();
            content->updateGeometry();
            QCoreApplication::sendPostedEvents(content, QEvent::LayoutRequest);
        }
        QTimer::singleShot(0, this, [this, generation] { finishFollow(generation); });
    });
}
void DemoStoryPanel::finishFollow(quint64 generation) {
    m_followQueued = false;
    if (generation != m_followGeneration) {
        queueFollow();
        return;
    }
    if (m_pendingFollowKey.isEmpty() || !m_scroll || !isVisible())
        return;
    auto *viewport = m_scroll->viewport();
    if (!viewport || viewport->height() <= 0)
        return; // show/resize will retry a still-pending transition
    const auto it = m_steps.constFind(m_pendingFollowKey);
    if (it == m_steps.cend() || !it->card || m_nextActionKey != m_pendingFollowKey) {
        m_pendingFollowKey.clear();
        return;
    }
    auto *bar = m_scroll->verticalScrollBar();
    QWidget *target = it->card;
    // A long evidence card may be taller than the viewport. In that case the
    // actionable button is the meaningful visibility target, not its full text.
    if (target->height() > viewport->height() && it->action)
        target = it->action;
    const int top = target->mapTo(viewport, QPoint(0, 0)).y();
    const int bottom = top + target->height();
    const int height = viewport->height();
    m_pendingFollowKey.clear(); // one transition, one decision (including no-op)
    if (top >= 0 && bottom <= height)
        return; // already visible: keep manual position and avoid cosmetic jumps
    const int margin = qMin(5, qMax(0, (height - target->height()) / 2));
    int delta = 0;
    if (top < 0 || target->height() > height)
        delta = top - margin;
    else if (bottom > height)
        delta = bottom - height + margin;
    bar->setValue(qBound(bar->minimum(), bar->value() + delta, bar->maximum()));
}

void DemoStoryPanel::updateProgress() {
    int passed = 0, failed = 0, running = 0;
    for (const auto &def : definitions) {
        const auto it = m_steps.constFind(u(def.key));
        if (it == m_steps.cend())
            continue;
        switch (it->state.status) {
        case DemoGuideStatus::Pass:
            ++passed;
            break;
        case DemoGuideStatus::Fail:
            ++failed;
            break;
        case DemoGuideStatus::Running:
            ++running;
            break;
        default:
            break;
        }
    }
    m_progress->setValue(passed);
    const auto stop = m_steps.constFind("stop");
    const bool locked = stop != m_steps.cend() && stop->state.status == DemoGuideStatus::Pass;
    QString text = QStringLiteral("证据 %1 / %2 通过").arg(passed).arg(EvidenceSteps);
    if (failed)
        text += QStringLiteral(" · %1 失败").arg(failed);
    if (running)
        text += QStringLiteral(" · %1 查验中").arg(running);
    if (passed == EvidenceSteps && !locked)
        text += QStringLiteral(" · 待锁定");
    if (locked)
        text += QStringLiteral(" · 已确认锁定");
    m_progressText->setText(text);
    m_progress->setAccessibleName(text);
}
} // namespace rd
