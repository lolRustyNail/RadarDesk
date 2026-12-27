// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QEventLoop>
#include <QListWidget>
#include <QLineEdit>
#include <QTableView>
#include <QTimer>
#include <chrono>
#include <cstdio>

using namespace rd;
namespace {
int pass = 0, fail = 0;
void check(bool value, const char *label) {
    std::fprintf(stderr, "%s %s\n", value ? "PASS" : "FAIL", label);
    value ? ++pass : ++fail;
}
void settle() {
    QEventLoop loop;
    QTimer::singleShot(90, &loop, &QEventLoop::quit);
    loop.exec();
}
bool rx(EventHub &hub, const QString &channel, quint32 id, const QByteArray &bytes) {
    CanPacket p;
    p.id = id;
    p.fd = true;
    p.data = bytes;
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return hub.injectExternalCan(channel, p, -1, ns);
}
int visibleLines(QListWidget *lines) {
    int count = 0;
    for (int i = 0; i < lines->count(); ++i)
        if (!lines->item(i)->isHidden()) ++count;
    return count;
}
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app);
    EventHub hub;
    hub.setMockAllowed(false);
    TracePanel traceAll(&hub), traceSelected(&hub);
    TerminalPanel log1(&hub, TerminalPanel::Kind::Log), log2(&hub, TerminalPanel::Kind::Log),
        cli(&hub, TerminalPanel::Kind::Console);
    auto *all = traceAll.findChild<QTableView *>("traceTable");
    auto *selected = traceSelected.findChild<QTableView *>("traceTable");
    auto *lines1 = log1.findChild<QListWidget *>("terminalLines");
    auto *lines2 = log2.findChild<QListWidget *>("terminalLines");
    auto *cliLines = cli.findChild<QListWidget *>("terminalLines");
    if (!all || !selected || !lines1 || !lines2 || !cliLines) return 2;
    QString error;
    check(hub.beginExternalCan({"CAN0", "CAN1"}, false, &error), "controlled physical-mode fixture, no real SDK");
    const auto epoch1 = hub.externalCanGeneration();
    traceAll.setWorkspaceBinding("CAN0", true, epoch1);
    traceSelected.setWorkspaceBinding("CAN0", true, epoch1);
    log1.setWorkspaceBinding("CAN0", true, epoch1);
    log2.setWorkspaceBinding("CAN0", true, epoch1);
    cli.setWorkspaceBinding("CAN0", true, epoch1);
    traceSelected.focusFilter("CAN0", 0x100, false, true, false);
    log1.applyConfig({{"rx", "0x100"}, {"framing", 0}, {"timeoutMs", 0}});
    log2.applyConfig({{"rx", "0x101"}, {"framing", 0}, {"timeoutMs", 0}});
    cli.applyConfig({{"rx", "0x580"}, {"tx", "0x581"}, {"framing", 0}, {"timeoutMs", 0}});
    int ready1=0,ready2=0,readyCli=0;
    QObject::connect(&log1, &TerminalPanel::textLineReady, &app, [&](const TerminalLine &) { ++ready1; });
    QObject::connect(&log2, &TerminalPanel::textLineReady, &app, [&](const TerminalLine &) { ++ready2; });
    QObject::connect(&cli, &TerminalPanel::textLineReady, &app, [&](const TerminalLine &) { ++readyCli; });
    CanRxFilter filter1,filter2;
    check(log1.passiveLogSubscription(&filter1) && log2.passiveLogSubscription(&filter2) &&
              filter1.channel == filter2.channel && filter1.id == 0x100 && filter2.id == 0x101 &&
              !cli.passiveLogSubscription(&filter1), "independent passive subscriptions, CLI is not Log");
    // Each QWidget intentionally remains hidden: hidden views are still subscribed.
    check(rx(hub,"CAN0",0x100,"alpha\r") && rx(hub,"CAN0",0x101,"beta\r") &&
              rx(hub,"CAN1",0x100,"WRONG\r\n") && rx(hub,"CAN0",0x580,"CLI\r") &&
              rx(hub,"CAN0",0x100,"\n") && rx(hub,"CAN0",0x101,"\n") &&
              rx(hub,"CAN0",0x580,"\n"), "interleaved fragments and unrelated source/IDs feed one hub");
    settle();
    check(all->model()->rowCount()==6 && selected->model()->rowCount()==2,
          "same-channel Trace monitors independently filter without duplicate ingress");
    check(lines1->count()==1 && lines2->count()==1 && cliLines->count()==1 &&
              lines1->item(0)->text().contains("alpha") && lines2->item(0)->text().contains("beta") &&
              cliLines->item(0)->text().contains("CLI") &&
              !lines1->item(0)->text().contains("WRONG"),
          "hidden terminal streams remain independent, no cross-ID/channel assembly");
    check(ready1==1 && ready2==1 && readyCli==1 && hub.snapshot().size()==7,
          "one live complete-line callback per subscription, raw events not duplicated");
    const auto snap = hub.snapshot();
    if (snap.size() != 7) return 3;
    const auto firstSeq = snap.at(0).seq, lastSeq = snap.at(4).seq, otherSeq = snap.at(2).seq;
    TerminalLine line;
    check(log1.revealLine(firstSeq) && log1.currentLine(&line) &&
              line.fragmentSeqs == QVector<quint64>({firstSeq,lastSeq}) && line.epoch == epoch1 &&
              line.complete && !line.uncertain && !log1.revealLine(otherSeq),
          "precise CRLF split fragment references survive other IDs with no spurious gap");
    log1.applyConfig({{"rx","0x100"},{"filter","does-not-match"},{"timeoutMs",0}});
    check(lines1->count()==1 && visibleLines(lines1)==0 && visibleLines(lines2)==1 &&
              ready1==1 && ready2==1, "visual text filter stays local; rebuild emits no false live callbacks");
    check(!log1.revealLine(firstSeq) && visibleLines(lines1)==0 &&
              log2.config()["rx"].toString()=="0x101",
          "exact reveal reports hidden match without changing local or other filter");
    log1.applyConfig({{"rx","0x100"},{"filter",""},{"timeoutMs",0}});
    check(log1.revealLine(firstSeq) && visibleLines(lines1)==1, "operator explicitly clears local text filter and reveals exact row");
    traceSelected.applyConfig({{"channel","CAN1"},{"id","0x101"},{"idMode",0}});
    check(selected->model()->rowCount()==2 && all->model()->rowCount()==6 &&
              traceSelected.config()["channel"].toString()=="CAN0",
          "filter/preset restoration cannot escape workspace binding or change another trace");
    check(rx(hub,"CAN0",0x100,"oldpart"), "begin old epoch partial (valid fixture payload)");
    settle();
    hub.endExternalCan();
    traceAll.setWorkspaceBinding("CAN0",false);
    traceSelected.setWorkspaceBinding("CAN0",false);
    log1.setWorkspaceBinding("CAN0",false);
    log2.setWorkspaceBinding("CAN0",false);
    cli.setWorkspaceBinding("CAN0",false);
    check(lines1->count()==2 && ready1==1, "disconnect flushes old partial as read-only, never emits a live complete line");
    check(hub.beginExternalCan({"CAN0"},false,&error), "reconnect controlled fixture");
    const auto epoch2=hub.externalCanGeneration();
    traceAll.setWorkspaceBinding("CAN0",true,epoch2);
    traceSelected.setWorkspaceBinding("CAN0",true,epoch2);
    log1.setWorkspaceBinding("CAN0",true,epoch2);
    log2.setWorkspaceBinding("CAN0",true,epoch2);
    cli.setWorkspaceBinding("CAN0",true,epoch2);
    check(epoch2!=epoch1 && rx(hub,"CAN0",0x100,"new\r\n") &&
              rx(hub,"CAN0",0x101,"next\r\n"), "new physical source epoch");
    settle();
    check(lines1->count()==1 && lines2->count()==1 && cliLines->count()==0 &&
              lines1->item(0)->text().contains("new") && !lines1->item(0)->text().contains("oldpart") &&
              all->model()->rowCount()==2 && selected->model()->rowCount()==1,
          "all overlapping views reset to exact new epoch, no old fragment text");
    // EventHub restarts scene-local sequence numbers on CAN reopen. A raw
    // sequence alone can therefore refer to a new event, never old evidence.
    const auto newer = hub.snapshot();
    TerminalLine newLine;
    check(!newer.isEmpty() && log1.revealLine(newer.first().seq) && log1.currentLine(&newLine) &&
              newLine.epoch==epoch2 && newLine.text=="new" && newLine.fragmentSeqs.size()==1,
          "reused scene-local sequence resolves only new epoch and new bytes");
    traceSelected.applyConfig({{"id","0x101"},{"hex","AB"},{"follow",false},{"aggregate",true},
                               {"presets",QJsonObject{{"old",QJsonObject{{"channel","CAN0"},{"id","0x101"}}}}}});
    traceSelected.setFrozen(true);
    traceSelected.findChild<QLineEdit *>("traceSearch")->setText("previous");
    log2.applyConfig({{"rx","0x123"},{"rxIdFormat",2},{"rxFrameFormat",2},{"framing",2},
                      {"codec",1},{"hex",true},{"filter","previous"},{"follow",false},{"timeoutMs",0}});
    cli.applyConfig({{"rx","0x600"},{"tx","0x601"},{"fd",true},{"extended",true},{"brs",true},
                     {"codec",1},{"framing",1},{"filter","previous"},{"timeoutMs",0}});
    cli.findChild<QLineEdit *>("consoleCommand")->setText("old draft");
    const auto centralCount = hub.snapshot().size();
    traceSelected.resetWorkspaceConfiguration();
    log2.resetWorkspaceConfiguration();
    cli.resetWorkspaceConfiguration();
    const auto t=traceSelected.config(), l=log2.config(), c=cli.config();
    check(t["channel"].toString().isEmpty() && t["id"].toString().isEmpty() &&
              t["hex"].toString().isEmpty() && !t["aggregate"].toBool() && t["follow"].toBool() &&
              t["presets"].toObject().isEmpty() && selected->model()->rowCount()==0 &&
              traceSelected.findChild<QLineEdit *>("traceSearch")->text().isEmpty(),
          "fixed Trace reuse resets filter, presets, aggregate, search, follow and unbinds");
    check(l["channel"].toString().isEmpty() && l["rx"].toString()=="0x100" &&
              l["rxIdFormat"].toInt()==0 && l["rxFrameFormat"].toInt()==0 &&
              l["framing"].toInt()==0 && l["codec"].toInt()==0 && !l["hex"].toBool() &&
              l["filter"].toString().isEmpty() && l["follow"].toBool() && l["timeoutMs"].toInt()==1500 &&
              lines2->count()==0 && !log2.passiveLogSubscription(&filter2),
          "fixed Log reuse resets RX, framing, codecs, filters, timeout, follow and subscription");
    check(c["channel"].toString().isEmpty() && c["rx"].toString()=="0x580" && c["tx"].toString()=="0x581" &&
              c["fd"].toBool() && !c["extended"].toBool() && !c["brs"].toBool() &&
              c["framing"].toInt()==0 && c["codec"].toInt()==0 && c["filter"].toString().isEmpty() &&
              cli.findChild<QLineEdit *>("consoleCommand")->text().isEmpty() && cliLines->count()==0,
          "fixed CLI reuse clears draft and restores precise safe protocol defaults");
    TerminalPanel uart(&hub,TerminalPanel::Kind::Uart);
    uart.setWorkspaceBinding({},false);
    uart.applyConfig({{"framing",2},{"codec",1},{"hex",true},{"timeoutMs",0}});
    uart.resetWorkspaceConfiguration();
    const auto u=uart.config();
    check(u["channel"].toString().isEmpty() && u["framing"].toInt()==1 && u["codec"].toInt()==0 &&
              !u["hex"].toBool() && u["timeoutMs"].toInt()==1500,
          "fixed UART reuse restores LF text defaults without fictitious alias");
    check(hub.snapshot().size()==centralCount && hub.externalCanGeneration()==epoch2 &&
              all->model()->rowCount()==2 && lines1->count()==1,
          "view resets preserve central raw capture and other independently bound views");
    hub.endExternalCan();
    std::fprintf(stderr,"workspace overlap: %d passed, %d failed\n",pass,fail);
    return fail ? 1 : 0;
}
