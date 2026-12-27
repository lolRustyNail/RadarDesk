// SPDX-License-Identifier: MIT
#include "ui/device_workspace_widgets.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QEventLoop>
#include <QLineEdit>
#include <QListWidget>
#include <QKeyEvent>
#include <QPushButton>
#include <QTimer>
#include <cstdio>
using namespace rd;
namespace {
void settle(){
    QEventLoop loop;QTimer::singleShot(40,&loop,&QEventLoop::quit);loop.exec();
    QApplication::processEvents();
}
void type(QLineEdit *field,const QString &text){
    field->setFocus();field->selectAll();
    for(const auto c:text){
        QKeyEvent press(QEvent::KeyPress,int(c.toUpper().unicode()),Qt::NoModifier,QString(c));QApplication::sendEvent(field,&press);
        QKeyEvent release(QEvent::KeyRelease,int(c.toUpper().unicode()),Qt::NoModifier,QString(c));QApplication::sendEvent(field,&release);
    }
}
int failures=0;
void check(bool yes,const char *why){std::fprintf(stderr,"%s %s\n",yes?"PASS":"FAIL",why);failures+=!yes;}
}
int main(int argc,char **argv){
    QApplication app(argc,argv);theme::apply(app);
    EventHub hub;hub.setMockAllowed(false);
    auto *cli=new TerminalPanel(&hub,TerminalPanel::Kind::Console);
    SourcePane pane(cli,true);pane.setObjectName("workspacePane_softwareGate");
    pane.setSources({{"config/can0","Synthetic / CAN0"}},"config/can0");
    pane.setBound(true);pane.setCompactBodyScrolling(true);cli->setOuterBindingHeader(true);
    auto *send=cli->findChild<QPushButton*>("consoleSend");
    auto *input=cli->findChild<QLineEdit*>("consoleCommand");
    auto *rx=cli->findChild<QLineEdit*>("terminalRxId");
    if(!send||!input||!rx)return 2;
    // Core-only fake session; no device controller/transport exists. Never send.
    QString error;
    check(hub.beginExternalCan({"CAN0"},true,&error),"software-only active mode test setup");
    cli->setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());
    pane.setStatus(QStringLiteral("已连接 · TX 锁定"),"success");
    pane.resize(280,145);pane.show();pane.activateWindow();settle();
    check(cli->property("terminalDataCompact").toBool()&&!send->isEnabled()&&!send->isVisible(),
          "small managed panel compresses only the already locked command row");
    hub.setExternalCanTxAuthorized(true);pane.setStatus(QStringLiteral("已连接 · TX 已授权"),"warning");settle();
    check(send->isEnabled()&&send->isVisible()&&input->isVisible()&&cli->property("terminalDataCompact").toBool(),
          "actual core authorization always restores original visible command row, even compact");
    type(input,QStringLiteral("test draft never transmitted"));input->setSelection(5,5);
    pane.resize(570,300);settle();
    check(!cli->property("terminalDataCompact").toBool()&&send->isEnabled()&&input->text()=="test draft never transmitted"&&
          input->selectedText()=="draft"&&input==cli->findChild<QLineEdit*>("consoleCommand"),
          "grow preserves actual authorized unsubmitted command and selected text in original editor");
    pane.resize(280,145);settle();
    check(cli->property("terminalDataCompact").toBool()&&send->isEnabled()&&input->isVisible()&&input->selectedText()=="draft",
          "shrink preserves current authorized edit/selection without submitting it");
    pane.resize(570,300);settle();
    type(rx,QStringLiteral("0x5A0"));rx->setSelection(2,2);
    pane.resize(280,145);settle();
    check(!cli->property("terminalDataCompact").toBool()&&rx->hasFocus()&&rx->selectedText()=="5A",
          "shrink defers moving the active RX ID editor and uncommitted selection");
    auto *rows=cli->findChild<QListWidget*>("terminalLines");
    if(rows)rows->setFocus();
    settle();
    check(cli->property("terminalDataCompact").toBool()&&rx->text()=="0x5A0"&&send->isEnabled(),
          "natural focus change applies adaptive layout without losing typed ID or authority");
    hub.endExternalCan();cli->setWorkspaceBinding("CAN0",false);pane.setStatus(QStringLiteral("离线 · TX 锁定"),"muted");settle();
    check(!send->isEnabled()&&!send->isVisible()&&input->text().isEmpty(),"disconnect clears old command instead of retaining it in hidden chrome");
    check(hub.beginExternalCan({"CAN0"},true,&error),"new fake session begins explicitly");
    cli->setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());
    hub.setExternalCanTxAuthorized(true);settle();
    check(send->isEnabled()&&send->isVisible()&&input->text().isEmpty()&&rx==cli->findChild<QLineEdit*>("terminalRxId"),
          "new authorized generation cannot resurrect old draft or replace the editor");
    hub.setExternalCanTxAuthorized(false);hub.endExternalCan();cli->setWorkspaceBinding("CAN0",false);
    check(!hub.txArmed()&&!hub.health().txDepth&&hub.snapshot().isEmpty(),"zero commands/events sent and no real transport");
    return failures?1:0;
}
