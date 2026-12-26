// SPDX-License-Identifier: MIT
#include "drivers/can_rx_controller.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

using namespace rd;
using namespace rd::drivers;
namespace {
int fails = 0, checks = 0;
void check(bool ok, const char *label) {
    ++checks;
    if (!ok) {
        ++fails;
        std::fprintf(stderr, "FAIL: %s\n", label);
    }
}
bool waitFor(std::function<bool()> yes, int timeout = 3000) {
    QElapsedTimer t;
    t.start();
    do {
        QCoreApplication::processEvents();
        if (yes())
            return true;
        QThread::msleep(1);
    } while (t.elapsed() < timeout);
    return false;
}
qint64 stamp() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
enum class Behavior {
    Normal,
    Burst,
    OpenFailure,
    ReadFailure,
    SlowOpen,
    CloseFailure,
    SlowClose,
    SlowSend,
    SendFailure,
    ArmFailure,
    SlowArm
};
struct Probe {
    explicit Probe(Behavior b) : behavior(b), gui(std::this_thread::get_id()) {}
    const Behavior behavior;
    const std::thread::id gui;
    std::thread::id worker;
    std::atomic<int> opens{0}, reads{0}, closes{0}, arms{0}, disarms{0}, sends{0};
    std::atomic<bool> wrongThread{false}, release{false}, holdRead{false}, readBlocked{false}, unplug{false};
};
class Fake final : public ICanRxBackend {
  public:
    explicit Fake(std::shared_ptr<Probe> p) : p(std::move(p)) {}
    bool open(const CanRxConfig &config, CanRxOpenInfo *info, QString *error) override {
        active = config.mode == CanBusMode::ActiveBench;
        p->worker = std::this_thread::get_id();
        threadCheck();
        ++p->opens;
        if (p->behavior == Behavior::SlowOpen)
            while (!p->release.load())
                QThread::msleep(1);
        if (p->behavior == Behavior::OpenFailure) {
            *error = QStringLiteral("simulated partial open failure");
            return false;
        }
        *info = {QStringLiteral("isolated mock backend"), QStringLiteral("fake device, no hardware")};
        return true;
    }
    CanRxReadBatch readBatch(int maxEvents) override {
        threadCheck();
        const auto read = ++p->reads;
        if (p->holdRead.load()) {
            p->readBlocked = true;
            while (p->holdRead.load())
                QThread::msleep(1);
            p->readBlocked = false;
        }
        CanRxReadBatch batch;
        if (p->unplug.load()) {
            batch.fatal = true;
            batch.error = QStringLiteral("isolated unplug");
            return batch;
        }
        if (read == 1 || p->behavior == Behavior::Burst) {
            int count = p->behavior == Behavior::Burst ? maxEvents : 2;
            for (int i = 0; i < count; ++i) {
                CanRxFrame f;
                f.channel = i % 2;
                f.packet.id = 0x320 + f.channel;
                f.packet.fd = true;
                f.packet.brs = true;
                f.packet.esi = true;
                f.packet.data = QByteArray::fromHex("0102030405060708090A0B0C");
                f.captureSteadyNs = stamp();
                f.deviceTimestampNs = 100000 + i;
                batch.frames.push_back(f);
            }
            if (p->behavior != Behavior::Burst) {
                batch.unsupportedFrames = 2;
                batch.invalidFrames = 1;
                CanRxFrame bad = batch.frames.first();
                bad.channel = 2;
                batch.frames.push_back(bad);
            }
        }
        if (p->behavior == Behavior::ReadFailure && read >= 1) {
            batch.error = QStringLiteral("simulated unplug");
            batch.fatal = true;
        }
        if (p->sends > 0 && !echoReported) {
            echoReported = true;
            ++batch.unsupportedFrames; // fake SDK echo record, not another bus RX event
        }
        return batch;
    }
    bool setTransmitAuthorized(bool value, QString *error) override {
        threadCheck();
        if (!value) {
            authorized = false;
            ++p->disarms;
            return true;
        }
        ++p->arms;
        if (p->behavior == Behavior::SlowArm)
            while (!p->release.load())
                QThread::msleep(1);
        if (!active || p->behavior == Behavior::ArmFailure) {
            *error = QStringLiteral("isolated arm refusal");
            return false;
        }
        authorized = true;
        return true;
    }
    CanTxResult transmit(int, const CanPacket &) override {
        threadCheck();
        ++p->sends;
        if (p->behavior == Behavior::SlowSend)
            while (!p->release.load())
                QThread::msleep(1);
        if (!authorized || p->behavior == Behavior::SendFailure)
            return {false, true, QStringLiteral("isolated send refusal; no retry"), -1};
        return {true, false, QStringLiteral("isolated SDK handoff only"), stamp()};
    }
    bool close(QString *error) override {
        threadCheck();
        ++p->closes;
        if (p->behavior == Behavior::SlowClose)
            while (!p->release.load())
                QThread::msleep(1);
        if (p->behavior == Behavior::CloseFailure) {
            *error = QStringLiteral("simulated reset failure");
            return false;
        }
        return true;
    }

