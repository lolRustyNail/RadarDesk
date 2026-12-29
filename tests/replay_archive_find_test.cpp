// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "core/replay_search_acceleration.h"
#include "tests/archive_find_fixture.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <future>

using namespace rd;
namespace fx = rd::archive_find_fixture;
using Status = EventHub::ReplayMatchStatus;
using Direction = EventHub::ReplayMatchDirection;
using Query = EventHub::ReplayCanQuery;
using Result = EventHub::ReplayCanSearchResultPtr;
namespace {
int failures = 0;
bool check(bool good, const char *name) {
    std::fprintf(stderr, "%s %s\n", good ? "PASS" : "FAIL", name);
    if (!good) ++failures;
    return good;
}
bool found(const Result &r, int i, const EventHub::ReplayArchivePtr &a) {
    return r && r->status == Status::Found && r->archive == a &&
           r->match.index == quint64(i) && r->match.seq == fx::seq(i) &&
           r->match.relativeNs == fx::stamp(i) - fx::StartNs && r->match.channel == "CAN0" &&
           r->match.can.id == 0x321 && !r->match.can.extended &&
           r->match.can.fd == (i == 512 || i == 26000) && r->match.can.brs == r->match.can.fd &&
           r->match.tx == (i == 512 || i == fx::Count - 1) && r->match.can.data == fx::hitData(i);
}
bool hasStatus(const Result &r, Status status, quint64 examined) {
    return r && r->status == status && r->examined == examined && !r->match.seq;
}
// Native byte-limited index blocks with only UART rows. Even a query
// guaranteed not to match these blocks must verify their raw SHA before
// reporting any later CAN hit or an honest negative.
constexpr int UartPrefix = 24;
constexpr int UartThenCanCount = UartPrefix + 3;
bool writeUartThenCan(const QString &path, int count = UartThenCanCount, int largeUartRows = UartPrefix) {
    const int prefix = count - 3;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    const auto header = fx::line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    if (f.write(header) != header.size()) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto large = QString::fromLatin1(QByteArray(64 * 1024, 'x').toBase64());
    for (int i = 0; i < count; ++i) {
        QJsonObject row = fx::event(1);
        row["seq"] = QString::number(fx::seq(i));
        row["sourceSeq"] = QString::number(i + 1);
        row["monoNs"] = QString::number(fx::stamp(i));
        row["captureMonoNs"] = QString::number(fx::stamp(i));
        if (i < prefix) {
            row["serial"] = true;
            row["data64"] = i < largeUartRows ? large : QStringLiteral("eA==");
            for (auto key : {"id", "fd", "extended", "brs"}) row.remove(QString::fromLatin1(key));
        } else if (i == prefix + 1) {
            row["extended"] = true; // same numeric ID and payload, wrong IDE
        } else if (i == prefix + 2) {
            row["channel"] = "CAN1"; // same numeric ID and payload, wrong channel
        }
        const auto bytes = fx::line(row);
        if (f.write(bytes) != bytes.size()) return false;
        hash.addData(bytes);
    }
    const auto footer = fx::line({{"type", "footer"}, {"count", QString::number(count)},
        {"dropped", "0"}, {"sha256", QString::fromLatin1(hash.result().toHex())}});
    return f.write(footer) == footer.size() && f.flush();
}
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    QString why;
    Query q;
    namespace acceleration = rd::replay_search_acceleration;
    check(!acceleration::eligibleNative(0, acceleration::MinNativeBytes) &&
          !acceleration::eligibleNative(3, acceleration::MinNativeBytes) &&
          !acceleration::eligibleNative(1, acceleration::MinNativeBytes - 1) &&
          !acceleration::eligibleNative(2, acceleration::MinNativeBytes - 1) &&
          acceleration::eligibleNative(1, acceleration::MinNativeBytes) &&
          acceleration::eligibleNative(2, acceleration::MinNativeBytes),
          "fixed native-only 64 MiB construction gate; small/ASC/unsupported never eligible");
    check(!acceleration::worthwhileCoverage(acceleration::MinRangeRows - 1, acceleration::MinRangeRows - 1) &&
          !acceleration::worthwhileCoverage(acceleration::MinRangeRows, acceleration::MinNegativeRows - 1) &&
          acceleration::worthwhileCoverage(acceleration::MinRangeRows, acceleration::MinNegativeRows) &&
          !acceleration::worthwhileCoverage(acceleration::MinRangeRows + 1, acceleration::MinNegativeRows) &&
          acceleration::worthwhileCoverage(acceleration::MinRangeRows + 1, acceleration::MinNegativeRows + 1) &&
          !acceleration::worthwhileCoverage(acceleration::MinRangeRows, acceleration::MinRangeRows + 1),
          "fixed minimum range and half-coverage gate, including exact/odd boundaries");
    acceleration::CanFingerprint fingerprint;
    const auto maxHash = acceleration::CanFingerprint::keyHash("CAN1", 0x1fffffff, true);
    check(!fingerprint.mayContain(maxHash), "new complete native all-UART summary is a definite negative");
    fingerprint.observe("CAN1", 0x1fffffff, true);
    fingerprint.observe("CAN0", 0, false);
    check(fingerprint.mayContain(maxHash) &&
          fingerprint.mayContain(acceleration::CanFingerprint::keyHash("CAN0", 0, false)),
          "observed exact full-range keys always remain possible candidates");
    check(EventHub::parseReplayCanQuery("CAN0", "801", false, "12 ?? 34", &q, &why) &&
          q.id == 0x321 && q.payload == QVector<int>({0x12, -1, 0x34}), "strict decimal ID and whole-byte wildcard query");
    Query compact;
    check(EventHub::parseReplayCanQuery("CAN0", "0X321", false, "12??34", &compact, &why) &&
          compact.payload == q.payload && compact.id == q.id, "compact HEX pattern agrees with separated bytes");
    for (const auto &id : {QString(), QStringLiteral("321x"), QStringLiteral("0x321,0x322"),
                           QStringLiteral("0x800"), QStringLiteral("-1"), QStringLiteral("0x1FFFFFFF")})
        check(!EventHub::parseReplayCanQuery("CAN0", id, false, {}, &compact, &why), "invalid or nonexact standard identifier rejected");
    for (const auto &pattern : {QStringLiteral("A B"), QStringLiteral("12 ? 34"), QStringLiteral("GG"),
                                QStringLiteral("??A"), QString(130, 'A'), QString(513, 'A')})
        check(!EventHub::parseReplayCanQuery("CAN0", "0x321", false, pattern, &compact, &why), "bad or oversized payload pattern rejected");
    check(!EventHub::parseReplayCanQuery("COM7", "0x321", false, {}, &compact, &why) &&
          EventHub::parseReplayCanQuery("CAN1", "0x1FFFFFFF", true, {}, &compact, &why), "CAN type and extended range enforced");

