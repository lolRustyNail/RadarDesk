// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include <QWidget>
#include <QHash>
#include <QElapsedTimer>
#include <deque>

class QTableWidget;
class QComboBox;
class QLabel;
namespace rd {

struct ChannelMeasure {
    quint64 rx = 0, tx = 0, payload = 0, fd = 0, classic = 0, brs = 0, standard = 0, extended = 0;
    ChannelMeasure &operator+=(const ChannelMeasure &);
};
struct ChannelStatsRow {
    QString channel, source;
    bool serial = false;
    ChannelMeasure total, window;
    quint64 missing = 0, nonIncreasing = 0, peakOneSecond = 0;
    int recentIds = 0;
    bool recentIdsLowerBound = false;
};
struct ChannelTalker {
    QString channel, source;
    quint32 id = 0;
    bool extended = false;
    quint64 rx = 0, tx = 0, payload = 0;
};
struct ChannelStatsSnapshot {
    QVector<ChannelStatsRow> rows;
    QVector<ChannelTalker> talkers;
    quint64 ignoredSources = 0, ignoredEvents = 0;
    bool idSampleLimited = false;
    double windowSeconds = 5;
    qint64 latestNs = -1;
};

// Counts in fixed 100-ms host monotonic bins; total counts are exact for all
// accepted eventBatch events from retained sources. ID detail uses a separate
// bounded sample, never affects aggregate counters or recorder.
class ChannelStatsModel {
  public:
    static constexpr int MaxSources = 64, MaxIdSamples = 65536, BucketSlots = 101;
    static constexpr qint64 BinNs = 100000000;
    void ingest(const QVector<RawEvent> &events);
    void clear();
    ChannelStatsSnapshot snapshot(qint64 nowNs, int windowSeconds = 5) const;
    qint64 latestNs() const {
        return latestNs_;
    }
    int idSampleCount() const {
        return int(samples_.size());
    }
    int sourceCount() const {
        return sources_.size();
    }

  private:
    struct Bucket {
        qint64 index = -1;
        ChannelMeasure measure;
    };
    struct Source {
        QString channel, source;
        bool serial = false;
        ChannelMeasure total;
        QVector<Bucket> bins = QVector<Bucket>(BucketSlots);
        struct Sequence {
            quint64 last = 0, epoch = 0;
            bool known = false;
        };
        QHash<QString, Sequence> sequenceByStream;
        quint64 missing = 0, nonIncreasing = 0;
    };
    struct IdSample {
        qint64 ns;
        int sourceIndex;
        quint32 id;
        bool extended, tx;
        quint32 bytes;
    };
    QVector<Source> sources_;
    QHash<QString, int> sourceIndex_;
    std::deque<IdSample> samples_;
    qint64 latestNs_ = -1, sampleLostNs_ = -1;
    quint64 ignoredEvents_ = 0, lastSeenSeq_ = 0;
};

class ChannelStatsPanel final : public QWidget {
    Q_OBJECT
  public:
    explicit ChannelStatsPanel(EventHub *hub, QWidget *parent = nullptr);
    void ingest(const QVector<RawEvent> &events);
    void clear();
    void setHealth(const HealthStats &health);
  signals:
    void focusTrace(const QString &channel, quint32 id, bool extended);

  private:
    EventHub *hub_;
    ChannelStatsModel model_;
    HealthStats health_;
    QElapsedTimer elapsed_;
    qint64 anchorNs_ = -1;
    QComboBox *window_, *source_;
    QTableWidget *stats_, *talkers_;
    QLabel *mode_, *healthLabel_, *limits_;
    QLabel *eventsMetric_, *payloadMetric_, *sourcesMetric_, *lossMetric_;
    void refresh();
};
} // namespace rd
