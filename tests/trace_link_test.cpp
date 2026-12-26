// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QEventLoop>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTableView>
#include <QTimer>
#include <cstdlib>
using namespace rd;
namespace {
void check(bool ok, const char *text) {
    if (!ok) {
        qCritical() << "FAIL" << text;
        std::exit(1);
    }
    qInfo() << "PASS" << text;
}
RawEvent can(quint64 seq, quint64 sourceSeq, QString channel, QString source, QByteArray data,
             bool ext = false, bool fd = true) {
    RawEvent e;
    e.seq = seq;
    e.sourceSeq = sourceSeq;
    e.monoNs = qint64(seq) * 1000000;
    e.captureMonoNs = e.monoNs;
    e.channel = channel;
    e.sourceKey = source;
    e.epoch = 1;
    e.can.id = 0x100;
    e.can.data = data;
    e.can.extended = ext;
    e.can.fd = fd;
    return e;
}
RawEvent uart(quint64 seq, quint64 sourceSeq, QByteArray data) {
    auto e = can(seq, sourceSeq, "COM7", "mock/UART", {}, false, false);
    e.serial = true;
    e.data = data;
    return e;
}
void wait(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
quint64 selected(QTableView *t) {
    return t->currentIndex().data(Qt::UserRole + 1).toULongLong();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    EventHub hub;
    TracePanel trace(&hub);
    TerminalPanel log(&hub, TerminalPanel::Kind::Log);
    log.setChannel("CAN1");
    TerminalPanel serial(&hub, TerminalPanel::Kind::Uart);
    auto *table = trace.findChild<QTableView *>("traceTable");
    auto *ll = log.findChild<QListWidget *>("terminalLines");
    auto *ul = serial.findChild<QListWidget *>("terminalLines");
    check(table && ll && ul, "actual native panes constructed");
    QVector<RawEvent> events{can(1, 1, "CAN0", "mock/CAN0", "OTHER\r\n"),
                             can(2, 1, "CAN1", "mock/CAN1", "W", true),
                             can(3, 2, "CAN1", "mock/CAN1", "ARN\r", true),
                             can(4, 3, "CAN1", "mock/CAN1", "\n", true),
                             can(5, 4, "CAN1", "mock/CAN1", "STD\r\n", false, false),
                             uart(6, 1, "UART example\n")};
    hub.eventBatch(events);
    check(ll->count() == 2 && ul->count() == 1, "independent CAN and UART displayed lines");
    trace.focusFilter("CAN0", 0x100, false, true, false);
    check(trace.revealEvent(1) && selected(table) == 1, "exact retained CAN0 event");
    const auto original = trace.config();
    check(!trace.revealEvent(4, false) && !table->currentIndex().isValid() &&
              trace.config()["channel"] == original["channel"],
          "hidden exact event fails, stale selection clears and filter unchanged");
    hub.stateChanged();
    check(trace.findChild<QLabel *>("traceStatus")->text().contains("#4") &&
              trace.findChild<QLabel *>("traceStatus")->text().contains(QStringLiteral("调整显示筛选")),
          "hidden-link explanation survives normal refresh");
    check(trace.revealEvent(4, true) && selected(table) == 4,
          "explicit view-only exact reveal for same CAN ID on other channel");
    const auto adjusted = trace.config();
    check(adjusted["channel"] == "CAN1" && adjusted["idFormat"].toInt() == 2 &&
              adjusted["frameType"].toInt() == 2 && adjusted["direction"] == "RX",
          "explicit focus includes exact channel/STD-EXT/FD/direction");
    trace.showAggregate(true);
    check(trace.revealEvent(4, false) && trace.findChild<QComboBox *>("traceView")->currentIndex() == 0 &&
              selected(table) == 4,
          "latest aggregate event still reveals exact chronological row");
    check(trace.revealEvent(2, false) && selected(table) == 2, "historical raw fragment selected exactly");
    check(!trace.revealEvent(6, true) && !table->currentIndex().isValid() &&
              trace.config()["channel"] == "CAN1",
          "serial event cannot masquerade as nearby CAN even with display adjustment");
    check(!trace.revealEvent(999, true) && !table->currentIndex().isValid(),
          "absent raw event never nearest-match");
    quint64 selectedEvent = 0, reveal = 0, nearby = 0;
    TerminalLine selectedLine;
    QObject::connect(&log, &TerminalPanel::eventSelected, &log, [&](quint64 seq) { selectedEvent = seq; });
    QObject::connect(&log, &TerminalPanel::lineSelected, &log,
                     [&](const TerminalLine &line) { selectedLine = line; });
    QObject::connect(&log, &TerminalPanel::revealRequested, &log, [&](quint64 seq) { reveal = seq; });
    QObject::connect(&log, &TerminalPanel::nearbyCanRequested, &log, [&](quint64 seq) { nearby = seq; });
    ll->setCurrentRow(0);
    check(selectedEvent == 4 && selectedLine.firstSeq == 2 && selectedLine.lastSeq == 4 &&
              selectedLine.fragmentSeqs == QVector<quint64>({2, 3, 4}),
          "assembled line selection reports real final fragment and all constituent sequence identities");
    check(selectedLine.channel == "CAN1" && selectedLine.extended && selectedLine.fd &&
              selectedLine.complete && !selectedLine.uncertain && selectedLine.fragmentRefsComplete,
          "assembled source identity, extent and completeness explicit");
    check(log.findChild<QLabel *>("terminalPending")->text().contains("#4") &&
              log.findChild<QLabel *>("terminalPending")->text().contains(QStringLiteral("定位原始 CAN")),
          "visible exact terminal anchor status");
    check(log.requestRevealCurrent() && reveal == 4 && nearby == 0,
          "explicit CAN reveal emits final raw event only");
    check(log.revealLine(3) && log.requestRevealCurrent() && reveal == 3,
          "programmatic middle fragment focus preserved by explicit reveal");
    check(!log.requestNearbyCurrent(), "CAN terminal never requests neighboring CAN");
    check(!log.revealLine(999) && !ll->currentItem(), "terminal absent selection clears stale line");
    check(log.revealLine(2), "restore first exact fragment");
    log.findChild<QLineEdit *>("terminalFilter")->setText("no match");
    wait(150);
    check(!log.revealLine(2) && !ll->currentItem() &&
              log.findChild<QLineEdit *>("terminalFilter")->text() == "no match",
          "hidden terminal line clears stale selection without mutating filter");
    log.findChild<QLineEdit *>("terminalFilter")->clear();
    wait(150);
    quint64 uartSelected = 0, uartNearby = 0, uartExact = 0;
    QObject::connect(&serial, &TerminalPanel::eventSelected, &serial,
                     [&](quint64 seq) { uartSelected = seq; });
    QObject::connect(&serial, &TerminalPanel::nearbyCanRequested, &serial,
                     [&](quint64 seq) { uartNearby = seq; });
    QObject::connect(&serial, &TerminalPanel::revealRequested, &serial,
                     [&](quint64 seq) { uartExact = seq; });
    ul->setCurrentRow(0);
    TerminalLine uartLine;
    check(serial.currentLine(&uartLine) && uartLine.serial && uartLine.lastSeq == 6 && uartSelected == 6,
          "UART line retains its own raw source identity");
    check(uartNearby == 0 && !serial.requestRevealCurrent() && uartExact == 0,
          "UART click never automatically reveals guessed CAN event");
    check(serial.requestNearbyCurrent() && uartNearby == 6,
          "explicit UART nearby request passes original UART sequence");
    check(serial.findChild<QLabel *>("terminalPending")->text().contains(QStringLiteral("附近 CAN")),
          "UART nearby semantics distinct in visible status");
    auto partial = can(7, 6, "CAN1", "mock/CAN1", "broken", true); // missing source seq 5
    hub.eventBatch({partial, can(8, 8, "CAN1", "mock/CAN1", "new\r\n", true)});
    check(log.revealLine(7), "partial source fragment remains explicitly addressable");
    TerminalLine uncertain;
    check(log.currentLine(&uncertain) && uncertain.uncertain && !uncertain.complete && uncertain.lastSeq == 7,
          "partial uncertain line is not advertised complete");
    check(log.revealLine(8) && log.currentLine(&uncertain) && uncertain.uncertain && uncertain.complete,
          "boundary seen after gap still labeled uncertain");
    EventHub oversizedHub;
    TerminalPanel oversized(&oversizedHub, TerminalPanel::Kind::Log);
    QVector<RawEvent> fragments;
    fragments.reserve(8193);
    for (quint64 n = 1; n <= 8192; ++n)
        fragments.append(can(n, n, "CAN0", "mock/oversize", "a"));
    fragments.append(can(8193, 8193, "CAN0", "mock/oversize", "\r\n"));
    oversizedHub.eventBatch(fragments);
    check(oversized.revealLine(8193), "capped fragment reference list retains actual final event anchor");
    TerminalLine big;
    check(oversized.currentLine(&big) && big.lastSeq == 8193 && !big.fragmentRefsComplete && big.uncertain &&
              big.fragmentSeqs.last() == 8193,
          "capped list explicitly incomplete; final raw sequence never lost");
    trace.resize(1110, 460);
    trace.show();
    app.processEvents();
    log.resize(330, 310);
    log.show();
    app.processEvents();
    check(log.minimumSizeHint().width() < 300, "terminal remains compact for 1366 window");
    if (argc > 1)
        check(log.grab().save(QString::fromLocal8Bit(argv[1])), "actual native terminal feedback screenshot");
    return 0;
}
