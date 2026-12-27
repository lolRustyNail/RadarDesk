// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QTimer>
#include <deque>
#include <cstdio>
using namespace rd;
namespace {
constexpr qint64 ByteLimit = 24LL * 1024 * 1024;
constexpr int CountLimit = 25000;
int failures = 0;
void check(bool ok, const char *name) {
    std::fprintf(stderr, "%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
}
struct Spec {
    quint64 seq;
    qint64 ns, bytes;
    int length;
    char fill;
    bool tx;
};
QByteArray line(const QJsonObject &obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}
QVector<Spec> generate(const QString &path, int count, bool large) {
    QFile f(path);
    QVector<Spec> specs;
    if (!f.open(QIODevice::WriteOnly))
        return specs;
    const auto head = line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    if (f.write(head) != head.size())
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int i = 0; i < count; i++) {
        // Equal-length aliases keep the existing exact FIFO byte oracle; the
        // first/last-only UARTs exercise manifest stability at the 24 MiB cap.
        const QString channel = large ? (i==0 ? QStringLiteral("COM1") : i+1==count ? QStringLiteral("COM9") : QStringLiteral("COM7"))
                                      : QStringLiteral("CAN0");
        const QString source = QStringLiteral("synthetic/replay-fixture");
        const QString note = QStringLiteral("SYNTHETIC");
        Spec s{quint64(i) * 2 + 1,
               1000000LL + qint64(i / 3) * 1000000LL,
               0,
               large ? (i % 2 ? 32000 : 64000) : 8,
               char(i % 251),
               !large && i % 29 == 0};
        const QByteArray data(s.length, s.fill);
        s.bytes = 256LL + s.length + 2LL * (source.size() + channel.size() + note.size());
        QJsonObject e{{"type", "event"},
                      {"seq", QString::number(s.seq)},
                      {"monoNs", QString::number(s.ns)},
                      {"captureMonoNs", QString::number(s.ns)},
                      {"deviceTimestampNs", "-1"},
                      {"channel", channel},
                      {"sourceKey", source},
                      {"sourceSeq", QString::number(i + 1)},
                      {"epoch", "1"},
                      {"serial", large},
                      {"tx", s.tx},
                      {"txOwner", s.tx ? "5" : "0"},
                      {"data64", QString::fromLatin1(data.toBase64())},
                      {"note", note}};
        if (!large) {
            e["id"] = 801;
            e["fd"] = true;
            e["extended"] = false;
            e["brs"] = true;
        }
        const auto row = line(e);
        if (f.write(row) != row.size())
            return {};
        hash.addData(row);
        specs.append(s);
    }
    const auto footer = line({{"type", "footer"},
                              {"count", QString::number(count)},
                              {"dropped", "7"},
                              {"ingressDropped", "3"},
                              {"displayDropped", "5"},
                              {"sha256", QString::fromLatin1(hash.result().toHex())}});
    if (f.write(footer) != footer.size() || !f.flush())
        return {};
    f.close();
    return specs;
}
struct Expected {
    int prefix = 0;
    int first = 0;
    qint64 bytes = 0;
};
Expected legacy(const QVector<Spec> &all, qint64 pos) {
    Expected out;
    std::deque<int> scene;
    const qint64 cutoff = all.first().ns + qBound(qint64(0), pos, all.last().ns - all.first().ns);
    for (int i = 0; i < all.size() && all[i].ns <= cutoff; i++) {
        scene.push_back(i);
        out.bytes += all[i].bytes;
        ++out.prefix;
        while (!scene.empty() && (scene.size() > CountLimit || out.bytes > ByteLimit)) {
            out.bytes -= all[scene.front()].bytes;
            scene.pop_front();
        }
    }
    out.first = scene.empty() ? out.prefix : scene.front();
    return out;
}
bool matches(EventHub &hub, const QVector<Spec> &all, const Expected &expected) {
    const auto snap = hub.snapshot();
    const auto h = hub.health();
    if (snap.size() != expected.prefix - expected.first || h.historyBytes != expected.bytes ||
        h.accepted != quint64(expected.prefix) || h.recordDropped != 7 || h.ingressDropped != 3 ||
        h.displayDropped != 5 || hub.txArmed() || hub.recording() || h.txDepth != 0)
        return false;
    for (int i = 0; i < snap.size(); ++i) {
        const auto &source = all[expected.first + i];
        const auto &actual = snap[i];
        if (actual.seq != source.seq || actual.monoNs != source.ns || actual.tx != source.tx ||
            actual.data != QByteArray(source.length, source.fill))
            return false;
    }
    return true;
}
QByteArray digest(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    while (!f.atEnd())
        h.addData(f.read(128 * 1024));
    return h.result();
}
void waitMs(int n) {
    QEventLoop l;
    QTimer::singleShot(n, &l, &QEventLoop::quit);
    l.exec();
}
void exercise(const QString &path, const QVector<Spec> &all, const QString &csvPrefix, bool byteCase) {
    EventHub hub;
    QString error;
    int resets = 0, batches = 0;
    bool batchOk = true, seenReset = false;
    QVector<quint64> emitted;
    QObject::connect(&hub, &EventHub::reset, &hub, [&] {
        ++resets;
        seenReset = true;
        emitted.clear();
        batches = 0;
    });
    QObject::connect(&hub, &EventHub::eventBatch, &hub, [&](const QVector<RawEvent> &batch) {
        batchOk &= seenReset && batch.size() <= 256;
        for (const auto &e : batch)
            emitted.append(e.seq);
        ++batches;
    });
    check(hub.loadReplay(path, &error) && hub.replayMode(),
          byteCase ? "load valid schema2 byte-bound trace" : "load valid schema2 count-bound trace");
    if (!hub.replayMode()) {
        std::fprintf(stderr, "%s\n", error.toUtf8().constData());
        return;
    }
    const qint64 duration = all.last().ns - all.first().ns;
    const auto initial = legacy(all, duration);
    quint64 cumulative = quint64(initial.first);
    check(matches(hub, all, initial) && hub.health().historyEvicted == cumulative,
          byteCase ? "initial byte cap matches old FIFO" : "initial count cap matches old FIFO");
    if (byteCase)
        check(initial.first > 0 && initial.prefix - initial.first < CountLimit,
              "byte budget actually binds independently");
    else
        check(initial.first > 0 && initial.prefix - initial.first == CountLimit,
              "count budget actually binds independently");
    QByteArray before;
    if (!byteCase) {
        check(hub.exportCsv(csvPrefix + "-before.csv", &error), "complete raw CSV export before seek");
        before = digest(csvPrefix + "-before.csv");
    }
    const QVector<qint64> seeks = {
        -10, 0, 1000000, 2000001, duration / 2, duration - 1000000, duration + 1000, duration / 3, duration};
    for (auto pos : seeks) {
        resets = 0;
        batches = 0;
        emitted.clear();
        seenReset = false;
        batchOk = true;
        const auto expected = legacy(all, pos);
        hub.seekReplay(pos);
        if (byteCase) {
            const auto sources=hub.replaySources();
            check(sources.can.isEmpty()&&sources.uart==QStringList({"COM1","COM7","COM9"}),
                  "byte-capped suffix does not displace first/last-only source evidence");
        }
        cumulative += quint64(expected.first);
        bool order = emitted.size() == expected.prefix - expected.first;
        for (int i = 0; order && i < emitted.size(); i++)
            order &= emitted[i] == all[expected.first + i].seq;
        check(matches(hub, all, expected) && hub.health().historyEvicted == cumulative && resets == 1 &&
                  batchOk && order && hub.replayPositionNs() == qBound(qint64(0), pos, duration) &&
                  hub.replayDurationNs() == duration,
              byteCase ? "byte-limited seek FIFO equivalence, reset/order/evictions"
                       : "count-limited seek FIFO equivalence, reset/order/evictions");
    }
    if (!byteCase) {
        check(hub.exportCsv(csvPrefix + "-after.csv", &error) && !before.isEmpty() &&
                  before == digest(csvPrefix + "-after.csv"),
              "complete raw CSV export byte-identical after arbitrary seeks");
    }
    const qint64 nearEnd = qMax(qint64(0), duration - 2000000);
    const auto near = legacy(all, nearEnd);
    hub.seekReplay(nearEnd);
    cumulative += quint64(near.first);
    hub.setReplaySpeed(4.0);
    hub.playReplay();
    waitMs(180);
    const auto final = legacy(all, duration);
    cumulative +=
        quint64((near.prefix - near.first) + (final.prefix - near.prefix) - (final.prefix - final.first));
    check(!hub.replayPlaying() && hub.replayPositionNs() == duration && matches(hub, all, final) &&
              hub.health().historyEvicted == cumulative,
          "play resumes from optimized prefix without duplicating equal-timestamp events");
    CanPacket p;
    p.id = 0x321;
    p.data = QByteArray(8, 0);
    hub.setTxArmed(true);
    check(!hub.txArmed() && !hub.enqueueCan("CAN0", p, &error) && !hub.recording() &&
              hub.health().txDepth == 0,
          "seek/play never enables live transmission or recording");
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    const QString small = temp.filePath("count.rdl"), large = temp.filePath("bytes.rdl");
    const auto smallSpecs = generate(small, 32000, false);
    const auto largeSpecs = generate(large, 600, true);
    check(smallSpecs.size() == 32000 && largeSpecs.size() == 600,
          "generate checksummed synthetic schema2 fixtures above both independent caps");
    if (smallSpecs.isEmpty() || largeSpecs.isEmpty())
        return 2;
    exercise(small, smallSpecs, temp.filePath("raw"), false);
    exercise(large, largeSpecs, temp.filePath("raw-large"), true);
    return failures ? 1 : 0;
}
