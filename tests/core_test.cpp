// SPDX-License-Identifier: MIT
#include "../core/engine.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <QFile>
#include <QDebug>

namespace {
int failures = 0;
#define CHECK(test)                                                                                          \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            qCritical().noquote() << "FAIL" << __LINE__ << #test;                                            \
            ++failures;                                                                                      \
        }                                                                                                    \
    } while (false)
void waitMs(int ms) {
    QEventLoop l;
    QTimer::singleShot(ms, &l, &QEventLoop::quit);
    l.exec();
}
int txCount(const QVector<rd::RawEvent> &list) {
    int n = 0;
    for (const auto &e : list)
        if (e.tx)
            ++n;
    return n;
}
rd::RawEvent rx(quint32 id, const QByteArray &bytes, const QString &channel = "CAN0") {
    rd::RawEvent e;
    e.channel = channel;
    e.can.id = id;
    e.can.data = bytes;
    e.data = bytes;
    return e;
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using namespace rd;
    CHECK(hexBytes(QByteArray::fromHex("01aBff")) == "01 AB FF");
    CHECK(formatId(0x100) == "0x100");
    CHECK(formatId(0x1fffffff) == "0x1FFFFFFF");
    for (int n = 0; n <= 8; ++n)
        CHECK(dlcForLen(n) == n);
    CHECK(dlcForLen(12) == 9 && dlcForLen(64) == 15);
    CHECK(dlcForLen(9) == -1 && dlcForLen(11) == -1 && dlcForLen(65) == -1 && dlcForLen(-1) == -1);
    CanPacket p;
    p.id = 0x581;
    p.data = QByteArray(12, 'a');
    QString err;
    CHECK(validateCan(p, &err) && err.isEmpty());
    p.fd = false;
    CHECK(!validateCan(p, &err) && !err.isEmpty());
    p.data = "a";
    p.brs = true;
    CHECK(!validateCan(p));
    p.brs = false;
    CHECK(validateCan(p));
    p.id = 0x800;
    CHECK(!validateCan(p));
    p.extended = true;
    CHECK(validateCan(p));
    p.id = 0x20000000;
    CHECK(!validateCan(p));
    const auto fragments = fragmentConsole("DEMO_1234");
    CHECK(fragments.size() == 2 && fragments.at(0) == "DEMO_123" && fragments.at(1) == "4\r\n");
    CHECK(fragmentConsole("OK\r\n") == QVector<QByteArray>{"OK\r\n"});
    LineAssembler line;
    CHECK(line.feed("OK_1234\r").isEmpty());
    CHECK(line.feed("\n") == QStringList{"OK_1234"});
    const QByteArray utf = QString::fromUtf8("温度").toUtf8();
    CHECK(line.feed(utf.left(1)).isEmpty());
    CHECK(line.feed(utf.mid(1) + "\r\n") == QStringList{QString::fromUtf8("温度")});
    CHECK(line.feed("A\r\nB\r\n") == QStringList({"A", "B"}));
    CHECK(line.feed("partial").isEmpty());
    CHECK(line.flushPartial().size() == 1);
    CHECK(line.flushPartial().isEmpty());
    LineAssembler lf(false);
    CHECK(lf.feed("a\nB\r\n") == QStringList({"a", "B"}));
    LineAssembler tiny(true, 4);
    CHECK(tiny.feed("12345").size() == 1);

    EventHub hub;
    QVector<RawEvent> delivered;
    QObject::connect(&hub, &EventHub::eventBatch,
                     [&](const QVector<RawEvent> &events) { delivered += events; });
    hub.seedDemo();
    CHECK(hub.snapshot().size() == 7);
    CHECK(delivered.size() == 7);
    int monitor = 0, log = 0, console = 0, other = 0, uart = 0;
    LineAssembler logLines, consoleLines;
    QStringList logs, consoles;
    for (const auto &e : hub.snapshot()) {
        if (e.serial) {
            ++uart;
            continue;
        }
        if (e.channel != "CAN0") {
            ++other;
            continue;
        }
        ++monitor;
        if (e.can.id == 0x100) {
            ++log;
            logs += logLines.feed(e.data);
        }
        if (e.can.id == 0x580) {
            ++console;
            consoles += consoleLines.feed(e.data);
        }
    }
    CHECK(monitor == 5 && log == 2 && console == 2 && other == 1 && uart == 1);
    CHECK(logs == QStringList{"INFO ok"} && consoles == QStringList{"OK_1234"});
    p = CanPacket{};
    p.id = 0x581;
    p.data = "x";
    CHECK(!hub.enqueueCan("CAN0", p, &err));
    hub.setTxArmed(true);
    CHECK(!hub.txArmed());
    hub.startMock();
    hub.setTxArmed(true);
    CHECK(hub.txArmed());
    CHECK(!hub.enqueueCan("CAN9", p, &err));
    CHECK(hub.enqueueCan("CAN0", p, &err));
    hub.stopAllTx();
    waitMs(50);
    CHECK(txCount(hub.snapshot()) == 0 && !hub.txArmed());
    hub.setTxArmed(true);
    CHECK(hub.enqueueConsole("CAN0", 0x581, "DEMO_1234"));
    p.data = "Z";
    CHECK(hub.enqueueCan("CAN0", p));
    waitMs(50);
    QVector<RawEvent> tx;
    for (const auto &e : hub.snapshot())
        if (e.tx)
            tx.append(e);
    CHECK(tx.size() == 3);
    if (tx.size() == 3)
        CHECK(tx[0].data == "DEMO_123" && tx[1].data == "4\r\n" && tx[2].data == "Z");
    hub.stopMock();
    CHECK(!hub.txArmed() && !hub.isMockRunning());
    QTemporaryDir temp;
    CHECK(temp.isValid());
    const QString path = temp.filePath("trace.jsonl");
    CHECK(hub.startRecording(path, &err));
    hub.injectMock(rx(0x100, "hello\r\n"));
    RawEvent serial;
    serial.channel = "COM7";
    serial.serial = true;
    serial.data = QByteArray("\0\1\xff", 3);
    hub.injectMock(serial);
    hub.stopRecording();
    CHECK(!hub.recording());
    CHECK(!hub.startRecording(path, &err)); // existing trace never truncated
    CHECK(hub.loadReplay(path, &err));
    CHECK(hub.replayMode());
    const auto saved = hub.snapshot();
    CHECK(saved.size() == 2);
    if (saved.size() == 2)
        CHECK(saved[0].data == "hello\r\n" && saved[1].serial && saved[1].data == serial.data &&
              saved[0].seq < saved[1].seq && saved[0].monoNs <= saved[1].monoNs);
    hub.startMock();
    hub.setTxArmed(true);
    CHECK(!hub.enqueueCan("CAN0", p));
    CHECK(!hub.txArmed() && !hub.isMockRunning());
    CHECK(!hub.startRecording(temp.filePath("bad.jsonl")));
    hub.injectMock(rx(0x100, "ignore"));
    CHECK(hub.snapshot().size() == 2);
    const QString bad = temp.filePath("truncated.jsonl");
    QFile broken(bad);
    CHECK(broken.open(QIODevice::WriteOnly));
    broken.write("{\"type\":\"radardesk\",\"schema\":1,\"source\":\"mock\"}\n{");
    broken.close();
    CHECK(!hub.loadReplay(bad, &err));
    CHECK(hub.replayMode() && hub.snapshot().size() == 2);
    hub.leaveReplay();
    CHECK(!hub.replayMode() && hub.snapshot().isEmpty());
    for (int i = 0; i < 4200; ++i)
        hub.injectMock(rx(0x100, "x"));
    CHECK(hub.droppedCount() == 104);
    CHECK(hub.totalCount() == 4200);
    CHECK(hub.snapshot().size() == 4200);
    qInfo().noquote() << (failures ? "FAIL" : "PASS") << "RadarDesk mock core checks, failures:" << failures;
    return failures ? 1 : 0;
}
