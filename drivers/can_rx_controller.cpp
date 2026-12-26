// SPDX-License-Identifier: MIT
#include "drivers/can_rx_controller.h"
#include <QThread>
#include <QSet>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>

namespace rd::drivers {
namespace {
using namespace std::chrono_literals;
constexpr int ReadLimit = 256, DrainLimit = 512, TxLimit = 256;
quint64 sat(quint64 a, quint64 b) {
    return a + std::min(b, std::numeric_limits<quint64>::max() - a);
}
QString clip(const QString &text) {
    return text.left(2048);
}
qint64 steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace
quint64 CanRxCounters::totalDropped() const {
    return sat(sat(unsupported, invalid), sat(mailboxDropped, hubRejected));
}
struct CanRxController::Worker {
    explicit Worker(int limit, const CanRxConfig &config)
        : capacity(limit), active(config.mode == CanBusMode::ActiveBench) {
        for (const auto &channel : config.channels)
            channels.insert(channel.index);
    }
    struct Request {
        quint64 id = 0;
        int channel = 0;
        CanPacket packet;
    };
    struct Completion {
        Request request;
        CanTxResult result;
    };
    const int capacity;
    const bool active;
    QSet<int> channels;
    // Guarded by mutex. Stop cancels every unclaimed request. The sole
    // already-claimed call may complete and is accounted honestly.
    bool armDesired = false, backendArmed = false, armCall = false, txInFlight = false;
    quint64 armGeneration = 0;
    std::deque<Request> txQueue;
    std::deque<Completion> txResults;
    QSet<quint64> outstanding;
    void cancelTx(const QString &why) {
        armDesired = false;
        ++armGeneration;
        while (!txQueue.empty()) {
            CanTxResult result;
            result.error = why;
            txResults.push_back({std::move(txQueue.front()), result});
            txQueue.pop_front();
            counters.txNotAccepted = sat(counters.txNotAccepted, 1);
        }
    }
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<CanRxFrame> queue;
    CanRxCounters counters;
    bool opened = false, done = false, fatal = false, cleanupFailed = false;
    QString detail, error;
};

CanRxController::CanRxController(EventHub *hub, QObject *parent)
    : CanRxController(hub, [] { return createZlgRxBackend(); }, parent) {}
CanRxController::CanRxController(EventHub *hub, BackendFactory factory, QObject *parent, int mailboxCapacity)
    : QObject(parent), m_hub(hub), m_factory(std::move(factory)),
      m_capacity(std::clamp(mailboxCapacity, 1, 65536)) {
    Q_ASSERT(!hub || hub->thread() == thread());
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, &CanRxController::drain);
}
CanRxController::~CanRxController() {
    m_destroying = true;
    m_timer.stop();
    auto worker = m_worker;
    if (!worker)
        return;
    worker->stop.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        worker->cancelTx(QStringLiteral("Controller shutdown; not submitted"));
    }
    worker->cv.notify_all();
    bool finished;
    {
        std::unique_lock<std::mutex> lock(worker->mutex);
        finished = worker->cv.wait_for(lock, 250ms, [&] { return worker->done; });
    }
    if (finished) {
        // Publish all remaining valid events while physical acquisition is reserved.
        while (m_worker)
            drain();
    } else {
        // A stuck vendor call cannot safely be killed or unloaded. It owns its
        // backend and thread independently. Keep the hub reservation, preventing
        // another open/Mock/TX/replay, until application restart.
        {
            std::lock_guard<std::mutex> lock(worker->mutex);
            auto &c = worker->counters;
            const auto dropped =
                sat(sat(c.unsupported, c.invalid), sat(c.mailboxDropped, quint64(worker->queue.size())));
            if (m_hub && dropped > m_accounted)
                m_hub->accountExternalCanDrops(dropped - m_accounted);
            worker->queue.clear();
        }
        if (m_thread.joinable())
            m_thread.detach();
        qWarning("CAN RX driver did not close within shutdown grace period; acquisition reservation "
                 "retained. Restart application.");
    }
}
bool CanRxController::isBusy() const {
    return m_state == CanRxState::Opening || m_state == CanRxState::Receiving ||
           m_state == CanRxState::Stopping;
}
bool CanRxController::isReceiving() const {
    return m_state == CanRxState::Receiving;
}
QString CanRxController::stateText() const {
    switch (m_state) {
    case CanRxState::Idle:
        return QStringLiteral("未连接");
    case CanRxState::Opening:
        return QStringLiteral("正在打开");
    case CanRxState::Receiving:
        return activeSession() ? QStringLiteral("主动台架模式") : QStringLiteral("只读接收中");
    case CanRxState::Stopping:
        return QStringLiteral("正在关闭");
    case CanRxState::Fault:
        return QStringLiteral("连接故障");
    }
    return {};
}
void CanRxController::setState(CanRxState s) {
    if (s == m_state)
        return;
    m_state = s;
    if (!m_destroying)
        emit stateChanged();
}
bool CanRxController::start(const CanRxConfig &config, QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    auto reject = [&](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };
    if (isBusy() || m_worker || m_destroying)
        return reject(QStringLiteral("Physical CAN acquisition is already active or closing"));
    if (!m_hub || !m_factory)
        return reject(QStringLiteral("Physical CAN backend/hub unavailable"));
    QString why;
    if (!validateCanRxConfig(config, &why))
        return reject(why);
    QStringList channels;
    for (const auto &entry : config.channels)
        channels.push_back(QStringLiteral("CAN%1").arg(entry.index));
    auto worker = std::make_shared<Worker>(m_capacity, config);
    // Reserve synchronously before any call to the vendor. The hub's own
    // stateChanged callback cannot start a second controller because this
    // instance is marked Opening before that callback.
    const auto previous = m_state;
    m_state = CanRxState::Opening;
    m_worker = worker;
    if (!m_hub->beginExternalCan(channels, worker->active, &why)) {
        m_worker.reset();
        m_state = previous;
        return reject(why);
    }
    m_counters = {};
    m_accounted = 0;
    m_error.clear();
    m_detail = worker->active ? QStringLiteral("物理 CAN · USB-CANFD · Active bench")
                              : QStringLiteral("物理 CAN · USB-CANFD · RX only");
    try {
        m_thread = std::thread(&CanRxController::run, worker, m_factory, config);
    } catch (const std::exception &) {
        m_worker.reset();
        if (m_hub)
            m_hub->endExternalCan();
        m_error = QStringLiteral("Cannot start CAN RX worker thread");
        setState(CanRxState::Fault);
        return reject(m_error);
    }
    m_reportedArmed = m_reportedArming = false;
    m_reportedPending = 0;
    m_timer.start();
    emit stateChanged();
    emit countersChanged();
    return true;
}
void CanRxController::requestStop() {
    Q_ASSERT(QThread::currentThread() == thread());
    const auto worker = m_worker;
    if (!worker)
        return;
    worker->stop.store(true, std::memory_order_release);
    stopTx();
    worker->cv.notify_all();
    setState(CanRxState::Stopping);
}
bool CanRxController::activeSession() const {
    return m_worker && m_worker->active;
}
bool CanRxController::txArmed() const {
    auto w = m_worker;
    if (!w || m_state != CanRxState::Receiving)
        return false;
    std::lock_guard<std::mutex> lock(w->mutex);
    return w->active && w->armDesired && w->backendArmed && !w->armCall && !w->fatal &&
           !w->stop.load(std::memory_order_acquire);
}
bool CanRxController::txArming() const {
    auto w = m_worker;
    if (!w)
        return false;
    std::lock_guard<std::mutex> lock(w->mutex);
    return w->active && w->armDesired && (!w->backendArmed || w->armCall) && !w->fatal &&
           !w->stop.load(std::memory_order_acquire);
}
int CanRxController::txPending() const {
    auto w = m_worker;
    if (!w)
        return 0;
    std::lock_guard<std::mutex> lock(w->mutex);
    return int(w->outstanding.size());
}
void CanRxController::reportTxState() {
    const bool armed = txArmed(), arming = txArming();
    const int pending = txPending();
    if (armed == m_reportedArmed && arming == m_reportedArming && pending == m_reportedPending)
        return;
    m_reportedArmed = armed;
    m_reportedArming = arming;
    m_reportedPending = pending;
    if (!m_destroying)
        emit txArmChanged();
}
bool CanRxController::setTxArmed(bool armed, QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    if (!armed) {
        stopTx();
        return true;
    }
    auto reject = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    auto w = m_worker;
    if (!w || !w->active || !isReceiving() || !m_hub || !m_hub->externalCanActive() || m_hub->replayMode() ||
        m_destroying)
        return reject(QStringLiteral("Arm requires an explicitly opened Active bench session"));
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        if (w->fatal || w->stop.load(std::memory_order_acquire))
            return reject(QStringLiteral("Physical CAN is stopping or faulted"));
        if (w->armDesired)
            return true;
        if (w->backendArmed || w->armCall || w->txInFlight || !w->outstanding.isEmpty())
            return reject(QStringLiteral("Previous stop is still draining; arm only after it has completed"));
        w->armDesired = true;
        ++w->armGeneration;
    }
    w->cv.notify_all();
    reportTxState();
    return true;
}
void CanRxController::stopTx() {
    Q_ASSERT(QThread::currentThread() == thread());
    auto w = m_worker;
    if (!w)
        return;
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->cancelTx(QStringLiteral("Stopped before SDK submission"));
    }
    w->cv.notify_all();
    reportTxState();
}
bool CanRxController::queueTx(quint64 requestId, const QString &channel, const CanPacket &packet,
                              QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    auto reject = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    auto w = m_worker;
    if (!w || !w->active || !isReceiving() || !m_hub || !m_hub->externalCanActive() || m_hub->replayMode() ||
        m_destroying)
        return reject(QStringLiteral("Active CAN TX session not available"));
    const int index = channel == "CAN0" ? 0 : channel == "CAN1" ? 1 : -1;
    QString why;
    if (!requestId || !w->channels.contains(index) || packet.esi || !validateCan(packet, &why))
        return reject(why.isEmpty() ? QStringLiteral("Invalid request, channel, or RX-only ESI flag") : why);
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        if (!w->armDesired || !w->backendArmed || w->armCall || w->fatal ||
            w->stop.load(std::memory_order_acquire))
            return reject(QStringLiteral("Physical TX is not armed"));
        if (w->outstanding.contains(requestId) || w->outstanding.size() >= TxLimit)
            return reject(QStringLiteral("Duplicate request or bounded TX mailbox full"));
        w->outstanding.insert(requestId);
        w->txQueue.push_back({requestId, index, packet});
    }
    w->cv.notify_all();
    reportTxState();
    return true;
}
void CanRxController::run(const std::shared_ptr<Worker> &w, BackendFactory factory,
                          CanRxConfig config) noexcept {
    std::unique_ptr<ICanRxBackend> backend;
    QString fatalError;
    auto fault = [&](const QString &reason) {
        if (fatalError.isEmpty())
            fatalError = clip(reason.isEmpty() ? QStringLiteral("CAN RX backend failed") : reason);
    };
    try {
        if (!w->stop.load(std::memory_order_acquire)) {
            backend = factory();
            if (!backend) {
                fault(QStringLiteral("CAN RX backend unavailable"));
            } else {
                CanRxOpenInfo info;
                QString error;
                if (!backend->open(config, &info, &error))
                    fault(error);
                else {
                    std::lock_guard<std::mutex> lock(w->mutex);
                    w->opened = true;
                    w->detail = clip(info.deviceDescription + QStringLiteral(" · ") + info.sdkDescription);
                }
            }
        }
        while (backend && fatalError.isEmpty() && !w->stop.load(std::memory_order_acquire)) {
            auto batch = backend->readBatch(ReadLimit);
            {
                std::lock_guard<std::mutex> lock(w->mutex);
                auto &c = w->counters;
                c.unsupported = sat(c.unsupported, batch.unsupportedFrames);
                c.invalid = sat(c.invalid, batch.invalidFrames);
                c.received = sat(c.received, sat(quint64(batch.frames.size()),
                                                 sat(batch.unsupportedFrames, batch.invalidFrames)));
                const auto now = steadyNs();
                // Defensive bound even if a faulty backend violates readBatch's max.
                const int count = int(std::min<qsizetype>(ReadLimit, batch.frames.size()));
                c.invalid = sat(c.invalid, quint64(batch.frames.size() - count));
                for (int i = 0; i < count; ++i) {
                    auto &frame = batch.frames[i];
                    const auto channel = std::find_if(
                        config.channels.cbegin(), config.channels.cend(),
                        [&](const CanRxChannelConfig &entry) { return entry.index == frame.channel; });
                    if (channel == config.channels.cend() || !validateCan(frame.packet) ||
                        frame.deviceTimestampNs < -1 || frame.captureSteadyNs < 0 ||
                        frame.captureSteadyNs > now) {
                        c.invalid = sat(c.invalid, 1);
                        continue;
                    }
                    if (int(w->queue.size()) >= w->capacity)
                        c.mailboxDropped = sat(c.mailboxDropped, 1);
                    else
                        w->queue.push_back(std::move(frame));
                }
                c.mailboxHighWater = std::max(c.mailboxHighWater, int(w->queue.size()));
                if (!batch.error.isEmpty()) {
                    if (batch.fatal)
                        fault(batch.error);
                    else
                        w->detail = clip(batch.error);
                } else if (batch.fatal)
                    fault(QStringLiteral("CAN RX backend disconnected"));
            }
            // Read first so a known disconnect prevents any new TX request.
            if (w->active && fatalError.isEmpty()) {
                bool doArmCall = false, desired = false;
                quint64 generation = 0;
                {
                    std::lock_guard<std::mutex> lock(w->mutex);
                    if (w->stop.load(std::memory_order_acquire))
                        w->cancelTx(QStringLiteral("Stopped before SDK submission"));
                    else if (!batch.error.isEmpty())
                        w->cancelTx(QStringLiteral("RX reported an error; TX disarmed"));
                    if (w->armDesired != w->backendArmed) {
                        doArmCall = true;
                        desired = w->armDesired;
                        generation = w->armGeneration;
                        w->armCall = true;
                    }
                }
                if (doArmCall) {
                    QString why;
                    bool ok = false;
                    try {
                        ok = backend->setTransmitAuthorized(desired, &why);
                    } catch (...) {
                        why = QStringLiteral("Backend arm/disarm exception");
                    }
                    std::lock_guard<std::mutex> lock(w->mutex);
                    w->armCall = false;
                    w->backendArmed = ok && desired;
                    if (!ok) {
                        w->cancelTx(QStringLiteral("Backend arm/disarm refused; not submitted"));
                        fault(why.isEmpty() ? QStringLiteral("Backend arm/disarm refused") : why);
                    } else if (generation != w->armGeneration) {
                        // Stop raced SDK arm call. Never dispatch; next loop disarms.
                        w->armDesired = false;
                    }
                }
                Worker::Request request;
                bool claimed = false;
                {
                    std::lock_guard<std::mutex> lock(w->mutex);
                    if (fatalError.isEmpty() && !w->stop.load(std::memory_order_acquire) && w->armDesired &&
                        w->backendArmed && !w->armCall && !w->txQueue.empty()) {
                        request = std::move(w->txQueue.front());
                        w->txQueue.pop_front();
                        w->txInFlight = claimed = true;
                    }
                }
                if (claimed) {
                    CanTxResult result;
                    try {
                        result = backend->transmit(request.channel, request.packet);
                    } catch (...) {
                        result.fatal = true;
                        result.error =
                            QStringLiteral("SDK submission exception; acceptance unknown, never retry");
                    }
                    if (result.accepted &&
                        (result.captureSteadyNs < 0 || result.captureSteadyNs > steadyNs())) {
                        result.accepted = false;
                        result.fatal = true;
                        result.error =
                            QStringLiteral("SDK reported acceptance but invalid timestamp; outcome unknown");
                    }
                    if (!result.accepted)
                        result.captureSteadyNs = -1;
                    if (result.error.isEmpty())
                        result.error = result.accepted
                                           ? QStringLiteral("SDK accepted; wire delivery not verified")
                                           : QStringLiteral("SDK did not confirm acceptance; no retry");
                    result.error = clip(result.error);
                    {
                        std::lock_guard<std::mutex> lock(w->mutex);
                        w->txInFlight = false;
                        w->txResults.push_back({std::move(request), result});
                        if (result.accepted)
                            w->counters.txAccepted = sat(w->counters.txAccepted, 1);
                        else
                            w->counters.txNotAccepted = sat(w->counters.txNotAccepted, 1);
                        if (!result.accepted || result.fatal) {
                            w->cancelTx(
                                QStringLiteral("TX submission error; cancelled before SDK submission"));
                            fault(result.error);
                        }
                    }
                }
            }
            // Always yield when polling, including unsupported-only bursts.
            std::unique_lock<std::mutex> lock(w->mutex);
            w->cv.wait_for(lock, batch.frames.isEmpty() ? 2ms : 1ms,
                           [&] { return w->stop.load(std::memory_order_acquire); });
        }
    } catch (const std::exception &ex) {
        fault(QStringLiteral("CAN RX worker exception: ") + QString::fromUtf8(ex.what()));
    } catch (...) {
        fault(QStringLiteral("CAN RX worker exception"));
    }
    // close() is mandatory even after partial open failure, and on this same
    // worker thread. A failed close leaves the physical reservation quarantined.
    bool cleanupFailed = false;
    bool shouldDisarm = false;
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->cancelTx(QStringLiteral("Session ended before SDK submission"));
        w->fatal = !fatalError.isEmpty();
        w->error = fatalError;
        shouldDisarm = w->active && w->backendArmed;
        w->backendArmed = false;
    }
    if (backend && shouldDisarm) {
        try {
            QString why;
            if (!backend->setTransmitAuthorized(false, &why))
                fault(QStringLiteral("Backend disarm failed: ") + why);
        } catch (...) {
            fault(QStringLiteral("Backend disarm exception"));
        }
    }
    if (backend) {
        try {
            QString error;
            if (!backend->close(&error)) {
                cleanupFailed = true;
                fatalError = clip(fatalError + QStringLiteral(" · CAN RX close failed: ") + error);
            }
        } catch (...) {
            cleanupFailed = true;
            fatalError = clip(fatalError + QStringLiteral(" · CAN RX close exception"));
        }
        backend.reset();
    }
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->fatal = !fatalError.isEmpty();
        w->error = fatalError;
        w->cleanupFailed = cleanupFailed;
        if (cleanupFailed)
            w->detail = QStringLiteral("CAN RX cleanup failed; restart required before further acquisition");
        w->done = true;
    }
    w->cv.notify_all();
}
void CanRxController::drain() {
    Q_ASSERT(QThread::currentThread() == thread());
    auto worker = m_worker;
    if (!worker || m_draining)
        return;
    m_draining = true;
    bool opened, done, fatal, empty, cleanupFailed;
    QString detail, error;
    CanRxCounters counts;
    std::deque<CanRxFrame> frames;
    std::deque<Worker::Completion> completions;
    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        const auto limit = std::min<size_t>(DrainLimit, worker->queue.size());
        for (size_t i = 0; i < limit; ++i) {
            frames.push_back(std::move(worker->queue.front()));
            worker->queue.pop_front();
        }
        completions.swap(worker->txResults);
        for (const auto &completion : completions)
            worker->outstanding.remove(completion.request.id);
        counts = worker->counters;
        counts.mailboxDepth = int(worker->queue.size());
        opened = worker->opened;
        done = worker->done;
        fatal = worker->fatal;
        cleanupFailed = worker->cleanupFailed;
        detail = worker->detail;
        error = worker->error;
        empty = worker->queue.empty() && worker->outstanding.isEmpty();
    }
    counts.published = m_counters.published;
    counts.hubRejected = m_counters.hubRejected;
    const auto workerLoss = sat(sat(counts.unsupported, counts.invalid), counts.mailboxDropped);
    if (m_hub && workerLoss > m_accounted)
        m_hub->accountExternalCanDrops(workerLoss - m_accounted);
    m_accounted = workerLoss;
    for (const auto &frame : frames) {
        QString why;
        if (m_hub && m_hub->injectExternalCan(QStringLiteral("CAN%1").arg(frame.channel), frame.packet,
                                              frame.deviceTimestampNs, frame.captureSteadyNs, &why))
            counts.published = sat(counts.published, 1);
        else
            counts.hubRejected = sat(counts.hubRejected, 1); // hub already accounts its own rejection
    }
    // No API call from this worker, no queued per-frame signal.
    m_counters = counts;
    if (!detail.isEmpty())
        m_detail = detail;
    if (fatal)
        m_error = error;
    // Deliver accepted SDK results before releasing the physical hub gate.
    for (const auto &completion : completions) {
        const auto &r = completion.request;
        const auto &outcome = completion.result;
        emit txFinished(r.id, QStringLiteral("CAN%1").arg(r.channel), r.packet, outcome.accepted,
                        outcome.captureSteadyNs, outcome.error);
    }
    reportTxState();
    if (done && empty) {
        m_timer.stop();
        if (m_thread.joinable())
            m_thread.join();
        m_worker.reset();
        // Preserve last physical capture, leave idle only after backend cleanup.
        if (m_hub && !cleanupFailed)
            m_hub->endExternalCan();
        setState(fatal ? CanRxState::Fault : CanRxState::Idle);
    } else if (fatal) {
        setState(CanRxState::Stopping);
    } else if (m_state == CanRxState::Opening && opened && !worker->stop.load(std::memory_order_acquire)) {
        setState(CanRxState::Receiving);
    }
    m_draining = false;
    if (!m_destroying)
        emit countersChanged();
}
} // namespace rd::drivers
