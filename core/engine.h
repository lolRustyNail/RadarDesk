// SPDX-License-Identifier: MIT
#pragma once
#include <QObject>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QQueue>
#include <QFile>
#include <QElapsedTimer>
#include <QTimer>
#include <QMetaType>
#include <QHash>
#include <QJsonObject>
#include <memory>
#include <optional>
#include <chrono>
#include <functional>

QT_BEGIN_NAMESPACE
class QTemporaryFile;
QT_END_NAMESPACE

namespace rd {
struct CanPacket {
    quint32 id = 0;
    bool fd = true, extended = false, brs = false;
    QByteArray data;
    bool esi = false; // RX metadata; valid only on FD frames.
};
struct RawEvent {
    quint64 seq = 0;
    qint64 monoNs = 0;
    QString channel;
    bool serial = false, tx = false;
    CanPacket can;
    QByteArray data;
    QString note;
    QString sourceKey;
    quint64 sourceSeq = 0;
    qint64 deviceTimestampNs = -1;
    quint64 epoch = 0;
    quint64 txOwner = 0;
    qint64 captureMonoNs = -1;
    // Read-only replay evidence, independent of CanPacket. A JSONL reader may
    // use false as the compatible ESI value when the original omitted it.
    // Neither transport, encoding nor CSV writes this presence bit.
    bool archivedEsiDeclared = false;
};
// Immutable, typed source evidence from the strict whole-file validation pass.
struct ReplaySources {
    static constexpr int MaxUartAliases = 64;
    static constexpr int MaxProfileHints = 32;
    QStringList can, uart;
    QStringList declaredCanOnly, declaredUartOnly;
    bool uartLimited = false, uartUnselectable = false;
    bool canHintsLimited = false, uartHintsLimited = false;
};
// A bounded snapshot of the chosen ordinary source, not an integrity proof.
struct RecoverySource {
    QString path;
    qint64 bytes = 0;
    QByteArray identity;
};
struct RecoveryResult {
    quint64 eventCount = 0;
    qint64 prefixBytes = 0;
    QString reason;
};
struct HealthStats {
    quint64 accepted = 0, ingressDropped = 0, displayDropped = 0, historyEvicted = 0, recordDropped = 0,
            txRejected = 0, recorded = 0;
    quint64 externalCanDropped = 0; // software ingress loss, already included in ingressDropped
    quint64 lastRecordedSequence = 0; // exact last written, not last displayed
    qint64 historyBytes = 0, ingressBytes = 0, recordBytes = 0;
    int ingressDepth = 0, displayDepth = 0, recordDepth = 0, txDepth = 0;
};
QString hexBytes(const QByteArray &);
QString formatId(quint32);
int dlcForLen(int);
bool validateCan(const CanPacket &, QString *error = nullptr);
QVector<QByteArray> fragmentConsole(const QByteArray &);

// Delimiter handling is byte-level, so split CRLF and UTF-8 are safe.
// If crlf=false, LF is delimiter and terminal CR (if any) is removed.
// Oversized partial lines produce a visible marker; reconnect/reset can flush partial.
class LineAssembler {
  public:
    explicit LineAssembler(bool crlf = true, int maxBytes = 64 * 1024);
    QStringList feed(const QByteArray &);
    QStringList flushPartial();
    void clear();

