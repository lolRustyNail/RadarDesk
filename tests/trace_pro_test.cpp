// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QLocale>
#include <QImage>
#include <QColor>
#include <QTableView>
#include <QHeaderView>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryDir>
#include <QFile>
#include <QDebug>
#include <cstdlib>
using namespace rd;
namespace {
constexpr int SeqRole = Qt::UserRole + 1, MaskRole = Qt::UserRole + 7, ComparedRole = Qt::UserRole + 8,
              LenRole = Qt::UserRole + 9, ChangeRole = Qt::UserRole + 10, GapRole = Qt::UserRole + 11;
void check(bool ok, const char *msg) {
    if (!ok) {
        qCritical() << "FAIL" << msg;
        std::exit(1);
    }
    qInfo() << "PASS" << msg;
}
RawEvent ev(quint64 seq, quint64 sourceSeq, qint64 ms, quint32 id, QByteArray payload,
            QString channel = "CAN0", QString source = "synthetic/A") {
    RawEvent e;
    e.seq = seq;
    e.sourceSeq = sourceSeq;
    e.monoNs = ms * 1000000;
    e.captureMonoNs = e.monoNs;
    e.epoch = 1;
    e.channel = channel;
    e.sourceKey = source;
    e.can.id = id;
    e.can.data = payload;
    e.can.fd = true;
    return e;
}
int rowFor(QAbstractItemModel *m, quint64 seq) {
    for (int r = 0; r < m->rowCount(); ++r)
        if (m->index(r, 0).data(SeqRole).toULongLong() == seq)
            return r;
    return -1;
}
QVariant value(QAbstractItemModel *m, quint64 seq, int col, int role = Qt::DisplayRole) {
    int r = rowFor(m, seq);
    return r < 0 ? QVariant() : m->index(r, col).data(role);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QLocale originalLocale;
    EventHub hub;
    TracePanel trace(&hub);
    auto *table = trace.findChild<QTableView *>("traceTable");
    check(table && table->model(), "native Trace model/view");
    check(table->locale().toString(8) == QStringLiteral("8") &&
          table->locale().toString(10000) == QStringLiteral("10000") && QLocale() == originalLocale,
          "Trace numeric fields always use plain ASCII without altering the host locale");
    auto *m = table->model();
    hub.eventBatch({ev(1, 1, 0, 0x100, QByteArray::fromHex("010203")), ev(2, 2, 5, 0x200, "X"),
                    ev(3, 3, 10, 0x100, QByteArray::fromHex("010403")),
                    ev(4, 4, 30, 0x100, QByteArray::fromHex("010403")),
                    ev(5, 6, 50, 0x100, QByteArray::fromHex("FF0403")), ev(6, 7, 53, 0x200, "Y"),
                    ev(7, 8, 65, 0x100, QByteArray::fromHex("FF04"))});
    check(m->rowCount() == 7, "all raw events preserved");
    check(value(m, 1, 8, ComparedRole) == false && value(m, 1, 15).toString() == "—",
          "first frame has no invented predecessor");
    check(value(m, 3, 15).toString() == "10.000" && value(m, 3, 8, MaskRole).toULongLong() == 2,
          "interleaved ID period and exact changed byte");
    check(value(m, 4, 15).toString() == "20.000" && !value(m, 4, 8, ChangeRole).toBool(),
          "identical payload has period but no change");
    check(value(m, 5, 15).toString() == "—" && !value(m, 5, 8, ComparedRole).toBool() &&
              value(m, 5, 8, GapRole).toString().contains(QStringLiteral("断点")),
          "source seq gap suppresses fake interval and comparison");
    check(value(m, 7, 15).toString() == "15.000" && value(m, 7, 7, LenRole).toBool() &&
              value(m, 7, 8, MaskRole).toULongLong() == 4,
          "length removal recorded as real change");
    trace.setChangedOnly(true);
    check(m->rowCount() == 2 && rowFor(m, 3) >= 0 && rowFor(m, 7) >= 0,
          "change-only excludes unknown baselines and unchanged events");
    trace.setChangedOnly(false);
    check(m->rowCount() == 7, "turn off change-only reveals raw history");
    trace.setDbcNames("CAN0",
                      {{quint64(0x100), "=Status"}, {quint64(0x200), "Other"}, {0x80000100ULL, "StatusExt"}});
    trace.setDbcNames("CAN1", {{quint64(0x100), "CAN1Status"}});
    check(m->columnCount() == 22 && value(m, 3, 21).toString() == "=Status" &&
              value(m, 2, 21).toString() == "Other",
          "mapped message Name column and exact standard ID");
    check(!table->isColumnHidden(21), "first DBC mapping exposes message name");
    if (argc > 2) {
        trace.resize(1170, 420);
        trace.show();
        app.processEvents();
        const auto screen = trace.grab().toImage();
        int changedPixels = 0;
        for (int y = 0; y < screen.height(); ++y)
            for (int x = 0; x < screen.width(); ++x)
                if (screen.pixelColor(x, y) == QColor("#ffe1a4"))
                    ++changedPixels;
        check(changedPixels > 5, "actual delegate renders orange changed byte token");
        check(screen.save(QString::fromLocal8Bit(argv[2])), "native raw change screenshot");
    }
    trace.showAggregate(true);
    check(m->rowCount() == 2 && value(m, 7, 9).toULongLong() == 5, "aggregate groups and rolling count");
    check(value(m, 7, 15).toString() == "15.000" && value(m, 7, 16).toString() == "10.000" &&
              value(m, 7, 17).toString() == "20.000",
          "aggregate last/min/max observed periods");
    check(value(m, 7, 18).toString() == "15.000" && value(m, 7, 19).toString() == "10.000" &&
              value(m, 7, 20).toULongLong() == 3,
          "mean, peak-to-peak jitter and valid count");
    trace.selectSeq(3);
    check(trace.findChild<QComboBox *>("traceView")->currentIndex() == 0 &&
              table->currentIndex().data(SeqRole).toULongLong() == 3,
          "aggregate historical selection drills to exact original event");
    trace.focusFilter("CAN0", 0x100, false, true, false);
    check(m->rowCount() == 5, "precise focus filter respects channel/format/direction");
    trace.setChangedOnly(true);
    QJsonObject saved = trace.config();
    check(saved["changedOnly"].toBool(), "changed filter persisted");
    trace.setChangedOnly(false);
    trace.applyConfig(saved);
    check(trace.findChild<QCheckBox *>("traceChangedOnly")->isChecked(), "changed filter restored");
    trace.setChangedOnly(false);
    auto gapOther = ev(8, 10, 70, 0x200, "Z"); // missing seq9 occurs on another ID
    auto next = ev(9, 11, 75, 0x100, QByteArray::fromHex("FF05"));
    hub.eventBatch({gapOther, next});
    check(value(m, 9, 15).toString() == "—" && !value(m, 9, 8, ComparedRole).toBool(),
          "source break on another ID invalidates this message comparison");
    auto reset = ev(10, 1, 80, 0x100, "A");
    reset.epoch = 2;
    hub.eventBatch({reset});
    check(value(m, 10, 15).toString() == "—" && value(m, 10, 8, GapRole).toString().contains("epoch"),
          "epoch separation");
    auto backwards = ev(11, 2, 79, 0x100, "B");
    backwards.epoch = 2;
    hub.eventBatch({backwards});
    check(value(m, 11, 15).toString() == "—", "backwards PC time not a period");
    auto unknown = ev(12, 0, 90, 0x100, "C", "CAN0", QString());
    hub.eventBatch({unknown});
    check(value(m, 12, 15).toString() == "—" && !value(m, 12, 8, ComparedRole).toBool(),
          "unknown provenance cannot fabricate observed continuity");
    QJsonObject all = trace.config();
    all["channel"] = "全部";
    all["direction"] = "全部";
    all["id"] = "";
    all["idFormat"] = 0;
    all["frameType"] = 0;
    all["changedOnly"] = false;
    trace.applyConfig(all);
    auto otherChannel = ev(13, 1, 100, 0x100, "X", "CAN1", "synthetic/B");
    auto ext = ev(14, 3, 101, 0x100, "Y");
    ext.can.extended = true;
    ext.epoch = 2;
    auto tx = ev(15, 1, 102, 0x100, "Z", "CAN0", "synthetic/A/TX");
    tx.tx = true;
    auto classic = ev(16, 4, 103, 0x100, "K");
    classic.can.fd = false;
    classic.epoch = 2;
    hub.eventBatch({otherChannel, ext, tx, classic});
    check(value(m, 13, 21).toString() == "CAN1Status" && value(m, 14, 21).toString() == "StatusExt" &&
              value(m, 15, 21).toString() == "=Status",
          "DBC name mapping separates channels and STD/EXT ID");
    trace.setDbcNames("CAN0", {});
    check(value(m, 14, 21).toString() == "—" && value(m, 13, 21).toString() == "CAN1Status",
          "clear channel name mapping leaves other channel intact");
    trace.setDbcNames("CAN0", {{quint64(0x100), "=Status"}, {0x80000100ULL, "StatusExt"}});
    trace.showAggregate(true);
    check(m->rowCount() == 7, "source/channel/extended/FD/direction independent group keys");
    check(value(m, 16, 20).toULongLong() == 0 && value(m, 15, 20).toULongLong() == 0 &&
              value(m, 14, 20).toULongLong() == 0,
          "new group has no borrowed periods");
    trace.showAggregate(false);
    trace.setChangedOnly(true);
    const int visible = m->rowCount();
    QTemporaryDir temp;
    QString path = temp.filePath("trace_changes.csv"), err;
    check(trace.exportVisibleCsv(path, &err), "changed view exports only visible original event bytes");
    QFile file(path);
    file.open(QIODevice::ReadOnly);
    auto csv = file.readAll();
    check(csv.count('\n') == visible + 1 && csv.contains("01 04 03") && csv.contains("FF 04"),
          "export exact raw changed payloads");
    check(csv.contains("dbc_name") && csv.contains("\"'=Status\""),
          "DBC name exported as formula-safe metadata");
    trace.setChangedOnly(false);
    check(m->rowCount() == 16, "changed filter does not alter event cache");
    trace.setFrozen(true);
    hub.eventBatch({ev(17, 5, 105, 0x100, "N")});
    check(m->rowCount() == 16, "freeze leaves view stable");
    trace.setFrozen(false); // direct synthetic test hub has no snapshot
    // Validate large bounded aggregate with known intervals, then rollover.
    EventHub bulkHub;
    TracePanel bulk(&bulkHub);
    auto *bt = bulk.findChild<QTableView *>("traceTable");
    auto *bm = bt->model();
    bulk.showAggregate(true);
    QVector<RawEvent> batch;
    for (int i = 1; i <= 10001; ++i)
        batch.push_back(ev(i, i, i, 0x300, QByteArray("A")));
    bulkHub.eventBatch(batch);
    check(bm->rowCount() == 1 && value(bm, 10001, 9).toULongLong() == 10000 &&
              value(bm, 10001, 20).toULongLong() == 10000,
          "rolling cap counts ending intervals and non-lifetime frames");
    check(value(bm, 10001, 16).toString() == "1.000" && value(bm, 10001, 19).toString() == "0.000",
          "period statistics survive rollover");
    bulkHub.eventBatch({ev(10002, 10002, 10002, 0x300, QByteArray("B"))});
    check(value(bm, 10002, 9).toULongLong() == 10000 && value(bm, 10002, 8, MaskRole).toULongLong() == 1,
          "incremental aggregate changes and rolling stats");
    // Opposite arrival and ID order, then a new payload for the earlier ID.
    // A grouped table that still sorts by arrival passes row-count checks but jumps here.
    EventHub monitored;
    TracePanel viewer(&monitored), peer(&monitored);
    auto *rx = viewer.findChild<QTableView *>("traceTable");
    auto *other = peer.findChild<QTableView *>("traceTable");
    auto *clearView = viewer.findChild<QPushButton *>("traceClearDisplay");
    auto *restore = viewer.findChild<QPushButton *>("traceRestoreDisplay");
    auto *empty = viewer.findChild<QLabel *>("traceEmptyHint");
    auto *footer = viewer.findChild<QLabel *>("traceStatus");
    check(rx && other && clearView && restore && empty && footer, "native RX controls");
    QString receiveLog = temp.filePath("receive.jsonl");
    check(monitored.startRecording(receiveLog, &err), "record isolated synthetic source through real hub");
    auto deliver = [&](quint32 id, const QByteArray &data) {
        RawEvent e; e.channel = "CAN0"; e.can.id = id; e.can.data = data; monitored.injectMock(e);
        QEventLoop wait; QTimer::singleShot(100, &wait, &QEventLoop::quit); wait.exec();
    };
    viewer.showAggregate(true);
    deliver(0x231, "B"); deliver(0x091, "A");
    auto *rm = rx->model();
    check(rx->horizontalHeader()->sortIndicatorSection() == 3 && rm->rowCount() == 2 &&
          rm->index(0,3).data().toString() == formatId(0x091), "fixed numerical IDs independent of arrival");
    const auto oldLow = rm->index(0,0).data(SeqRole).toULongLong();
    deliver(0x231, "b"); deliver(0x091, "a");
    check(rm->index(0,3).data().toString() == formatId(0x091) && rm->index(0,9).data().toInt() == 2 &&
          rm->index(0,0).data(SeqRole).toULongLong() > oldLow &&
          rx->horizontalHeader()->visualIndex(8) < rx->horizontalHeader()->visualIndex(16),
          "latest payload updates in place and detailed interval columns never precede payload");
    viewer.showAggregate(false);
    check(rx->horizontalHeader()->sortIndicatorSection() == 0 && rm->rowCount() == 4,
          "chronological order restored when leaving fixed-ID mode");
    viewer.setFrozen(true); deliver(0x300, "C");
    check(rm->rowCount() == 4 && other->model()->rowCount() == 5, "freeze is local while recording continues");
    clearView->click();
    check(rm->rowCount() == 0 && empty->text().contains(QStringLiteral("已清屏")) &&
          other->model()->rowCount() == 5 && restore->isEnabled(), "clear display only, including frames arriving while frozen");
    deliver(0x300, "D"); viewer.setFrozen(false);
    check(rm->rowCount() == 1 && rm->index(0,8).data().toString() == hexBytes(QByteArray("D")) &&
          !rm->index(0,8).data(ComparedRole).toBool() && other->model()->rowCount() == 6 &&
          footer->text().contains("RX 1 / TX 0"), "unfreeze keeps cutoff and never compares with a pre-clear byte");
    restore->click();
    check(rm->rowCount() == 6 && !restore->isEnabled() && footer->text().contains("RX 6 / TX 0"),
          "restore exact retained cache without duplicate events");
    monitored.stopRecording();
    EventHub replay;
    check(replay.loadReplay(receiveLog, &err) && replay.replayArchiveEventCount() == 6 &&
          !monitored.txArmed() && !replay.txArmed() && !monitored.externalCanActive(),
          "recorded file still contains all six frames; no device or TX");
    // Actual native rendering for visual inspection, not a hardware trace.
    bulk.resize(1170, 470);
    bulk.show();
    app.processEvents();
    check(bulk.minimumSizeHint().width() < 865, "compact center panel fits laptop");
    if (argc > 1)
        check(bulk.grab().save(QString::fromLocal8Bit(argv[1])), "native Trace screenshot");
    return 0;
}
