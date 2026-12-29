// SPDX-License-Identifier: MIT
#include "ui/channel_stats.h"
#include "ui/replay_observation.h"
#include "ui/replay_health_labels.h"
#include "ui/theme.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <QSignalBlocker>
#include <QVariant>
#include <QFrame>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QApplication>
#include <QStyle>
#include <QSizePolicy>
#include <algorithm>
#include <limits>

namespace rd {
ChannelMeasure &ChannelMeasure::operator+=(const ChannelMeasure &b) {
    rx += b.rx;
    tx += b.tx;
    payload += b.payload;
    fd += b.fd;
    classic += b.classic;
    brs += b.brs;
    standard += b.standard;
    extended += b.extended;
    return *this;
}
void ChannelStatsModel::clear() {
    sources_.clear();
    sourceIndex_.clear();
    samples_.clear();
    firstObservedNs_ = latestNs_ = latestIgnoredNs_ = -1;
    sampleLostNs_ = -1;
    observedEvents_ = ignoredEvents_ = 0;
    lastSeenSeq_ = 0;
}
void ChannelStatsModel::ingest(const QVector<RawEvent> &events) {
    for (const auto &e : events) {
        if (e.monoNs < 0 || e.channel.isEmpty())
            continue;
        if (e.seq && e.seq <= lastSeenSeq_)
            continue;
        if (e.seq)
            lastSeenSeq_ = e.seq;
        ++observedEvents_;
        firstObservedNs_ = firstObservedNs_ < 0 ? e.monoNs : qMin(firstObservedNs_, e.monoNs);
        latestNs_ = qMax(latestNs_, e.monoNs);
        const QString stream = e.sourceKey.isEmpty() ? QStringLiteral("未知来源") : e.sourceKey;
        // The hub assigns distinct local/mock RX/TX stream keys. They are
        // one logical mock channel, but sequence counters remain independent.
        const bool mock = stream == QStringLiteral("mock/") + e.channel + QStringLiteral("/rx") ||
                          stream == QStringLiteral("mock/") + e.channel + QStringLiteral("/tx") ||
                          stream == QStringLiteral("local/") + e.channel + QStringLiteral("/rx") ||
                          stream == QStringLiteral("local/") + e.channel + QStringLiteral("/tx");
        const QString source =
            mock ? (e.serial ? QStringLiteral("MOCK UART") : QStringLiteral("MOCK CAN")) : stream;
        const QString identity = (e.serial ? QStringLiteral("uart|") : QStringLiteral("can|")) +
                                 QString::number(e.channel.size()) + QLatin1Char(':') + e.channel + source;
        auto it = sourceIndex_.constFind(identity);
        int idx = 0;
        if (it == sourceIndex_.cend()) {
            if (sources_.size() >= MaxSources) {
                ++ignoredEvents_;
                latestIgnoredNs_ = qMax(latestIgnoredNs_, e.monoNs);
                continue;
            }
            idx = sources_.size();
            Source s;
            s.channel = e.channel;
            s.source = source;
            s.serial = e.serial;
            sources_.append(s);
            sourceIndex_.insert(identity, idx);
        } else
            idx = it.value();
        Source &s = sources_[idx];
        ChannelMeasure m;
        m.rx = e.tx ? 0 : 1;
        m.tx = e.tx ? 1 : 0;
        m.payload = quint64(e.serial ? e.data.size() : e.can.data.size());
        if (!e.serial) {
            m.fd = e.can.fd;
            m.classic = !e.can.fd;
            m.brs = e.can.fd && e.can.brs;
            m.standard = !e.can.extended;
            m.extended = e.can.extended;
        }
        s.total += m;
        const qint64 bin = e.monoNs / BinNs;
        // Old batches cannot overwrite a newer ring slot.
        auto &slot = s.bins[int(bin % BucketSlots)];
        if (bin >= slot.index) {
            if (bin != slot.index) {
                slot.index = bin;
                slot.measure = {};
            }
            slot.measure += m;
        }
        if (e.sourceSeq) {
            auto &seq = s.sequenceByStream[stream];
            if (seq.known && seq.epoch == e.epoch) {
                if (e.sourceSeq > seq.last) {
                    s.missing += e.sourceSeq - seq.last - 1;
                    seq.last = e.sourceSeq;
                } else
                    ++s.nonIncreasing;
            } else {
                seq.known = true;
                seq.epoch = e.epoch;
                seq.last = e.sourceSeq;
            }
        }
        if (!e.serial) {
            if (samples_.size() >= MaxIdSamples) {
                sampleLostNs_ = qMax(sampleLostNs_, samples_.front().ns);
                samples_.pop_front();
            }
            samples_.push_back({e.monoNs, idx, e.can.id, e.can.extended, e.tx, quint32(e.can.data.size())});
        }
    }
    // Input is normally monotonic; stale sample removal from front cannot
    // corrupt aggregate counts. Snapshot checks actual timestamps independently.
    const qint64 oldest = qMax<qint64>(0, latestNs_ - 10000000000LL - BinNs);
    while (!samples_.empty() && samples_.front().ns < oldest)
        samples_.pop_front();
}
ChannelStatsSnapshot ChannelStatsModel::snapshot(qint64 nowNs, int seconds) const {
    ChannelStatsSnapshot result;
    seconds = qBound(2, seconds, 10);
    result.windowSeconds = seconds;
    result.firstObservedNs = firstObservedNs_;
    result.latestNs = latestNs_;
    result.latestIgnoredNs = latestIgnoredNs_;
    result.observedEvents = observedEvents_;
    result.ignoredEvents = ignoredEvents_;
    result.ignoredSources = ignoredEvents_ ? 1 : 0;
    nowNs = qMax<qint64>(0, nowNs);
    // A window includes N*10 bins ending at the current bin, even when the
    // current bin is partial. Boundary rounding is less than 100 ms.
    const qint64 last = nowNs / BinNs, start = qMax<qint64>(0, last - seconds * 10 + 1);
    const qint64 cutoff = start * BinNs;
    result.windowStartNs = cutoff;
    result.idSampleLimited = sampleLostNs_ >= cutoff && sampleLostNs_ <= nowNs;
    QVector<QHash<quint64, ChannelTalker>> perSource(sources_.size());
    for (const auto &p : samples_) {
        if (p.ns < cutoff || p.ns > nowNs || p.sourceIndex < 0 || p.sourceIndex >= sources_.size())
            continue;
        quint64 key = quint64(p.id) | (p.extended ? 1ULL << 32 : 0);
        auto &map = perSource[p.sourceIndex];
        auto ti = map.find(key);
        // Bound derived maps too; the sample itself limits aggregate entries.
        if (ti == map.end()) {
            const auto &s = sources_[p.sourceIndex];
            ti = map.insert(key, {s.channel, s.source, p.id, p.extended, 0, 0, 0});
        }
        auto &t = ti.value();
        if (p.tx)
            ++t.tx;
        else
            ++t.rx;
        t.payload += p.bytes;
    }
    for (int i = 0; i < sources_.size(); ++i) {
        const auto &s = sources_[i];
        ChannelStatsRow row;
        row.channel = s.channel;
        row.source = s.source;
        row.serial = s.serial;
        row.total = s.total;
        row.missing = s.missing;
        row.nonIncreasing = s.nonIncreasing;
        // Exact sum of retained bins, rolling one-second maximum within this window.
        quint64 running = 0;
        quint64 counts[10] = {};
        for (qint64 bin = start; bin <= last; ++bin) {
            const auto &b = s.bins[int(bin % BucketSlots)];
            quint64 count = 0;
            if (b.index == bin) {
                row.window += b.measure;
                count = b.measure.rx + b.measure.tx;
            }
            auto &previous = counts[int((bin - start) % 10)];
            running -= previous;
            running += count;
            previous = count;
            row.peakOneSecond = qMax(row.peakOneSecond, running);
        }
        row.recentIds = perSource[i].size();
        row.recentIdsLowerBound = result.idSampleLimited && !s.serial;
        result.rows.append(row);
        for (const auto &t : perSource[i])
            result.talkers.append(t);
    }
    std::sort(result.talkers.begin(), result.talkers.end(), [](const auto &a, const auto &b) {
        const auto ca = a.rx + a.tx, cb = b.rx + b.tx;
        if (ca != cb)
            return ca > cb;
        if (a.channel != b.channel)
            return a.channel < b.channel;
        if (a.id != b.id)
            return a.id < b.id;
        return a.extended < b.extended;
    });
    return result;
}
ChannelStatsCoverage assessChannelStatsCoverage(const ChannelStatsSnapshot &snap, bool replay,
                                                bool archiveAvailable, quint64 deliveredPrefix,
                                                bool cursorConfirmed) {
    ChannelStatsCoverage coverage;
    coverage.observed = snap.observedEvents;
    coverage.counted = snap.observedEvents >= snap.ignoredEvents ? snap.observedEvents - snap.ignoredEvents : 0;
    coverage.replay = replay;
    coverage.archiveAvailable = replay && archiveAvailable;
    coverage.cursorConfirmed = coverage.archiveAvailable && cursorConfirmed;
    coverage.deliveredPrefix = coverage.archiveAvailable ? deliveredPrefix : 0;
    coverage.prefixConsistent = coverage.archiveAvailable && coverage.observed <= deliveredPrefix &&
                                 snap.ignoredEvents <= snap.observedEvents;
    if (coverage.prefixConsistent)
        coverage.unobservedPrefix = deliveredPrefix - coverage.observed;
    // Strict archives are nondecreasing in time. A prefix omitted before a
    // *strictly earlier* first observation cannot affect the current bins.
    // An equal-time boundary may have excluded records at the same timestamp.
    // If the first observation is later, the omitted time range is unknown
    // without another read; report uncertainty, never invent a missing count.
    coverage.windowLeftUncertain = coverage.unobservedPrefix &&
        (snap.firstObservedNs < 0 || snap.firstObservedNs >= snap.windowStartNs);
    coverage.sourceWindowLimited = snap.ignoredEvents &&
        (snap.latestIgnoredNs < 0 || snap.latestIgnoredNs >= snap.windowStartNs);
    coverage.cumulativePrefixCovered = coverage.prefixConsistent && coverage.cursorConfirmed &&
        !coverage.unobservedPrefix && !snap.ignoredEvents;
    coverage.recordedWindowCovered = coverage.prefixConsistent && coverage.cursorConfirmed &&
        !coverage.windowLeftUncertain && !coverage.sourceWindowLimited;
    return coverage;
}
namespace {
QTableWidget *table(QWidget *parent, const QStringList &headers) {
    auto *w = new QTableWidget(0, headers.size(), parent);
    w->setHorizontalHeaderLabels(headers);
    w->setSelectionBehavior(QAbstractItemView::SelectRows);
    w->setSelectionMode(QAbstractItemView::SingleSelection);
    w->setEditTriggers(QAbstractItemView::NoEditTriggers);
    w->setAlternatingRowColors(true);
    w->verticalHeader()->hide();
    w->verticalHeader()->setDefaultSectionSize(23);
    w->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    return w;
}
void cell(QTableWidget *t, int r, int c, const QString &s) {
    auto *item = t->item(r, c);
    if (!item) {
        item = new QTableWidgetItem;
        t->setItem(r, c, item);
    }
    if (item->text() != s)
        item->setText(s);
}
QString count(quint64 n) {
    return QString::number(n);
}
QString rate(quint64 n, double window) {
    return QString::number(double(n) / window, 'f', 1);
}
QLabel *makeMetricCard(QHBoxLayout *layout, const QString &caption, const QString &tooltip) {
    // A single quiet metrics strip, not four independent bordered cards.
    if (layout->count()) {
        auto *separator = new QFrame;
        separator->setFrameShape(QFrame::VLine);
        separator->setFrameShadow(QFrame::Plain);
        separator->setMaximumWidth(1);
        layout->addWidget(separator);
    }
    auto *metric = new QWidget;
    metric->setToolTip(tooltip);
    auto *content = new QVBoxLayout(metric);
    content->setContentsMargins(9, 5, 9, 5);
    content->setSpacing(2);
    auto *label = new QLabel(caption);
    label->setObjectName("observationMetricCaption");
    theme::setRole(label, "muted");
    label->setWordWrap(true);
    auto *value = new QLabel(QStringLiteral("—"));
    auto font = value->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() + 4);
    value->setFont(font);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    content->addWidget(label);
    content->addWidget(value);
    layout->addWidget(metric, 1);
    return value;
}
class ShareDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QString value = opt.text;
        opt.text.clear();
        auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        const double ratio = qBound(0., index.data(Qt::UserRole).toDouble(), 1.);
        const auto &t = theme::tokens();
        painter->save();
        const QRect bar(option.rect.left() + 8, option.rect.bottom() - 5, qMax(1, option.rect.width() - 16),
                        3);
        painter->setPen(Qt::NoPen);
        painter->setBrush(t.line);
        painter->drawRoundedRect(bar, 1.5, 1.5);
        if (ratio > 0) {
            QRect fill = bar;
            fill.setWidth(qMax(1, int(bar.width() * ratio)));
            painter->setBrush(t.teal);
            painter->drawRoundedRect(fill, 1.5, 1.5);
        }
        // Value is drawn above, not over a two-tone bar with uncertain contrast.
        painter->setPen(option.state & QStyle::State_Selected ? t.selectionText : t.text);
        painter->drawText(option.rect.adjusted(4, 0, -4, -5), Qt::AlignCenter, value);
        painter->restore();
    }
};
} // namespace
ChannelStatsPanel::ChannelStatsPanel(EventHub *hub, QWidget *parent) : QWidget(parent), hub_(hub) {
    setObjectName("channelStatsPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(5);
    auto *header = new QHBoxLayout;
    mode_ = new QLabel;
    theme::setRole(mode_, "section");
    window_ = new QComboBox;
    window_->setObjectName("channelStatsWindow");
    for (int n : {2, 5, 10})
        window_->addItem(QStringLiteral("%1 s").arg(n), n);
    window_->setCurrentIndex(1);
    auto *clearButton = new QPushButton(QStringLiteral("清空统计"));
    clearButton->setObjectName(QStringLiteral("channelStatsClear"));
    clearButton->setToolTip(QStringLiteral("仅清空本地统计，不修改原始历史、录制或 TX"));
    header->addWidget(mode_, 1);
    header->addWidget(new QLabel(QStringLiteral("滚动窗")));
    header->addWidget(window_);
    header->addWidget(clearButton);
    layout->addLayout(header);
    limits_ = new QLabel(QStringLiteral(
        "主机单调到达时间 · 100 ms 分桶 · 全窗固定秒数；数据载荷速率 ≠ 实际总线负载（无 CAN 物理时序）。"));
    limits_->setObjectName(QStringLiteral("channelStatsCoverage"));
    limits_->setWordWrap(true);
    limits_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::setRole(limits_, "muted");
    layout->addWidget(limits_);
    auto *summary = new QHBoxLayout;
    summary->setSpacing(0);
    eventsMetric_ = makeMetricCard(summary, QStringLiteral("观测窗事件 / s"),
                                   QStringLiteral("CAN RX/TX 帧 + UART 接收块，非线速"));
    payloadMetric_ = makeMetricCard(summary, QStringLiteral("观测窗载荷 B / s"),
                                    QStringLiteral("实际观测 CAN/UART 数据字节；不含总线开销"));
    sourcesMetric_ = makeMetricCard(summary, QStringLiteral("观测来源"),
                                    QStringLiteral("自本面板清空后实际观测到的独立逻辑来源"));
    lossMetric_ = makeMetricCard(summary, QStringLiteral("系统丢弃 · 入口/显示/记录"),
                                 QStringLiteral("系统累计分层计数，不可简单相加；非统计窗或物理总线错误"));
    lossMetric_->setObjectName("channelStatsLossValue");
    auto *metricStrip = new QWidget(this);
    metricStrip->setProperty("rdRole", "section");
    summary->setContentsMargins(0, 1, 0, 1);
    metricStrip->setLayout(summary);
    layout->addWidget(metricStrip);
    auto *channelsTitle = new QLabel(QStringLiteral("来源与通道"), this);
    theme::setRole(channelsTitle, "section");
    layout->addWidget(channelsTitle);
    stats_ = table(this, {QStringLiteral("通道 / 来源"), QStringLiteral("累计 RX"), QStringLiteral("累计 TX"),
                          QStringLiteral("窗 RX"), QStringLiteral("窗 TX"), QStringLiteral("事件/s"),
                          QStringLiteral("载荷 B/s"), QStringLiteral("1s峰值"), QStringLiteral("FD/Classic"),
                          QStringLiteral("BRS"), QStringLiteral("STD/EXT"), QStringLiteral("ID数"),
                          QStringLiteral("Seq缺口/乱序")});
    stats_->setObjectName("channelStatsTable");
    for (int c : {1, 2})
        stats_->horizontalHeaderItem(c)->setToolTip(QStringLiteral("自最近清空/回放定位重建后，本面板纳入的观测计数；非整档或物理累计。"));
    for (int c : {3, 4, 5, 6, 7, 8, 9, 10, 11})
        stats_->horizontalHeaderItem(c)->setToolTip(QStringLiteral("仅当前已观测的100ms分桶；覆盖提示见上方，速率分母为固定选定秒数。"));
    stats_->setMinimumHeight(84);
    stats_->setMaximumHeight(215);
    const int widths[] = {156, 65, 65, 57, 57, 76, 82, 70, 94, 60, 89, 65, 105};
    for (int i = 0; i < 13; ++i)
        stats_->setColumnWidth(i, widths[i]);
    layout->addWidget(stats_, 0);
    auto *detail = new QHBoxLayout;
    auto *hotTitle = new QLabel(QStringLiteral("热点 CAN ID"), this);
    theme::setRole(hotTitle, "section");
    detail->addWidget(hotTitle);
    auto *hotHint = new QLabel(QStringLiteral("双击定位 · 观测占比 ≠ 总线负载"), this);
    theme::setRole(hotHint, "muted");
    detail->addWidget(hotHint);
    source_ = new QComboBox;
    source_->setObjectName("channelStatsSource");
    source_->addItem(QStringLiteral("所有 CAN 通道"), QString());
    detail->addStretch();
    detail->addWidget(source_);
    layout->addLayout(detail);
    talkers_ = table(this, {QStringLiteral("通道 / 来源"), QStringLiteral("CAN ID"), QStringLiteral("格式"),
                            QStringLiteral("观测占比"), QStringLiteral("RX"), QStringLiteral("TX"),
                            QStringLiteral("事件/s"), QStringLiteral("载荷 B/s")});
    talkers_->setObjectName("channelStatsTalkers");
    talkers_->setMinimumHeight(90);
    talkers_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 8; ++i)
        talkers_->setColumnWidth(i, i == 1 ? 100 : i == 3 ? 100 : 72);
    talkers_->setItemDelegateForColumn(3, new ShareDelegate(talkers_));
    layout->addWidget(talkers_, 1);
    healthLabel_ = new QLabel;
    healthLabel_->setObjectName("channelStatsLossDetail");
    healthLabel_->setWordWrap(true);
    theme::setRole(healthLabel_, "muted");
    layout->addWidget(healthLabel_);
    connect(clearButton, &QPushButton::clicked, this, &ChannelStatsPanel::clear);
    connect(window_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    connect(source_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    connect(talkers_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        auto *i = talkers_->item(row, 0);
        if (i)
            emit focusTrace(i->data(Qt::UserRole).toString(), i->data(Qt::UserRole + 1).toUInt(),
                            i->data(Qt::UserRole + 2).toBool());
    });
    if (hub_) {
        connect(hub_, &EventHub::eventBatch, this, &ChannelStatsPanel::ingest);
        connect(hub_, &EventHub::reset, this, &ChannelStatsPanel::clear);
        connect(hub_, &EventHub::stateChanged, this, [this] { refresh(); });
        connect(hub_, &EventHub::replayPositionChanged, this,
                [this](qint64, qint64) { /* coalesced by timer */ });
        ingest(hub_->snapshot());
    }
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] {
        if (isVisible())
            refresh();
    });
    timer->start(250);
    refresh();
}
void ChannelStatsPanel::ingest(const QVector<RawEvent> &events) {
    model_.ingest(events);
    if (model_.latestNs() > anchorNs_) {
        anchorNs_ = model_.latestNs();
        elapsed_.start();
    }
}
void ChannelStatsPanel::clear() {
    model_.clear();
    anchorNs_ = -1;
    refresh();
}
void ChannelStatsPanel::setHealth(const HealthStats &h) {
    health_ = h;
}
void ChannelStatsPanel::refresh() {
    const bool replay = hub_ && hub_->replayMode();
    const bool asc = replay && hub_->replayCanMode() == "imported-asc";
    if (hub_)
        health_ = hub_->health();
    qint64 now = anchorNs_ >= 0 ? anchorNs_ + (elapsed_.isValid() ? elapsed_.nsecsElapsed() : 0) : 0;
    if (replay)
        now = hub_->replayStartNs() + hub_->replayPositionNs();
    const auto snap = model_.snapshot(now, window_->currentData().toInt());
    const auto coverage = assessChannelStatsCoverage(snap, replay, hub_ && bool(hub_->replayArchive()),
        hub_ && replay ? hub_->totalCount() : 0, hub_ && hub_->replayCursorIndexConfirmed());
    mode_->setText(asc      ? QStringLiteral("ASC · 文件观测窗口")
                   : replay ? QStringLiteral("REPLAY · 回放观测窗口")
                   : hub_ && hub_->externalCanActive() ? QStringLiteral("ZLG · 主机观测；物理负载未知")
                                                       : QStringLiteral("测量统计 · CAN / UART 分源"));
    QString scopeText, scopeDetail = QStringLiteral("统计仅含本面板自最近清空/定位重建后收到的事件，"
        "不是整份记录或物理总线计数。按主机时间100ms分桶，速率分母为固定2/5/10秒；载荷速率不等于物理总线负载。"
        "完整档案来源清单独立于本面板已观测来源，缺少统计行不代表档案中没有该来源。\n");
    scopeDetail.replace(QStringLiteral("主机时间"), observation::timeLabel(hub_));
    if (replay)
        scopeDetail += observation::timeDetail(hub_) + QStringLiteral(" ") + observation::sourceDetail(hub_) +
                       QStringLiteral(" ") + observation::directionDetail(hub_) + QStringLiteral("\n");
    bool coverageWarning = false;
    if (!replay) {
        scopeText = QStringLiteral("统计仅本面板观测 · 载荷速率 ≠ 总线负载");
        if (health_.displayDropped) {
            scopeText += QStringLiteral(" · 有显示丢弃（系统累计）");
            coverageWarning = true;
        }
        scopeDetail += QStringLiteral("已分发观测 %1 条，纳入 %2 条。系统累计丢弃不可直接归因当前窗口；显示丢弃可能影响本面板观测，不等于录制丢失。")
            .arg(coverage.observed).arg(coverage.counted);
    } else if (!coverage.archiveAvailable) {
        scopeText = QStringLiteral("回放源不可用 · 统计覆盖未知 · 禁止发送");
        scopeDetail += QStringLiteral("当前没有可验证的回放档案，不以空统计证明无事件。");
        coverageWarning = true;
    } else {
        scopeText = QStringLiteral("观测 %1 / 前缀 %2 条 · ").arg(coverage.observed).arg(coverage.deliveredPrefix);
        QStringList parts;
        if (!coverage.prefixConsistent) parts << QStringLiteral("前缀计数未确认");
        else if (coverage.unobservedPrefix) parts << QStringLiteral("累计非全档");
        else if (snap.ignoredEvents) parts << QStringLiteral("累计来源受限");
        if (!coverage.cursorConfirmed) parts << QStringLiteral("游标分发待确认");
        if (coverage.windowLeftUncertain || !coverage.prefixConsistent) parts << QStringLiteral("窗覆盖未知");
        if (coverage.sourceWindowLimited) parts << QStringLiteral("窗来源受限");
        if (coverage.recordedWindowCovered) parts << QStringLiteral("档案窗无已知截断");
        if (parts.isEmpty()) parts << QStringLiteral("仅已观测事件");
        scopeText += parts.join(QStringLiteral(" · "));
        coverageWarning = !coverage.cumulativePrefixCovered || !coverage.recordedWindowCovered;
        scopeDetail += QStringLiteral("档案已分发前缀 %1 条；本面板收到 %2 条，纳入 %3 条。前缀按严格档案事件条数计，不是事件序号，也不是整档总量。\n")
            .arg(coverage.deliveredPrefix).arg(coverage.observed).arg(coverage.counted);
        if (coverage.prefixConsistent)
            scopeDetail += QStringLiteral("此前未纳入本轮观测的前缀 %1 条（可能因打开/定位时的有界历史或手动清空）；来源上限另排除 %2 条。\n")
                .arg(coverage.unobservedPrefix).arg(snap.ignoredEvents);
        if (!coverage.cursorConfirmed)
            scopeDetail += QStringLiteral("当前游标的档案前缀索引尚未确认到齐（例如达到本次回放分发批次上限）；不把推进游标等同于已送达全部事件。\n");
        scopeDetail += QStringLiteral("最早已观测时间 %1；窗左边界 %2 ns。只有严格早于窗左界的已观测起点，才能排除未观测前缀与窗口交叠；相等时间不作完整保证。")
            .arg(snap.firstObservedNs < 0 ? QStringLiteral("未知") : QString::number(snap.firstObservedNs) + QStringLiteral(" ns"))
            .arg(snap.windowStartNs);
        if (coverage.recordedWindowCovered)
            scopeDetail += QStringLiteral(" 当前档案窗无已知前缀截断或来源遗漏；不代表原记录或物理总线无丢失。");
    }
    if (limits_->text() != scopeText) { limits_->setText(scopeText); limits_->setAccessibleName(scopeText); }
    if (limits_->toolTip() != scopeDetail) limits_->setToolTip(scopeDetail);
    const auto scopeTone = coverageWarning ? QStringLiteral("warning") : QString();
    if (limits_->property("rdState").toString() != scopeTone) theme::setState(limits_, scopeTone);
    quint64 totalEvents = 0, totalPayload = 0;
    for (const auto &r : snap.rows) {
        totalEvents += r.window.rx + r.window.tx;
        totalPayload += r.window.payload;
    }
    eventsMetric_->setText(rate(totalEvents, snap.windowSeconds));
    payloadMetric_->setText(rate(totalPayload, snap.windowSeconds));
    sourcesMetric_->setText(QString::number(snap.rows.size()));
    const auto declared = hub_ ? hub_->replaySourceSessionLosses() : EventHub::ReplayDeclaredLosses{};
    if (auto *caption = lossMetric_->parentWidget()->findChild<QLabel *>("observationMetricCaption"))
        caption->setText(replay ? QStringLiteral("档案声明 · 入口/显示/记录")
                                : QStringLiteral("系统丢弃 · 入口/显示/记录"));
    lossMetric_->setText(replay ? replay_health::compact(declared)
                                : QStringLiteral("%1 / %2 / %3")
                                      .arg(health_.ingressDropped)
                                      .arg(health_.displayDropped)
                                      .arg(health_.recordDropped));
    lossMetric_->parentWidget()->setToolTip(
        replay ? replay_health::detail(hub_, declared)
               : QStringLiteral("系统累计分层计数，不可简单相加；非统计窗或物理总线错误"));
    stats_->setRowCount(snap.rows.size());
    const int desired =
        qBound(84,
               stats_->horizontalHeader()->height() +
                   qBound(2, int(snap.rows.size()), 7) * stats_->verticalHeader()->defaultSectionSize() + 16,
               215);
    if (stats_->height() != desired)
        stats_->setFixedHeight(desired);
    const auto prev = source_->currentData().toString();
    QStringList choices;
    for (const auto &r : snap.rows)
        if (!r.serial)
            choices.append(r.channel + QStringLiteral(" / ") + r.source);
    bool changed = source_->count() != choices.size() + 1;
    if (!changed)
        for (int i = 0; i < choices.size(); ++i)
            if (source_->itemData(i + 1).toString() != choices[i]) {
                changed = true;
                break;
            }
    if (changed) {
        QSignalBlocker b(source_);
        source_->clear();
        source_->addItem(QStringLiteral("所有 CAN 通道"), QString());
        for (const auto &label : choices)
            source_->addItem(label, label);
        const int at = source_->findData(prev);
        if (at >= 0)
            source_->setCurrentIndex(at);
    }
    for (int i = 0; i < snap.rows.size(); ++i) {
        const auto &r = snap.rows[i];
        const auto &w = r.window;
        const auto &t = r.total;
        const QString label = r.channel + QStringLiteral(" / ") + r.source;
        const QString ids = r.serial ? QStringLiteral("—")
                                     : (r.recentIdsLowerBound ? QStringLiteral("≥") : QString()) +
                                           QString::number(r.recentIds);
        QStringList row = {label,
                           count(t.rx),
                           count(t.tx),
                           count(w.rx),
                           count(w.tx),
                           rate(w.rx + w.tx, snap.windowSeconds),
                           rate(w.payload, snap.windowSeconds),
                           count(r.peakOneSecond),
                           r.serial ? QStringLiteral("—") : count(w.fd) + "/" + count(w.classic),
                           r.serial ? QStringLiteral("—") : count(w.brs),
                           r.serial ? QStringLiteral("—") : count(w.standard) + "/" + count(w.extended),
                           ids,
                           count(r.missing) + "/" + count(r.nonIncreasing)};
        for (int c = 0; c < row.size(); ++c)
            cell(stats_, i, c, row[c]);
    }
    const QString filter = source_->currentData().toString();
    int row = 0;
    quint64 canWindow = 0;
    for (const auto &r : snap.rows) {
        if (!r.serial && (filter.isEmpty() || r.channel + QStringLiteral(" / ") + r.source == filter))
            canWindow += r.window.rx + r.window.tx;
    }
    talkers_->setRowCount(qMin(100, int(snap.talkers.size())));
    for (const auto &t : snap.talkers) {
        const QString label = t.channel + QStringLiteral(" / ") + t.source;
        if (!filter.isEmpty() && label != filter)
            continue;
        if (row >= 100)
            break;
        if (row >= talkers_->rowCount())
            talkers_->setRowCount(row + 1);
        const double proportion = canWindow ? qMin(1., double(t.rx + t.tx) / double(canWindow)) : 0.;
        const QString share = (snap.idSampleLimited ? QStringLiteral("≥") : QString()) +
                              QString::number(proportion * 100., 'f', 1) + QStringLiteral("%");
        const QStringList values = {label,
                                    formatId(t.id),
                                    t.extended ? "EXT" : "STD",
                                    share,
                                    count(t.rx),
                                    count(t.tx),
                                    rate(t.rx + t.tx, snap.windowSeconds),
                                    rate(t.payload, snap.windowSeconds)};
        for (int c = 0; c < values.size(); ++c)
            cell(talkers_, row, c, values[c]);
        talkers_->item(row, 3)->setData(Qt::UserRole, proportion);
        talkers_->item(row, 3)->setToolTip(
            QStringLiteral("该 ID 的观测事件 / 本面板观测的当前所选 CAN 通道窗口事件。"
                           "窗覆盖不完整时不代表整档占比；ID样本限额下的≥仅相对于本面板观测分母。非总线占用时间。"));
        auto *item = talkers_->item(row, 0);
        item->setData(Qt::UserRole, t.channel);
        item->setData(Qt::UserRole + 1, t.id);
        item->setData(Qt::UserRole + 2, t.extended);
        ++row;
    }
    talkers_->setRowCount(row);
    const auto healthTone =
        (replay ? replay_health::nonzero(declared)
                : bool(health_.ingressDropped || health_.recordDropped || health_.displayDropped))
            ? QStringLiteral("warning")
            : QString();
    if (healthLabel_->property("rdState").toString() != healthTone) theme::setState(healthLabel_, healthTone);
    if (replay) {
        healthLabel_->setText(
            replay_health::detail(hub_, declared) +
            (declared.archiveAvailable
                 ? QStringLiteral(" 当前回放历史裁剪（含定位重建）%1。").arg(health_.historyEvicted)
                 : QStringLiteral(" 当前回放源失效；不能证明没有事件或丢失。")) +
            (snap.idSampleLimited ? QStringLiteral(" ID 样本上限 65536，热点/唯一 ID 为下界。") : QString()) +
            (snap.ignoredEvents
                 ? QStringLiteral(" 来源上限 64，其他来源事件 %1 未计入。").arg(snap.ignoredEvents)
                 : QString()));
        return;
    }
    const QString lossScope = QStringLiteral("系统级累计（非当前统计窗）");
    healthLabel_->setText(
        lossScope + QStringLiteral("：入口丢弃 %1 · 显示丢弃 %2 · 当前历史淘汰 %3 · 记录丢弃 %4。Seq "
                                   "缺口仅表示本面板观测差异，不代表物理总线错误。%5%6")
            .arg(health_.ingressDropped)
            .arg(health_.displayDropped)
            .arg(health_.historyEvicted)
            .arg(health_.recordDropped)
            .arg(snap.idSampleLimited ? QStringLiteral(" ID 样本上限 65536，热点/唯一 ID 为下界。")
                                      : QString())
            .arg(snap.ignoredEvents
                     ? QStringLiteral(" 来源上限 64，其他来源事件 %1 未计入。").arg(snap.ignoredEvents)
                     : QString()));
}
} // namespace rd
