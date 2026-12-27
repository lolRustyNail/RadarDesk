// SPDX-License-Identifier: MIT
#include "drivers/serial_receiver.h"
#include "drivers/serial_panel.h"
#include "core/engine.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSpinBox>
#include <limits>
#include <QPushButton>
#include <QMessageBox>
#include <QAbstractButton>
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QTimer>
#include <QDebug>
#include <pty.h>
#include <unistd.h>
#include <fcntl.h>
using namespace rd::drivers;
int main(int argc, char **argv) {
    // Native widgets and dialogs under the offscreen Qt platform; PTYs only.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int master = -1, slave = -1;
    char name[256] = {};
    if (openpty(&master, &slave, name, nullptr, nullptr) != 0) {
        qCritical() << "FAIL PTY create";
        return 1;
    }
    ::close(slave);
    SerialReceiver rx;
    QString error;
    SerialRxConfig config;
    config.port = QString::fromLocal8Bit(name);
    QByteArray all;
    int maxChunk = 0;
    QObject::connect(&rx, &SerialReceiver::received, &app, [&](const QByteArray &b) {
        all += b;
        maxChunk = qMax(maxChunk, int(b.size()));
    });
    auto check = [](bool ok, const char *n) {
        qInfo() << (ok ? "PASS" : "FAIL") << n;
        return ok;
    };
    bool pass = true;
    pass &= check(!rx.isOpen(), "Default closed");
    SerialRxConfig invalid = config;
    invalid.baud = 1;
    pass &= check(!rx.open(invalid, &error) && !rx.isOpen(), "Invalid config rejected");
    pass &= check(rx.open(config, &error), "Explicit PTY RX-only open");
    if (!rx.isOpen()) {
        qCritical() << error;
        ::close(master);
        return 1;
    }
    pass &= check(!rx.open(config, &error), "Duplicate open rejected");
    pass &= check(!rx.txStatus().capable && !rx.armTx(&error) && !rx.enqueueTx("blocked", &error),
                  "Default read-only receiver cannot arm or write");
    QByteArray payload;
    for (int i = 0; i < 18000; ++i)
        payload.append(char(i & 255));
    int offset = 0;
    QElapsedTimer timer;
    timer.start();
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    while (timer.elapsed() < 3000 && all.size() < payload.size()) {
        if (offset < payload.size()) {
            const auto n =
                ::write(master, payload.constData() + offset, qMin<qsizetype>(1024, payload.size() - offset));
            if (n > 0)
                offset += int(n);
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        usleep(1000);
    }
    pass &= check(all == payload && rx.bytesReceived() == quint64(payload.size()), "Exact PTY binary bytes");
    pass &= check(maxChunk > 0 && maxChunk <= 4096, "Receive chunks bounded");
    char c = 0;
    pass &= check(::read(master, &c, 1) < 0, "No adapter outbound bytes");
    rx.close();
    pass &= check(!rx.isOpen(), "Close releases port");
    pass &= check(rx.open(config, &error), "Explicit reopen");
    pass &= check(rx.bytesReceived() == 0, "Reopen counters reset");
    rx.close();
    int master2 = -1, slave2 = -1;
    char name2[256] = {};
    if (openpty(&master2, &slave2, name2, nullptr, nullptr) != 0) {
        ::close(master);
        return 1;
    }
    ::close(slave2);
    fcntl(master2, F_SETFL, fcntl(master2, F_GETFL) | O_NONBLOCK);
    SerialRegistry registry;
    SerialRxConfig c1 = config, c2 = config;
    c2.port = QString::fromLocal8Bit(name2);
    const auto s1 = SerialRegistry::sourceForPort(c1.port), s2 = SerialRegistry::sourceForPort(c2.port);
    QHash<QString, QByteArray> received;
    QObject::connect(&registry, &SerialRegistry::received, &app,
                     [&](const QString &source, const QByteArray &b) { received[source] += b; });
    pass &= check(!s1.isEmpty() && !s2.isEmpty() && s1 != s2, "Distinct normalized sources");
    pass &=
        check(registry.open(c1, &error) && registry.open(c2, &error) && registry.activeSources().size() == 2,
              "Independent simultaneous PTY opens");
    pass &= check(!registry.open(c1, &error) && registry.activeSources().size() == 2,
                  "Registry duplicate source rejected");
    auto alias = c1;
    alias.port.replace("/dev/pts/", "/dev/pts/./");
    pass &= check(SerialRegistry::sourceForPort(alias.port) == s1 && !registry.open(alias, &error),
                  "Canonical alias duplicate rejected");
    auto bad = c1;
    bad.port = "tcp://example.invalid:1000";
    pass &= check(!registry.open(bad, &error) && registry.activeSources().size() == 2,
                  "Non-local invalid candidate rejected");
    const QByteArray p1 = QByteArray::fromHex("000102ff80100a"), p2 = QByteArray::fromHex("aa007f80bb1234");
    ::write(master, p1.data(), p1.size());
    ::write(master2, p2.data(), p2.size());
    timer.restart();
    while (timer.elapsed() < 2000 && (received[s1].size() < p1.size() || received[s2].size() < p2.size())) {
        app.processEvents(QEventLoop::AllEvents, 10);
        usleep(1000);
    }
    pass &= check(received[s1] == p1 && received[s2] == p2, "Independent simultaneous binary streams exact");
    pass &= check(::read(master, &c, 1) < 0 && ::read(master2, &c, 1) < 0,
                  "Neither registry source emits outbound bytes");
    const auto gen1 = registry.generation(s1), gen2 = registry.generation(s2);
    registry.close(s1);
    pass &= check(registry.activeSources() == QStringList{s2}, "Close one preserves other");
    const QByteArray tail("second");
    ::write(master2, tail.data(), tail.size());
    timer.restart();
    while (timer.elapsed() < 2000 && received[s2].size() < p2.size() + tail.size()) {
        app.processEvents(QEventLoop::AllEvents, 10);
        usleep(1000);
    }
    pass &= check(received[s2] == p2 + tail && registry.generation(s2) == gen2,
                  "Other port remains receiving and generation stable");
    pass &=
        check(registry.open(c1, &error) && registry.generation(s1) > gen1 && registry.bytesReceived(s1) == 0,
              "Reopen gets new generation and reset byte count");
    registry.closeAll();
    pass &= check(registry.activeSources().isEmpty(), "Close all releases both");

    // All transmission tests use local virtual PTYs, no physical hardware.
    QByteArray text, binary, parsed;
    pass &= check(parseSerialPayload(QStringLiteral("hello"), false, "\r\n", &text, &error) &&
                      text == QByteArray("hello\r\n") &&
                      parseSerialPayload(QStringLiteral("00 FF 01 7f"), true, {}, &binary, &error) &&
                      binary == QByteArray::fromHex("00ff017f"),
                  "Text and HEX parser preserves exact suffix and embedded NULL");
    pass &= check(!parseSerialPayload("0x23", true, {}, &parsed, &error) &&
                      !parseSerialPayload("123", true, {}, &parsed, &error) &&
                      !parseSerialPayload("hello", false, "invalid", &parsed, &error) &&
                      !parseSerialPayload("", false, {}, &parsed, &error),
                  "Invalid HEX/suffix/empty payload rejected");
    auto txCfg = c1;
    txCfg.allowTx = true;
    auto passive = c2;
    pass &= check(registry.open(txCfg, &error) && registry.open(passive, &error), "Explicit TX-capable and independent RX-only ports");
    pass &= check(registry.txStatus(s1).capable && !registry.txStatus(s1).armed &&
                      !registry.txStatus(s2).capable && !registry.enqueueTx(s1, binary, &error) &&
                      !registry.armTx(s2, &error),
                  "Open with TX capability still disarmed; other port remains RX-only");
    QHash<QString, QByteArray> confirmed;
    QStringList notices;
    QObject::connect(&registry, &SerialRegistry::txWritten, &app,
                     [&](const QString &source, const QByteArray &bytes) { confirmed[source] += bytes; });
    QObject::connect(&registry, &SerialRegistry::txNotice, &app,
                     [&](const QString &source, const QString &notice) { notices << source + notice; });
    auto readMaster = [](int fd) {
        QByteArray bytes;
        char buffer[4096];
        while (true) {
            const auto n = ::read(fd, buffer, sizeof(buffer));
            if (n <= 0)
                break;
            bytes.append(buffer, n);
        }
        return bytes;
    };
    auto drainFor = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            app.processEvents(QEventLoop::AllEvents, 5);
            usleep(1000);
        }
    };
    drainFor(40);
    pass &= check(readMaster(master).isEmpty() && readMaster(master2).isEmpty() && confirmed.isEmpty(),
                  "No hidden bytes on open or disarmed enqueue");
    pass &= check(registry.armTx(s1, &error) && registry.enqueueTx(s1, binary, &error) &&
                      registry.enqueueTx(s1, text, &error), "Explicit arm and one-shot queue on selected port");
    QByteArray observed;
    timer.restart();
    while (timer.elapsed() < 2000 && (observed.size() < binary.size() + text.size() ||
                                      confirmed[s1].size() < binary.size() + text.size())) {
        app.processEvents(QEventLoop::AllEvents, 10);
        observed += readMaster(master);
        usleep(1000);
    }
    pass &= check(observed == binary + text && confirmed[s1] == observed &&
                      registry.txStatus(s1).bytesWritten == quint64(observed.size()) &&
                      !registry.txStatus(s1).pendingBytes && !registry.txStatus(s1).inFlightBytes &&
                      readMaster(master2).isEmpty() && confirmed[s2].isEmpty(),
                  "Actual PTY output exact binary/text, confirmed exact bytes, no cross-port TX");
    // Do not process events between enqueue and stop: all app-queued bytes
    // must be cancellable without sending a prefix.
    const auto previous = confirmed[s1];
    const QByteArray limit(65536, char(0xa5));
    pass &= check(registry.enqueueTx(s1, limit, &error) && !registry.enqueueTx(s1, "x", &error) &&
                      registry.txStatus(s1).pendingBytes == 65536,
                  "Byte queue cap enforced atomically");
    registry.stopTx(s1);
    drainFor(40);
    pass &= check(!registry.txStatus(s1).armed && !registry.txStatus(s1).pendingBytes &&
                      registry.txStatus(s1).cancelledBytes == 65536 &&
                      confirmed[s1] == previous && readMaster(master).isEmpty() && !notices.isEmpty(),
                  "Stop cancels unsent bytes with no hidden output");
    pass &= check(registry.armTx(s1, &error), "Fresh explicit re-arm");
    bool admitted = true;
    for (int n = 0; n < 64; ++n)
        admitted &= registry.enqueueTx(s1, "x", &error);
    pass &= check(admitted && !registry.enqueueTx(s1, "y", &error) &&
                      registry.txStatus(s1).pendingMessages == 64,
                  "Message queue cap enforced");
    registry.stopAllTx();
    drainFor(40);
    pass &= check(!registry.txStatus(s1).armed && readMaster(master).isEmpty(),
                  "Global stop clears unsent queue and disarms all ports");
    // Exercise backpressure from a non-reading PTY. Stop must not submit
    // additional application bytes; already host-driver submitted bytes may finish.
    pass &= check(registry.armTx(s1, &error) && registry.enqueueTx(s1, limit, &error),
                  "Bounded large write accepted for chunked transfer");
    drainFor(30);
    const auto beforeStop = registry.txStatus(s1);
    registry.stopTx(s1);
    QByteArray tailTx;
    timer.restart();
    while (timer.elapsed() < 1500 && registry.txStatus(s1).inFlightBytes) {
        tailTx += readMaster(master);
        app.processEvents(QEventLoop::AllEvents, 5);
        usleep(1000);
    }
    drainFor(30);
    tailTx += readMaster(master);
    const auto afterStop = registry.txStatus(s1);
    const auto submitted = quint64(limit.size() - beforeStop.pendingBytes);
    pass &= check(afterStop.bytesWritten - quint64(previous.size()) <= submitted &&
                      tailTx.size() <= qsizetype(submitted) &&
                      tailTx == limit.left(tailTx.size()) && !afterStop.armed && !afterStop.pendingBytes,
                  "Stop does not submit additional chunks after driver backpressure");
    registry.close(s1);
    pass &= check(registry.activeSources() == QStringList{s2} &&
                      !registry.enqueueTx(s1, binary, &error),
                  "Detach disarms TX capability and preserves separate RX source");
    pass &= check(registry.open(txCfg, &error) && !registry.txStatus(s1).armed &&
                      !registry.enqueueTx(s1, binary, &error),
                  "Reopen never re-arms or resumes TX");
    drainFor(40);
    pass &= check(readMaster(master).isEmpty(), "No auto-retry bytes after reopen");
    registry.closeAll();

    // End-to-end native panel: confirm exact local PTY dialogs programmatically,
    // exercise real controls and central raw recording, never actual hardware.
    {
        rd::EventHub hub;
        SerialPanel panel(&hub);
        panel.resize(930, 620);
        panel.show();
        auto *nameField = panel.findChild<QLineEdit *>("serialPortName");
        auto *allow = panel.findChild<QCheckBox *>("serialAllowTx");
        auto *open = panel.findChild<QPushButton *>("serialOpen");
        auto *arm = panel.findChild<QPushButton *>("serialArmTx");
        auto *send = panel.findChild<QPushButton *>("serialSendTx");
        auto *format = panel.findChild<QComboBox *>("serialTxFormat");
        auto *input = panel.findChild<QLineEdit *>("serialTxInput");
        const bool controls = nameField && allow && open && arm && send && format && input;
        pass &= check(controls, "Native SerialPanel controls exist");
        if (controls) {
            auto confirm = [&] {
                QTimer::singleShot(0, &panel, [] {
                    auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if (dialog && dialog->button(QMessageBox::Yes))
                        dialog->button(QMessageBox::Yes)->click();
                });
            };
            pass &= check(!allow->isChecked() && !arm->isEnabled() && !send->isEnabled() &&
                              !panel.anyTxArmed(),
                          "Native panel defaults disconnected/read-only and disarmed");
            nameField->setText(c1.port);
            allow->setChecked(true);
            confirm();
            open->click();
            pass &= check(panel.activeSources() == QStringList{s1} && !allow->isChecked() &&
                              arm->isEnabled() && !send->isEnabled(),
                          "Native explicit open grants only selected port capability, clears next-open opt-in");
            confirm();
            arm->click();
            format->setCurrentIndex(1);
            input->setText(QStringLiteral("00 42 FF"));
            pass &= check(panel.anyTxArmed() && send->isEnabled(), "Native explicit per-port arm + HEX validation");
            QTemporaryDir capture;
            const auto file = capture.filePath("serial-ui-pty.jsonl");
            pass &= check(capture.isValid() && hub.startRecording(file, &error),
                          "Start real central recording of synthetic PTY");
            send->click();
            QByteArray output;
            timer.restart();
            while (timer.elapsed() < 2000 && (output.size() < 3 || panel.hasPendingSerialTx())) {
                app.processEvents(QEventLoop::AllEvents, 10);
                output += readMaster(master);
                usleep(1000);
            }
            const auto events = hub.snapshot();
            bool confirmedEvent = false;
            for (const auto &event : events)
                confirmedEvent |= event.serial && event.tx && event.channel == s1 &&
                                  event.data == QByteArray::fromHex("0042ff");
            pass &= check(output == QByteArray::fromHex("0042ff") && confirmedEvent &&
                              !panel.hasPendingSerialTx(),
                          "Native Send button writes exact PTY bytes and records confirmed serial TX event");
            panel.stopAllSerialTx();
            pass &= check(!panel.anyTxArmed() && !send->isEnabled(), "Native global stop disarms TX");
            hub.stopRecording();
            // UI restoration never opens; entering replay cannot transmit.
            panel.closePort();
            pass &= check(hub.loadReplay(file, &error) && hub.replayMode() && !open->isEnabled() &&
                              panel.activeSources().isEmpty() && !send->isEnabled(),
                          "Recorded PTY replay opens with physical UI disabled");
            drainFor(30);
            pass &= check(readMaster(master).isEmpty(), "Replay creates no hidden physical output");
            hub.leaveReplay();
            pass &= check(panel.activeSources().isEmpty() && !panel.anyTxArmed(),
                          "Leaving replay does not reopen or re-arm SerialPanel");
            // Transition the isolated legacy panel to managed ownership:
            // use the already authorized virtual PTY only, no hardware.
            nameField->setText(c1.port);allow->setChecked(false);confirm();open->click();
            pass &= check(panel.activeSources()==QStringList{s1},"Explicit legacy PTY RX reopen for ownership test");
            panel.setWorkspaceSources({s1,s2,s1,QStringLiteral("SERIAL:/dev/pts/\tbad")});
            pass &= check(panel.activeSources().isEmpty()&&!panel.anyTxArmed()&&nameField->isReadOnly()&&
                              nameField->text().isEmpty()&&send->isHidden()&&!panel.selectWorkspaceSource(QStringLiteral("SERIAL:/dev/pts/\tbad")),
                          "Entering managed mode closes unmanaged PTY, rejects control characters, no fake source or send composer");
            auto *baudField=panel.findChild<QSpinBox *>();
            const auto defaults=panel.workspaceConfig(s1);
            const QJsonObject wanted1{{"schema",1},{"baud",115200},{"dataBits",8},{"parity","N"},{"stopBits",1},{"allowTx",true},{"armed",true}};
            const QJsonObject wanted2{{"schema",1},{"baud",57600},{"dataBits",7},{"parity","E"},{"stopBits",2},{"armed",true}};
            bool churn=baudField!=nullptr;
            for(int n=0;n<100&&churn;++n){
                churn &= panel.applyWorkspaceConfig(s1,wanted1,&error)&&panel.applyWorkspaceConfig(s2,wanted2,&error)&&
                         panel.selectWorkspaceSource(s1)&&baudField->value()==115200&&!allow->isChecked();
                baudField->setValue(230400);allow->setChecked(true);
                churn &= panel.selectWorkspaceSource(s2)&&baudField->value()==57600&&!allow->isChecked()&&
                         panel.selectWorkspaceSource(s1)&&baudField->value()==230400&&!allow->isChecked();
                panel.setWorkspaceSources({s2,s2});
                churn &= panel.workspaceConfig(s1).isEmpty()&&!panel.selectWorkspaceSource(s1)&&
                         !panel.sendWorkspaceBytes(s1,quint64(n+1),"blocked",&error);
                panel.setWorkspaceSources({s1,s2,s1});
                churn &= panel.workspaceConfig(s1)==defaults&&panel.selectWorkspaceSource(s1)&&
                         baudField->value()==115200&&!allow->isChecked()&&!panel.workspaceConfig(s2).contains("armed")&&
                         panel.workspaceConfig(s2).value("baud").toInt()==57600&&!panel.isOpen();
            }
            pass &= check(churn,"100 offline UART remove/readd cycles, separate source drafts, dedupe and no inherited TX");
            auto bad=wanted1;bad["baud"]=115200.5;const auto prior=panel.workspaceConfig(s1);
            pass &= check(!panel.applyWorkspaceConfig(s1,bad,&error)&&panel.workspaceConfig(s1)==prior,
                          "Fractional UART config rejected atomically");
            bad["baud"]=std::numeric_limits<double>::infinity();
            pass &= check(!panel.applyWorkspaceConfig(s1,bad,&error)&&panel.workspaceConfig(s1)==prior,
                          "Nonfinite UART config rejected atomically");
            pass &= check(panel.selectWorkspaceSource(s1)&&panel.applyWorkspaceConfig(s1,wanted1,&error)&&!allow->isChecked(),
                          "Managed UART restored malicious TX fields remain locked");
            allow->setChecked(true);confirm();open->click();
            const auto generation=panel.sourceGeneration(s1);
            pass &= check(generation&&panel.sourceTxStatus(s1).capable&&!panel.sourceTxStatus(s1).armed&&
                              !panel.sendWorkspaceBytes(s1,generation,"blocked",&error)&&
                              !panel.applyWorkspaceConfig(s1,wanted2,&error),
                          "Explicit managed virtual PTY open capability locked; active config cannot restore");
            if(baudField){
                baudField->setValue(230400);
                pass &= check(baudField->value()==115200&&panel.workspaceConfig(s1).value("baud").toInt()==115200,
                              "Programmatic edit of disabled active UART fields rolls back");
            }
            confirm();arm->click();
            pass &= check(panel.sourceTxStatus(s1).armed&&!panel.sendWorkspaceBytes(s1,generation+1,"blocked",&error),
                          "Managed PTY arm is explicit; stale generation refused");
            panel.setWorkspaceSources({s2});
            pass &= check(!panel.isOpen()&&!panel.anyTxArmed()&&!panel.sendWorkspaceBytes(s1,generation,"blocked",&error),
                          "Removed active PTY closes/disarms and old binding is denied");
            panel.setWorkspaceSources({s1,s2});panel.selectWorkspaceSource(s1);
            pass &= check(panel.workspaceConfig(s1)==defaults&&!allow->isChecked()&&!panel.isOpen(),
                          "Reusing canonical UART endpoint creates fresh offline draft");
            allow->setChecked(true);confirm();open->click();const auto newer=panel.sourceGeneration(s1);
            pass &= check(newer>generation&&!panel.sourceTxStatus(s1).armed,"Reopen generation changed, remains locked");
            confirm();arm->click();
            pass &= check(panel.sourceTxStatus(s1).armed&&!panel.sendWorkspaceBytes(s1,generation,"blocked",&error)&&
                              panel.sendWorkspaceBytes(s1,newer,QByteArray::fromHex("00ff42"),&error),
                          "Managed current generation only accepts exact synthetic PTY bytes");
            QByteArray managedOutput;timer.restart();
            while(timer.elapsed()<2000&&(managedOutput.size()<3||panel.hasPendingSerialTx())){
                app.processEvents(QEventLoop::AllEvents,10);managedOutput+=readMaster(master);usleep(1000);
            }
            pass &= check(managedOutput==QByteArray::fromHex("00ff42")&&panel.sourceTxStatus(s1).bytesWritten==3,
                          "Only authorized generation's bytes reached local virtual PTY");
            panel.closePort();
        }
        panel.close();
    }

    QVector<int> extras;
    bool limits = true;
    for (int i = 0; i < 9; ++i) {
        int m = -1, sl = -1;
        char n[256] = {};
        if (openpty(&m, &sl, n, nullptr, nullptr) != 0) {
            limits = false;
            break;
        }
        ::close(sl);
        extras.append(m);
        auto cfg = config;
        cfg.port = QString::fromLocal8Bit(n);
        bool opened = registry.open(cfg, &error);
        limits &= (opened == (i < 8));
    }
    pass &= check(limits && registry.activeSources().size() == 8, "Eight-source cap; ninth rejected");
    registry.closeAll();
    for (int m : extras)
        ::close(m);
    ::close(master);
    ::close(master2);
    return pass ? 0 : 1;
}
