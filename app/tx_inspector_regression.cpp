// SPDX-License-Identifier: MIT
#include "app/tx_inspector_regression.h"
#include "app/mainwindow.h"
#include "drivers/can_device_panel.h"
#include "ui/free_workspace_canvas.h"
#include "ui/tx_panel.h"
#include <QAction>
#include <QToolBar>
#include <QToolButton>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QMdiSubWindow>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>

namespace rd {
namespace {
void settle(int ms = 280) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}
}
int runTxInspectorRegression(MainWindow &w, const QString &screens) {
    int checks=0;bool okay=true;
    const auto check=[&](bool pass,const QString &label){
        ++checks;okay&=pass;qInfo().noquote()<<(pass?"PASS":"FAIL")<<label;return pass;};
    const auto shot=[&](MainWindow &window,const QString &name){
        if(screens.isEmpty())return;
        QDir().mkpath(screens);
        check(window.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);
    };
    const auto state=[&] { return w.findChild<QTextBrowser*>("eventInspector")->toPlainText(); };
    const auto textHas=[&](const QStringList &words){
        const auto text=state();
        for(const auto &word:words)if(!text.contains(word)){
            qWarning().noquote()<<"Missing Inspector field:"<<word<<"; actual:"<<text;
            return false;
        }
        return !text.contains(QStringLiteral("物理 TX 未实现"));
    };
    auto *panel=w.findChild<drivers::CanDevicePanel*>();
    auto *inspect=w.findChild<QTextBrowser*>("eventInspector");
    auto *showInspector=w.findChild<QAction*>("workspaceViewAction_propertyDock");
    auto *showTx=w.findChild<QAction*>("workspaceViewAction_tx");
    auto *single=w.findChild<QPushButton*>("txSendOnce");
    const auto idle=[&]{return !w.hub()->externalCanActive()&&!w.hub()->txArmed()&&!w.hub()->isMockRunning()&&
        !w.hub()->replayMode()&&!panel->isBusy();};
    if(!check(w.deviceWorkspaceMode()&&panel&&inspect&&showInspector&&showTx&&single&&idle()&&!w.hub()->mockAllowed(),
              "native empty device-first workspace, no live adapter or Mock"))return 1;
    auto *bar=w.findChild<QToolBar*>("mainToolbar");
    auto *txButton=bar?qobject_cast<QToolButton*>(bar->widgetForAction(showTx)):nullptr;
    if(!check(txButton && txButton->isVisible() && txButton->isEnabled(), "normal toolbar exposes the CAN TX editor"))return 1;
    txButton->click();settle();
    // A newly opened, unbound control displays its source chooser, not an active editor.
    auto *openedCanvas=w.workspaceFreeCanvas();
    check(openedCanvas && openedCanvas->controlVisible("tx") && openedCanvas->activeControl()=="tx" &&
          !single->isEnabled() && idle() && w.hub()->health().txDepth==0,
          "clicking the actual toolbar opens its unbound control and never grants or sends");
    showInspector->trigger();showTx->trigger();settle();
    if(auto *canvas=w.workspaceFreeCanvas()){
        if(auto *tx=canvas->window("tx"))tx->setGeometry(8,8,640,510);
        if(auto *property=canvas->window("propertyDock"))property->setGeometry(654,8,360,510);
        canvas->activateControl("tx");
    }
    settle();
    check(inspect->isVisible()&&textHas({"发送安全", "设备离线", "未绑定 CAN 通道","不能发送","未映射 DBC"})&&
          !state().contains(QStringLiteral("Demo_Radar"))&&!single->isEnabled()&&idle(),
          "actual TX menu then Inspector shows unbound offline and genuinely unmapped DBC, no path or grant");
    shot(w,"01-unbound");
    QString device,why;
    check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic disconnected profile",{},0,&device,&why)&&
          w.bindWorkspaceView("tx",device+"/can0",&why),"fixture adds only one disconnected profile and binds its TX control");
    // Do not wait for the 500 ms periodic ticker: a binding event itself
    // must immediately update the currently selected TX Inspector.
    check(textHas({"绑定通道：CAN0","当前来源不可用","当前无发送路径"})&&!single->isEnabled()&&idle(),
          "binding an offline CAN alias does not imply availability, permission or physical connection");
    settle();
    shot(w,"02-bound-offline");
    QTemporaryDir temp;
    const auto dbcPath=temp.filePath("Synthetic-Inspector.dbc");
    QFile dbc(dbcPath);
    const QByteArray dbcText="BO_ 291 InspectorFixture: 1 DBG\n SG_ Value : 0|8@1+ (1,0) [0|255] \"\" DBG\n";
    bool dbcReady=temp.isValid()&&dbc.open(QIODevice::WriteOnly)&&dbc.write(dbcText)==dbcText.size();
    dbc.close();
    dbcReady=dbcReady&&w.txPanel()->loadDbc("CAN0",dbcPath,&why);settle();
    check(dbcReady&&textHas({"Synthetic-Inspector.dbc","未映射 DBC"})&&!state().contains(QStringLiteral("内置合成数据库"))&&
          !single->isEnabled()&&idle(),"real temporary DBC is identified by its loaded file; absent second mapping never invents demo data");

    // Occupancy-only synthetic fact. Do not use a backend, call the controller,
    // arm TX, or inject physical frames. The native driver panel stays idle.
    const bool marked=w.hub()->beginExternalCan({"CAN1"},true,&why);settle();
    check(marked&&w.hub()->externalCanActive()&&!panel->isReceiving()&&!panel->isBusy()&&
          textHas({"占用","当前禁止发送","来源不可用"})&&!single->isEnabled()&&!w.hub()->txArmed(),
          "synthetic hub reservation without a confirmed receiver reports transition, not active bench or permission");
    w.hub()->endExternalCan();settle();
    check(idle()&&textHas({"设备离线","当前来源不可用"}),"reservation exit restores accurate offline description");

    const auto path=temp.filePath("synthetic-inspector.jsonl");
    EventHub fixture;
    bool recorded=temp.isValid()&&fixture.startRecording(path,&why);
    if(recorded){RawEvent e;e.channel="CAN0";e.can.id=0x123;e.can.data=QByteArray::fromHex("010203");
        e.data=e.can.data;e.note="Synthetic Inspector fixture";fixture.injectMock(e);settle(80);fixture.stopRecording();}
    const bool opened=recorded&&w.openReplayAt(path,&why);
    if(opened)w.hideWorkspaceView("trace"); // Only hide the newly shown Trace in this explicit screenshot fixture.
    w.showWorkspaceView("tx");settle();
    check(opened&&w.hub()->replayMode()&&!w.hub()->externalCanActive()&&!panel->isBusy()&&!w.hub()->txArmed()&&
          textHas({"离线回放","所有 CAN 发送路径禁止"})&&!single->isEnabled(),
          "opening a real synthetic recording produces accurate read-only Inspector, with no hardware or TX");
    shot(w,"03-readonly-replay");
    w.hub()->leaveReplay();settle();
    check(idle()&&textHas({"设备离线"}),"replay exit restores offline inspector without restoring TX");

    MainWindow mock(nullptr,false,true);
    mock.resize(1366,768);mock.show();mock.showTx();settle();
    auto *mockInspect=mock.findChild<QTextBrowser*>("eventInspector");
    auto *mockPanel=mock.findChild<drivers::CanDevicePanel*>();
    const auto mockText=mockInspect?mockInspect->toPlainText():QString();
    check(mockInspect&&mockInspect->isVisible()&&mock.hub()->mockAllowed()&&mock.hub()->isMockRunning()&&
          !mock.hub()->externalCanActive()&&!mock.hub()->txArmed()&&(!mockPanel||!mockPanel->isBusy())&&
          mockText.contains(QStringLiteral("独立 Mock · TX 锁定"))&&mockText.contains(QStringLiteral("无物理 CAN"))&&
          mockText.contains(QStringLiteral("内置合成数据库")),
          "actual independent Mock window is explicitly synthetic, with its actual built-in example database and no grant");
    shot(mock,"04-independent-mock");
    mock.hub()->stopMock();settle();
    check(mockInspect&&mockInspect->toPlainText().contains(QStringLiteral("独立 Mock 已停止"))&&
          !mock.hub()->externalCanActive()&&!mock.hub()->txArmed(),"stopped independent Mock no longer claims a virtual or physical sending path");
    qInfo()<<"TX Inspector GUI regression"<<checks<<(okay?"ALL PASS":"FAILED");
    return okay?0:1;
}
} // namespace rd
