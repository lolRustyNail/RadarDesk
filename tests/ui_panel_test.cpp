// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QBrush>
#include <QApplication>
#include <QTableView>
#include <QScrollBar>
#include <QListWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QEventLoop>
#include <QTimer>
#include <QDebug>
#include <QHeaderView>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonArray>

namespace {
void waitFor(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
rd::RawEvent frame(quint64 seq, quint32 id, const QByteArray &payload, bool tx = false) {
    rd::RawEvent e;
    e.seq = seq;
    e.monoNs = qint64(seq) * 1000000;
    e.channel = QStringLiteral("CAN0");
    e.can.id = id;
    e.can.data = payload;
    e.tx = tx;
    return e;
}
rd::RawEvent serial(quint64 seq, const QByteArray &payload) {
    rd::RawEvent e;
    e.seq = seq;
    e.monoNs = qint64(seq) * 1000000;
    e.channel = QStringLiteral("SERIAL:TEST");
    e.serial = true;
    e.data = payload;
    return e;
}
int fail = 0;
void check(bool c, const char *s) {
    if (!c) {
        qCritical() << "FAIL" << s;
        ++fail;
    } else
        qInfo() << "PASS" << s;
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    rd::theme::apply(app,rd::theme::Density::Compact,rd::theme::Appearance::Light);
    rd::EventHub hub;
    rd::TracePanel trace(&hub);
    auto *table = trace.findChild<QTableView *>("traceTable");
    check(table != nullptr, "Trace model view constructed");
    if (!table)
        return 1;
    // Emit synthetic batches through the UI's normal event signal; not a hardware test.
    trace.showAggregate(true);
    QVector<rd::RawEvent> b;
    for (quint64 i = 1; i <= 5000; ++i)
        b.append(frame(i, 0x100, QByteArray("1234")));
    hub.eventBatch(b);
    check(table->model()->rowCount() == 1, "aggregate one ID");
    check(table->model()->index(0, 9).data().toULongLong() == 5000, "aggregate count");
    b.clear();
    for (quint64 i = 5001; i <= 11000; ++i)
        b.append(frame(i, 0x100, QByteArray("5678")));
    hub.eventBatch(b);
    check(table->model()->rowCount() == 1, "rolling aggregate one ID");
    check(table->model()->index(0, 9).data().toULongLong() == 10000, "rolling aggregate cap count");
    b.clear();
    for (quint64 i = 11001; i <= 21000; ++i)
        b.append(frame(i, 0x200, QByteArray("abcd")));
    hub.eventBatch(b);
    check(table->model()->rowCount() == 1, "old aggregate fully evicted");
    check(table->model()->index(0, 9).data().toULongLong() == 10000, "new aggregate cap");
    trace.showAggregate(false);
    check(table->model()->rowCount() == 10000, "raw trace cap");
    auto *filter = trace.findChild<QLineEdit *>("traceIdFilter");
    filter->setText("0x100");
    waitFor(150);
    check(table->model()->rowCount() == 0, "ID filter debounce");
    filter->clear();
    waitFor(150);
    check(table->model()->rowCount() == 10000, "remove ID filter");
    trace.resize(1050, 410);
    trace.show();
    app.processEvents();
    auto *traceFollow = trace.findChild<QCheckBox *>("traceFollow");
    traceFollow->setChecked(true);
    app.processEvents();
    check(traceFollow->isChecked() &&
              table->verticalScrollBar()->value() == table->verticalScrollBar()->maximum(),
          "Checked follow reaches the newest visible row");
    trace.selectSeq(15000);
    check(!traceFollow->isChecked(), "Explicit historical trace selection pauses follow");
    traceFollow->setChecked(true);
    app.processEvents();
    check(table->verticalScrollBar()->value() == table->verticalScrollBar()->maximum(),
          "Reenable follow returns to latest");
    table->verticalScrollBar()->triggerAction(QAbstractSlider::SliderSingleStepSub);
    check(!traceFollow->isChecked(), "Manual trace scroll clears follow state");
    trace.setFrozen(true);
    hub.eventBatch({frame(22000, 0x300, "x")});
    check(table->model()->rowCount() == 10000, "freeze preserves displayed snapshot");

    rd::TerminalPanel log(&hub, rd::TerminalPanel::Kind::Log);
    auto *lines = log.findChild<QListWidget *>("terminalLines");
    check(lines && !log.findChild<QPushButton *>("consoleSend"), "log receive-only");
    if (!lines)
        return 1;
    const QByteArray utf = QStringLiteral("中文").toUtf8();
    hub.eventBatch({frame(1, 0x100, utf.left(2)), frame(2, 0x100, utf.mid(2) + "\r"), frame(3, 0x100, "\n"),
                    frame(4, 0x100, "TX\r\n", true)});
    check(lines->count() == 1 && lines->item(0)->text().contains(QStringLiteral("中文")),
          "split UTF8 and CRLF correctly; TX ignored");
    log.selectSeq(2);
    check(lines->currentRow() == 0, "fragment-to-line selection");
    check(!log.findChild<QCheckBox *>("terminalFollow")->isChecked(),
          "Historical terminal focus pauses follow visibly");
    auto cfg = log.config();
    cfg.insert("timeoutMs", 100);
    log.applyConfig(cfg);
    hub.eventBatch({frame(5, 0x100, "partial")});
    waitFor(400);
    check(lines->count() == 1 && lines->item(0)->text().contains(QStringLiteral("等待超时")),
          "live partial timeout marker");
    auto *filterLog = log.findChild<QLineEdit *>("terminalFilter");
    filterLog->setText("not found");
    waitFor(150);
    check(lines->count() == 1 && lines->item(0)->isHidden(), "terminal filter retains cache");
    filterLog->clear();
    waitFor(150);
    check(!lines->item(0)->isHidden(), "clear filter reveals retained row");
    rd::TerminalPanel uart(&hub, rd::TerminalPanel::Kind::Uart);
    auto *channels = uart.findChild<QComboBox *>("terminalChannel");
    check(channels != nullptr, "UART channel selector");
    hub.eventBatch({serial(6, "detect\n")});
    check(channels->findText("SERIAL:TEST") >= 0, "external serial auto discovered");
    uart.setChannel("SERIAL:TEST");
    hub.eventBatch({serial(7, "new line\n")});
    auto *u = uart.findChild<QListWidget *>("terminalLines");
    check(u->count() == 1 && u->item(0)->text().contains("new line"), "UART independent external RX");
    // Reconnect epoch must visibly finish old partial data, never mix it with new bytes.
    auto before = serial(8, "old incomplete");
    before.sourceKey = "external-test";
    before.epoch = 1;
    auto after = serial(9, "new only\n");
    after.sourceKey = "external-test";
    after.epoch = 2;
    hub.eventBatch({before, after});
    check(u->count() == 3 && u->item(1)->text().contains(QStringLiteral("断开/epoch 变化")) &&
              u->item(1)->text().contains("old incomplete"),
          "reconnect flushes old partial with marker");
    check(u->item(2)->text().contains("new only") && !u->item(2)->text().contains("old incomplete"),
          "reconnect does not combine epochs");
    rd::TerminalPanel console(&hub, rd::TerminalPanel::Kind::Console);
    console.resize(320,300);console.show();app.processEvents();
    check(console.minimumSizeHint().width()<=335&&console.findChild<QPushButton*>("terminalViewSettings")->isVisible()&&console.findChild<QLineEdit*>("terminalFilter")->isVisible(),"Compact Console keeps search/settings visible");
    check(console.findChild<QComboBox*>("terminalCodec")&&console.findChild<QComboBox*>("terminalFraming")&&console.findChild<QCheckBox*>("terminalHex")->isVisible(),"Decoder/framing in settings, HEX directly visible");

    console.show();
    log.show();
    uart.show();
    app.processEvents();
    qInfo() << "Terminal minimum widths" << console.minimumSizeHint() << log.minimumSizeHint()
            << uart.minimumSizeHint();
    check(console.minimumSizeHint().width() + log.minimumSizeHint().width() + uart.minimumSizeHint().width() <
              865,
          "three terminal docks fit laptop width");
    check(console.minimumSizeHint().height() < 330, "console minimum height fits laptop");
    {
        rd::EventHub compactHub;
        rd::TerminalPanel cli(&compactHub, rd::TerminalPanel::Kind::Console);
        rd::TerminalPanel compactLog(&compactHub, rd::TerminalPanel::Kind::Log);
        rd::TerminalPanel compactUart(&compactHub, rd::TerminalPanel::Kind::Uart);
        auto contained = [](QWidget &panel, const char *name) {
            auto *w = panel.findChild<QWidget *>(QString::fromLatin1(name));
            return w && w->isVisible() && !w->size().isEmpty() &&
                   panel.rect().contains(QRect(w->mapTo(&panel, QPoint()), w->size()));
        };
        cli.setOuterBindingHeader(true);
        compactLog.setOuterBindingHeader(true);
        compactUart.setOuterBindingHeader(true);
        cli.setWorkspaceBinding("CAN0", false);
        compactLog.setWorkspaceBinding("CAN0", false);
        compactUart.setWorkspaceBinding("SERIAL:COM3", false);
        cli.resize(329,276);compactLog.resize(371,276);compactUart.resize(355,276);
        cli.show();compactLog.show();compactUart.show();app.processEvents();
        bool essential = true;
        for(auto *p : {&cli,&compactLog,&compactUart}) {
            for(const char *name : {"terminalFilter","terminalHex","terminalFollow","terminalNext",
                                    "terminalViewSettings","terminalLines","terminalPending"})
                essential &= contained(*p,name);
            essential &= p->findChild<QComboBox *>("terminalChannel")->isHidden() &&
                         p->findChild<QLabel *>("terminalState")->isHidden();
            auto *data = p->findChild<QListWidget *>("terminalLines");
            auto *pending = p->findChild<QLabel *>("terminalPending");
            essential &= data->height() >= 96 && data->horizontalScrollBarPolicy()==Qt::ScrollBarAlwaysOff &&
                         pending->text()==QStringLiteral("缓存 0 行") &&
                         pending->accessibleName()==pending->text() &&
                         pending->toolTip().contains(QStringLiteral("未完结")) &&
                         pending->toolTip().contains(QStringLiteral("裁剪"));
        }
        essential &= cli.size()==QSize(329,276)&&compactLog.size()==QSize(371,276)&&compactUart.size()==QSize(355,276);
        check(essential,"Managed narrow CLI/Log/UART contain real controls, readable data area and full accessible status");
        check(contained(cli,"terminalRxId")&&contained(cli,"consoleTxId")&&contained(cli,"consoleCommand")&&
                  contained(cli,"consoleSend")&&!cli.findChild<QPushButton *>("consoleSend")->isEnabled()&&
                  cli.findChild<QPushButton *>("consoleSend")->toolTip().contains(QStringLiteral("离线")),
              "Managed compact CLI retains IDs and disabled send with explicit offline reason");
        check(contained(compactLog,"terminalRxId")&&
                  compactUart.findChild<QWidget *>("terminalBindingBar")->isHidden()&&
                  !compactLog.findChild<QPushButton *>("consoleSend")&&!compactUart.findChild<QPushButton *>("consoleSend"),
              "Managed Log keeps RX ID and UART removes only redundant binding row; both remain receive-only");
        cli.findChild<QCheckBox *>("terminalFollow")->setChecked(false);
        check(!cli.config()["follow"].toBool(),"Direct Follow toggle retains existing configuration meaning");
        cli.setOuterBindingHeader(false);compactUart.setOuterBindingHeader(false);app.processEvents();
        check(contained(cli,"terminalChannel")&&contained(cli,"terminalState")&&
                  contained(compactUart,"terminalChannel")&&contained(compactUart,"terminalState")&&
                  !cli.findChild<QPushButton *>("consoleSend")->isEnabled(),
              "Detaching header restores internal binding/status without changing send gate");
    }
    check(trace.findChild<QLabel *>("traceStatus")->accessibleName()==
              trace.findChild<QLabel *>("traceStatus")->text()&&
              trace.findChild<QLabel *>("traceFilterStatus")->accessibleName()==
              trace.findChild<QLabel *>("traceFilterStatus")->text(),
          "Trace eliding statuses preserve full accessible logical text");
    rd::TerminalPanel isolated(&hub, rd::TerminalPanel::Kind::Log);
    auto isolatedCfg = isolated.config();
    isolatedCfg["channel"] = "CAN1";
    isolatedCfg["rx"] = "0x312";
    isolatedCfg["rxIdFormat"] = 2;
    isolatedCfg["rxFrameFormat"] = 2;
    isolated.applyConfig(isolatedCfg);
    rd::CanRxFilter subscription;
    check(isolated.passiveLogSubscription(&subscription) && subscription.channel == "CAN1" &&
              subscription.id == 0x312 && subscription.idFormat == 2 && subscription.frameFormat == 2,
          "Passive Log exports exact configured receive subscription");
    auto good = frame(100, 0x312, "FD ext\r\n");
    good.channel = "CAN1";
    good.can.extended = true;
    good.can.fd = true;
    auto std = good;
    std.seq = 101;
    std.can.extended = false;
    std.can.data = "STD\r\n";
    auto classic = good;
    classic.seq = 102;
    classic.can.fd = false;
    classic.can.data = "Classic\r\n";
    auto other = good;
    other.seq = 103;
    other.channel = "CAN0";
    other.can.data = "other\r\n";
    auto transmit = good;
    transmit.seq = 104;
    transmit.tx = true;
    transmit.can.data = "TX\r\n";
    hub.eventBatch({good, std, classic, other, transmit});
    auto *isolatedLines = isolated.findChild<QListWidget *>("terminalLines");
    check(isolatedLines->count() == 1 && isolatedLines->item(0)->text().contains("FD ext"),
          "Independent Log filters channel, ID format, FD/Classic and RX-only");
    auto saved = isolated.config();
    check(saved["rxIdFormat"].toInt() == 2 && saved["rxFrameFormat"].toInt() == 2,
          "Independent RX formats persist in panel config");
    saved["rx"] = "0x800";
    saved["rxIdFormat"] = 1;
    isolated.applyConfig(saved);
    check(!isolated.passiveLogSubscription(&subscription),
          "Impossible standard-ID subscription is explicitly invalid");
    isolated.applyConfig(isolatedCfg);
    auto fragment = [&](quint64 seq, quint64 sourceSeq, quint32 id, const QByteArray &data) {
        auto e = good;
        e.seq = seq;
        e.sourceKey = "synthetic-can1-rx";
        e.epoch = 1;
        e.sourceSeq = sourceSeq;
        e.can.id = id;
        e.can.data = data;
        return e;
    };
    hub.eventBatch({fragment(201, 1, 0x312, "head"), fragment(202, 2, 0x333, "other"),
                    fragment(203, 3, 0x312, "tail\r\n")});
    check(isolatedLines->count() == 1 && isolatedLines->item(0)->text().contains("headtail"),
          "Other observed CAN IDs do not create a false fragment gap");
    hub.eventBatch({fragment(204, 4, 0x312, "old"), fragment(205, 6, 0x312, "new\r\n")});
    check(isolatedLines->count() == 3 &&
              isolatedLines->item(1)->text().contains(QStringLiteral("源序号间断")) &&
              isolatedLines->item(1)->text().contains("old") &&
              isolatedLines->item(2)->text().contains(QStringLiteral("完整性未知")) &&
              isolatedLines->item(2)->text().contains("new") &&
              !isolatedLines->item(2)->text().contains("oldnew"),
          "Missing source sequence terminates pending line and labels subsequent boundary uncertain");
    check(isolated.findChild<QLabel *>("terminalPending")->text().contains(QStringLiteral("源间断 1")),
          "Source continuity uncertainty is visible independently of raw recorder loss");

    // A completed stream must not displace an older partial line at the 32-stream cap.
    isolated.applyConfig(isolatedCfg);
    QVector<rd::RawEvent> burst;
    for (int i = 0; i < 33; ++i) {
        auto e = fragment(300 + i, 1, 0x312, i == 1 ? "done\r\n" : "head");
        e.sourceKey = QStringLiteral("test-stream-%1").arg(i);
        burst.append(e);
    }
    auto tail = fragment(333, 2, 0x312, "tail\r\n");
    tail.sourceKey = burst.first().sourceKey;
    burst.append(tail);
    hub.eventBatch(burst);
    check(isolatedLines->count() == 2 && isolatedLines->item(0)->text().contains("done") &&
              isolatedLines->item(1)->text().contains("headtail"),
          "Stream eviction prefers completed rows over pending data");
    isolated.applyConfig(isolatedCfg);
    burst.clear();
    for (int i = 0; i < 33; ++i) {
        auto e = fragment(400 + i, 1, 0x312, QByteArray::number(i));
        e.sourceKey = QStringLiteral("busy-stream-%1").arg(i);
        burst.append(e);
    }
    hub.eventBatch(burst);
    check(isolatedLines->count() == 1 &&
              isolatedLines->item(0)->data(Qt::UserRole).toULongLong() == 400,
          "When all streams are pending, evict by original event order");

    // Professional Trace: numeric filters, strict whole-byte match, preset restore and safe raw CSV.
    rd::TracePanel pro(&hub);
    auto *pt = pro.findChild<QTableView *>("traceTable");
    auto *pid = pro.findChild<QLineEdit *>("traceIdFilter"),
         *ph = pro.findChild<QLineEdit *>("traceHexFilter");
    auto *pft = pro.findChild<QComboBox *>("traceFrameType"),
         *pif = pro.findChild<QComboBox *>("traceIdFormat");
    auto a = frame(301, 0x100, QByteArray::fromHex("123434"));
    a.monoNs = 1234567890123;
    a.captureMonoNs = 1234567890000;
    a.sourceKey = "=synthetic";
    a.note = "+formula";
    a.sourceSeq = 11;
    auto otherId = a;
    otherId.seq = 302;
    otherId.can.id = 0x1000;
    otherId.can.extended = true;
    otherId.can.fd = false;
    auto c = a;
    c.seq = 303;
    c.can.id = 0x210;
    c.can.data = QByteArray::fromHex("127F34");
    c.can.extended = true;
    auto e = a;
    e.seq = 304;
    e.can.id = 0x211;
    e.can.data = QByteArray::fromHex("123445");
    e.tx = true;
    hub.eventBatch({a, otherId, c, e});
    pid->setText("0x100");
    waitFor(130);
    check(pt->model()->rowCount() == 1, "numeric ID exact, not substring");
    auto *filterNotice = pro.findChild<QLabel *>("traceFilterStatus");
    check(filterNotice && filterNotice->text().isEmpty(), "normal exact mode has no redundant syntax legend");
    QJsonObject legacy = pro.config();
    legacy.remove("idMode");
    legacy["id"] = "100";
    pro.applyConfig(legacy);
    check(pro.config()["idMode"].toInt() == 1 && pt->model()->rowCount() == 2 &&
          filterNotice && filterNotice->text().contains(QStringLiteral("子串")),
          "legacy project explicitly retains substring ID behavior");
    auto exact = pro.config();
    exact["idMode"] = 0;
    exact["id"] = "0x100";
    pro.applyConfig(exact);
    check(pt->model()->rowCount() == 1, "return to exact numeric ID mode");
    pid->setText("256,0x210-0x211");
    waitFor(130);
    check(pt->model()->rowCount() == 3, "decimal and hex ID list/range");
    ph->setText("12 ?? 34");
    waitFor(130);
    check(pt->model()->rowCount() == 2, "payload wildcard byte alignment");
    ph->setText("1");
    waitFor(130);
    check(pt->model()->rowCount() == 0 &&
              pro.findChild<QLabel *>("traceFilterStatus")->text().contains(QStringLiteral("格式错误")),
          "invalid HEX visibly rejects");
    ph->clear();
    pid->setText("0x210-0x100");
    waitFor(130);
    check(pt->model()->rowCount() == 0, "reversed numeric ID range rejects");
    pid->setText("0x100,0x210");
    waitFor(130);
    pft->setCurrentIndex(2);
    pif->setCurrentIndex(2);
    check(pt->model()->rowCount() == 1, "FD and EXT filter");
    check(pro.saveFilterPreset("Demo") && !pro.saveFilterPreset("Demo"),
          "named preset save, duplicate protected");
    pid->clear();
    pif->setCurrentIndex(0);
    waitFor(130);
    check(pro.applyFilterPreset("Demo") && pt->model()->rowCount() == 1, "preset restores exact filters");
    auto cfgPro = pro.config();
    QJsonArray cols = cfgPro["columns"].toArray();
    QJsonObject hide = cols[0].toObject();
    hide["hidden"] = true;
    cols[0] = hide;
    const int payloadPosition = pt->horizontalHeader()->visualIndex(8);
    QJsonObject width = cols[payloadPosition].toObject();
    width["width"] = 456;
    width["hidden"] = true;
    cols.removeAt(payloadPosition);
    cols.insert(2, width);
    cfgPro["columns"] = cols;
    pro.applyConfig(cfgPro);
    check(!pt->isColumnHidden(0) && pt->isColumnHidden(8) && pt->horizontalHeader()->visualIndex(8) == 2,
          "column restore order/hide, essential time cannot be hidden");
    auto restored = pro.config()["columns"].toArray();
    bool remembered = false;
    for (const auto &v : restored)
        if (v.toObject()["index"].toInt() == 8)
            remembered = v.toObject()["width"].toInt() == 456;
    check(remembered, "hidden column retains saved width");
    pro.resetColumns();
    const auto *resetHeader = pt->horizontalHeader();
    check(!pt->isColumnHidden(8) && resetHeader->visualIndex(3) == 2 &&
          resetHeader->visualIndex(21) == 3 && resetHeader->visualIndex(4) == 4 &&
          resetHeader->visualIndex(2) == 5 && resetHeader->visualIndex(7) == 6 &&
          resetHeader->visualIndex(8) == 7 && pt->columnWidth(8) >= 200,
          "column reset restores ID, name, type, direction, byte length and payload in order");
    pif->setCurrentIndex(0);
    pft->setCurrentIndex(0);
    pid->setText("0x100");
    waitFor(130);
    QTemporaryDir tmp;
    QString path = tmp.filePath("trace.csv"), error;
    check(pro.exportVisibleCsv(path, &error), "visible raw CSV export");
    QFile out(path);
    QByteArray content;
    if (out.open(QIODevice::ReadOnly))
        content = out.readAll();
    check(content.contains("1234567890123") && content.contains("1234567890000") &&
              content.contains("'=synthetic") && content.contains("'+formula") &&
              content.contains("12 34 34"),
          "CSV exact nanoseconds, payload and formula-safe metadata");
    check(!pro.exportVisibleCsv(path, &error), "CSV refuses overwrite");
    pro.showAggregate(true);
    check(!pro.exportVisibleCsv(tmp.filePath("aggregate.csv"), &error), "aggregate not mis-exported as raw");
    pro.showAggregate(false);
    pro.resize(830, 400);
    pro.show();
    app.processEvents();
    check(pro.minimumSizeHint().width() < 865, "Trace compact panel for laptop center");
    pro.resize(1180, 620);
    app.processEvents();
    check(pro.findChild<QPushButton *>("traceColumns")->isVisible(),
          "column controls accessible in larger workspace");
    check(pro.findChild<QPushButton*>("traceMoreActions")->isVisible()&&pro.findChild<QPushButton*>("traceCopy")&&pro.findChild<QPushButton*>("traceExportCsv"),"Trace secondary copy/export reachable via real overflow");
    const auto beforeTheme=pro.config();
    const auto lightId=pt->model()->index(0,3).data(Qt::ForegroundRole).value<QBrush>().color();
    rd::theme::setAppearance(app,rd::theme::Appearance::Dark);pro.refreshTheme();log.refreshTheme();console.refreshTheme();uart.refreshTheme();app.processEvents();
    const auto darkId=pt->model()->index(0,3).data(Qt::ForegroundRole).value<QBrush>().color();
    check(lightId.isValid()&&darkId==rd::theme::color(rd::theme::Tone::Primary)&&darkId!=lightId&&pt->model()->rowCount()==1,"Live dark theme recolors Trace model without clearing events");
    check(pro.config()["id"].toString()==beforeTheme["id"].toString(),"Theme switch preserves exact filter");
    rd::theme::setAppearance(app,rd::theme::Appearance::Light);pro.refreshTheme();log.refreshTheme();console.refreshTheme();uart.refreshTheme();


    rd::TerminalPanel signalLog(&hub, rd::TerminalPanel::Kind::Log);
    QVector<rd::TerminalLine> received;
    QObject::connect(&signalLog, &rd::TerminalPanel::textLineReady, &signalLog,
                     [&](const rd::TerminalLine &line) { received.append(line); });
    auto fa = frame(401, 0x100, "WA"), fb = frame(402, 0x100, "RN\r\n");
    fa.sourceKey = fb.sourceKey = "mock-channel";
    fa.epoch = fb.epoch = 9;
    fa.sourceSeq = 1;
    fb.sourceSeq = 2;
    hub.eventBatch({fa, fb, frame(403, 0x100, "TX\r\n", true)});
    check(received.size() == 1 && received[0].text == "WARN" && received[0].complete &&
              !received[0].uncertain && received[0].panelRole == "Log" &&
              received[0].fragmentSeqs == QVector<quint64>{401, 402} &&
              received[0].firstMonoNs == fa.monoNs && received[0].lastMonoNs == fb.monoNs,
          "passive text signal retains immutable fragment refs and times");
    signalLog.applyConfig(signalLog.config());
    check(received.size() == 1, "history rebuild emits no completed text signal");
    auto *liveRows = signalLog.findChild<QListWidget *>("terminalLines");
    int removals = 0;
    QObject::connect(liveRows->model(), &QAbstractItemModel::rowsRemoved, &signalLog,
                     [&](const QModelIndex &, int, int) { ++removals; });
    QVector<rd::RawEvent> packets;
    for (int i = 0; i < 2500; ++i)
        packets.append(frame(1000 + i, 0x100, "ok\r\n"));
    hub.eventBatch(packets);
    check(liveRows->count() == 2000 && received.size() == 2501 &&
          liveRows->item(0)->data(Qt::UserRole).toULongLong() == 1500,
          "live triggers receive every row including those rolled out before display");
    liveRows->setCurrentRow(100);
    auto *selected = liveRows->currentItem();
    removals = 0;
    for (int i = 0; i < 50; ++i)
        packets[i].seq = 3500 + i;
    hub.eventBatch(packets.mid(0, 50));
    check(removals == 1 && liveRows->currentItem() == selected && liveRows->currentRow() == 50,
          "single batch removal preserves surviving selection");
    for (int i = 0; i < 60; ++i)
        packets[i].seq = 3550 + i;
    hub.eventBatch(packets.mid(0, 60));
    check(removals == 2 && !liveRows->currentItem() && liveRows->count() == 2000,
          "evicted selection is cleared without selecting a replacement");
    return fail ? 1 : 0;
}