    const auto path = temp.filePath("long-mixed-find.jsonl");
    EventHub hub;
    if (!check(temp.isValid() && fx::writeMixed(path) && hub.loadReplay(path, &why), "write and strictly open long synthetic mixed archive")) return 1;
    const auto archive = hub.replayArchive();
    const auto original = fx::hashFile(path);
    const auto snapshot = hub.snapshot();
    const auto cursor = hub.replayCursorIndex();
    const auto position = hub.replayPositionNs();
    check(archive && !original.isEmpty() && hub.replayArchiveEventCount() == fx::Count && cursor == fx::Count &&
          snapshot.size() <= 25000 && !snapshot.isEmpty() && snapshot.first().seq > fx::seq(1),
          "early matches are outside the actual bounded EOF history");
    check(hub.replaySources().can == QStringList({"CAN0", "CAN1"}) && hub.replaySources().uart.contains("CAN0"),
          "whole archive sources distinguish same-name UART/CAN");
    int batches = 0, resets = 0, tx = 0;
    QObject::connect(&hub, &EventHub::eventBatch, [&](const QVector<RawEvent> &) { ++batches; });
    QObject::connect(&hub, &EventHub::reset, [&] { ++resets; });
    QObject::connect(&hub, &EventHub::physicalCanTxRequested, [&](quint64, const QString &, const CanPacket &) { ++tx; });
    const auto search = [&](quint64 begin, quint64 end, Direction d) { return EventHub::findReplayCan(archive, q, begin, end, d); };
    const auto first = std::async(std::launch::async, [&] { return search(0, fx::Count, Direction::Next); }).get();
    check(found(first, 1, archive) && first->examined == 2, "worker finds early exact hit without loading whole archive into memory");
    check(found(search(2, fx::Count, Direction::Next), 511, archive) &&
          found(search(512, fx::Count, Direction::Next), 512, archive), "next excludes prior index and crosses block boundary at identical timestamp");
    check(found(search(513, 29999, Direction::Previous), 26000, archive) &&
          found(search(0, 512, Direction::Previous), 511, archive) &&
          found(search(0, 511, Direction::Previous), 1, archive), "previous visits exact ordinals backwards, including >25000 equal-time records");
    check(found(search(29999, 30000, Direction::Next), 29999, archive) &&
          found(search(30000, fx::Count, Direction::Next), fx::Count - 1, archive) &&
          found(search(0, fx::Count, Direction::Previous), fx::Count - 1, archive), "single-record and EOF bounds are exact");
    check(hasStatus(search(0, 1, Direction::Previous), Status::NotFound, 1) &&
          hasStatus(search(0, 0, Direction::Previous), Status::NotFound, 0) &&
          hasStatus(search(fx::Count, fx::Count, Direction::Next), Status::NotFound, 0), "empty or exhausted range does not wrap or substitute a frame");
    Query other = q;
    other.channel = "CAN1";
    auto cross = EventHub::findReplayCan(archive, other, 0, 2, Direction::Next);
    other.channel = "CAN0"; other.extended = true;
    auto ext = EventHub::findReplayCan(archive, other, 3, 7, Direction::Next);
    check(cross && cross->status == Status::Found && cross->match.index == 0 && cross->match.channel == "CAN1" &&
          ext && ext->status == Status::Found && ext->match.index == 6 && ext->match.can.extended &&
          hasStatus(search(2, 5, Direction::Next), Status::NotFound, 3), "same ID/bytes in other channel, extended frame or UART cannot satisfy CAN0 standard query");
    Query zero{"CAN0", 0x777, false, {}};
    const auto zeroDlc = EventHub::findReplayCan(archive, zero, 777, 778, Direction::Next);
    zero.payload = {-1};
    check(zeroDlc && zeroDlc->status == Status::Found && zeroDlc->match.can.data.isEmpty() &&
          hasStatus(EventHub::findReplayCan(archive, zero, 777, 778, Direction::Next), Status::NotFound, 1), "zero-DLC matches empty pattern but not a one-byte wildcard");
    Query maxPayload{"CAN0", 0x1fffffff, true, QVector<int>(64, 0xab)};
    auto longest = EventHub::findReplayCan(archive, maxPayload, 888, 889, Direction::Next);
    check(longest && longest->status == Status::Found && longest->match.can.data.size() == 64,
          "exact maximum extended identifier and full 64-byte FD payload");
    maxPayload.payload.append(0xab);
    check(hasStatus(EventHub::findReplayCan(archive, maxPayload, 888, 889, Direction::Next), Status::InvalidQuery, 0), "core rejects overlong byte query independent of widgets");
    Query wrong = q; wrong.payload = {256};
    check(hasStatus(EventHub::findReplayCan(archive, wrong, 0, 1, Direction::Next), Status::InvalidQuery, 0) &&
          hasStatus(search(2, 1, Direction::Previous), Status::InvalidQuery, 0) &&
          hasStatus(search(0, fx::Count + 1, Direction::Next), Status::InvalidQuery, 0) &&
          hasStatus(EventHub::findReplayCan({}, q, 0, 0, Direction::Next), Status::InvalidQuery, 0), "invalid range/query/archive is not an archive read error");
    Query absent{"CAN0", 0x555, false, {}};
    qint64 progress = -1;
    bool cancel = false, monotonic = true;
    auto cancelled = EventHub::findReplayCan(archive, absent, 0, fx::Count, Direction::Next,
        [&] { return cancel; }, [&](qint64 done, qint64 total) { monotonic &= done >= progress && done <= total && total == fx::Count; progress = done; if (done > 0) cancel = true; });
    check(cancelled && cancelled->status == Status::Cancelled && !cancelled->match.seq && monotonic &&
          progress > 0 && progress <= 512 && cancelled->examined == quint64(progress), "cooperative cancel stops at verified block, not after a full file scan");
    check(hasStatus(EventHub::findReplayCan(archive, absent, 0, fx::Count, Direction::Previous, [] { return true; }),
                    Status::Cancelled, 0), "pre-cancelled backward search reads no records");
    cancel = false;
    auto cancelledHit = EventHub::findReplayCan(archive, q, 0, 2, Direction::Next, [&] { return cancel; },
        [&](qint64 done, qint64) { if (done) cancel = true; });
    check(hasStatus(cancelledHit, Status::Cancelled, 2), "cancellation on candidate progress never exposes speculative hit");
    auto noHit = EventHub::findReplayCan(archive, absent, 0, fx::Count, Direction::Previous);
    check(hasStatus(noHit, Status::NotFound, fx::Count), "complete no-match scans all requested records with an honest negative result");
    check(hub.replayArchive() == archive && hub.replayCursorIndex() == cursor && hub.replayPositionNs() == position &&
          !snapshot.isEmpty() && hub.snapshot().size() == snapshot.size() && hub.snapshot().first().seq == snapshot.first().seq &&
          hub.snapshot().last().seq == snapshot.last().seq && !batches && !resets && !tx && !hub.txArmed() &&
          !hub.externalCanActive() && !hub.replayPlaying() && fx::hashFile(path) == original,
          "search, no-match, invalid input and cancel never seek, emit traffic, mutate archive or authorize TX");
    hub.seekReplay(0);
    const auto early = hub.snapshot();
    check(hub.replayCursorIndex() == 1 && early.size() == 1 && early.first().seq == fx::seq(0) &&
          found(search(1, fx::Count, Direction::Next), 1, archive) && hub.replayCursorIndex() == 1,
          "whole-file search is independent of the actual sought bounded window");

