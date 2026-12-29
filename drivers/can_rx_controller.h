// SPDX-License-Identifier: MIT
#pragma once
#include "drivers/can_rx_backend.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <thread>
#include <limits>

namespace rd::drivers {
enum class CanRxState { Idle, Opening, Receiving, Stopping, Fault };
struct CanRxCounters {
    quint64 received = 0, published = 0, unsupported = 0, invalid = 0, mailboxDropped = 0, hubRejected = 0;
    quint64 txAccepted = 0, txNotAccepted = 0;
    int mailboxDepth = 0, mailboxHighWater = 0;
    quint64 totalDropped() const;
};

// GUI-thread controller, worker-owned backend. No SDK operation on GUI thread.
class CanRxController final : public QObject {
    Q_OBJECT
  public:
    using BackendFactory = std::function<std::unique_ptr<ICanRxBackend>()>;
    explicit CanRxController(EventHub *hub, QObject *parent = nullptr);
    explicit CanRxController(EventHub *hub, BackendFactory factory, QObject *parent = nullptr,
                             int mailboxCapacity = 8192);
    ~CanRxController() override;
    bool start(const CanRxConfig &, QString *error = nullptr);
    void requestStop();
    // Forget only a completed, released session's display diagnostics. Never
    // alter an active worker or a retained cleanup-failure reservation.
    bool clearCompletedSessionDiagnostics();
    // A typed display fact for a completed worker whose cleanup failed and
    // whose real Hub reservation is still held. It never grants or releases.
    bool cleanupRestartRequired() const;
    bool isBusy() const;
    bool isReceiving() const;
    bool activeSession() const;
    bool readyForTx() const;
    void stopTx();
    int txPending() const;
    bool queueTx(quint64 requestId, const QString &channel, const CanPacket &, QString *error = nullptr);
    CanRxState state() const {
        return m_state;
    }
    QString stateText() const;
    QString detail() const {
        return m_detail;
    }
    QString error() const {
        return m_error;
    }
    CanRxCounters counters() const {
        return m_counters;
    }
  signals:
    void stateChanged();
    void countersChanged();
    void txFinished(quint64 requestId, const QString &channel, const rd::CanPacket &packet, bool accepted,
                    qint64 captureSteadyNs, const QString &detail);

  private:
    struct Worker;
    static void run(const std::shared_ptr<Worker> &, BackendFactory, CanRxConfig) noexcept;
    void drain();
    void setState(CanRxState);
    QPointer<EventHub> m_hub;
    BackendFactory m_factory;
    int m_capacity;
    QTimer m_timer;
    std::shared_ptr<Worker> m_worker;
    std::thread m_thread;
    CanRxState m_state = CanRxState::Idle;
    QString m_detail, m_error;
    CanRxCounters m_counters;
    quint64 m_accounted = 0;
    bool m_destroying = false, m_draining = false;
    bool m_cleanupReservationRetained = false;
};
} // namespace rd::drivers
