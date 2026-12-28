// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <chrono>
#include <cstdio>
using namespace rd;
namespace {
qint64 nowNs(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
void spin(int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
struct Request { quint64 token; QString channel; CanPacket packet; };
}
int main(int argc,char **argv) {
    QApplication app(argc,argv); int failures=0;
    auto check=[&](bool ok,const char *what){std::fprintf(stderr,"%s %s\n",ok?"PASS":"FAIL",what); if(!ok)++failures;return ok;};
    EventHub hub; hub.setMockAllowed(false); TxPanel panel(&hub); QString error;
    if(!check(hub.beginExternalCan({"CAN0"},true,&error),"open only an in-process fake adapter")) return 1;
    panel.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration()); hub.setExternalCanTxAuthorized(true);
    auto *id=panel.findChild<QLineEdit*>("txId"), *hex=panel.findChild<QLineEdit*>("txRawHex");
    auto *name=panel.findChild<QLineEdit*>("txJobName");
    auto *table=panel.findChild<QTableWidget*>("txJobs");
    auto *save=panel.findChild<QPushButton*>("txAddJob"), *editorSend=panel.findChild<QPushButton*>("txSendOnce");
    auto *notice=panel.findChild<QLabel*>("txNotice");
    id->setText("0x321");hex->setText("01");name->setText("First");save->click();
    panel.findChild<QPushButton*>("txCopySelected")->click();
    if(!check(table->rowCount()==2,"two saved rows with identical channel, ID and bytes")) return 1;
    auto sendRow=[&](int r){return table->cellWidget(r,7)->findChild<QPushButton*>("txStartJob");};
    auto stopRow=[&](int r){return table->cellWidget(r,7)->findChild<QPushButton*>("txStopJob");};
    auto counters=[&](int r){return table->item(r,5)->text();};
    auto status=[&](int r){return table->item(r,6)->text();};
    QVector<Request> handed; bool burst=true; int rx=0;
    auto finish=[&](Request r,bool ok){hub.completeExternalCanTx(r.token,r.channel,r.packet,ok,nowNs(),ok?"synthetic accepted":"synthetic refused");};
    QObject::connect(&hub,&EventHub::physicalCanTxRequested,&panel,[&](quint64 token,const QString &ch,const CanPacket &p){
        handed.append({token,ch,p});
        if(!burst) return;
        burst=false; finish(handed.last(),true);
        CanPacket sample;sample.id=0x322; sample.data=QByteArray::fromHex("02");
        // A deliberately full display queue. No bus, driver or physical device.
        for(int i=0;i<4200;i++) if(hub.injectExternalCan("CAN0",sample,-1,nowNs())) ++rx;
    });
    sendRow(0)->click();spin(650);
    check(handed.size()==1 && rx==4200 && hub.health().displayDropped>0 && !hub.health().displayDepth &&
          !hub.health().txDepth && status(0)==QStringLiteral("SDK 已接受") && counters(0)=="1 / 1" &&
          counters(1)=="0 / 0" && sendRow(0)->isEnabled(), "SDK receipt releases only its row even when its display event was dropped");
    bool sdkOnly=false;
    for (const auto &ev:hub.snapshot()) if(ev.tx && ev.can.id==0x321)
        sdkOnly |= ev.note.contains("not wire confirmation") && ev.deviceTimestampNs==-1;
    check(sdkOnly && table->item(0,5)->toolTip().contains(QStringLiteral("不代表总线 ACK")),
          "history and counters describe SDK acceptance, never wire ACK");

    sendRow(0)->click();spin(95);
    if(!check(handed.size()==2,"second attempt reached the fake SDK"))return 1;
    const auto first=handed.last(); stopRow(0)->click(); sendRow(0)->click();
    check(status(0)==QStringLiteral("已入队") && !sendRow(0)->isEnabled() && counters(0)=="3 / 1",
          "replacement attempt with identical ID waits behind the retired in-flight attempt");
    finish(first,true); finish(first,true);
    check(counters(0)=="3 / 2" && status(0)==QStringLiteral("已入队") && !sendRow(0)->isEnabled(),
          "late receipt counted exactly once but cannot release a newer identical request");
    spin(95);
    if(!check(handed.size()==3 && handed.last().token>first.token,"replacement receives a distinct driver token"))return 1;
    finish(handed.last(),true);spin(60);
    check(counters(0)=="3 / 3" && counters(1)=="0 / 0" && sendRow(0)->isEnabled(),
          "new request completes only on its own receipt, without double counting the display event");
    sendRow(1)->click();spin(95);
    if(!check(handed.size()==4,"second identical row reached the fake sink only once"))return 1;
    finish(handed.last(),false);spin(60);
    check(!hub.txArmed() && !hub.health().txDepth && counters(1)=="1 / 0" &&
          status(1)==QStringLiteral("未确认") && counters(0)=="3 / 3" && !sendRow(0)->isEnabled() &&
          notice->text().contains("synthetic refused"),"rejected receipt updates only its owner and revokes permission without retry");
    hub.setExternalCanTxAuthorized(true);sendRow(0)->click();spin(95);
    if(!check(handed.size()==5,"next request explicitly authorized"))return 1;
    panel.findChild<QPushButton*>("txStopAll")->click(); finish(handed.last(),true);spin(80);
    check(!hub.txArmed() && handed.size()==5 && counters(0)=="4 / 4" && status(0)==QStringLiteral("停止") &&
          !sendRow(0)->isEnabled(),"already handed-off acceptance after global STOP records the count, never reactivates or rearms");
    hub.setExternalCanTxAuthorized(true);sendRow(0)->click();spin(95);
    if(!check(handed.size()==6,"hold one request through disconnection"))return 1;
    const auto previousDevice=handed.last();
    hub.endExternalCan();panel.setWorkspaceBinding("CAN0",false);
    check(hub.beginExternalCan({"CAN0"},true,&error),"open new fake session using same alias");
    panel.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());hub.setExternalCanTxAuthorized(true);
    sendRow(1)->click();spin(95);
    if(!check(handed.size()==7,"new session handed off a new request"))return 1;
    finish(previousDevice,true);
    check(counters(0)=="5 / 4" && counters(1)=="2 / 0" && status(1)==QStringLiteral("已入队") &&
          !sendRow(1)->isEnabled(),"old-session token cannot change counts, status or readiness of the reconnected row");
    finish(handed.last(),true);spin(60);
    check(counters(1)=="2 / 1" && sendRow(1)->isEnabled(),"new-session completion requires its own token");