    const auto legacy = temp.filePath("legacy-only-can.jsonl");
    if (!check(fx::writeLegacy(legacy, false) && hub.loadReplay(legacy, &why), "open valid legacy schema1 CAN archive")) return 1;
    const auto replacement = hub.replayArchive();
    auto legacyHit = EventHub::findReplayCan(replacement, q, 0, 1, Direction::Next);
    check(legacyHit && legacyHit->status == Status::Found && legacyHit->match.seq == 77 && legacyHit->match.index == 0 &&
          first->archive != replacement, "legacy match remains exact and previous result token cannot belong to new archive");
    check(hasStatus(EventHub::findReplayCan(replacement, absent, 0, 1, Direction::Next),
                    Status::NotFound, 1),
          "strictly parsed native schema1 exact absent ID retains honest negative count");
    hub.rejectPreparedReplayRead(archive, "old search read error");
    check(hub.replayArchive() == replacement && !hub.txArmed(), "stale read failure does not invalidate current archive");
    const auto serial = temp.filePath("legacy-uart.jsonl");
    check(fx::writeLegacy(serial, true) && hub.loadReplay(serial, &why) && hub.replaySources().can.isEmpty() &&
          hasStatus(EventHub::findReplayCan(hub.replayArchive(), q, 0, 1, Direction::Next), Status::InvalidQuery, 0),
          "UART alias CAN0 and unobserved CAN declarations never become CAN query sources");