  private:
    bool m_crlf;
    int m_limit;
    QByteArray m_partial;
};

// UI-thread-owned hub; actual transport/SDK remains outside core. Physical TX only after explicit controller authorization.
class EventHub : public QObject {
    Q_OBJECT
  public:
    explicit EventHub(QObject *parent = nullptr);
    ~EventHub() override;
    bool resetIdleWorkspace();
    void setMockAllowed(bool allowed);
    bool mockAllowed() const { return m_mockAllowed; }
    void startMock();
    void stopMock();
    bool isMockRunning() const;
    bool replayMode() const;
    // User-facing availability follows the live source. Mock dispatch is
    // initialized lazily on a user action, never by restoring an editor.
    bool canStartCanTx() const;
    bool prepareManualCanTx();
    bool txArmed() const;
    void setTxArmed(bool);
    bool enqueueCan(const QString &channel, const CanPacket &, QString *error = nullptr);
    bool enqueueConsole(const QString &channel, quint32 id, const QByteArray &command, bool fd = true,
                        bool extended = false, bool brs = false, QString *error = nullptr);
    bool enqueueCanOwned(const QString &, const CanPacket &, quint64 owner, QString *error = nullptr);
    void cancelTxOwner(quint64 owner);
    // All callbacks must be serialized on the hub/UI thread. Capture steadyNs
    // shares std::chrono::steady_clock's epoch, not the hardware clock.
    bool beginExternalCan(const QStringList &channels, QString *error = nullptr);
    bool beginExternalCan(const QStringList &channels, bool activeBench, QString *error = nullptr);
    bool externalCanTxMode() const;
    // Observation only. A nonzero token identifies this exact owner already
    // handed to the adapter; it is not a permission or a new dispatch.
    quint64 pendingPhysicalRequestForOwner(quint64 owner) const {
        return owner && m_physicalTxFrame.txOwner == owner ? m_physicalTxPending : 0;
    }
    void setExternalCanTxAuthorized(bool authorized);
    void completeExternalCanTx(quint64 requestId, const QString &channel, const CanPacket &packet,
                               bool accepted, qint64 captureSteadyNs, const QString &detail);
    void endExternalCan();
    bool externalCanActive() const;
    QStringList externalCanChannels() const;
    quint64 externalCanGeneration() const { return externalCanActive() ? m_externalCanEpoch : 0; }
    bool injectExternalCan(const QString &logicalChannel, const CanPacket &, qint64 deviceTimestampNs,
                           qint64 captureSteadyNs, QString *error = nullptr);
    void accountExternalCanDrops(quint64 count);
    QString replayCanMode() const;
    bool beginExternalSerial(const QString &channel, bool allowTx = false);
    quint64 externalSerialEpoch(const QString &channel) const;
    // Read-only offline-workbench observation; never opens, closes or grants
    // a serial session.
    bool externalSerialActive() const {
        for (const auto &source : m_external)
            if (source.active && source.explicitLifecycle) return true;
        return false;
    }
    void endExternalSerial(const QString &channel);
    bool injectExternalSerial(const QString &channel, const QByteArray &bytes, QString *error = nullptr);
    bool injectExternalSerialTx(const QString &channel, const QByteArray &bytes, QString *error = nullptr);
    void stopAllTx();
    void seedDemo();
    void injectMock(const RawEvent &);
    QVector<RawEvent> snapshot() const;
    // Read only the time of an exact retained event; no snapshot or archive read.
    std::optional<qint64> retainedEventTime(quint64 seq) const;
    bool startRecording(const QString &path, QString *error = nullptr);
    bool startRecording(const QString &path, const QJsonObject &config, QString *error = nullptr);
    // Shared upper contract; smaller budgets permit deterministic boundary verification.
    bool startRecordingBounded(const QString &path, const QJsonObject &config, qint64 maxFileBytes,
                               quint64 maxEvents, QString *error = nullptr);
    QJsonObject replayConfig() const;
    void stopRecording();
    bool recording() const;
    static constexpr qint64 ReplayMaxFileBytes = 2LL * 1024 * 1024 * 1024;
    static constexpr quint64 ReplayMaxEvents = 5000000;
    struct ReplayArchive;
    struct PreparedSeek;
    using ReplayArchivePtr = std::shared_ptr<const ReplayArchive>;
    using PreparedSeekPtr = std::shared_ptr<const PreparedSeek>;
    using ReplayCancel = std::function<bool()>;
    using ReplayProgress = std::function<void(qint64, qint64)>;
    // Archive-only match, not a Trace filter, selection, time seek or TX job.
    // One opposite-direction search is another half-open [begin,end) range.
    struct ReplayCanQuery {
        QString channel;
        quint32 id = 0;
        bool extended = false;
        QVector<int> payload; // optional contiguous bytes, -1 = one-byte wildcard
    };
    enum class ReplayMatchDirection { Previous, Next };
    enum class ReplayMatchStatus { Found, NotFound, Cancelled, InvalidQuery, ReadFailure };
    struct ReplayCanMatch {
        quint64 index = 0; // actual zero-based event ordinal, including non-CAN events
        quint64 seq = 0;
        qint64 relativeNs = 0;
        QString channel;
        CanPacket can;
        bool tx = false;
        bool archivedEsiDeclared = false;
    };
    struct ReplayCanSearchResult {
        ReplayArchivePtr archive;
        ReplayMatchStatus status = ReplayMatchStatus::InvalidQuery;
        ReplayCanMatch match;
        quint64 examined = 0;
        QString error;
    };
    using ReplayCanSearchResultPtr = std::shared_ptr<const ReplayCanSearchResult>;
    static bool parseReplayCanQuery(const QString &channel, const QString &id, bool extended,
                                    const QString &hex, ReplayCanQuery *out, QString *error = nullptr);
    static ReplayCanSearchResultPtr findReplayCan(const ReplayArchivePtr &, const ReplayCanQuery &,
                                                  quint64 begin, quint64 end, ReplayMatchDirection,
                                                  ReplayCancel = {}, ReplayProgress = {});
    quint64 replayArchiveEventCount() const;
    quint64 replayCursorIndex() const; // next archive ordinal, not proof of time coverage or view observations
    // Preparation is thread-independent; install/apply only on the hub thread.
    static ReplayArchivePtr prepareReplay(const QString &, QString *error = nullptr,
                                          ReplayCancel = {}, ReplayProgress = {});
    bool installPreparedReplay(const ReplayArchivePtr &, QString *error = nullptr);
    ReplayArchivePtr replayArchive() const;
    // Verified native JSONL schema (1/2), external ASC (0), or no archive (-1).
    int replayArchiveSchema() const;
    // Presence is separate from the legacy numeric counters. Missing footer
    // declarations remain unknown, even when the compatibility counter is 0.
    struct ReplayDeclaredLosses {
        bool archiveAvailable = false;
        bool recoveredPrefix = false;
        std::optional<quint64> ingress, display, record, externalCan;
        bool faultWindow = false; // only when resolving source-session loss on a slice
    };
    ReplayDeclaredLosses replayDeclaredLosses() const;
    // For fault windows, return source-session evidence, not the slice writer's own count.
    ReplayDeclaredLosses replaySourceSessionLosses() const;
    // Full original file bytes; cached only after validation. Not publisher authentication.
    static QString replayFilePath(const ReplayArchivePtr &archive);
    static QByteArray replayFileSha256(const ReplayArchivePtr &archive);
    // Read at most one validated index block; no cursor, selection, recording or transport mutation.
    static bool inspectReplayEvent(const ReplayArchivePtr &, quint64 seq, qint64 ns, RawEvent *row,
                                   QString *error = nullptr);
    // Empty until the writer has closed a complete file; no disk access on query.
    QByteArray finishedRecordingSha256(const QString &path) const;
    ReplaySources replaySources() const;
    static PreparedSeekPtr prepareReplaySeek(const ReplayArchivePtr &, qint64 relativeNs,
                                             QString *error = nullptr, ReplayCancel = {}, ReplayProgress = {});
    // Exact original event navigation: the archive ordinal, not every event
    // at its timestamp, determines the exclusive prefix. Missing identity and
    // cancellation are not evidence of a corrupt recording.
    enum class ExactSeekStatus { Prepared, Missing, Cancelled, ReadFailure };
    static PreparedSeekPtr prepareExactReplaySeek(const ReplayArchivePtr &, quint64 seq, qint64 monoNs,
                                                  ExactSeekStatus *status = nullptr, QString *error = nullptr,
                                                  ReplayCancel = {}, ReplayProgress = {});
    bool applyPreparedReplaySeek(const PreparedSeekPtr &, QString *error = nullptr);
    void rejectPreparedReplayRead(const ReplayArchivePtr &, const QString &reason);
    bool loadReplay(const QString &path, QString *error = nullptr);
    // Explicitly derive a new independently checksummed schema2 file from the
    // contiguous syntactically valid prefix of an interrupted/corrupt capture.
    // Original recording is never modified; unknown original losses are labeled.
    static bool recoverPrefix(const QString &input, const QString &output, RecoveryResult *result = nullptr,
                              QString *error = nullptr);
    static bool inspectRecoverySource(const QString &, RecoverySource *, QString *error = nullptr);
    static bool beginRecoveredPrefix(const QString &, QTemporaryFile &, QString *error = nullptr);
    static bool writeRecoveredPrefix(const RecoverySource &, int borrowedFd, RecoveryResult *,
                                     QString *error = nullptr, ReplayCancel = {}, ReplayProgress = {});
    static bool publishRecoveredPrefix(const RecoverySource &, QTemporaryFile &, const QString &,
                                       QString *error = nullptr);
    void leaveReplay();
    quint64 droppedCount() const;
    quint64 totalCount() const;
    HealthStats health() const;
    void setMockRate(int framesPerSecond);
    int mockRate() const;
    void playReplay();
    void pauseReplay();
    void seekReplay(qint64 relativeNs);
    bool replayPlaying() const;
    qint64 replayDurationNs() const;
    qint64 replayStartNs() const;
    qint64 replayPositionNs() const;
    // Whether totalCount() is the verified record-count prefix at the current
    // replay time. Exact ordinal navigation can intentionally stop before
    // later records at the same timestamp; this also leaves confirmation false.
    // A bounded seek still publishes only its retained suffix;
    // this flag never claims that all of that prefix reached an analysis view.
    bool replayCursorIndexConfirmed() const;
    void setReplaySpeed(double);
    double replaySpeed() const;
    bool exportCsv(const QString &path, QString *error = nullptr) const;
    // Two-phase archive export: an unnamed/private staging file in the target directory.
    // Worker takes only the fixed archive and a borrowed descriptor (no hub or GUI).
    // The owner publishes *after* rechecking cancellation and session identity.
    static bool beginReplayCsv(const QString &path, QTemporaryFile &stage, QString *error = nullptr);
    static bool writeReplayCsv(const ReplayArchivePtr &, int borrowedFd, QString *error = nullptr,
                               ReplayCancel = {}, ReplayProgress = {});
    static bool publishReplayCsv(QTemporaryFile &stage, const QString &path, QString *error = nullptr);

