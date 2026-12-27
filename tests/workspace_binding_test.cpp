// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QComboBox>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <chrono>
#include <cstdio>

using namespace rd;
namespace {
int passed = 0, failed = 0;
void check(bool condition, const char *message) {
    std::fprintf(stderr, "%s %s\n", condition ? "PASS" : "FAIL", message);
    condition ? ++passed : ++failed;
}
void wait(int ms = 70) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
qint64 steady() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool rx(EventHub &hub, const QString &channel, quint32 id, const QByteArray &bytes) {
    CanPacket p;
    p.id = id;
    p.fd = true;
    p.data = bytes;
    return hub.injectExternalCan(channel, p, -1, steady());
}
QByteArray line(const QJsonObject &obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}
bool replayFixture(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const auto header = line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}});
    if (f.write(header) != header.size())
        return false;
    for (int i = 0; i < 2; ++i) {
        const auto event = line({{"type", "event"}, {"seq", QString::number(i + 1)},
                                 {"monoNs", QString::number(100 + i)}, {"channel", i ? "CAN1" : "CAN0"},
                                 {"serial", false}, {"tx", false}, {"id", 256}, {"fd", true},
                                 {"extended", false}, {"brs", false}, {"data64", "QQ0K"}, {"note", "fixture"}});
        if (f.write(event) != event.size())
            return false;
    }
    return f.flush();
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app);
    EventHub hub;
    hub.setMockAllowed(false);
    TracePanel trace(&hub);
    TerminalPanel log(&hub, TerminalPanel::Kind::Log);
    TerminalPanel console(&hub, TerminalPanel::Kind::Console);
    TerminalPanel uart(&hub, TerminalPanel::Kind::Uart);
    auto *table = trace.findChild<QTableView *>("traceTable");
    auto *traceChannel = trace.findChild<QComboBox *>("traceChannel");
    auto *logChannel = log.findChild<QComboBox *>("terminalChannel");
    auto *uartChannel = uart.findChild<QComboBox *>("terminalChannel");
    auto *logLines = log.findChild<QListWidget *>("terminalLines");
    auto *uartLines = uart.findChild<QListWidget *>("terminalLines");
    auto *send = console.findChild<QPushButton *>("consoleSend");
    auto *input = console.findChild<QLineEdit *>("consoleCommand");
    if (!table || !traceChannel || !logChannel || !uartChannel || !logLines || !uartLines || !send || !input)
        return 2;
    trace.setWorkspaceBinding({}, false);
    log.setWorkspaceBinding({}, false);
    uart.setWorkspaceBinding({}, false);
    console.setWorkspaceBinding({}, false);
    CanRxFilter sub;
    check(!traceChannel->isEnabled() && !logChannel->isEnabled() && !uartChannel->isEnabled() &&
              !uartChannel->isEditable() && uartChannel->findText("COM7") < 0 &&
              table->model()->rowCount() == 0 && !log.passiveLogSubscription(&sub) && !send->isEnabled(),
          "unbound workspace has no source, no fictitious COM7 or TX");

    trace.applyConfig({{"channel", "CAN1"}});
    trace.setChannelFilter("CAN0");
    log.applyConfig({{"channel", "CAN1"}, {"rx", "0x100"}});
    log.setChannel("CAN1");
    uart.applyConfig({{"channel", "SERIAL:COM7"}});
    check(trace.config()["channel"].toString().isEmpty() && log.config()["channel"].toString().isEmpty() &&
              uart.config()["channel"].toString().isEmpty(),
          "legacy filters and settings cannot bind a managed view");

    QString error;
    check(hub.beginExternalCan({"CAN0", "CAN1"}, true, &error), "synthetic physical-mode test gate opens");
    const auto epoch = hub.externalCanGeneration();
    trace.setWorkspaceBinding("CAN0", false);
    log.setWorkspaceBinding("CAN0", false);
    check(rx(hub, "CAN0", 0x100, "A\r\n") && rx(hub, "CAN1", 0x100, "B\r\n"), "inject two fake CAN channels");
    wait();
    check(table->model()->rowCount() == 0 && logLines->count() == 0 && !log.passiveLogSubscription(&sub),
          "first binding disconnected hides previous alias history even if hub has events");

    trace.setWorkspaceBinding("CAN0", true, epoch);
    log.setWorkspaceBinding("CAN0", true, epoch);
    console.setWorkspaceBinding("CAN0", true, epoch);
    check(table->model()->rowCount() == 1 && logLines->count() == 1 && logLines->item(0)->text().contains("A") &&
              log.passiveLogSubscription(&sub) && sub.channel == "CAN0" && !send->isEnabled(),
          "bound active channel shows only exact physical source epoch; console starts locked");
    const auto before = hub.snapshot();
    quint64 otherSeq = 0;
    for (const auto &e : before)
        if (e.channel == "CAN1")
            otherSeq = e.seq;
    check(otherSeq && !trace.revealEvent(otherSeq, true), "exact reveal cannot change bound channel");
    trace.focusFilter("CAN1", 0x100, false, true, false);
    trace.applyConfig({{"channel", "CAN1"}, {"presets", QJsonObject{{"other", QJsonObject{{"channel","CAN1"}}}}}});
    trace.applyFilterPreset("other");
    log.applyConfig({{"channel", "CAN1"}, {"rx", "0x100"}});
    check(trace.config()["channel"].toString() == "CAN0" && log.config()["channel"].toString() == "CAN0" &&
              table->model()->rowCount() == 1 && logLines->count() == 1,
          "filter/config/preset and terminal config cannot escape binding");
    check(rx(hub, "CAN1", 0x100, "C\r\n") && rx(hub, "CAN0", 0x100, "D\r\n"), "inject subsequent cross-channel events");
    wait();
    check(table->model()->rowCount() == 2 && logLines->count() == 2 &&
              logLines->item(1)->text().contains("D"), "only bound channel receives live exact rows");

    hub.setExternalCanTxAuthorized(true);
    check(send->isEnabled(), "console gate enables only after explicit matching physical authorization");
    input->setText("stale draft");
    console.setWorkspaceBinding("CAN0", true, epoch + 1);
    check(!send->isEnabled() && input->text().isEmpty(), "stale generation closes console gate and clears draft");
    console.setWorkspaceBinding("CAN0", true, epoch);
    check(send->isEnabled(), "restore exact session generation");
    input->setText("do-not-submit");
    QTimer::singleShot(0, [&] {
        // The confirmation event loop permits a device/view change; the old
        // request must be rejected even when Yes is pressed in that old modal.
        console.setWorkspaceBinding({}, false);
        for (auto *w : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(w))
                if (auto *yes = box->button(QMessageBox::Yes)) {
                    yes->click();
                    return;
                }
    });
    send->click();
    check(hub.health().txDepth == 0 && !send->isEnabled() && input->text().isEmpty(),
          "modal Yes after explicit rebind cannot enqueue stale command");
    hub.stopAllTx();
    hub.endExternalCan();
    trace.setWorkspaceBinding("CAN0", false);
    log.setWorkspaceBinding("CAN0", false);
    check(table->model()->rowCount() == 2 && logLines->count() == 2,
          "same disconnected binding preserves retained read-only history");
    trace.setWorkspaceBinding({}, false);
    log.setWorkspaceBinding({}, false);
    trace.setWorkspaceBinding("CAN0", false);
    log.setWorkspaceBinding("CAN0", false);
    check(table->model()->rowCount() == 0 && logLines->count() == 0,
          "explicit rebind via empty does not revive previous alias history");

    check(hub.beginExternalCan({"CAN0"}, false, &error), "reopen fake physical RX epoch");
    const auto epoch2 = hub.externalCanGeneration();
    trace.setWorkspaceBinding("CAN0", true, epoch2);
    log.setWorkspaceBinding("CAN0", true, epoch2);
    console.setWorkspaceBinding("CAN0", true, epoch2);
    check(epoch2 != epoch && rx(hub, "CAN0", 0x100, "E\r\n"), "inject new same-alias epoch");
    wait();
    check(table->model()->rowCount() == 1 && logLines->count() == 1 &&
              logLines->item(0)->text().contains("E") && !send->isEnabled(),
          "new generation has exact isolated rows and RX-only denies console TX");
    hub.endExternalCan();

    const QString port = "SERIAL:COM5", otherPort = "SERIAL:COM6";
    check(hub.beginExternalSerial(port) && hub.beginExternalSerial(otherPort), "fake UART lifecycles open separately");
    check(hub.injectExternalSerial(port, "U-old\n") && hub.injectExternalSerial(otherPort, "V\n"),
          "actual EventHub UART ingress with exact sources");
    wait();
    uart.setWorkspaceBinding(port, false);
    check(uartLines->count() == 0 && uartChannel->findText(otherPort) < 0,
          "UART offline binding ignores old data and unrelated auto-discovery");
    uart.setWorkspaceBinding(port, true, 100);
    check(uartLines->count() == 1 && uartLines->item(0)->text().contains("U-old"),
          "UART registry generation is distinct from source epoch; exact current source works");
    hub.endExternalSerial(port);
    uart.setWorkspaceBinding(port, false);
    check(uartLines->count() == 1, "UART disconnected retained line is read-only");
    check(hub.beginExternalSerial(port) && hub.injectExternalSerial(port, "U-new\n"), "reopen same UART alias");
    uart.setWorkspaceBinding(port, true, 101);
    wait();
    check(uartLines->count() == 1 && uartLines->item(0)->text().contains("U-new"),
          "new UART source epoch excludes retained old alias data");
    hub.endExternalSerial(port);
    hub.endExternalSerial(otherPort);

    trace.setWorkspaceBinding("CAN0", false, 0, true);
    log.setWorkspaceBinding("CAN0", false, 0, true);
    console.setWorkspaceBinding("CAN0", false, 0, true);
    check(table->model()->rowCount() == 0 && logLines->count() == 0 && !send->isEnabled(),
          "replay source binding alone cannot expose live data or authorize TX");
    QTemporaryDir td;
    const auto path = td.filePath("workspace-replay.rdl");
    check(replayFixture(path) && hub.loadReplay(path, &error), "explicit replay fixture opens");
    check(table->model()->rowCount() == 1 && logLines->count() == 1 && !send->isEnabled(),
          "explicit replay shows only bound historical channel; TX remains disabled");
    hub.leaveReplay();
    check(table->model()->rowCount() == 0 && logLines->count() == 0 && !send->isEnabled(),
          "leaving replay clears historical rows and keeps TX locked");
    {
        EventHub demo;
        demo.startMock();
        demo.setTxArmed(true);
        TerminalPanel managedConsole(&demo, TerminalPanel::Kind::Console);
        TracePanel managedTrace(&demo);
        managedConsole.setWorkspaceBinding("CAN0", true, 1);
        managedTrace.setWorkspaceBinding("CAN0", true, 1);
        wait();
        check(!managedConsole.findChild<QPushButton *>("consoleSend")->isEnabled() &&
                  managedTrace.findChild<QTableView *>("traceTable")->model()->rowCount() == 0,
              "managed views never accept or send Mock data even when demo hub is armed");
        demo.stopMock();
    }
    std::fprintf(stderr, "workspace binding: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
