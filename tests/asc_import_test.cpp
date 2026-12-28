// SPDX-License-Identifier: MIT
#include "core/asc_import.h"
#include "core/session_catalog.h"
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <array>
namespace {
bool put(const QString &path, const QByteArray &b) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(b) == b.size();
}
QByteArray readFile(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
} // namespace
int main(int argc, char **argv) {
    using namespace rd;
    QCoreApplication app(argc, argv);
    QString why;
    int n = 0;
    bool ok = true;
    const auto ck = [&](bool v, const QString &why) {
        ++n;
        ok &= v;
        qInfo().noquote() << (v ? "PASS" : "FAIL") << why;
        return v;
    };
    const QByteArray header = "base hex timestamps absolute\n", good = "1.123456789 1 123 Rx d 2 0A FF\n";
    asc::ReadResult out;
    const QByteArray pre = QByteArray::fromHex("efbbbf") +
                           "date text-not-used-as-a-clock\r\n// note\r\nbase hex timestamps absolute\r\n";
    if (!ck(asc::read(pre + good + "1.123456789 2 123x Tx d 0", out, &why) && out.rows.size() == 2,
            "BOM, CRLF, last line without newline and equal ns"))
        return 1;
    const auto r = out.rows[0].event, s = out.rows[1].event;
    ck(r.monoNs == 1123456789 && r.captureMonoNs == -1 && r.deviceTimestampNs == -1 && s.monoNs == r.monoNs &&
           r.seq == 1 && s.seq == 2,
       "integer nanoseconds, no invented UTC or hardware timestamp");
    ck(!r.can.fd && !r.can.extended && s.can.extended && r.can.id == s.can.id && r.channel == "CAN0" &&
           s.channel == "CAN1" && r.sourceKey == "asc/ch1/rx" && s.sourceKey == "asc/ch2/tx" &&
           r.sourceSeq == 1 && s.sourceSeq == 1 && r.can.data == QByteArray::fromHex("0aff") && !r.tx &&
           s.tx && s.can.data.isEmpty(),
       "same ID and equal time retain different channel, IDE, archived direction, source and bytes");
    ck(r.note.contains(QStringLiteral("行 4")) && out.comments == 1 &&
           out.dateText == "text-not-used-as-a-clock",
       "retains original ASC ordinal, mapping, note and uninterpreted date text");
    const auto py = readFile("tests/data/asc/python-can-4.6.1-synthetic.asc");
    if (!ck(!py.isEmpty() && asc::read(py, out, &why) && out.rows.size() == 5 && out.can == 2 && out.fd == 3,
            "independent python-can 4.6.1 ASCWriter golden data"))
        return 1;
    const auto &r4 = out.rows[3].event, &r5 = out.rows[4].event;
    QByteArray payload;
    for (int i = 0; i < 64; ++i)
        payload += char(i);
    ck(r4.can.fd && r4.can.esi && r4.can.brs && r4.tx && r4.can.data == payload.left(12) &&
           r4.channel == "CAN1" && r4.can.id == 0x123 && r4.monoNs == 375000000 && r5.can.fd && r5.can.brs &&
           !r5.can.esi && r5.can.extended && !r5.tx && r5.can.id == 0x1abc123 && r5.can.data == payload &&
           r5.monoNs == 500000000 && out.rows[2].event.can.fd && out.rows[2].event.can.data.isEmpty() &&
           out.rows[1].event.tx,
       "golden exact FD flags, original times, 0/12/64 payload, plus historic Tx");
    // All 16 legal FD DLC values with the exact original flags and no hidden padding.
    for (int length : {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64}) {
        auto d = payload.left(length).toHex(' ').toUpper();
        auto msg = "0.0 CANFD 2 Rx 1FFFFFFFx 0 1 " + QByteArray::number(dlcForLen(length), 16) + ' ' +
                   QByteArray::number(length) + ' ' + d + " 0 0 5000 0 0 0 0 0\n";
        ck(asc::read(header + msg, out, &why) && out.rows[0].event.can.data == payload.left(length) &&
               out.rows[0].event.can.esi && !out.rows[0].event.can.brs,
           "FD length " + QString::number(length));
    }
    const auto badrow = [&](const QByteArray &text, int line) {
        const auto prev = out.rows.size();
        return !asc::read(text, out, &why) && out.rows.size() == prev &&
               why.contains(QStringLiteral("第 %1 行").arg(line));
    };
    for (const QByteArray &row : QList<QByteArray>{"0.01 1 123 Rx d 1 01",
                                                   "1.3 0 123 Rx d 0",
                                                   "1.3 3 123 Rx d 0",
                                                   "1.3 1 800 Rx d 0",
                                                   "1.3 1 20000000x Rx d 0",
                                                   "1.3 1 123 Rx r 8",
                                                   "1.3 1 ErrorFrame",
                                                   "1.3 1 123 Unknown d 0",
                                                   "1.3 1 123 Rx d 2 00",
                                                   "1.3 1 123 Rx d 0 FF",
                                                   "1.3 1 123 Rx d 1 F",
                                                   "1.3 1 123 Rx d 1 FG",
                                                   "1.3 1 123 Rx d 0 garbage",
                                                   "1.3000000000 1 123 Rx d 0",
                                                   "1e3 1 123 Rx d 0",
                                                   "-1.3 1 123 Rx d 0",
                                                   "99999999999.1 1 123 Rx d 0",
                                                   "1.3 CANFD 1 Rx 123 NAME 0 0 0 0",
                                                   "1.3 CANFD 1 Rx 123 0 1 9 11",
                                                   "1.3 CANFD 1 Rx 123 0 0 0 0 0 0 7000 0 0 0 0 0",
                                                   "1.3 CANFD 1 Rx 123 0 0 0 0 10 0 1000 0 0 0 0 0",
                                                   "1.3 CANFD 1 Rx 123 0 0 0 0",
                                                   "1.3 LIN 1 Rx 1",
                                                   "Begin Triggerblock second",
                                                   "End Triggerblock",
                                                   "base dec timestamps absolute",
                                                   QByteArray("1.3 1 123 Rx d 0") + char(0),
                                                   QByteArray(4098, 'A')})
        ck(badrow(header + good + row + '\n', 3),
           "reject whole file at original line 3: " + QString::fromLatin1(row.left(30)));
    ck(badrow("base dec timestamps absolute\n" + good, 1) &&
           badrow("base hex timestamps relative\n" + good, 1) && badrow(good, 1) &&
           badrow(header + "Begin Triggerblock one\n" + good, 3) &&
           badrow(header + "Begin Triggerblock one\n" + good + "End Triggerblock\n" + good, 5),
       "refuse unknown base, time basis, unclosed/repeated block or payload after block");
    ck(badrow(QByteArray(asc::MaxBytes + 1, ' '), 1), "reject over 16 MiB before parsing");
    ck(badrow(header + good.repeated(asc::MaxRows + 1), asc::MaxRows + 2),
       "reject >50,000 frames instead of loading truncated archive");
    ck(!asc::read(header + good, out, &why, [] { return true; }) && why.contains(QStringLiteral("取消")),
       "cancel does not install partial data");
    QTemporaryDir tmp;
    const auto longPath = tmp.filePath("synthetic-long.asc"), broken = tmp.filePath("broken.asc");
    QByteArray many = header;
    constexpr int total = 30010;
    for (int i = 0; i < total; ++i) {
        const int ch = (i % 2) + 1;
        many += "10." + QByteArray::number(i).rightJustified(9, '0') + ' ' + QByteArray::number(ch) + ' ' +
                (i == 0 ? "132" : "123") +
                (i == 0 ? " Rx d 2 AB CD" : (i % 2 ? " Tx d 1 2A" : " Rx d 1 22")) + '\n';
        if (i % 256 == 255)
            many += "// byte range of indexed metadata\n";
    }
    EventHub hub;
    int actualTx = 0;
    QObject::connect(&hub, &EventHub::physicalCanTxRequested, [&] { ++actualTx; });
    if (!ck(tmp.isValid() && put(longPath, many) && put(broken, header + good + "1.4 1 ErrorFrame\n") &&
                hub.loadReplay(longPath, &why),
            "load complete 30,010-frame external archive"))
        return 1;
    const auto a = hub.replayArchive();
    ck(hub.replayCanMode() == "imported-asc" && hub.replaySources().can == QStringList({"CAN0", "CAN1"}) &&
           hub.replayArchiveEventCount() == total && hub.replayStartNs() == 10000000000LL &&
           hub.replayDurationNs() == total - 1 && hub.replayPositionNs() == total - 1 &&
           hub.snapshot().first().seq > 1 && hub.snapshot().size() <= 25000,
       "actual replay EOF, two original channels, bounded retained suffix, ns precision above 2^32");
    const auto copy = tmp.filePath("not-native.jsonl");
    ck(!hub.exportWindow(copy, 10000000000LL, 5, 5, &why) && !QFileInfo::exists(copy),
       "does not mislabel external ASC as a native fault capture");
    const auto csv = tmp.filePath("export.csv");
    ck(hub.exportCsv(csv, &why) && readFile(csv).startsWith("seq,asc_time_ns,capture_ns,device_ns"),
       "full archive CSV labels external time and does not invent capture or hardware timestamps");
    ck(!hub.txArmed() && !hub.externalCanActive() && hub.health().txDepth == 0 && actualTx == 0 &&
           readFile(longPath) == many,
       "read-only import keeps source identical and sends nothing");
    EventHub::ReplayCanQuery q;
    EventHub::parseReplayCanQuery("CAN0", "0x132", false, "AB CD", &q, &why);
    const auto found = EventHub::findReplayCan(a, q, 0, total, EventHub::ReplayMatchDirection::Next);
    ck(found && found->status == EventHub::ReplayMatchStatus::Found && found->match.seq == 1 &&
           found->match.relativeNs == 0 && found->match.index == 0 && hub.replayPositionNs() == total - 1,
       "archive lookup finds old exact frame absent from EOF history without moving the cursor");
    auto seek = EventHub::prepareReplaySeek(a, 256, &why);
    ck(seek && hub.applyPreparedReplaySeek(seek, &why) && hub.replayPositionNs() == 256 &&
           hub.snapshot().size() == 257 && hub.snapshot().last().seq == 257 &&
           hub.snapshot().last().monoNs == 10000000256LL,
       "seek across index boundary yields exact inclusive prefix and source file time");
    ck(!hub.loadReplay(broken, &why) && why.contains(QStringLiteral("第 3 行")) && hub.replayArchive() == a &&
           hub.replayPositionNs() == 256 && actualTx == 0,
       "failed replacement retains exact active archive and cursor; no partial switch");
    SessionCatalog catalog;
    QString ignored;
    ck(catalog.addSessionPath(longPath, &why) &&
           catalog.sessions().first().status == SessionStatus::ExternalAsc &&
           !catalog.sessions().first().recordDropped && !catalog.sessions().first().eventCount &&
           catalog.markValidated(longPath) && catalog.sessions().first().replayOpened &&
           !SessionCatalog::validateNewTracePath(tmp.filePath("new.asc"), &ignored, &why),
       "catalog labels external input, loss unknown; never permits recording to ASC");
    QFile changed(longPath);
    if (!ck(changed.open(QIODevice::ReadWrite) && changed.seek(many.indexOf("AB CD")) &&
                changed.write("AB EE", 5) == 5 && changed.flush(),
            "modify only synthetic fixture after indexing"))
        return 1;
    changed.close();
    auto previous = EventHub::findReplayCan(a, q, 0, total, EventHub::ReplayMatchDirection::Next);
    ck(previous && previous->status == EventHub::ReplayMatchStatus::ReadFailure,
       "changed file cannot return a cached match");
    qInfo() << "ASC IMPORT CORE" << n << (ok ? "ALL PASS" : "FAIL");
    return ok ? 0 : 1;
}