    // New-only publish: never expose a partial destination. Optional progress
    // counts selected rows; cancellation is honored until final publication.
    // Immutable selection captured on the owning thread before any picker. Only
    // the borrowed private stage descriptor and snapshot are handed to the worker.
    struct FaultWindowSource;
    using FaultWindowSourcePtr = std::shared_ptr<const FaultWindowSource>;
    FaultWindowSourcePtr captureReplayFaultWindowSource(QString *error = nullptr) const;
    static bool beginFaultWindow(const QString &path, QTemporaryFile &stage, QString *error = nullptr);
    static bool writeFaultWindowStage(const FaultWindowSourcePtr &, int borrowedFd, qint64 centerMonoNs,
                                      qint64 beforeNs, qint64 afterNs, QString *error,
                                      ReplayCancel = {}, ReplayProgress = {});
    static bool publishFaultWindow(const FaultWindowSourcePtr &, QTemporaryFile &, const QString &path,
                                   QString *error = nullptr);
    bool exportWindow(const QString &path, qint64 centerMonoNs, qint64 beforeNs, qint64 afterNs,
                      QString *error = nullptr) const;
    bool exportWindowCancellable(const QString &path, qint64 centerMonoNs, qint64 beforeNs, qint64 afterNs,
                                 QString *error, ReplayCancel, ReplayProgress = {}) const;
  signals:
    void eventBatch(const QVector<rd::RawEvent> &events);
    void reset();
    void stateChanged();
    void notice(const QString &);
    void replayPositionChanged(qint64 positionNs, qint64 durationNs);
    void physicalCanTxRequested(quint64 requestId, const QString &channel, const rd::CanPacket &packet);
    void physicalTxStopRequested();
    // Non-lossy control-plane receipt (not a bus ACK). Unlike eventBatch,
    // accepted results do not depend on paint/model backpressure.
    void physicalCanTxReceipt(quint64 requestId, quint64 owner, quint64 generation, const QString &channel,
                              const rd::CanPacket &packet, bool sdkAccepted, const QString &detail);
    // Observation only: a matched in-flight request was not confirmed. The hub
    // has already stopped the queue and revoked permission before notifying.
    void physicalCanTxUnconfirmed(quint64 owner, quint64 generation, const QString &channel,
                                  const rd::CanPacket &packet, const QString &reason);

