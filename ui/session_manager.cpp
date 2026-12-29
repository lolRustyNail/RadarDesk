// SPDX-License-Identifier: MIT
#include "session_manager.h"
#include "ui/theme.h"
#include <QAbstractTableModel>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QVBoxLayout>
#include <QTimer>
#include <QRegularExpression>
#include <tuple>

namespace rd {
namespace {
enum Col { Name, Status, Date, Count, Loss, Size, Format, Project, SliceWriter, Columns };
QString countText(const std::optional<quint64> &n) {
    return n ? QString::number(*n) : QStringLiteral("—");
}
FaultWindowLoss summaryLoss(const SessionInfo &s) {
    return s.faultWindow ? s.faultSourceLoss
                         : FaultWindowLoss{s.ingressDropped, s.displayDropped, s.recordDropped, s.externalCanDropped};
}
std::optional<quint64> sliceWriterLoss(const SessionInfo &s) {
    return s.faultWindow && s.status == SessionStatus::FooterPresent ? s.recordDropped : std::nullopt;
}
QString specified(const std::optional<quint64> &n) {
    return n ? QString::number(*n) : QStringLiteral("未知");
}
QString sliceLossDetail(const SessionInfo &s) {
    const auto &v = s.faultSourceLoss;
    QString result = QStringLiteral("来源会话声明：入口 %1 · 显示 %2 · 记录 %3")
                         .arg(specified(v.ingress), specified(v.display), specified(v.record));
    if (s.canMode == "physical-rx" || s.canMode == "physical-active")
        result += QStringLiteral(" · ZLG 软件丢弃 %1").arg(specified(v.externalCan));
    return result + QStringLiteral("\n片段写入丢弃：%1。仅快速读取声明，未核验全部事件；未知不是零。")
                        .arg(specified(sliceWriterLoss(s)));
}
QString label(const QString &text) {
    return text.isEmpty() ? QStringLiteral("—") : text;
}
QString dateText(const SessionInfo &row) {
    if (row.createdUtc.isValid())
        return row.createdUtc.toLocalTime().toString("yyyy-MM-dd HH:mm:ss");
    if (row.modifiedUtc.isValid())
        return row.modifiedUtc.toLocalTime().toString("yyyy-MM-dd HH:mm:ss") + QStringLiteral(" (修改)");
    return QStringLiteral("—");
}
} // namespace
class SessionTableModel : public QAbstractTableModel {
  public:
    explicit SessionTableModel(QObject *p = nullptr) : QAbstractTableModel(p) {}
    QVector<SessionInfo> rows;
    void setRows(QVector<SessionInfo> value) {
        beginResetModel();
        rows = std::move(value);
        endResetModel();
    }
    int rowCount(const QModelIndex &p = {}) const override {
        return p.isValid() ? 0 : int(rows.size());
    }
    int columnCount(const QModelIndex &p = {}) const override {
        return p.isValid() ? 0 : Columns;
    }
    QVariant headerData(int section, Qt::Orientation o, int role) const override {
        if (o != Qt::Horizontal || section < 0 || section >= Columns)
            return {};
        if (role == Qt::ToolTipRole && section == Loss)
            return QStringLiteral("普通记录显示文件尾部声明；故障片段显示来源会话声明。顺序：入口 / 显示 / 记录。— 表示未知。");
        if (role == Qt::ToolTipRole && section == SliceWriter)
            return QStringLiteral("片段文件自身的写入丢弃声明，不代表来源会话没有丢失。");
        if (role != Qt::DisplayRole)
            return {};
        static const QStringList titles{QStringLiteral("会话文件"),
                                        QStringLiteral("状态"),
                                        QStringLiteral("创建时间 / 修改时间"),
                                        QStringLiteral("事件数*"),
                                        QStringLiteral("损失* 入/显/录"),
                                        QStringLiteral("文件大小"),
                                        QStringLiteral("格式"),
                                        QStringLiteral("工程 / 工作区"),
                                        QStringLiteral("片段写入*")};
        return titles[section];
    }
    QVariant data(const QModelIndex &i, int role) const override {
        if (!i.isValid() || i.row() < 0 || i.row() >= rows.size())
            return {};
        const auto &s = rows[i.row()];
        if (role == Qt::ToolTipRole && s.faultWindow && (i.column() == Loss || i.column() == SliceWriter))
            return sliceLossDetail(s);
        if (role == Qt::ToolTipRole)
            return s.path + QStringLiteral("\n") + sessionStatusText(s) + QStringLiteral("\n") + s.reason +
                   (s.replayFailure.isEmpty() ? QString() : QStringLiteral("\n上次打开失败：") + s.replayFailure);
        if (role == Qt::TextAlignmentRole && (i.column() == Count || i.column() == Size))
            return int(Qt::AlignRight | Qt::AlignVCenter);
        if (role == Qt::ForegroundRole && i.column() == Status) {
            // A footer is evidence to inspect, not a verified success.
            if (!s.replayFailure.isEmpty() || s.recoveredPrefix || s.status == SessionStatus::Incomplete)
                return theme::color(theme::Tone::Warning);
            if (s.status == SessionStatus::Invalid || s.status == SessionStatus::Unavailable ||
                s.status == SessionStatus::LimitExceeded)
                return theme::color(theme::Tone::Danger);
            if (s.replayOpened && s.status == SessionStatus::FooterPresent)
                return theme::color(theme::Tone::Success);
            return theme::color(theme::Tone::Muted);
        }
        if (role != Qt::DisplayRole)
            return {};
        switch (i.column()) {
        case Name:
            return QFileInfo(s.path).fileName();
        case Status:
            return sessionStatusText(s);
        case Date:
            return dateText(s);
        case Count:
            return countText(s.eventCount);
        case Loss: {
            const auto v = summaryLoss(s);
            return (s.faultWindow ? QStringLiteral("来源 ") : QString()) + countText(v.ingress) + "/" +
                   countText(v.display) + "/" + countText(v.record);
        }
        case SliceWriter:
            return s.faultWindow ? countText(sliceWriterLoss(s)) : QString();
        case Size:
            return sessionBytesText(s.bytes);
        case Format:
            return s.metadataKind == "ASC" ? QStringLiteral("ASC（只读）")
                   : s.schema > 0          ? QStringLiteral("JSONL v%1").arg(s.schema)
                                           : QStringLiteral("—");
        case Project:
            return label(QStringList{s.project, s.workspace}.filter(QRegularExpression(".+")).join(" / "));
        default:
            return {};
        }
    }
};
class SessionProxy : public QSortFilterProxyModel {
  public:
    explicit SessionProxy(QObject *p = nullptr) : QSortFilterProxyModel(p) {}
    QString text;
    int status = -1;
    void setQuery(const QString &s) {
        text = s;
        invalidateFilter();
    }
    void setStatus(int s) {
        status = s;
        invalidateFilter();
    }

