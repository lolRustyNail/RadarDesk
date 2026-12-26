// SPDX-License-Identifier: MIT
#include "../core/engine.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <QFile>
#include <QElapsedTimer>
#include <QDebug>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <thread>
#include <chrono>

namespace {
int failures = 0;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical().noquote() << "FAIL" << __LINE__ << #x;                                               \
            ++failures;                                                                                      \
        }                                                                                                    \
    } while (false)
void waitMs(int ms) {
    QEventLoop l;
    QTimer::singleShot(ms, &l, &QEventLoop::quit);
    l.exec();
}
QByteArray readAll(const QString &p) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
bool put(const QString &p, const QByteArray &data) {
    QFile f(p);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(data) == data.size() && f.flush();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    rd::EventHub hub;
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    quint64 observed = 0;
    int biggest = 0;
    QObject::connect(&hub, &rd::EventHub::eventBatch, [&](const QVector<rd::RawEvent> &v) {
        observed += v.size();
        biggest = qMax(biggest, int(v.size()));
    });
    const QString trace = tmp.filePath("stress.jsonl");
    QString err;
    QJsonObject config;
    config["workspace"] = "Bench A";
    config["consoleRx"] = "0x591";
    config["logRx"] = "0x321";
    config["terminalChannel"] = "CAN1";
    QJsonObject tooBig;
    tooBig["payload"] = QString(64 * 1024 + 1, 'X');
    CHECK(!hub.startRecording(tmp.filePath("oversize.jsonl"), tooBig, &err));
    CHECK(hub.startRecording(trace, config, &err));
    hub.setMockRate(2400);
    QElapsedTimer elapsed;
    elapsed.start();
    hub.startMock();
    waitMs(1100);
    hub.stopMock();
    hub.stopRecording();
    const auto runtime = elapsed.elapsed();
    for (int i = 0; i < 20 && hub.health().displayDepth > 0; ++i)
        waitMs(30);
    const auto h = hub.health();
    qInfo() << "sustained mock 2400 target/s, elapsed ms" << runtime << "accepted" << h.accepted << "observed"
            << observed << "recorded" << h.recorded << "ingress/display/record dropped" << h.ingressDropped
            << h.displayDropped << h.recordDropped;
    CHECK(runtime >= 1000);
    CHECK(h.accepted >= 1700 && h.accepted <= 3600);
    CHECK(h.ingressDropped == 0 && h.displayDropped == 0 && h.recordDropped == 0);
    CHECK(h.recorded == h.accepted);
    CHECK(observed == h.accepted);
    CHECK(biggest <= 1024); // bounded adaptive live display catch-up
    CHECK(h.historyBytes <= 24LL * 1024 * 1024);
    const QByteArray raw = readAll(trace);
    CHECK(raw.contains("\"schema\":2") && raw.contains("\"type\":\"footer\""));
    CHECK(hub.loadReplay(trace, &err));
    CHECK(hub.replayConfig() == config);
    CHECK(hub.totalCount() == h.recorded);
    CHECK(hub.replayDurationNs() > 500000000);
    const auto snap = hub.snapshot();
    quint64 last = 0;
    for (const auto &e : snap) {
        CHECK(e.seq > last);
        CHECK(!e.sourceKey.isEmpty());
        CHECK(e.sourceSeq > 0);
        CHECK(e.captureMonoNs >= 0 && e.captureMonoNs <= e.monoNs);
        CHECK(e.deviceTimestampNs == -1);
        last = e.seq;
    }
    const auto duration = hub.replayDurationNs();
    CHECK(hub.replayPositionNs() == duration);
    hub.setReplaySpeed(2);
    CHECK(hub.replaySpeed() == 2);
    hub.playReplay();
    CHECK(hub.replayPlaying());
    waitMs(100);
    hub.pauseReplay();
    CHECK(!hub.replayPlaying());
    const auto paused = hub.replayPositionNs();
    CHECK(paused > 0 && paused < duration);
    waitMs(40);
    CHECK(hub.replayPositionNs() == paused);
    hub.seekReplay(duration / 2);
    CHECK(hub.replayPositionNs() == duration / 2 && hub.totalCount() < h.recorded);
    rd::CanPacket p;
    p.id = 0x123;
    p.data = "x";
    hub.setTxArmed(true);
    CHECK(!hub.enqueueCan("CAN0", p));
    CHECK(!hub.injectExternalSerial("SERIAL:COM8", "x", &err));
    CHECK(hub.exportCsv(tmp.filePath("export.csv"), &err));
    const QByteArray csv = readAll(tmp.filePath("export.csv"));
    CHECK(csv.count('\n') == int(h.recorded + 1));
    QByteArray bad = raw;
    const int hashAt = bad.lastIndexOf("\"sha256\":\"") + 10;
    CHECK(hashAt > 9);
    bad[hashAt] = bad[hashAt] == 'a' ? 'b' : 'a';
    CHECK(put(tmp.filePath("bad.jsonl"), bad));
    CHECK(!hub.loadReplay(tmp.filePath("bad.jsonl"), &err));
    CHECK(hub.replayMode());
    CHECK(put(tmp.filePath("trunc.jsonl"), raw.left(raw.lastIndexOf('\n', raw.size() - 2) + 1)));
    CHECK(!hub.loadReplay(tmp.filePath("trunc.jsonl"), &err));
    hub.leaveReplay();
    CHECK(hub.replayConfig().isEmpty());
    // GUI deliberately stalls; worker must keep producing, count ingress losses, stay bounded.
    const QString dropTrace = tmp.filePath("droptrace.jsonl");
    CHECK(hub.startRecording(dropTrace, &err));
    hub.setMockRate(50000);
    hub.startMock();
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    auto burst = hub.health();
    qInfo() << "blocked GUI, ingress depth/bytes/dropped" << burst.ingressDepth << burst.ingressBytes
            << burst.ingressDropped;
    CHECK(burst.ingressDepth <= 8192 && burst.ingressBytes <= 8LL * 1024 * 1024);
    CHECK(burst.ingressDropped > 0);
    hub.setMockRate(2400);
    waitMs(180);
    hub.stopMock();
    hub.stopRecording();
    auto dropHealth = hub.health();
    CHECK(dropHealth.ingressDropped > 0);
    CHECK(dropHealth.displayDepth <= 4096);
    CHECK(dropHealth.displayDropped > 0);
    qInfo() << "drop trace footer ingress/display/record" << dropHealth.ingressDropped
            << dropHealth.displayDropped << dropHealth.recordDropped;
    CHECK(hub.loadReplay(dropTrace, &err));
    CHECK(hub.replayConfig().isEmpty());
    CHECK(hub.health().ingressDropped == dropHealth.ingressDropped);
    CHECK(hub.health().displayDropped == dropHealth.displayDropped);
    CHECK(hub.health().recordDropped == dropHealth.recordDropped);
    QHash<QString, quint64> previous;
    bool gap = false;
    for (const auto &e : hub.snapshot()) {
        if (!e.sourceKey.startsWith("mock/"))
            continue;
        CHECK(e.sourceKey == "mock/" + e.channel + "/rx");
        const auto old = previous.value(e.sourceKey, 0);
        CHECK(e.sourceSeq > old);
        if (old && e.sourceSeq > old + 1)
            gap = true;
        previous[e.sourceKey] = e.sourceSeq;
    }
    CHECK(previous.size() >= 2 && gap);
    // Backward compatibility: old schema2 footer omitted the optional loss fields.
    const auto complete = readAll(dropTrace);
    const int footerBegin = complete.lastIndexOf(char(10), complete.size() - 2) + 1;
    auto footer = QJsonDocument::fromJson(complete.mid(footerBegin)).object();
    footer.remove("ingressDropped");
    footer.remove("displayDropped");
    const auto oldSchema2 = tmp.filePath("oldschema2.jsonl");
    CHECK(put(oldSchema2,
              complete.left(footerBegin) + QJsonDocument(footer).toJson(QJsonDocument::Compact) + char(10)));
    CHECK(hub.loadReplay(oldSchema2, &err));
    CHECK(hub.health().ingressDropped == 0 && hub.health().displayDropped == 0);
    footer["ingressDropped"] = "-1";
    const auto invalidFooter = tmp.filePath("invalidfooter.jsonl");
    CHECK(put(invalidFooter,
              complete.left(footerBegin) + QJsonDocument(footer).toJson(QJsonDocument::Compact) + char(10)));
    CHECK(!hub.loadReplay(invalidFooter, &err));
    hub.leaveReplay();
    // Large serial chunks demonstrate byte caps separately from count caps.
    for (int i = 0; i < 500; ++i)
        CHECK(hub.injectExternalSerial("SERIAL:COM8", QByteArray(64 * 1024, char(i)), &err));
    auto bounded = hub.health();
    CHECK(bounded.historyBytes <= 24LL * 1024 * 1024 && bounded.historyEvicted > 0);
    CHECK(bounded.displayDepth < 100 && bounded.displayDropped > 0);
    CHECK(!hub.injectExternalSerial("SERIAL:COM8", QByteArray(64 * 1024 + 1, 'x'), &err));
    // Test worker stop drain, raw binary fidelity and owned cancellation.
    CHECK(hub.startRecording(tmp.filePath("binary.jsonl"), &err));
    const QByteArray data = QByteArray("\0\xff\x10\n", 4);
    CHECK(hub.injectExternalSerial("SERIAL:COM8", data, &err));
    rd::RawEvent tagged;
    tagged.channel = "CAN0";
    tagged.can.id = 0x1A1;
    tagged.can.fd = true;
    tagged.can.brs = true;
    tagged.can.data = QByteArray::fromHex("deadbeef");
    tagged.deviceTimestampNs = 123456;
    hub.injectMock(tagged);
    hub.setMockRate(1);
    hub.startMock();
    hub.setTxArmed(true);
    CHECK(hub.enqueueCanOwned("CAN0", p, 42, &err));
    CHECK(hub.enqueueCanOwned("CAN0", p, 43, &err));
    hub.cancelTxOwner(42);
    waitMs(60);
    hub.stopMock();
    hub.stopRecording();
    CHECK(hub.loadReplay(tmp.filePath("binary.jsonl"), &err));
    auto events = hub.snapshot();
    CHECK(events.size() == 3);
    if (events.size() == 3) {
        CHECK(events[0].serial && events[0].channel == "SERIAL:COM8" && events[0].data == data);
        CHECK(events[1].deviceTimestampNs == 123456 && events[1].can.brs &&
              events[1].data == QByteArray::fromHex("deadbeef"));
        CHECK(events[2].tx && events[2].txOwner == 43);
    }
    hub.leaveReplay();
    // Asynchronous recorder accounting under a large-byte burst: every accepted
    // byte event is recorded or explicitly counted as dropped; queue stays bounded.
    CHECK(hub.startRecording(tmp.filePath("byteburst.jsonl"), &err));
    for (int i = 0; i < 300; ++i)
        CHECK(hub.injectExternalSerial("SERIAL:COM8", QByteArray(64 * 1024, char(i)), &err));
    const auto recBound = hub.health();
    CHECK(recBound.recordDepth <= 16384 && recBound.recordBytes <= 16LL * 1024 * 1024);
    hub.stopRecording();
    const auto recFinal = hub.health();
    CHECK(recFinal.recorded + recFinal.recordDropped == 300);
    qInfo() << "record byte burst recorded/dropped" << recFinal.recorded << recFinal.recordDropped;
    CHECK(hub.loadReplay(tmp.filePath("byteburst.jsonl"), &err));
    CHECK(hub.totalCount() == recFinal.recorded);
    CHECK(hub.health().recordDropped == recFinal.recordDropped);
    hub.leaveReplay();
    // Reconnect epochs and source sequence are independent per physical serial channel.
    const QString audit = tmp.filePath("reconnect.jsonl");
    CHECK(hub.startRecording(audit, &err));
    CHECK(!hub.beginExternalSerial(" "));
    CHECK(hub.beginExternalSerial("SERIAL:COM99"));
    CHECK(hub.injectExternalSerial("SERIAL:COM99", "first\r", &err));
    CHECK(hub.injectExternalSerial("SERIAL:COM99", "second", &err));
    hub.endExternalSerial("SERIAL:COM99");
    CHECK(!hub.injectExternalSerial("SERIAL:COM99", "stale", &err));
    CHECK(hub.beginExternalSerial("SERIAL:COM99"));
    CHECK(hub.injectExternalSerial("SERIAL:COM99", "\n", &err));
    hub.endExternalSerial("SERIAL:COM99");
    CHECK(hub.beginExternalSerial("SERIAL:COM100"));
    CHECK(hub.injectExternalSerial("SERIAL:COM100", "other", &err));
    hub.endExternalSerial("SERIAL:COM100");
    rd::RawEvent formula;
    formula.channel = "CAN0";
    formula.can.id = 0x123;
    formula.can.data = "x";
    formula.sourceKey = "=SUM(1,2)";
    formula.note = "  +TEST";
    hub.injectMock(formula);
    hub.stopRecording();
    CHECK(hub.loadReplay(audit, &err));
    const auto reconnect = hub.snapshot();
    CHECK(reconnect.size() == 5);
    if (reconnect.size() == 5) {
        CHECK(reconnect[0].epoch == 1 && reconnect[0].sourceSeq == 1);
        CHECK(reconnect[1].epoch == 1 && reconnect[1].sourceSeq == 2);
        CHECK(reconnect[2].epoch == 2 && reconnect[2].sourceSeq == 1);
        CHECK(reconnect[3].epoch == 1 && reconnect[3].sourceSeq == 1);
        CHECK(reconnect[4].sourceKey == "=SUM(1,2)" && reconnect[4].note == "  +TEST");
    }
    CHECK(hub.health().ingressDropped == 1);
    const auto safeCsv = tmp.filePath("safe.csv");
    CHECK(hub.exportCsv(safeCsv, &err));
    CHECK(readAll(safeCsv).contains("'=SUM(1,2)") && readAll(safeCsv).contains("'  +TEST"));
    CHECK(!hub.beginExternalSerial("SERIAL:COM99"));
    hub.leaveReplay();
    CHECK(!hub.injectExternalSerial("SERIAL:COM99", "stale again", &err));
    CHECK(hub.beginExternalSerial("SERIAL:COM99"));
    CHECK(hub.injectExternalSerial("SERIAL:COM99", "valid", &err));
    CHECK(hub.snapshot().last().epoch == 3 && hub.snapshot().last().sourceSeq == 1);
    hub.endExternalSerial("SERIAL:COM99");
    // Export exact raw events around one monotonic center with inclusive bounds,
    // independent of the current replay cursor. Verify metadata and readback.
    const auto windowSource = tmp.filePath("window-source.jsonl");
    CHECK(hub.startRecording(windowSource, &err));
    CHECK(hub.injectExternalSerial("SERIAL:COM8", "first", &err));
    waitMs(5);
    CHECK(hub.injectExternalSerial("SERIAL:COM8", "middle", &err));
    waitMs(5);
    CHECK(hub.injectExternalSerial("SERIAL:COM8", "last", &err));
    hub.stopRecording();
    const auto liveEvents = hub.snapshot();
    CHECK(liveEvents.size() >= 3);
    const auto center = liveEvents[liveEvents.size() - 2].monoNs;
    const auto targetSeq = liveEvents[liveEvents.size() - 2].seq;
    const auto liveSlice = tmp.filePath("live-slice.jsonl");
    CHECK(hub.exportWindow(liveSlice, center, 0, 0, &err));
    CHECK(!hub.exportWindow(liveSlice, center, 0, 0, &err));
    CHECK(!hub.exportWindow(tmp.filePath("empty-window.jsonl"), 0, 0, 0, &err));
    CHECK(hub.loadReplay(windowSource, &err));
    hub.seekReplay(0);
    const auto offlineSlice = tmp.filePath("offline-slice.jsonl");
    CHECK(hub.exportWindow(offlineSlice, center, 0, 0, &err));
    CHECK(hub.loadReplay(offlineSlice, &err));
    const auto one = hub.snapshot();
    CHECK(one.size() == 1);
    if (one.size() == 1) {
        CHECK(one[0].seq == targetSeq && one[0].monoNs == center && one[0].data == "middle");
    }
    const auto windowConfig = hub.replayConfig();
    CHECK(windowConfig["kind"].toString() == "fault-window");
    CHECK(windowConfig["requestedStartNs"].toString() == QString::number(center));
    CHECK(windowConfig["actualFirstEventNs"].toString() == QString::number(center));
    CHECK(windowConfig["sourceScope"].toString() == "complete-loaded-replay");
    hub.leaveReplay();
    CHECK(hub.loadReplay(liveSlice, &err));
    CHECK(hub.replayConfig()["sourceScope"].toString() == "retained-live-history");
    CHECK(hub.snapshot().size() == 1);
    hub.leaveReplay();
    const auto legacy = tmp.filePath("legacy.jsonl");
    CHECK(put(legacy, "{\"type\":\"radardesk\",\"schema\":1,\"source\":\"mock\"}\n"
                      "{\"type\":\"event\",\"seq\":\"1\",\"monoNs\":\"90\",\"channel\":\"COM7\",\"serial\":"
                      "true,\"tx\":false,\"data64\":\"AAE=\",\"note\":\"legacy\"}\n"));
    CHECK(hub.loadReplay(legacy, &err));
    CHECK(hub.snapshot().size() == 1);
    if (hub.snapshot().size())
        CHECK(hub.snapshot()[0].data == QByteArray("\0\1", 2));
    QByteArray invalidTime = readAll(legacy);
    invalidTime.replace("\"monoNs\":\"90\"", "\"monoNs\":\"9223372036854775807\"");
    const auto overflowFile = tmp.filePath("timestamp-overflow.jsonl");
    CHECK(put(overflowFile, invalidTime));
    CHECK(!hub.loadReplay(overflowFile, &err));
    CHECK(hub.replayMode() && hub.snapshot().size() == 1);
    hub.leaveReplay();
    const auto interrupted = tmp.filePath("interrupted-recovery.jsonl");
    const QByteArray prefix = raw.left(raw.lastIndexOf('\n', raw.size() - 2) + 1);
    CHECK(put(interrupted, prefix + "{\"type\":\"event\","));
    const auto recovered = tmp.filePath("recovered.jsonl");
    rd::RecoveryResult recovery;
    CHECK(rd::EventHub::recoverPrefix(interrupted, recovered, &recovery, &err));
    CHECK(recovery.eventCount == h.recorded && recovery.prefixBytes > 0);
    CHECK(readAll(interrupted) == prefix + "{\"type\":\"event\",");
    CHECK(!rd::EventHub::recoverPrefix(interrupted, recovered, &recovery, &err)); // never overwrite
    CHECK(!rd::EventHub::recoverPrefix(trace, tmp.filePath("valid-not-repaired.jsonl"), &recovery, &err));
    CHECK(hub.loadReplay(recovered, &err));
    CHECK(hub.totalCount() == h.recorded &&
          hub.replayConfig()["recovery"].toObject()["originalLossUnknown"].toBool());
    CHECK(!hub.txArmed() && !hub.enqueueCan("CAN0", p));
    hub.leaveReplay();
    // Corruption in the middle stops recovery before the first invalid line; do
    // not skip bad rows or stitch later events into a misleading complete file.
    const int firstEnd = prefix.indexOf('\n');
    const int secondEnd = prefix.indexOf('\n', firstEnd + 1);
    QByteArray malformed = prefix.left(secondEnd + 1) + "broken\n" + prefix.mid(secondEnd + 1);
    const auto broken = tmp.filePath("broken-middle.jsonl");
    const auto recoveredOne = tmp.filePath("recovered-one.jsonl");
    CHECK(put(broken, malformed));
    CHECK(rd::EventHub::recoverPrefix(broken, recoveredOne, &recovery, &err) && recovery.eventCount == 1);
    CHECK(hub.loadReplay(recoveredOne, &err) && hub.snapshot().size() == 1);
    CHECK(hub.replayConfig()["recovery"].toObject()["originalIntegrityUnverified"].toBool());
    CHECK(readAll(broken) == malformed);
    qInfo() << "Recovery PASS: immutable contiguous prefix, explicit unknown original loss, checksum and "
               "replay guard";
    qInfo() << "pipeline test failures" << failures;
    return failures ? 1 : 0;
}
