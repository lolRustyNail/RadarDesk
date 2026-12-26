// SPDX-License-Identifier: MIT
#include "../core/engine.h"
#include "../core/session_catalog.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <limits>

namespace {
int failures = 0;
#define CHECK(test)                                                                                          \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            qCritical().noquote() << "FAIL" << __LINE__ << #test;                                            \
            ++failures;                                                                                      \
        }                                                                                                    \
    } while (false)
qint64 steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}
QByteArray readFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
bool writeFile(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(bytes) == bytes.size();
}
QByteArray line(const QJsonObject &obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}
QJsonObject obj(const QByteArray &bytes) {
    return QJsonDocument::fromJson(bytes).object();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using namespace rd;
    const auto originBefore = steadyNs();
    EventHub hub;
    const auto originAfter = steadyNs();
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QString err;
    CanPacket p;
    p.id = 0x321;
    p.data = QByteArray::fromHex("000102030405060708090a0b");
    p.brs = true;
    p.esi = true;
    CHECK(!hub.externalCanActive());
    CHECK(!hub.injectExternalCan("CAN0", p, 0, steadyNs(), &err));
    CHECK(!hub.beginExternalCan({}, &err));
    CHECK(!hub.beginExternalCan({"CAN0", "CAN0"}, &err));
    CHECK(!hub.beginExternalCan({"CAN2"}, &err));
    hub.startMock();
    CHECK(!hub.beginExternalCan({"CAN0"}, &err));
    hub.stopMock();
    const auto mock = dir.filePath("mock.jsonl");
    CHECK(hub.startRecording(mock, &err));
    CHECK(!hub.beginExternalCan({"CAN0"}, &err));
    hub.stopRecording();
    CHECK(hub.beginExternalSerial("SERIAL:virtual"));
    CHECK(hub.beginExternalCan({"CAN0", "CAN1"}, &err));
    CHECK(hub.externalCanChannels().size() == 2);
    CHECK(!hub.beginExternalCan({"CAN0"}, &err));
    hub.startMock();
    hub.setTxArmed(true);
    CHECK(!hub.isMockRunning() && !hub.txArmed());
    CHECK(!hub.enqueueCan("CAN0", p, &err));
    CHECK(!hub.enqueueConsole("CAN0", 0x581, "test", true, false, false, &err));
    const auto physical = dir.filePath("physical.jsonl");
    CHECK(hub.startRecording(physical, &err));
    CHECK(!hub.loadReplay(mock, &err));
    const auto cap0 = steadyNs();
    CHECK(hub.injectExternalCan("CAN0", p, 123456, cap0, &err));
    auto p1 = p;
    p1.data[0] = char(0xff);
    p1.esi = false;
    CHECK(hub.injectExternalCan("CAN1", p1, -1, steadyNs(), &err));
    CHECK(hub.injectExternalSerial("SERIAL:virtual", QByteArray("A\0B", 3), &err));
    auto corrupt = p;
    corrupt.data = QByteArray(9, 'x');
    CHECK(!hub.injectExternalCan("CAN0", corrupt, 0, steadyNs(), &err));
    CHECK(!hub.injectExternalCan("CAN2", p, 0, steadyNs(), &err));
    CHECK(!hub.injectExternalCan("CAN1", p, -2, steadyNs(), &err));
    CHECK(!hub.injectExternalCan("CAN1", p, 0, originBefore - 1, &err));
    CHECK(!hub.injectExternalCan("CAN1", p, 0, std::numeric_limits<qint64>::max(), &err));
    hub.accountExternalCanDrops(7);
    CHECK(hub.health().externalCanDropped == 12 && hub.health().ingressDropped == 12);
    hub.seedDemo();
    RawEvent injected;
    injected.channel = "CAN0";
    injected.can = p;
    hub.injectMock(injected);
    const auto old = hub.snapshot();
    CHECK(old.size() == 3);
    if (old.size() == 3) {
        CHECK(old[0].sourceKey == "physical/CAN0/rx" && old[1].sourceKey == "physical/CAN1/rx");
        CHECK(old[0].sourceSeq == 1 && old[1].sourceSeq == 1 && old[0].epoch == old[1].epoch);
        CHECK(old[0].captureMonoNs >= cap0 - originAfter && old[0].captureMonoNs <= cap0 - originBefore);
        CHECK(old[0].captureMonoNs <= old[0].monoNs && old[0].deviceTimestampNs == 123456);
        CHECK(old[0].can.brs && old[0].can.esi && old[0].can.data == p.data);
        CHECK(!old[1].can.esi && old[1].can.data == p1.data && old[1].deviceTimestampNs == -1);
        CHECK(old[2].serial && old[2].data == QByteArray("A\0B", 3));
    }
    CanPacket ext;
    ext.id = 0x1abcdef;
    ext.extended = true;
    ext.fd = false;
    ext.data = QByteArray::fromHex("deadbeef");
    CHECK(hub.injectExternalCan("CAN0", ext, 123457, steadyNs(), &err));
    CHECK(hub.snapshot().last().sourceSeq == 3); // rejected frame leaves a detectable per-source gap
    hub.endExternalCan();
    CHECK(!hub.externalCanActive());
    CHECK(!hub.injectExternalCan("CAN0", p, 0, steadyNs(), &err));
    hub.startMock();
    hub.seedDemo();
    CHECK(!hub.isMockRunning() && !hub.txArmed());
    CHECK(hub.injectExternalSerial("SERIAL:virtual", "continued", &err));
    CHECK(hub.snapshot().size() == 5);
    hub.stopRecording();
    const auto bytes = readFile(physical);
    auto lines = bytes.split('\n');
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    CHECK(lines.size() == 7);
    CHECK(obj(lines.first())["canMode"].toString() == "physical-rx");
    CHECK(obj(lines.last())["externalCanDropped"].toString() == "12");
    CHECK(obj(lines.last())["ingressDropped"].toString() == "12");
    CHECK(obj(lines.last())["count"].toString() == "5");
    const auto info = SessionCatalog::inspect(physical);
    CHECK(info.canMode == "physical-rx" && info.externalCanDropped && *info.externalCanDropped == 12);
    CHECK(hub.loadReplay(physical, &err));
    CHECK(hub.replayCanMode() == "physical-rx" && hub.health().externalCanDropped == 12);
    CHECK(hub.snapshot().size() == 5 && hub.snapshot().first().can.esi);
    CHECK(hub.snapshot().at(3).can.extended && !hub.snapshot().at(3).can.fd);
    CHECK(!hub.beginExternalCan({"CAN0"}, &err));
    CHECK(!hub.injectExternalCan("CAN0", p, 0, steadyNs(), &err));
    hub.setTxArmed(true);
    CHECK(!hub.txArmed() && !hub.enqueueCan("CAN0", p, &err));
    const auto window = dir.filePath("window.jsonl");
    const auto center = hub.snapshot().first().monoNs;
    CHECK(hub.exportWindow(window, center, center, 1000000000, &err));
    CHECK(obj(readFile(window).split('\n').first())["canMode"].toString() == "physical-rx");
    const auto csv = dir.filePath("physical.csv");
    CHECK(hub.exportCsv(csv, &err));
    CHECK(readFile(csv).split('\n').first().endsWith(",esi\r"));
    // Recover only actual complete event prefix, preserving physical metadata.
    const auto incomplete = dir.filePath("incomplete.jsonl");
    QByteArray partial;
    for (int i = 0; i < lines.size() - 1; ++i)
        partial += lines[i] + '\n';
    CHECK(writeFile(incomplete, partial));
    const auto recovered = dir.filePath("recovered.jsonl");
    RecoveryResult recovery;
    CHECK(EventHub::recoverPrefix(incomplete, recovered, &recovery, &err) && recovery.eventCount == 5);
    CHECK(hub.loadReplay(recovered, &err));
    CHECK(hub.replayCanMode() == "physical-rx" && hub.snapshot().size() == 5);
    CHECK(hub.replayConfig()["recovery"].toObject()["originalLossUnknown"].toBool());
    // Integrity checksum alone is insufficient: preserve semantic source guard.
    auto spoofHeader = obj(lines.first());
    spoofHeader["canMode"] = "mock";
    const auto spoof = dir.filePath("spoof.jsonl");
    CHECK(writeFile(spoof, line(spoofHeader) + bytes.mid(bytes.indexOf('\n') + 1)));
    CHECK(!hub.loadReplay(spoof, &err));
    auto spoofEvent = obj(lines.at(1));
    spoofEvent["tx"] = true;
    auto forged = line(obj(lines.first()));
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    for (int i = 1; i < lines.size() - 1; ++i) {
        const auto event = i == 1 ? line(spoofEvent) : lines.at(i) + '\n';
        forged += event;
        checksum.addData(event);
    }
    auto footer = obj(lines.last());
    footer["sha256"] = QString::fromLatin1(checksum.result().toHex());
    forged += line(footer);
    const auto spoofTx = dir.filePath("spooftx.jsonl");
    CHECK(writeFile(spoofTx, forged));
    CHECK(!hub.loadReplay(spoofTx, &err));
    hub.leaveReplay();
    CHECK(!hub.externalCanActive() && hub.replayCanMode().isEmpty());
    CHECK(hub.beginExternalCan({"CAN0"}, &err));
    CHECK(hub.injectExternalCan("CAN0", p, -1, steadyNs(), &err));
    CHECK(hub.snapshot().last().epoch > old[0].epoch && hub.snapshot().last().sourceSeq == 1);
    hub.endExternalCan();
    hub.startMock();
    CHECK(hub.isMockRunning());
    hub.stopMock();
    injected.sourceKey = "physical/CAN0/rx";
    hub.injectMock(injected);
    for (const auto &event : hub.snapshot())
        CHECK(!event.sourceKey.startsWith("physical/"));
    qInfo() << (failures ? "EXTERNAL CAN GATE FAIL" : "EXTERNAL CAN GATE PASS") << failures;
    return failures ? 1 : 0;
}