  protected:
    bool filterAcceptsRow(int row, const QModelIndex &) const override {
        const auto &s = static_cast<SessionTableModel *>(sourceModel())->rows[row];
        if (status == 100 && !s.replayOpened)
            return false;
        if (status == 101 && !s.recoveredPrefix)
            return false;
        if (status == 102 && s.replayFailure.isEmpty())
            return false;
        if (status >= 0 && status != 100 && status != 101 && status != 102 && status != int(s.status))
            return false;
        return sessionMatches(s, text);
    }
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override {
        const auto *m = static_cast<SessionTableModel *>(sourceModel());
        const auto &x = m->rows[a.row()];
        const auto &y = m->rows[b.row()];
        switch (a.column()) {
        case Count:
            if (x.eventCount != y.eventCount)
                return x.eventCount < y.eventCount;
            break;
        case Date: {
            const auto dx = x.createdUtc.isValid() ? x.createdUtc : x.modifiedUtc;
            const auto dy = y.createdUtc.isValid() ? y.createdUtc : y.modifiedUtc;
            if (dx != dy)
                return dx < dy;
            break;
        }
        case Size:
            if (x.bytes != y.bytes)
                return x.bytes < y.bytes;
            break;
        case Format:
            if (x.schema != y.schema)
                return x.schema < y.schema;
            break;
        case SliceWriter:
            if (sliceWriterLoss(x) != sliceWriterLoss(y)) return sliceWriterLoss(x) < sliceWriterLoss(y);
            break;
        case Loss: {
            const auto vx = summaryLoss(x), vy = summaryLoss(y);
            const auto lx = std::make_tuple(vx.ingress, vx.display, vx.record);
            const auto ly = std::make_tuple(vy.ingress, vy.display, vy.record);
            if (lx != ly)
                return lx < ly;
            break;
        }
        default: {
            const auto dx = m->data(a, Qt::DisplayRole).toString();
            const auto dy = m->data(b, Qt::DisplayRole).toString();
            const int cmp = QString::compare(dx, dy, Qt::CaseInsensitive);
            if (cmp != 0)
                return cmp < 0;
            break;
        }
        }
        return x.path < y.path;
    }
};
SessionManager::SessionManager(QWidget *parent) : QWidget(parent) {
    setObjectName("sessionManager");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(9, 7, 9, 7);
    layout->setSpacing(6);
    auto *heading = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("会话中心"), this);
    theme::setRole(title, "title");
    heading->addWidget(title);
    auto *hint = new QLabel(QStringLiteral("本地记录 · 只读回放"), this);
    theme::setRole(hint, "muted");
    heading->addStretch();
    heading->addWidget(hint);
    layout->addLayout(heading);
    auto *bar = new QHBoxLayout;
    auto *dir = new QPushButton(QStringLiteral("选择目录…"), this);
    auto *add = new QPushButton(QStringLiteral("添加文件…"), this);
    auto *refreshButton = new QPushButton(QStringLiteral("刷新"), this);
    m_create = new QPushButton(QStringLiteral("新录制…"), this);
    m_open = new QPushButton(QStringLiteral("打开只读回放"), this);
    dir->setObjectName("sessionChooseFolder");
    add->setObjectName("sessionAddFile");
    refreshButton->setObjectName("sessionRefresh");
    m_create->setObjectName("sessionCreate");
    m_open->setObjectName("sessionOpen");
    theme::setRole(m_open, "primary");
    bar->addWidget(dir);
    bar->addWidget(add);
    bar->addWidget(refreshButton);
    bar->addStretch(1);
    bar->addWidget(m_create);
    bar->addWidget(m_open);
    layout->addLayout(bar);
    m_folderLabel = new QLabel(this);
    m_folderLabel->setTextFormat(Qt::PlainText);
    m_folderLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_folderLabel->setWordWrap(true);
    theme::setRole(m_folderLabel, "muted");
    m_activeLabel = new QLabel(this);
    m_activeLabel->setTextFormat(Qt::PlainText);
    m_activeLabel->setWordWrap(true);
    theme::setRole(m_activeLabel, "section");
    layout->addWidget(m_folderLabel);
    layout->addWidget(m_activeLabel);
    auto *filters = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setObjectName("sessionSearch");
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(QStringLiteral("搜索文件名、工程、工作区、来源或状态…"));
    filters->addWidget(m_search, 1);
    m_statusFilter = new QComboBox(this);
    m_statusFilter->setObjectName("sessionStatusFilter");
    m_statusFilter->addItem(QStringLiteral("全部状态"), -1);
    m_statusFilter->addItem(QStringLiteral("有完整尾部"), int(SessionStatus::FooterPresent));
    m_statusFilter->addItem(QStringLiteral("曾成功打开"), 100);
    m_statusFilter->addItem(QStringLiteral("上次回放失败"), 102);
    m_statusFilter->addItem(QStringLiteral("恢复前缀"), 101);
    m_statusFilter->addItem(QStringLiteral("旧格式"), int(SessionStatus::Legacy));
    m_statusFilter->addItem(QStringLiteral("未完成 / 缺尾"), int(SessionStatus::Incomplete));
    m_statusFilter->addItem(QStringLiteral("格式异常"), int(SessionStatus::Invalid));
    m_statusFilter->addItem(QStringLiteral("超出限制"), int(SessionStatus::LimitExceeded));
    m_statusFilter->addItem(QStringLiteral("不可访问"), int(SessionStatus::Unavailable));
    filters->addWidget(m_statusFilter);
    layout->addLayout(filters);
    m_model = new SessionTableModel(this);
    m_proxy = new SessionProxy(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setDynamicSortFilter(true);
    m_table = new QTableView(this);
    m_table->setObjectName("sessionTable");
    m_table->setModel(m_proxy);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setSortingEnabled(true);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(27);
    m_table->horizontalHeader()->setMinimumSectionSize(52);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->setColumnWidth(Name, 190);
    m_table->setColumnWidth(Status, 154);
    m_table->setColumnWidth(Date, 180);
    m_table->setColumnWidth(Count, 72);
    m_table->setColumnWidth(Loss, 110);
    m_table->setColumnWidth(SliceWriter, 96);
    m_table->horizontalHeader()->moveSection(m_table->horizontalHeader()->visualIndex(SliceWriter),
                                             m_table->horizontalHeader()->visualIndex(Loss) + 1);
    m_table->setColumnWidth(Size, 88);
    m_table->setColumnWidth(Format, 96);
    m_table->sortByColumn(Date, Qt::DescendingOrder);
    layout->addWidget(m_table, 1);
    m_summary = new QLabel(this);
    m_summary->setObjectName("sessionSummary");
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    theme::setRole(m_summary, "muted");
    layout->addWidget(m_summary);
    auto *detailTitle = new QLabel(QStringLiteral("选中会话详情"), this);
    theme::setRole(detailTitle, "section");
    layout->addWidget(detailTitle);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(116);
    scroll->setMaximumHeight(190);
    m_detail = new QLabel(scroll);
    m_detail->setObjectName("sessionDetail");
    m_detail->setTextFormat(Qt::PlainText);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_detail->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    scroll->setWidget(m_detail);
    layout->addWidget(scroll);
    connect(dir, &QPushButton::clicked, this, &SessionManager::chooseFolder);
    connect(add, &QPushButton::clicked, this, &SessionManager::chooseTrace);
    connect(refreshButton, &QPushButton::clicked, this, &SessionManager::refresh);
    connect(m_create, &QPushButton::clicked, this, &SessionManager::chooseNewTrace);
    connect(m_open, &QPushButton::clicked, this, &SessionManager::openSelected);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &s) {
        m_proxy->setQuery(s);
        updateLossColumns();
        updateSelection();
    });
    connect(m_statusFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        m_proxy->setStatus(m_statusFilter->currentData().toInt());
        updateLossColumns();
        updateSelection();
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { updateSelection(); });
    // Opening playback is a deliberately labelled explicit button, not a selection side effect.
    updateRows();
}
QString SessionManager::directory() const {
    return m_catalog.directory();
}
bool SessionManager::setDirectory(const QString &path) {
    QString error;
    if (!m_catalog.setDirectory(path, &error)) {
        feedback(error);
        return false;
    }
    updateRows();
    return true;
}
bool SessionManager::addSessionPath(const QString &path) {
    QString error;
    if (!m_catalog.addSessionPath(path, &error)) {
        feedback(error);
        return false;
    }
    updateRows();
    return true;
}
void SessionManager::setActiveSession(const QString &path, bool recording) {
    m_activePath = path;
    m_recording = recording;
    // Successful registration already refreshes the catalog and its table.
    if (path.isEmpty() || !addSessionPath(path))
        refresh();
}
void SessionManager::setValidatedActiveSession(const QString &path, const SessionInfo &before) {
    m_activePath = path;
    m_recording = false;
    markValidated(path, &before);
}
void SessionManager::markValidated(const QString &path, const SessionInfo *before) {
    // Caller only invokes this after the real EventHub replay loader succeeded.
    const bool remembered = m_catalog.markValidated(path, before, SessionCatalog::Registration::IncludePath);
    updateRows();
    if (!remembered)
        feedback(QStringLiteral("会话摘要变化或未登记；本次成功打开不附到当前目录行。"));
}
void SessionManager::markReplayFailed(const QString &path, const QString &reason, const SessionInfo *before) {
    // An actual non-cancelled preparation/install failure supersedes earlier
    // success. A retry remains available; IO failure isn't proof of corruption.
    m_catalog.markReplayFailed(path, reason, before, SessionCatalog::Registration::IncludePath);
    updateRows();
}
void SessionManager::refresh() {
    m_catalog.refresh();
    updateRows();
}
const SessionInfo *SessionManager::selectedInfo() const {
    if (!m_table->selectionModel())
        return nullptr;
    const auto indexes = m_table->selectionModel()->selectedRows();
    if (indexes.isEmpty())
        return nullptr;
    const auto src = m_proxy->mapToSource(indexes.first());
    if (!src.isValid() || src.row() >= m_model->rows.size())
        return nullptr;
    return &m_model->rows[src.row()];
}
QString SessionManager::selectedPath() const {
    const auto *s = selectedInfo();
    return s ? s->path : QString();
}
void SessionManager::updateLossColumns() {
    bool anySlice = false;
    for (int row = 0; row < m_proxy->rowCount() && !anySlice; ++row) {
        const auto ix = m_proxy->mapToSource(m_proxy->index(row, 0));
        anySlice = ix.isValid() && m_model->rows.at(ix.row()).faultWindow;
    }
    m_table->setColumnHidden(SliceWriter, !anySlice);
}
void SessionManager::updateRows() {
    const QString selected = selectedPath();
    m_model->setRows(m_catalog.sessions());
    updateLossColumns();
    if (!selected.isEmpty()) {
        for (int i = 0; i < m_model->rows.size(); ++i)
            if (m_model->rows[i].path == selected) {
                const auto proxy = m_proxy->mapFromSource(m_model->index(i, 0));
                if (proxy.isValid())
                    m_table->selectRow(proxy.row());
                break;
            }
    }
    m_folderLabel->setText(
        m_catalog.directory().isEmpty()
            ? QStringLiteral("目录：未选择（仅显示本次显式登记会话）")
            : QStringLiteral("目录：%1 · 不递归扫描").arg(QDir::toNativeSeparators(m_catalog.directory())));
    theme::setState(m_activeLabel, m_recording ? "info" : "");
    m_activeLabel->setText(m_activePath.isEmpty() ? QStringLiteral("当前会话：无")
                                                  : QStringLiteral("当前会话：%1 · %2")
                                                        .arg(QFileInfo(m_activePath).fileName(),
                                                             m_recording ? QStringLiteral("正在录制")
                                                                         : QStringLiteral("已关联")));
    updateSelection();
}
void SessionManager::updateSelection() {
    const auto *s = selectedInfo();
    m_open->setEnabled(s && s->canAttemptReplay() && !m_recording);
    m_create->setEnabled(!m_recording);
    const QString note = m_catalog.scanNotice();
    const auto scope = m_table->isColumnHidden(SliceWriter)
        ? QStringLiteral("* 事件和损失为尾部声明值；须实际回放验证完整性。")
        : QStringLiteral("* 来源损失是来源会话声明，片段写入是本文件声明；须实际回放验证完整性。");
    m_summary->setText(QStringLiteral("显示 %1 / %2 项 · %3%4")
                           .arg(m_proxy->rowCount())
                           .arg(m_model->rowCount())
                           .arg(scope)
                           .arg(note.isEmpty() ? QString() : QStringLiteral("\n") + note));
    if (!s) {
        m_detail->setText(QStringLiteral("选择一条会话查看文件属性；不会自动打开或发送报文。"));
        return;
    }
    QString detail = QStringLiteral("%1\n%2 · %3 · %4")
        .arg(QDir::toNativeSeparators(s->path), sessionStatusText(*s), sessionBytesText(s->bytes), dateText(*s));
    const auto metadata = QStringLiteral("来源：%1 / CAN：%2   工程：%3   工作区：%4\n声明事件：%5")
        .arg(label(s->source), label(s->canMode), label(s->project), label(s->workspace), countText(s->eventCount));
    if (s->faultWindow) {
        detail += QStringLiteral("\n") + sliceLossDetail(*s) + QStringLiteral("\n") + metadata;
    } else {
        detail += QStringLiteral("\n") + metadata +
                  QStringLiteral("   采集丢失：%1   显示丢失：%2   录制丢失：%3")
                      .arg(countText(s->ingressDropped), countText(s->displayDropped), countText(s->recordDropped));
    }
    detail += QStringLiteral("\n") + s->reason;
    if (!s->replayFailure.isEmpty())
        detail += QStringLiteral("\n上次完整回放打开未成功：%1\n仍可显式重试；失败原因不一定是文件损坏。").arg(s->replayFailure);
    else if (s->replayOpened)
        detail += s->recoveredPrefix
                      ? QStringLiteral("\n此派生前缀曾成功通过实际回放解析；这不证明原始会话完整。")
                      : QStringLiteral("\n曾通过实际回放解析；当前仅快速摘要一致，不是全文重新校验。");
    if (s->replayOpened || !s->replayFailure.isEmpty())
        detail += QStringLiteral("\n大小、修改时间、格式或尾部声明 SHA-256 变化时清除记忆；每次打开仍严格校验原始流。");
    if (!s->checksum.isEmpty())
        detail += QStringLiteral("\n尾部 SHA-256 声明：") + s->checksum;
    m_detail->setText(detail);
}
void SessionManager::chooseFolder() {
    const auto p =
        QFileDialog::getExistingDirectory(this, QStringLiteral("选择本地会话目录"), m_catalog.directory(),
                                          QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (!p.isEmpty())
        setDirectory(p);
}
void SessionManager::chooseTrace() {
    const auto p = QFileDialog::getOpenFileName(
        this, QStringLiteral("添加本地会话文件"), m_catalog.directory(),
        QStringLiteral("可回放会话 (*.jsonl *.asc);;外部 ASC (*.asc);;RadarDesk 会话 (*.jsonl)"), nullptr,
        QFileDialog::DontResolveSymlinks);
    if (!p.isEmpty())
        addSessionPath(p);
}
void SessionManager::chooseNewTrace() {
    if (m_recording)
        return;
    const QString base =
        m_catalog.directory().isEmpty()
            ? QString()
            : QDir(m_catalog.directory())
                  .filePath(QStringLiteral("session-") +
                            QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss") + ".jsonl");
    auto p = QFileDialog::getSaveFileName(
        this, QStringLiteral("选择新录制文件（不能覆盖）"), base, QStringLiteral("RadarDesk 会话 (*.jsonl)"),
        nullptr, QFileDialog::DontConfirmOverwrite | QFileDialog::DontResolveSymlinks);
    if (p.isEmpty())
        return;
    if (QFileInfo(p).suffix().isEmpty())
        p += ".jsonl";
    QString normalized, error;
    if (!SessionCatalog::validateNewTracePath(p, &normalized, &error)) {
        feedback(error);
        return;
    }
    emit recordPathRequested(normalized); // MainWindow owns deliberate recorder start and NewOnly.
}
void SessionManager::openSelected() {
    if (m_recording) {
        feedback(QStringLiteral("请先停止录制，再打开回放。"));
        return;
    }
    const QString path = selectedPath();
    if (path.isEmpty())
        return;
    const auto current = SessionCatalog::inspect(path);
    if (!current.canAttemptReplay()) {
        feedback(QStringLiteral("当前文件无法回放：") + current.reason);
        refresh();
        return;
    }
    emit openRequested(current.path); // parent validates stream; no transport or TX here
}
void SessionManager::feedback(const QString &message) {
    m_summary->setText(message);
    emit notice(message);
}
} // namespace rd
