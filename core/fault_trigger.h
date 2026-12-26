// SPDX-License-Identifier: MIT
#pragma once
#include <QJsonObject>
#include <QMetaType>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QVector>

namespace rd {
enum class TriggerRole { Any = 0, CanLog = 1, Uart = 2, ConsoleRx = 3 };
struct TriggerRule {
    QString name;
    QString contains;
    TriggerRole role = TriggerRole::Any;
    QString channel; // exact channel; blank = any
    bool caseSensitive = false;
    int cooldownMs = 1000;
};
struct TriggerObservation {
    TriggerRole role = TriggerRole::Any;
    QString channel, sourceKey, text;
    quint64 epoch = 0, firstSeq = 0, lastSeq = 0;
    qint64 firstMonoNs = -1, lastMonoNs = -1;
    bool complete = false, uncertain = false, replay = false, tx = false;
};
struct TriggerHit {
    QString rule, channel, sourceKey, excerpt;
    quint64 epoch = 0, firstSeq = 0, lastSeq = 0;
    qint64 firstMonoNs = -1, lastMonoNs = -1;
};

// Only matches complete, certain passive RX text observations. No hardware or file I/O.
// Each rule has a host-monotonic cooldown; overlapping subscriptions are deduplicated
// by rule + raw source/epoch/fragment identity + text. Bounded transient state.
class FaultTriggerEngine {
  public:
    static constexpr int MaxRules = 8;
    static constexpr int MaxRecent = 1024;
    static bool validate(const TriggerRule &, QString *error = nullptr);
    bool setRules(const QVector<TriggerRule> &, QString *error = nullptr);
    const QVector<TriggerRule> &rules() const {
        return rules_;
    }
    bool arm(bool enabled);
    bool armed() const {
        return armed_;
    }
    void setReplayMode(bool replay);
    bool replayMode() const {
        return replay_;
    }
    void resetScene(); // Disarm and clear transient hit/cooldown state.
    QVector<TriggerHit> observe(const TriggerObservation &);
    QJsonObject config() const;
    bool applyConfig(const QJsonObject &, QString *error = nullptr);

  private:
    QVector<TriggerRule> rules_;
    QVector<qint64> lastHitNs_;
    QSet<QByteArray> recent_;
    QQueue<QByteArray> order_;
    bool armed_ = false, replay_ = false;
    void clearTransient();
};
} // namespace rd
Q_DECLARE_METATYPE(rd::TriggerHit)
