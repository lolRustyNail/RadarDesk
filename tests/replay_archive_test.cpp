// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <future>
using namespace rd;
namespace {
constexpr int Count = 225000;
constexpr qint64 Step = 10000;
int failures = 0;
void check(bool v, const char *name) {
    std::fprintf(stderr, "%s %s\n", v ? "PASS" : "FAIL", name);
    if (!v)
        ++failures;
}
QByteArray line(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}
qint64 stamp(int i) {
    return 1000000 + qint64(i / 3) * Step;
}
quint64 sequence(int i) {
    return quint64(i) * 2 + 1;
}
bool writeTrace(const QString &path, qint64 &footerOffset) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const auto head = line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    if (f.write(head) != head.size())
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int i = 0; i < Count; ++i) {
        const auto row = line({{"type", "event"},
                               {"seq", QString::number(sequence(i))},
                               {"monoNs", QString::number(stamp(i))},
                               {"captureMonoNs", QString::number(stamp(i))},
                               {"deviceTimestampNs", "-1"},
                               {"channel", i % 2 ? "CAN1" : "CAN0"},
                               {"sourceKey", "synthetic/replay-long"},
                               {"sourceSeq", QString::number(i + 1)},
                               {"epoch", "1"},
                               {"serial", false},
                               {"tx", false},
                               {"txOwner", "0"},
                               {"data64", QString::fromLatin1(QByteArray(32, char(i % 251)).toBase64())},
                               {"note", "SYNTHETIC LONG TRACE"},
                               {"id", 801},
                               {"fd", true},
                               {"extended", false},
                               {"brs", true}});
        if (f.write(row) != row.size())
            return false;
        hash.addData(row);
    }
    footerOffset = f.pos();
    const auto footer = line({{"type", "footer"},
                              {"count", QString::number(Count)},
                              {"dropped", "7"},
                              {"ingressDropped", "3"},
                              {"displayDropped", "5"},
                              {"sha256", QString::fromLatin1(hash.result().toHex())}});
    return f.write(footer) == footer.size() && f.flush();
}
bool exactSlice(const EventHub &hub, int begin, int end) {
    const auto got = hub.snapshot();
    if (got.size() != end - begin || hub.health().accepted != quint64(end))
        return false;
    for (int i = begin; i < end; ++i) {
        const auto &e = got.at(i - begin);
        if (e.seq != sequence(i) || e.monoNs != stamp(i) || e.data != QByteArray(32, char(i % 251)) ||
            e.channel != (i % 2 ? "CAN1" : "CAN0") || e.tx || !e.can.fd || !e.can.brs)
            return false;
    }
    return true;
}
bool exactPrefixCopy(const QString &original, const QString &output, qint64 expectedBytes) {
    QFile a(original), b(output);
    if (!a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly))
        return false;
    a.readLine();
    b.readLine();
    qint64 left = expectedBytes;
    while (left > 0) {
        const auto x = a.read(qMin(left, 1024LL * 1024));
        const auto y = b.read(x.size());
        if (x.isEmpty() || x != y)
            return false;
        left -= x.size();
    }
    return true;
}
bool changeFirstBlock(const QString &path) {
    const auto oldTime = QFileInfo(path).lastModified();
    const auto oldSize = QFileInfo(path).size();
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite))
        return false;
    f.readLine();
    const auto rowOffset = f.pos();
    auto row = f.readLine();
    const auto idx = row.indexOf("SYNTHETIC LONG TRACE");
    if (idx < 0 || !f.seek(rowOffset + idx) || f.write("s", 1) != 1 || !f.flush() ||
        !f.setFileTime(oldTime, QFileDevice::FileModificationTime))
        return false;
    f.close();
    return QFileInfo(path).size() == oldSize && QFileInfo(path).lastModified() == oldTime;
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    // Exact mixed-type CSV fixture: serial CAN-only columns stay empty,
    // while CAN flags remain numeric; avoid compiler-dependent conversions.
    {
        const auto path = temp.filePath("csv-types.rdl");
        const auto csvPath = temp.filePath("csv-types.csv");
        QFile fixture(path);
        const auto head = line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}});
        const auto can = line({{"type", "event"}, {"seq", "77"}, {"monoNs", "123"},
                               {"channel", "CAN0"}, {"serial", false}, {"tx", false},
                               {"id", 801}, {"fd", true}, {"extended", true}, {"brs", true},
                               {"esi", true}, {"data64", "AQI="}, {"note", "can"}});
        const auto serial = line({{"type", "event"}, {"seq", "78"}, {"monoNs", "124"},
                                  {"channel", "COM7"}, {"serial", true}, {"tx", false},
                                  {"data64", "AEL/"}, {"note", "serial"}});
        const bool written = fixture.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                             fixture.write(head) == head.size() && fixture.write(can) == can.size() &&
                             fixture.write(serial) == serial.size() && fixture.flush();
        fixture.close();
        EventHub csvHub;
        QString why;
        QFile exported(csvPath);
        const QByteArray expected =
            "seq,mono_ns,capture_ns,device_ns,source,source_seq,epoch,channel,direction,id,fd,extended,"
            "brs,len,hex,note,tx_owner,esi\r\n"
            "77,123,123,-1,\"CAN0\",77,0,\"CAN0\",\"RX\",\"0x321\",1,1,1,2,\"01 02\",\"can\",0,1\r\n"
            "78,124,124,-1,\"COM7\",78,0,\"COM7\",\"RX\",\"\",,,,3,\"00 42 FF\",\"serial\",0,\r\n";
        check(written && csvHub.loadReplay(path, &why) && csvHub.exportCsv(csvPath, &why) &&
                  exported.open(QIODevice::ReadOnly) && exported.readAll() == expected,
              "mixed CSV exact bytes: serial blank CAN-only fields, CAN flags numeric");
    }
    const auto legacy = temp.filePath("schema1.rdl");
    {
        QFile f(legacy);
        const auto head = line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}});
        const auto event = line({{"type", "event"},
                                 {"seq", "77"},
                                 {"monoNs", "123"},
                                 {"channel", "CAN0"},
                                 {"serial", false},
                                 {"tx", false},
                                 {"id", 801},
                                 {"fd", false},
                                 {"extended", false},
                                 {"brs", false},
                                 {"data64", "AQI="},
                                 {"note", "legacy"}});
        check(f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(head) == head.size() &&
                  f.write(event) == event.size() && f.flush(),
              "generate legacy schema1 fixture");
    }
    {
        EventHub old;
        QString why;
        check(old.loadReplay(legacy, &why) && old.snapshot().size() == 1 &&
                  old.snapshot().first().seq == 77 &&
                  old.snapshot().first().data == QByteArray::fromHex("0102"),
              "legacy schema1 remains compatible without pretending footer integrity");
        const auto oldArchive = old.replayArchive();
        QFile truncated(legacy);
        const bool cut = truncated.open(QIODevice::ReadWrite) && truncated.resize(truncated.size() - 1);
        truncated.close();
        const auto seek = EventHub::prepareReplaySeek(oldArchive, 0, &why);
        old.rejectPreparedReplayRead(oldArchive, why);
        check(cut && !seek && old.replayMode() && !old.replayArchive() && !old.txArmed(),
              "truncated legacy file fails lazy read and invalidated replay remains locked");
    }
    const auto path = temp.filePath("long.rdl");
    qint64 footerOffset = 0;
    QElapsedTimer timer;
    timer.start();
    check(writeTrace(path, footerOffset), "generate long synthetic checksummed raw trace");
    const auto bytes = QFileInfo(path).size();
    std::fprintf(stderr, "LONG file bytes %lld rows %d generate ms %lld\n", (long long)bytes, Count,
                 (long long)timer.elapsed());
    check(bytes > 64LL * 1024 * 1024 && Count > 150000, "fixture genuinely exceeds both former replay caps");
    QString error;
    int polls = 0;
    const auto cancelled = EventHub::prepareReplay(path, &error, [&] { return ++polls > 20; });
    check(!cancelled && error.contains("cancel", Qt::CaseInsensitive), "cancel before validation completes");
    QElapsedTimer open;
    open.start();
    std::atomic<qint64> progress{0};
    auto prepared = std::async(std::launch::async, [&] {
        return EventHub::prepareReplay(path, &error, {}, [&](qint64 done, qint64) { progress.store(done); });
    });
    const auto archive = prepared.get();
    std::fprintf(stderr, "LONG strict prepare ms %lld\n", (long long)open.elapsed());
    check(bool(archive) && progress.load() == bytes, "worker prepares strict archive and exact progress");
    if (!archive) {
        std::fprintf(stderr, "%s\n", qPrintable(error));
        return 2;
    }
    EventHub hub;
    timer.restart();
    check(hub.installPreparedReplay(archive, &error) && hub.replayMode() && hub.replayArchive() == archive &&
              exactSlice(hub, Count - 25000, Count),
          "install prepared EOF suffix exact, independent of file size");
    std::fprintf(stderr, "LONG install ms %lld\n", (long long)timer.elapsed());
    check(hub.health().ingressDropped == 3 && hub.health().displayDropped == 5 &&
              hub.health().recordDropped == 7,
          "preserve independent audit counters");
    const qint64 mid = stamp(Count / 2) - stamp(0);
    timer.restart();
    auto future =
        std::async(std::launch::async, [&] { return EventHub::prepareReplaySeek(archive, mid, &error); });
    const auto ready = future.get();
    const int middleEnd = (Count / 2 / 3 + 1) * 3;
    check(ready && hub.applyPreparedReplaySeek(ready, &error) &&
              exactSlice(hub, middleEnd - 25000, middleEnd),
          "asynchronous midpoint seek exact equal-time bounded suffix");
    std::fprintf(stderr, "LONG mid seek prepare+install ms %lld\n", (long long)timer.elapsed());
    check(!EventHub::prepareReplaySeek(archive, mid, &error, [] { return true; }),
          "cancel seek without changing installed scene");
    check(exactSlice(hub, middleEnd - 25000, middleEnd), "cancelled seek preserves scene");
    const auto oldest = EventHub::prepareReplaySeek(archive, 0, &error);
    check(oldest && hub.applyPreparedReplaySeek(oldest, &error) && exactSlice(hub, 0, 3),
          "oldest equal-time source sequence and exact bytes restored");
    hub.setTxArmed(true);
    CanPacket tx;
    tx.id = 0x321;
    tx.data = QByteArray(8, 0);
    check(!hub.txArmed() && !hub.enqueueCan("CAN0", tx, &error) &&
              !hub.startRecording(temp.filePath("must-not-create"), &error),
          "real or mock TX/record cannot be enabled in indexed replay");
    check(hub.exportWindow(temp.filePath("oldest.rdl"), stamp(0), 0, 0, &error),
          "raw export streams historically aged-out exact range");
    EventHub slice;
    check(slice.loadReplay(temp.filePath("oldest.rdl"), &error) && exactSlice(slice, 0, 3),
          "reopen exported raw window and compare exact identity");
    timer.restart();
    check(hub.exportCsv(temp.filePath("complete.csv"), &error),
          "stream full CSV independent of current view");
    QFile csv(temp.filePath("complete.csv"));
    quint64 csvLines = 0;
    if (csv.open(QIODevice::ReadOnly))
        while (!csv.atEnd()) {
            csv.readLine();
            ++csvLines;
        }
    check(csvLines == Count + 1, "complete CSV has every event plus header");
    std::fprintf(stderr, "LONG export+line verification ms %lld\n", (long long)timer.elapsed());
    check(!EventHub::recoverPrefix(path, temp.filePath("not-needed.rdl"), nullptr, &error),
          "refuse recovery of already complete valid trace");
    const auto interrupted = temp.filePath("interrupted.rdl");
    const auto recovered = temp.filePath("recovered.rdl");
    QFile copy(path);
    check(copy.copy(interrupted), "copy synthetic trace to independent recovery fixture");
    QFile cut(interrupted);
    const bool truncated = cut.open(QIODevice::ReadWrite) && cut.resize(footerOffset);
    cut.close();
    check(truncated && QFileInfo(interrupted).size() > 64LL * 1024 * 1024,
          "simulate interruption above old file cap");
    timer.restart();
    RecoveryResult rr;
    check(EventHub::recoverPrefix(interrupted, recovered, &rr, &error) && rr.eventCount == Count &&
              rr.prefixBytes > 64LL * 1024 * 1024,
          "stream two-pass recovery without whole prefix memory");
    check(exactPrefixCopy(interrupted, recovered, rr.prefixBytes),
          "derived recovery retains exact prefix bytes");
    std::fprintf(stderr, "LONG recovery+byte verification ms %lld\n", (long long)timer.elapsed());
    EventHub restored;
    check(restored.loadReplay(recovered, &error) && exactSlice(restored, Count - 25000, Count) &&
              restored.replayConfig()["recovery"].toObject()["originalLossUnknown"].toBool(),
          "large recovered prefix reopens; unknown original losses disclosed");
    check(!hub.applyPreparedReplaySeek(EventHub::prepareReplaySeek(restored.replayArchive(), 0, &error),
                                       &error),
          "stale seek from another archive rejected");
    check(changeFirstBlock(path), "mutate indexed block preserving file size and mtime");
    check(!hub.exportCsv(temp.filePath("tampered.csv"), &error) &&
              !QFileInfo::exists(temp.filePath("tampered.csv")) &&
              error.contains("block", Qt::CaseInsensitive),
          "stream export detects changed block and removes only its incomplete output");
    check(!hub.applyPreparedReplaySeek(oldest, &error) && !hub.replayArchive() && hub.replayMode() &&
              !hub.txArmed() && hub.snapshot().isEmpty(),
          "prepared stale block reverified at apply; fail-closed replay lock and clear evidence");
    hub.leaveReplay();
    check(!hub.replayMode(), "explicit exit from invalidated replay");
    std::fprintf(stderr, "LONG test result %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
