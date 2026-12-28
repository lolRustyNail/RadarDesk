// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTemporaryDir>

using rd::EventHub;
using rd::RawEvent;
namespace fx = rd::bookmark_identity_fixture;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    QString error;
    int n = 0;
    const auto check = [&](bool result, const char *why) {
        qInfo().noquote() << (result ? "PASS" : "FAIL") << ++n << why << (!result ? error : QString{});
        return result;
    };
    if (!check(dir.isValid(), "temporary synthetic-only files"))
        return 1;
    for (bool asc : {false, true}) {
        const auto ext = asc ? ".asc" : ".jsonl";
        const auto a = dir.filePath("a" + QString(ext)), b = dir.filePath("b" + QString(ext)),
                   c = dir.filePath("copy" + QString(ext));
        if (!check(fx::put(a, fx::sample(asc, false)) && fx::put(b, fx::sample(asc, true)) &&
                       QFile::copy(a, c),
                   "three independently valid synthetic sources"))
            return 1;
        const auto aa = EventHub::prepareReplay(a, &error), bb = EventHub::prepareReplay(b, &error),
                   cc = EventHub::prepareReplay(c, &error);
        if (!check(aa && bb && cc && EventHub::replayFileSha256(aa) == fx::sha(a) &&
                       EventHub::replayFileSha256(bb) == fx::sha(b) &&
                       EventHub::replayFileSha256(cc) == fx::sha(a) && fx::sha(a) != fx::sha(b),
                   "exact original bytes including BOM, CRLF or footer; independent names remain distinct"))
            return 1;
        const auto reencoded = dir.filePath("reencoded" + QString(ext));
        auto otherBytes = fx::sample(asc, false);
        if (asc)
            otherBytes.replace("\r\n", "\n");
        else
            otherBytes.prepend(' ');
        if (!check(fx::put(reencoded, otherBytes),
                   "same events, independently valid different physical encoding"))
            return 1;
        const auto rr = EventHub::prepareReplay(reencoded, &error);
        RawEvent sameRows;
        if (!check(rr && EventHub::replayFileSha256(rr) == fx::sha(reencoded) &&
                       EventHub::replayFileSha256(rr) != EventHub::replayFileSha256(aa) &&
                       EventHub::inspectReplayEvent(rr, 2, 1000000, &sameRows, &error) &&
                       sameRows.can.id == 0x311,
                   "same parsed rows must not erase differences in original file bytes"))
            return 1;
        RawEvent row;
        if (!check(EventHub::inspectReplayEvent(aa, 2, 1000000, &row, &error) && row.can.id == 0x311 &&
                       EventHub::inspectReplayEvent(bb, 2, 1000000, &row, &error) && row.can.id == 0x711,
                   "same sequence and ns are not file identity"))
            return 1;
        if (!check(!EventHub::inspectReplayEvent(aa, 2, 1000001, &row, &error) && !error.isEmpty() &&
                       row.can.id == 0x711 && !EventHub::inspectReplayEvent(aa, 9, 1000000, &row, &error) &&
                       !EventHub::inspectReplayEvent(aa, 0, 0, &row, &error),
                   "missing event cannot replace output or silently choose nearest"))
            return 1;
        const auto hold = EventHub::replayFileSha256(aa);
        if (!check(QFile::rename(a, a + ".original") && fx::put(a, fx::bytes(b) + "\n") &&
                       !EventHub::inspectReplayEvent(aa, 2, 1000000, &row, &error) &&
                       EventHub::replayFileSha256(aa) == hold,
                   "indexed snapshot cannot inspect changed path; cached identity remains original"))
            return 1;
    }
    const auto legacy = dir.filePath("schema1.jsonl");
    if (!check(rd::archive_find_fixture::writeLegacy(legacy, false), "valid schema-1 input"))
        return 1;
    const auto la = EventHub::prepareReplay(legacy, &error);
    RawEvent found;
    if (!check(la && fx::sha(legacy) == EventHub::replayFileSha256(la) &&
                   EventHub::inspectReplayEvent(la, 77, 5, &found, &error) && found.can.id == 801,
               "schema-1 source gets original-byte identity without editing its legacy encoding"))
        return 1;
    const auto invalid = dir.filePath("invalid.jsonl");
    if (!check(fx::put(invalid, "truncated input\n") && !EventHub::prepareReplay(invalid, &error) &&
                   EventHub::replayFileSha256({}).isEmpty(),
               "invalid input yields no published archive identity"))
        return 1;
    const auto many = dir.filePath("many.jsonl");
    if (!check(rd::archive_find_fixture::writeMixed(many), "synthetic mixed 33,017-event multi-block corpus"))
        return 1;
    const auto archive = EventHub::prepareReplay(many, &error);
    if (!check(archive && EventHub::replayFileSha256(archive) == fx::sha(many),
               "complete multi-block content cached"))
        return 1;
    EventHub hub;
    if (!check(hub.installPreparedReplay(archive, &error), "install verified archive"))
        return 1;
    const auto cursor = hub.replayCursorIndex(), count = hub.totalCount();
    for (int i : {0, 1, 511, 512, 513, 26000, 30001, 33016}) {
        const auto seq = rd::archive_find_fixture::seq(i);
        const auto ns = rd::archive_find_fixture::stamp(i);
        if (!check(EventHub::inspectReplayEvent(archive, seq, ns, &found, &error) && found.seq == seq &&
                       found.monoNs == ns &&
                       !EventHub::inspectReplayEvent(archive, seq + 1, ns, &found, &error),
                   "sparse sequence and repeated timestamp across historical block bounds"))
            return 1;
    }
    if (!check(hub.totalCount() == count && hub.replayCursorIndex() == cursor && !hub.replayPlaying() &&
                   !hub.txArmed() && !hub.externalCanActive(),
               "candidate inspection did not seek/play/transmit"))
        return 1;
    hub.leaveReplay();
    const auto record = dir.filePath("writer.jsonl");
    if (!check(hub.startRecording(record, &error) && hub.finishedRecordingSha256(record).isEmpty(),
               "in-progress writer publishes no digest"))
        return 1;
    for (int i = 0; i < 4; ++i) {
        RawEvent r;
        r.channel = "CAN0";
        r.can.id = 0x310 + i;
        r.can.data = QByteArray(2, char(i));
        hub.injectMock(r);
    }
    // stopRecording flushes pending synthetic ingress and records its final footer before join.
    hub.stopRecording();
    const auto flushed = EventHub::prepareReplay(record, &error);
    if (!check(flushed && hub.finishedRecordingSha256(record) == fx::sha(record) &&
                   EventHub::replayFileSha256(flushed) == fx::sha(record) &&
                   hub.finishedRecordingSha256(record + ".nope").isEmpty() &&
                   hub.finishedRecordingSha256(dir.filePath("WRITER.jsonl")).isEmpty(),
               "finished writer/read/index independently agree on full file including final footer"))
        return 1;
    const auto next = dir.filePath("writer2.jsonl");
    if (!check(hub.startRecordingBounded(next, {}, 1048576, 2, &error) &&
                   hub.finishedRecordingSha256(record).isEmpty(),
               "new bounded recording invalidates previous finished identity"))
        return 1;
    for (int i = 0; i < 4; ++i) {
        RawEvent r;
        r.channel = "CAN0";
        r.can.id = 0x421;
        r.can.data = QByteArray(2, char(i));
        hub.injectMock(r);
    }
    hub.stopRecording();
    if (!check(!hub.recording() && EventHub::prepareReplay(next, &error) &&
                   hub.finishedRecordingSha256(next) == fx::sha(next),
               "event-limited writer publishes only its own complete file"))
        return 1;
    qInfo() << "bookmark provenance core passed" << n;
    return 0;
}
