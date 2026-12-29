// SPDX-License-Identifier: MIT
// Synthetic Qt receive-window equivalence/benchmark and an independent paced
// mock recorder replay check. No hardware, real TX, or wall-time assertions.
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QThread>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QTableView>
#include <QPixmap>
#include <QPaintEvent>
#include <ctime>
#include <QDebug>
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <tuple>

namespace {
constexpr int Window = 10000, Batch = 256;
void require(bool v, const char *what) {
    if (!v) {
        qCritical() << "FAIL" << what;
        std::exit(1);
    }
}
rd::RawEvent frame(int n, int groups) {
    const int k = n % groups;
    rd::RawEvent e;
    e.seq = quint64(n) + 1;
    e.epoch = 1;
    e.monoNs = e.captureMonoNs = qint64(n) * 100000;
    e.sourceKey = k & 1 ? QStringLiteral("test/1:src|odd") : QStringLiteral("test/1:src|even");
    e.sourceSeq = quint64(n / 2) + 1;
    e.channel = k & 2 ? QStringLiteral("CAN1") : QStringLiteral("CAN0");
    e.can.extended = k & 4;
    e.can.fd = k & 8;
    e.tx = k & 16;
    e.can.id = 0x120 + quint32(k >> 5);
    // BRS/ESI deliberately change *within* a group: latest-frame evidence,
    // not part of the display grouping key. Mock TX cannot request ESI.
    e.can.brs = e.can.fd && (n / groups) % 2;
    e.can.esi = e.can.fd && !e.tx && (n / groups) % 3 == 1;
    e.can.data.resize(e.can.fd ? 64 : 8);
    for (qsizetype j = 0; j < e.can.data.size(); ++j)
        e.can.data[j] = char(n * 17 + j * 3 + n / groups);
    return e;
}
void verifyRows(QTableView *table, int n, int groups, bool agg, QByteArray &digest) {
    auto *m = table->model();
    const int kept = std::min(n, Window), first = n - kept;
    require(m->rowCount() == (agg ? std::min(kept, groups) : kept), "correct bounded row count");
    QVector<int> expectedSeq;
    for (int i = agg ? std::max(first, n - groups) : first; i < n; ++i)
        expectedSeq.push_back(i);
    QVector<QPair<int, int>> bySeq;
    bySeq.reserve(m->rowCount());
    for (int r = 0; r < m->rowCount(); ++r)
        bySeq.append({int(m->index(r, 10).data().toULongLong()) - 1, r});
    const auto order = [](const rd::RawEvent &e) {
        return std::make_tuple(e.can.id, e.channel, e.can.extended, e.can.fd, e.tx, e.sourceKey);
    };
    for (int r = 1; r < bySeq.size(); ++r) {
        require(agg ? order(frame(bySeq[r - 1].first, groups)) < order(frame(bySeq[r].first, groups))
                    : bySeq[r].first == bySeq[r - 1].first + 1,
                "correct visible sort order");
    }
    std::sort(bySeq.begin(), bySeq.end());
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (int i = 0; i < bySeq.size(); ++i) {
        const int seq = bySeq[i].first, r = bySeq[i].second;
        require(seq == expectedSeq[i], "no duplicated/missing representative");
        const auto e = frame(seq, groups);
        const int count = agg ? (seq - first) / groups + 1 : 1;
        require(m->index(r, 9).data().toULongLong() == quint64(count), "same exact retained group count");
        require(m->index(r, 8).data(Qt::UserRole + 6).toString().toLatin1() == e.can.data.toHex().toUpper(),
                "unchanged exact frame data");
        require(m->index(r, 11).data().toString() == e.sourceKey &&
                    m->index(r, 1).data().toString() == e.channel,
                "independent source and channel identity");
        require(m->index(r, 4).data().toString() ==
                    QStringLiteral("%1 / %2").arg(e.can.fd ? "FD" : "CAN", e.can.extended ? "EXT" : "STD"),
                "separate FD/Classic and STD/EXT");
        require(m->index(r, 3).data().toString() == rd::formatId(e.can.id) &&
                    m->index(r, 2).data().toString() == (e.tx ? "TX" : "RX") &&
                    m->index(r, 5).data().toString() ==
                        (e.can.fd ? (e.can.brs ? QStringLiteral("ON") : QStringLiteral("OFF"))
                                  : QStringLiteral("—")),
                "representative numeric ID, direction and original BRS flag");
        if (e.can.fd)
            require(m->index(r, 5)
                        .data(Qt::ToolTipRole)
                        .toString()
                        .contains(QStringLiteral("ESI=%1").arg(int(e.can.esi))),
                    "original ESI flag");
        require(m->index(r, 12).data().toULongLong() == e.sourceSeq, "correct source sequence");
        const bool compared = seq >= groups;
        const quint64 mask = !compared ? 0 : e.can.fd ? std::numeric_limits<quint64>::max() : 0xff;
        require(m->index(r, 8).data(Qt::UserRole + 7).toULongLong() == mask &&
                    m->index(r, 8).data(Qt::UserRole + 8).toBool() == compared,
                "exact previous-frame comparison and changed-byte mask");
        const QString period = QString::number(groups * 0.1, 'f', 3);
        require(m->index(r, 15).data().toString() == (compared ? period : QStringLiteral("—")),
                "known per-group interval");
        if (agg) {
            const int intervals = count - int(seq % groups >= first);
            require(m->index(r, 20).data().toUInt() == quint32(intervals), "rolling interval count");
            for (int c = 16; c <= 18; ++c)
                require(m->index(r, c).data().toString() == (intervals ? period : QStringLiteral("—")),
                        "rolling interval min/max/mean");
            require(m->index(r, 19).data().toString() ==
                        (intervals >= 2 ? QStringLiteral("0.000") : QStringLiteral("—")),
                    "rolling interval jitter");
        }
        // All user-facing columns and the mask for the original frame.
        for (int c = 0; c < m->columnCount(); ++c) {
            h.addData(m->index(r, c).data().toString().toUtf8());
            h.addData(QByteArray(1, '\0'));
        }
        h.addData(QByteArray::number(m->index(r, 8).data(Qt::UserRole + 7).toULongLong()));
        h.addData(QByteArray(1, '\n'));
    }
    digest = h.result().toHex();
}
// Exercise the recording and presentation paths separately from the timed,
// directly delivered GUI batches. Validate the physical file, not only its count.
void verifyCapture(QApplication &app) {
    constexpr int Total = 12288, Groups = 256;
    QTemporaryDir tmp;
    require(tmp.isValid(), "temporary synthetic capture directory");
    rd::EventHub hub;
    rd::TracePanel panel(&hub);
    auto *t = panel.findChild<QTableView *>("traceTable");
    require(t && t->model(), "capture route has a real Trace view");
    const QString path = tmp.filePath("mock-rx.jsonl");
    QString error;
    require(hub.startRecording(path, &error), "start independent mock recorder");
    int delivered = 0;
    const auto observer =
        QObject::connect(&hub, &rd::EventHub::eventBatch, [&](const QVector<rd::RawEvent> &batch) {
            for (const auto &e : batch) {
                const auto original = frame(delivered, Groups);
                require(e.seq == quint64(++delivered) && !e.tx && !e.serial &&
                            e.can.data == original.can.data && e.can.id == original.can.id &&
                            e.can.extended == original.can.extended && e.can.fd == original.can.fd &&
                            e.can.brs == original.can.brs && e.can.esi == original.can.esi &&
                            e.sourceKey == original.sourceKey && e.channel == original.channel,
                        "every delivered frame matches its original identity and payload in order");
            }
        });
    for (int i = 0; i < Total; i += Batch) {
        for (int j = i; j < i + Batch; ++j) {
            auto e = frame(j, Groups);
            e.tx = false; // Receive-only mock ingress; never arm or enqueue output.
            e.captureMonoNs = -1;
            hub.injectMock(e);
        }
        // A bounded paced load, not a saturated-bus throughput claim.
        QElapsedTimer wait;
        wait.start();
        while ((delivered < i + Batch || hub.health().recordDepth > 512) && wait.elapsed() < 5000) {
            app.processEvents();
            QThread::msleep(1);
        }
        require(delivered == i + Batch && hub.health().recordDepth <= 512, "mock GUI and writer drain");
    }
    hub.stopRecording();
    const auto health = hub.health();
    require(health.accepted == Total && health.recorded == Total && delivered == Total &&
                !health.ingressDropped && !health.displayDropped && !health.recordDropped,
            "accepted, recorded and delivered match with no queue loss");
    auto *m = t->model();
    require(m->rowCount() == Window, "old rows deliberately expired from bounded display only");
    for (int i = 0; i < Window; ++i)
        require(m->index(i, 10).data().toULongLong() == quint64(Total - Window + i + 1),
                "entire retained sequence");
    QFile f(path);
    require(f.open(QIODevice::ReadOnly), "open emitted JSONL");
    int archived = 0;
    while (!f.atEnd()) {
        const auto row = QJsonDocument::fromJson(f.readLine()).object();
        if (row.value("type").toString() != "event")
            continue;
        const auto e = frame(archived, Groups);
        require(row.value("seq").toString().toULongLong() == quint64(++archived) &&
                    row.value("channel").toString() == e.channel &&
                    row.value("sourceKey").toString() == e.sourceKey &&
                    row.value("id").toInt() == int(e.can.id) &&
                    row.value("extended").toBool() == e.can.extended &&
                    row.value("fd").toBool() == e.can.fd && row.value("brs").toBool() == e.can.brs &&
                    row.value("esi").toBool(false) == e.can.esi && !row.value("tx").toBool() &&
                    QByteArray::fromBase64(row.value("data64").toString().toLatin1()) == e.can.data,
                "archived event order, identity, direction, format and exact payload");
    }
    f.close();
    QObject::disconnect(observer); // Replay navigation is a new observation.
    require(archived == Total && hub.loadReplay(path, &error) && hub.totalCount() == Total,
            "actual archive strictly reopens with the full raw count");
    qInfo() << "MOCK_CAPTURE accepted" << health.accepted << "archived" << archived << "delivered"
            << delivered << "window" << Window << "expired" << Total - Window << "queue_drops"
            << health.ingressDropped << health.displayDropped << health.recordDropped;
}
class PaintCounter final : public QObject {
  public:
    qint64 paints = 0, pixels = 0;
    bool eventFilter(QObject *, QEvent *e) override {
        if (e->type() == QEvent::Paint) {
            ++paints;
            for (const auto &r : static_cast<QPaintEvent *>(e)->region())
                pixels += qint64(r.width()) * r.height();
        }
        return false;
    }
};
void run(QApplication &app, int total, int groups, bool agg, bool visible, bool checkViewSwitch) {
    rd::EventHub hub;
    rd::TracePanel p(&hub);
    p.resize(1100, 660);
    p.showAggregate(agg);
    if (visible)
        p.show();
    app.processEvents();
    auto *t = p.findChild<QTableView *>("traceTable");
    require(t, "real Trace table");
    PaintCounter painted;
    t->viewport()->installEventFilter(&painted);
    std::clock_t processTicks = 0;
    QVector<qint64> durations, modelTimes;
    for (int i = 0; i < total; i += Batch) {
        QVector<rd::RawEvent> b;
        b.reserve(Batch);
        for (int j = i; j < std::min(i + Batch, total); ++j)
            b.append(frame(j, groups));
        const auto cpuStart = std::clock();
        QElapsedTimer clk;
        clk.start();
        hub.eventBatch(b);
        modelTimes.push_back(clk.nsecsElapsed());
        app.processEvents();
        durations.push_back(clk.nsecsElapsed());
        processTicks += std::clock() - cpuStart;
    }
    t->viewport()->removeEventFilter(&painted);
    require(!visible || painted.paints > 0, "visible timed load actually painted");
    // Exercise the mutable viewport after load; resizing and manual scrolling
    // must not change model contents, group identity or retained history.
    if (visible) {
        p.resize(730, 420);
        app.processEvents();
        const auto idx = t->model()->index(t->model()->rowCount() / 2, 3);
        t->scrollTo(idx, QAbstractItemView::PositionAtCenter);
        app.processEvents();
        p.resize(1100, 660);
        app.processEvents();
        require(!t->viewport()->grab().isNull(), "can paint scrolled rows after resizing");
    }
    QByteArray digest;
    verifyRows(t, total, groups, agg, digest);
    if (checkViewSwitch && !agg) {
        // Chronological appends skip fixed-ID notification bookkeeping, but all
        // retained statistics and representatives must still exist on switching.
        p.showAggregate(true);
        QByteArray grouped;
        verifyRows(t, total, groups, true, grouped);
        p.showAggregate(false);
        require(t->model()->rowCount() == std::min(total, Window), "raw window restored on view switch");
    }
    qint64 sum = 0, model = 0;
    for (auto ns : durations)
        sum += ns;
    for (auto ns : modelTimes)
        model += ns;
    std::sort(durations.begin(), durations.end());
    auto quantile = [&](int p) { return durations.at((durations.size() * p + 99) / 100 - 1) / 1e6; };
    qInfo().noquote() << "TRACE_WINDOW" << (agg ? "aggregate" : "raw") << "visible" << visible << "input"
                      << total << "groups" << groups << "rows" << t->model()->rowCount() << "retained"
                      << std::min(total, Window) << "rolled" << std::max(total - Window, 0)
                      << "synchronous_ms" << model / 1e6 << "including_paint_ms" << sum / 1e6
                      << "batch_p50_ms" << quantile(50) << "batch_p95_ms" << quantile(95) << "batch_max_ms"
                      << quantile(100) << "viewport_paints" << painted.paints << "painted_pixels"
                      << painted.pixels << "process_clock_ms" << 1000.0 * processTicks / CLOCKS_PER_SEC
                      << "sha256" << digest;
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    rd::theme::apply(app);
    const auto a = app.arguments();
    auto number = [&](const char *s, int def) {
        int k = a.indexOf(s);
        return k >= 0 && k + 1 < a.size() ? a[k + 1].toInt() : def;
    };
    int n = number("--frames", 12288), g = number("--groups", 256);
    if (n < Window || n > 1000000 || g < 32 || g > 4096 || g % 32)
        return 2;
    if (a.contains("--aggregate-only") && a.contains("--raw-only"))
        return 2;
    if (!a.contains("--aggregate-only"))
        run(app, n, g, false, !a.contains("--hidden"), !a.contains("--benchmark-only"));
    if (!a.contains("--raw-only"))
        run(app, n, g, true, !a.contains("--hidden"), false);
    if (!a.contains("--benchmark-only"))
        verifyCapture(app);
    return 0;
}