    const auto negativeBlocks = temp.filePath("uart-then-can.jsonl");
    const auto negativeArchive = writeUartThenCan(negativeBlocks)
        ? EventHub::prepareReplay(negativeBlocks, &why) : EventHub::ReplayArchivePtr{};
    if (!check(bool(negativeArchive), "verify byte-limited all-UART initial blocks and later CAN rows"))
        return 1;
    for (auto d : {Direction::Next, Direction::Previous}) {
        qint64 lastProgress = -1;
        bool honestProgress = true;
        const auto negative = EventHub::findReplayCan(negativeArchive, q, 3, 21, d, {},
            [&](qint64 done, qint64 total) {
                honestProgress &= done >= lastProgress && done <= total && total == 18;
                lastProgress = done;
            });
        check(hasStatus(negative, Status::NotFound, 18) && honestProgress && lastProgress == 18,
              "verified partial negative ranges straddling byte-limited blocks keep exact progress/count");
    }
    const auto afterUart = EventHub::findReplayCan(negativeArchive, q, 0, UartThenCanCount, Direction::Next);
    const auto beforeWrongSource = EventHub::findReplayCan(negativeArchive, q, 0, UartThenCanCount, Direction::Previous);
    check(afterUart && beforeWrongSource && afterUart->status == Status::Found &&
          beforeWrongSource->status == Status::Found && afterUart->match.index == UartPrefix &&
          beforeWrongSource->match.index == UartPrefix && afterUart->examined == UartPrefix + 1 &&
          beforeWrongSource->examined == 3 && afterUart->match.seq == fx::seq(UartPrefix) &&
          afterUart->match.can.data == fx::hitData(1),
          "skip no-candidate UART blocks logically, retain exact hit/channel/IDE in both directions");
    int cancelChecks = 0;
    const auto midBlockCancel = EventHub::findReplayCan(negativeArchive, q, 0, UartPrefix,
        Direction::Next, [&] { return ++cancelChecks >= 5; });
    check(hasStatus(midBlockCancel, Status::Cancelled, 2) && cancelChecks == 5,
          "per-row cooperative cancellation still applies to verified negative blocks");
    // Positive fingerprint bits can collide, even for unrelated channels and
    // IDE formats. Actual predicate checks must always decide the final result.
    bool exactNegatives = true;
    for (quint32 id = 0x500; id < 0x540; ++id) {
        Query noCandidate{"CAN0", id, false, {}};
        exactNegatives &= hasStatus(EventHub::findReplayCan(negativeArchive, noCandidate, UartPrefix,
                                                           UartThenCanCount, Direction::Next), Status::NotFound, 3);
    }
    check(exactNegatives, "64 distinct absent IDs never falsely match another native row");
    if (!check(fx::corruptFirstBlock(negativeBlocks),
               "alter same-size/same-mtime byte-limited block with no CAN candidates")) return 1;
    const auto damagedNegative = EventHub::findReplayCan(negativeArchive, q, 0, UartThenCanCount, Direction::Next);
    const auto damagedReverse = EventHub::findReplayCan(negativeArchive, absent, 0, UartThenCanCount, Direction::Previous);
    const auto damagedPartial = EventHub::findReplayCan(negativeArchive, q, 0, 1, Direction::Previous);
    check(hasStatus(damagedNegative, Status::ReadFailure, 0) && damagedReverse &&
          damagedReverse->status == Status::ReadFailure && !damagedReverse->match.seq &&
          hasStatus(damagedPartial, Status::ReadFailure, 0),
          "hash mismatch in zero-CAN block catches corruption before a later hit or negative result");