    sendRow(0)->click();spin(95);
    if(!check(handed.size()==8,"hold a handoff through row edit"))return 1;
    auto oldDefinition=handed.last();stopRow(0)->click();table->setCurrentCell(0,0);
    panel.findChild<QPushButton*>("txEditSelected")->click();name->setText("renamed");save->click();
    finish(oldDefinition,true);
    check(counters(0)=="0 / 0" && counters(1)=="2 / 1",
          "a retired definition never credits a replacement row that has the same bytes");
    burst=true;id->setText("0x323");hex->setText("AB");editorSend->click();spin(650);
    check(handed.size()==9 && rx==8400 && notice->text().contains("0x323") &&
          notice->text().contains(QStringLiteral("SDK 已接受")) && notice->text().contains(QStringLiteral("未验证总线 ACK")) &&
          counters(0)=="0 / 0" && counters(1)=="2 / 1","direct-editor receipt also survives display drops without touching saved rows");
    // Imported TX rows are archival observations, even when they exactly match a saved
    // row or editor frame. They can never complete an SDK request or alter its counters.
    hub.endExternalCan(); panel.setWorkspaceBinding("CAN0",false); spin(80);
    const auto before0=counters(0), before1=counters(1);
    const auto handoffCount=handed.size(); int receipts=0;
    QObject::connect(&hub,&EventHub::physicalCanTxReceipt,&panel,[&]{++receipts;});
    QTemporaryDir tmp;
    const QByteArray historical="base hex timestamps absolute\n"
        "1.000000001 CANFD 1 Tx 321 0 0 1 1 01 0 0 1000 0 0 0 0 0\n"
        "1.000000003 CANFD 1 Tx 323 0 0 1 1 AB 0 0 1000 0 0 0 0 0\n";
    QFile file(tmp.filePath("matching-historic-tx.asc"));
    if(!check(tmp.isValid() && file.open(QIODevice::WriteOnly|QIODevice::NewOnly) &&
              file.write(historical)==historical.size() && file.flush(),"write isolated synthetic external TX archive"))return 1;
    const auto path=file.fileName(); file.close();
    if(!check(hub.loadReplay(path,&error) && hub.replayMode() && hub.replayCanMode()=="imported-asc",
              "import exact historical matching TX frames in read-only ASC replay"))return 1;
    spin(80);
    const auto rows=hub.snapshot();
    check(rows.size()==2 && rows[0].tx && rows[0].sourceKey=="asc/ch1/tx" && rows[0].can.id==0x321 &&
          rows[0].can.fd && rows[0].can.data==QByteArray::fromHex("01") &&
          rows[1].tx && rows[1].can.id==0x323 && rows[1].can.data==QByteArray::fromHex("AB"),
          "ASC TX events retain historical direction, identity and payload, not physical receipts");
    sendRow(0)->click(); sendRow(1)->click(); editorSend->click(); spin(80);
    check(counters(0)==before0 && counters(1)==before1 && receipts==0 && handed.size()==handoffCount &&
          !hub.health().txDepth && !hub.txArmed() && !sendRow(0)->isEnabled() && !editorSend->isEnabled(),
          "matching imported TX leaves SDK receipt/tally untouched and cannot transmit");
    check(file.open(QIODevice::ReadOnly) && file.readAll()==historical,
          "independent receipt/replay test leaves ASC source byte-identical");
    return failures ? 1 : 0;
}