  private:
    struct Producer;
    struct Recorder;
    FaultWindowSourcePtr captureFaultWindowSource(QString *error) const;
    void drain();
    void drainIngress(int limit = 4096, quint64 *ingressDroppedAtCutoff = nullptr);
    void publish(RawEvent);
    void appendRecord(const RawEvent &);
    void appendScene(const RawEvent &, bool pending = true);
    void clearScene(bool resetHealth = true);
    void appendDemoCan(const QString &, quint32, const QByteArray &);
    void checkRecorder();
    void recordCounters();
    void replayTick();
    void invalidateReplay(const QString &);
    void commitPreparedSeek(const PreparedSeek &);
    qint64 nowNs() const;
    bool rejectTx(QString *error, const QString &reason);
    std::unique_ptr<Producer> m_producer;
    std::unique_ptr<Recorder> m_recorder;
    std::chrono::steady_clock::time_point m_origin;
    QTimer m_drainTimer, m_replayTimer;
    QElapsedTimer m_replayWall;
    QQueue<RawEvent> m_tx, m_pending, m_history;
    ReplayArchivePtr m_replayArchive;
    QString m_finishedRecordingPath;
    QByteArray m_finishedRecordingSha256;
    QJsonObject m_replayConfig;
    QHash<QString, quint64> m_sourceSeq;
    struct ExternalSource {
        quint64 epoch = 0, seq = 0, txSeq = 0;
        bool active = false, explicitLifecycle = false, allowTx = false;
    };
    QHash<QString, ExternalSource> m_external;
    QHash<QString, quint64> m_externalCanSeq;
    QStringList m_externalCanChannels;
    QString m_replayCanMode;
    bool m_physicalCaptureContext = false, m_physicalCaptureActive = false;
    quint64 m_physicalTxToken = 0, m_physicalTxPending = 0;
    RawEvent m_physicalTxFrame;
    quint64 m_externalCanEpoch = 0, m_recordExternalCanStart = 0;
    qint64 m_externalCanStartSteadyNs = -1, m_physicalTxHandedSteadyNs = -1;
    quint64 m_recordIngressStart = 0, m_recordDisplayStart = 0;
    HealthStats m_health;
    qint64 m_pendingBytes = 0;
    quint64 m_nextSeq = 1, m_epoch = 0, m_ingressDroppedBase = 0;
    quint64 m_recordedBase = 0, m_recordDroppedBase = 0, m_lastRecordedSequence = 0;
    int m_rate = 40;
    quint64 m_replayIndex = 0;
    bool m_mockAllowed = true; // legacy isolated tests; MainWindow explicitly selects mode
    bool m_replay = false, m_armed = false, m_playing = false;
    bool m_replayCursorIndexConfirmed = false;
    double m_speed = 1.0;
    qint64 m_position = 0, m_duration = 0;
};
} // namespace rd
Q_DECLARE_METATYPE(rd::RawEvent)
Q_DECLARE_METATYPE(QVector<rd::RawEvent>)