  private:
    void threadCheck() {
        if (std::this_thread::get_id() == p->gui || std::this_thread::get_id() != p->worker)
            p->wrongThread.store(true);
    }
    std::shared_ptr<Probe> p;
    bool active = false, authorized = false, echoReported = false;
};
CanRxConfig config() {
    CanRxConfig c;
    // Fake backend never opens this file. Config is syntactically valid.
    c.sdkLibraryPath = QDir::temp().filePath(QStringLiteral("RadarDesk-isolated-test/zlgcan.dll"));
    c.channels = {{0, 500000, 2000000, false, RxTermination::Preserve},
                  {1, 500000, 2000000, false, RxTermination::Preserve}};
    return c;
}
CanRxController::BackendFactory factory(std::shared_ptr<Probe> p) {
    return [p] { return std::make_unique<Fake>(p); };
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QString error;
    const auto c = config();
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::Normal);
        CanRxController ctrl(&hub, factory(probe));
        check(ctrl.start(c, &error), "start accepted");
        check(ctrl.isBusy() && hub.externalCanActive(), "opening reserves before worker");
        check(!ctrl.start(c, &error), "duplicate start blocked");
        check(waitFor([&] { return ctrl.isReceiving() && ctrl.counters().published == 2; }),
              "receive both channels");
        const auto snap = hub.snapshot();
        check(snap.size() == 2, "two exact events");
        if (snap.size() == 2) {
            check(snap[0].channel == "CAN0" && snap[1].channel == "CAN1", "distinct physical channels");
            check(snap[0].can.esi && snap[0].can.brs && snap[0].can.fd && !snap[0].tx &&
                      snap[0].data.size() == 12,
                  "FD/ESI metadata preserved");
            check(snap[0].deviceTimestampNs == 100000 && snap[0].captureMonoNs >= 0 &&
                      snap[0].captureMonoNs <= snap[0].monoNs,
                  "clock domains preserved");
        }
        check(ctrl.counters().unsupported == 2 && ctrl.counters().invalid == 2 &&
                  ctrl.counters().totalDropped() == 4 && hub.health().externalCanDropped == 4,
              "unsupported and invalid losses exact");
        hub.startMock();
        hub.setTxArmed(true);
        check(!hub.isMockRunning() && !hub.txArmed() && !hub.enqueueCan("CAN0", CanPacket{}, &error),
              "Mock/TX blocked while reserved");
        QTemporaryDir dir;
        check(!hub.loadReplay(dir.filePath("missing"), &error), "replay blocked while reserved");
        ctrl.requestStop();
        check(ctrl.isBusy() && !ctrl.isReceiving() && hub.externalCanActive(), "stopping reserves");
        check(waitFor([&] { return !ctrl.isBusy(); }) && !hub.externalCanActive() &&
                  ctrl.state() == CanRxState::Idle,
              "normal cleanup releases");
        check(probe->opens == 1 && probe->closes == 1 && !probe->wrongThread,
              "backend only one non-GUI thread");
        const auto after = hub.snapshot().size();
        waitFor([] { return false; }, 30);
        check(hub.snapshot().size() == after, "no delayed events after cleanup");
    }
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::Burst);
        CanRxController ctrl(&hub, factory(probe), nullptr, 4);
        check(ctrl.start(c, &error), "burst starts");
        // Intentionally stall GUI without processing its timer.
        QThread::msleep(50);
        check(waitFor([&] { return ctrl.counters().mailboxDropped > 0; }), "bounded burst drops");
        ctrl.requestStop();
        check(waitFor([&] { return !ctrl.isBusy(); }), "burst drains before release");
        const auto n = ctrl.counters();
        check(n.mailboxDepth == 0 && n.mailboxHighWater <= 4 && n.mailboxDropped > 0, "hard mailbox bound");
        check(n.received == n.published + n.totalDropped() &&
                  hub.health().externalCanDropped == n.totalDropped(),
              "all observed events reconciled");
    }
    for (auto behavior : {Behavior::OpenFailure, Behavior::ReadFailure, Behavior::CloseFailure}) {
        EventHub hub;
        auto probe = std::make_shared<Probe>(behavior);
        CanRxController ctrl(&hub, factory(probe));
        check(ctrl.start(c, &error), "fault worker launched");
        if (behavior == Behavior::CloseFailure) {
            check(waitFor([&] { return ctrl.isReceiving(); }), "close fault precondition");
            ctrl.requestStop();
        }
        check(waitFor([&] { return ctrl.state() == CanRxState::Fault; }), "fault reported");
        check(!ctrl.error().isEmpty() && probe->closes == 1 && !probe->wrongThread,
              "fault cleanup on worker");
        check(hub.externalCanActive() == (behavior == Behavior::CloseFailure),
              "release only after confirmed cleanup");
        check(!hub.isMockRunning() && !hub.txArmed(), "no hidden fallback");
        if (behavior == Behavior::ReadFailure)
            check(ctrl.counters().published == 2, "fatal batch valid frames retained");
        if (behavior == Behavior::OpenFailure)
            check(hub.snapshot().isEmpty() && probe->reads == 0, "partial open never reads");
        if (behavior == Behavior::CloseFailure)
            check(!ctrl.start(c, &error), "failed cleanup quarantines reopen");
    }
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::SlowOpen);
        CanRxController ctrl(&hub, factory(probe));
        check(ctrl.start(c, &error) && waitFor([&] { return probe->opens == 1; }),
              "slow open occurs on worker");
        QElapsedTimer t;
        t.start();
        ctrl.requestStop();
        check(t.elapsed() < 100 && ctrl.isBusy() && hub.externalCanActive(),
              "stop nonblocking during slow open");
        probe->release = true;
        check(waitFor([&] { return !ctrl.isBusy(); }) && probe->reads == 0 && probe->closes == 1 &&
                  !hub.externalCanActive(),
              "stop during opening closes without reading");
    }
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::SlowClose);
        auto ctrl = std::make_unique<CanRxController>(&hub, factory(probe));
        check(ctrl->start(c, &error) && waitFor([&] { return ctrl->isReceiving(); }), "slow close opens");
        ctrl->requestStop();
        check(waitFor([&] { return probe->closes == 1; }), "slow cleanup entered");
        QElapsedTimer t;
        t.start();
        ctrl.reset();
        check(t.elapsed() < 1000 && hub.externalCanActive(), "destructor bounded and gate quarantined");
        probe->release = true;
        waitFor([] { return false; }, 30);
        check(hub.externalCanActive(), "detached worker does not publish or unlock later");
    }
    // Physical TX is explicitly separate from the default listen-only path.
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::Normal);
        CanRxController ctrl(&hub, factory(probe));
        check(ctrl.start(c, &error) && waitFor([&] { return ctrl.isReceiving(); }), "listen-only open");
        CanPacket frame;
        frame.id = 0x111;
        frame.data = QByteArray::fromHex("00112233");
        check(!ctrl.setTxArmed(true, &error) && !ctrl.queueTx(1, "CAN0", frame, &error) && probe->arms == 0 &&
                  probe->sends == 0,
              "listen-only cannot arm or queue");
        ctrl.requestStop();
        check(waitFor([&] { return !ctrl.isBusy(); }), "listen-only close");
    }
    for (auto behavior : {Behavior::Normal, Behavior::SlowSend, Behavior::SendFailure, Behavior::ArmFailure,
                          Behavior::SlowArm}) {
        EventHub hub;
        auto probe = std::make_shared<Probe>(behavior);
        CanRxController ctrl(&hub, factory(probe));
        auto activeConfig = c;
        activeConfig.mode = CanBusMode::ActiveBench;
        struct Completion {
            quint64 id;
            QString channel;
            CanPacket packet;
            bool accepted;
            qint64 time;
            bool gate;
        };
        QVector<Completion> completions;
        QObject::connect(&ctrl, &CanRxController::txFinished, &hub,
                         [&](quint64 id, const QString &channel, const CanPacket &packet, bool accepted,
                             qint64 time, const QString &) {
                             completions.push_back(
                                 {id, channel, packet, accepted, time, hub.externalCanActive()});
                         });
        check(ctrl.start(activeConfig, &error), "active bench open requested");
        check(waitFor([&] { return ctrl.isReceiving(); }) && ctrl.activeSession() && !ctrl.txArmed(),
              "active mode electrically distinct but software disarmed");
        CanPacket frame;
        frame.id = 0x123;
        frame.fd = true;
        frame.brs = true;
        frame.data = QByteArray::fromHex("00112233445566778899AABB");
        check(!ctrl.queueTx(10, "CAN0", frame, &error) && probe->sends == 0,
              "active session cannot submit without arm");
        check(ctrl.setTxArmed(true, &error), "explicit worker arm requested");
        if (behavior == Behavior::SlowArm) {
            check(waitFor([&] { return probe->arms == 1; }) && ctrl.txArming() && !ctrl.txArmed(),
                  "pending arm not yet authorized");
            ctrl.stopTx();
            check(!ctrl.txArming() && !ctrl.txArmed() && !ctrl.queueTx(10, "CAN0", frame, &error),
                  "stop wins in-flight arm race");
            probe->release = true;
            check(waitFor([&] { return probe->disarms == 1; }) && probe->sends == 0,
                  "backend disarmed after in-flight authorization");
        } else if (behavior == Behavior::ArmFailure) {
            check(waitFor([&] { return ctrl.state() == CanRxState::Fault; }) && !ctrl.txArmed() &&
                      probe->sends == 0 && probe->closes == 1,
                  "arm refusal closes without submission");
        } else {
            check(waitFor([&] { return ctrl.txArmed(); }), "backend-confirmed arm");
            auto bad = frame;
            bad.esi = true;
            check(!ctrl.queueTx(9, "CAN2", frame, &error) && !ctrl.queueTx(9, "CAN0", bad, &error),
                  "invalid TX channel and RX-only ESI rejected");
            check(ctrl.queueTx(10, "CAN0", frame, &error), "explicit valid request queued");
            if (behavior == Behavior::SlowSend) {
                check(waitFor([&] { return probe->sends == 1; }), "single in-flight submission");
                check(!ctrl.queueTx(10, "CAN1", frame, &error), "duplicate outstanding ID blocked");
                check(ctrl.queueTx(11, "CAN1", frame, &error) && ctrl.queueTx(12, "CAN0", frame, &error),
                      "pending requests queued");
                ctrl.requestStop();
                check(!ctrl.txArmed() && !ctrl.queueTx(13, "CAN0", frame, &error) && hub.externalCanActive(),
                      "stop revokes immediately; gate still held");
                probe->release = true;
                check(waitFor([&] { return !ctrl.isBusy(); }) && completions.size() == 3,
                      "in-flight result and cancellation delivered before close");
                int accepted = 0, cancelled = 0;
                for (const auto &r : completions) {
                    if (r.accepted && r.id == 10 && r.time >= 0 && r.gate)
                        ++accepted;
                    if (!r.accepted && (r.id == 11 || r.id == 12) && r.time == -1 && r.gate)
                        ++cancelled;
                }
                check(accepted == 1 && cancelled == 2 && probe->sends == 1 &&
                          ctrl.counters().txAccepted == 1 && ctrl.counters().txNotAccepted == 2,
                      "exact cancellation and accepted in-flight accounting");
            } else if (behavior == Behavior::SendFailure) {
                check(waitFor([&] { return ctrl.state() == CanRxState::Fault; }) && completions.size() == 1 &&
                          !completions[0].accepted && completions[0].gate && probe->sends == 1 &&
                          !ctrl.txArmed(),
                      "failed submission no retry, exact failure before gate release");
            } else {
                check(waitFor([&] { return completions.size() == 1; }) && completions[0].accepted &&
                          completions[0].time >= 0 && completions[0].channel == "CAN0" &&
                          completions[0].packet.data == frame.data,
                      "exact SDK acceptance metadata");
                check(waitFor([&] { return ctrl.counters().unsupported >= 3; }) && hub.snapshot().size() == 2,
                      "echo excluded from RX events");
                ctrl.stopTx();
                check(!ctrl.txArmed() && !ctrl.queueTx(11, "CAN0", frame, &error),
                      "disarm blocks further sends");
            }
        }
        ctrl.requestStop();
        check(waitFor([&] { return !ctrl.isBusy(); }) && !hub.externalCanActive() && !probe->wrongThread,
              "active backend cleanup same non-GUI thread");
    }
    {
        EventHub hub;
        auto probe = std::make_shared<Probe>(Behavior::Normal);
        CanRxController ctrl(&hub, factory(probe));
        auto activeConfig = c;
        activeConfig.mode = CanBusMode::ActiveBench;
        int completed = 0, cancelled = 0;
        QObject::connect(
            &ctrl, &CanRxController::txFinished, &hub,
            [&](quint64, const QString &, const CanPacket &, bool accepted, qint64 time, const QString &) {
                ++completed;
                if (!accepted && time == -1 && hub.externalCanActive())
                    ++cancelled;
            });
        check(ctrl.start(activeConfig, &error) && waitFor([&] { return ctrl.isReceiving(); }) &&
                  ctrl.setTxArmed(true, &error) && waitFor([&] { return ctrl.txArmed(); }),
              "bounded/unplug test armed");
        probe->holdRead = true;
        check(waitFor([&] { return probe->readBlocked.load(); }), "worker blocked in isolated fake read");
        CanPacket frame;
        frame.id = 0x123;
        frame.data = QByteArray::fromHex("0011");
        bool allQueued = true;
        for (quint64 id = 1; id <= 256; ++id)
            allQueued = ctrl.queueTx(id, "CAN0", frame, &error) && allQueued;
        check(allQueued && ctrl.txPending() == 256 && !ctrl.queueTx(257, "CAN0", frame, &error),
              "hard TX total outstanding bound");
        probe->unplug = true;
        probe->holdRead = false;
        check(waitFor([&] { return ctrl.state() == CanRxState::Fault; }) && completed == 256 &&
                  cancelled == 256 && !ctrl.txArmed() && !hub.externalCanActive() && probe->sends == 0,
              "pending requests cancelled before any send after RX disconnect");
        check(ctrl.counters().txNotAccepted == 256 && ctrl.counters().txAccepted == 0 &&
                  ctrl.txPending() == 0,
              "bounded results reconcile");
    }
    std::printf("CAN RX controller: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