    // Deliberately meet both preregistered activation thresholds. The first
    // 768 UART rows alone are >64 MiB with native metadata; all but the last
    // three logical events are UART, so >50% of the real query range is
    // guaranteed negative independent of fingerprint collisions.
    constexpr int EligibleRows = 73728;
    constexpr int EligiblePrefix = EligibleRows - 3;
    const auto eligiblePath = temp.filePath("large-eligible-negative-blocks.jsonl");
    const auto eligibleArchive = writeUartThenCan(eligiblePath, EligibleRows, 768)
        ? EventHub::prepareReplay(eligiblePath, &why) : EventHub::ReplayArchivePtr{};
    if (!check(bool(eligibleArchive) && QFileInfo(eligiblePath).size() >= acceleration::MinNativeBytes &&
               acceleration::worthwhileCoverage(EligibleRows, EligiblePrefix - 512),
               "strictly verified >64 MiB / 73728 rows with definitely negative byte-limited blocks"))
        return 1;
    const auto eligibleHit = EventHub::findReplayCan(eligibleArchive, q, 0, EligibleRows, Direction::Next);
    const auto eligibleReverse = EventHub::findReplayCan(eligibleArchive, q, 0, EligibleRows, Direction::Previous);
    check(eligibleHit && eligibleReverse && eligibleHit->status == Status::Found &&
          eligibleReverse->status == Status::Found && eligibleHit->match.index == EligiblePrefix &&
          eligibleReverse->match.index == EligiblePrefix && eligibleHit->match.seq == fx::seq(EligiblePrefix) &&
          eligibleHit->match.can.data == fx::hitData(1) && eligibleHit->examined == EligiblePrefix + 1 &&
          eligibleReverse->examined == 3,
          "eligible sparse exact hit crosses verified negative blocks and wrong IDE/source, preserving order/count");
    for (auto d : {Direction::Next, Direction::Previous}) {
        qint64 progressRows = -1;
        bool truthful = true;
        const auto partial = EventHub::findReplayCan(eligibleArchive, q, 3, 3 + acceleration::MinRangeRows,
            d, {}, [&](qint64 done, qint64 total) {
                truthful &= total == qint64(acceleration::MinRangeRows) && done >= progressRows && done <= total;
                progressRows = done;
            });
        check(hasStatus(partial, Status::NotFound, acceleration::MinRangeRows) && truthful &&
              progressRows == qint64(acceleration::MinRangeRows),
              "eligible partial negative range retains every checked ordinal and monotonic progress in each direction");
    }
    int eligibleCancelChecks = 0;
    const auto eligibleCancel = EventHub::findReplayCan(eligibleArchive, q, 0, EligibleRows, Direction::Next,
        [&] { return ++eligibleCancelChecks >= 5; });
    check(hasStatus(eligibleCancel, Status::Cancelled, 2) && eligibleCancelChecks == 5,
          "eligible route decision adds no cancel callback and preserves within-negative-block cancellation");
    const auto eligibleMiss = EventHub::findReplayCan(eligibleArchive, absent, 0, EligibleRows, Direction::Next);
    check(hasStatus(eligibleMiss, Status::NotFound, EligibleRows),
          "eligible complete miss counts every CAN/UART logical row");
    if (!check(fx::corruptFirstBlock(eligiblePath),
               "alter same size/mtime in a guaranteed negative block of the eligible archive")) return 1;
    const auto eligibleBad = EventHub::findReplayCan(eligibleArchive, q, 0, EligibleRows, Direction::Next);
    const auto eligibleBadReverse = EventHub::findReplayCan(eligibleArchive, absent, 0, EligibleRows,
                                                            Direction::Previous);
    const auto eligibleBadPartial = EventHub::findReplayCan(eligibleArchive, q, 3,
        3 + acceleration::MinRangeRows, Direction::Next);
    check(hasStatus(eligibleBad, Status::ReadFailure, 0) &&
          eligibleBadReverse && eligibleBadReverse->status == Status::ReadFailure &&
          !eligibleBadReverse->match.seq && eligibleBadReverse->examined < EligibleRows &&
          hasStatus(eligibleBadPartial, Status::ReadFailure, 0),
          "eligible sparse route still detects corrupt negative raw SHA in forward, backward and partial scans");

    const auto damaged = temp.filePath("damaged-separate-copy.jsonl");
    if (!check(QFile::copy(path, damaged) && hub.loadReplay(damaged, &why) && fx::corruptFirstBlock(damaged),
               "mutate separate synthetic copy preserving original size/mtime after strict open")) return 1;
    const auto damagedArchive = hub.replayArchive();
    const auto bad = EventHub::findReplayCan(damagedArchive, q, 0, 2, Direction::Next);
    check(bad && bad->status == Status::ReadFailure && !bad->match.seq && bad->error.contains("changed"),
          "lazy search verifies byte SHA and rejects same-size/same-mtime corrupted block");
    if (bad) hub.rejectPreparedReplayRead(damagedArchive, bad->error);
    check(hub.replayMode() && !hub.replayArchive() && !hub.txArmed() && hub.snapshot().isEmpty() &&
          !tx && fx::hashFile(path) == original, "actual read failure invalidates only current replay and stays TX locked; original bytes remain identical");
    std::fprintf(stderr, "ARCHIVE CAN FIND: %d failures\n", failures);
    return failures ? 1 : 0;
}
