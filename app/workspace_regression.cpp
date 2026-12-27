// SPDX-License-Identifier: MIT
#include "app/workspace_regression.h"
#include "app/mainwindow.h"
#include "ui/device_workspace_widgets.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "drivers/can_device_panel.h"
#ifdef RADARDESK_HAVE_SERIALPORT
#include "drivers/serial_panel.h"
#endif
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QScreen>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <memory>

namespace rd {
namespace {
void settle(int ms=0) {
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    if(ms>0){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
QJsonObject readObject(const QString &path) {
    QFile f(path);return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject();
}
bool writeObject(const QString &path,const QJsonObject &o) {
    QFile f(path);const auto bytes=QJsonDocument(o).toJson();
    return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(bytes)==bytes.size();
}
QByteArray hashFile(const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256):QByteArray();}
QString binding(const MainWindow &w,const QString &id){const auto p=w.workspaceRegistry().view(id);return p?p->binding:QString();}
QStringList tabIds(MainWindow &w){
    QStringList ids;auto *tabs=w.findChild<QTabWidget*>("primaryTabs");if(!tabs)return ids;
    for(int i=0;i<tabs->count();++i){
        auto name=tabs->widget(i)->objectName();if(name.startsWith("workspacePane_"))ids.append(name.mid(14));
    }
    return ids;
}
QTreeWidgetItem *treeItem(QTreeWidget *tree,const QString &key) {
    if(!tree)return nullptr;
    for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==key)return *it;
    return nullptr;
}
bool idle(const MainWindow &w) {
    auto *hub=w.hub();return !hub->isMockRunning()&&!hub->mockAllowed()&&!hub->externalCanActive()&&
        !hub->txArmed()&&!hub->replayMode()&&!hub->recording()&&hub->snapshot().isEmpty();
}
}
int runWorkspaceRegression(MainWindow &w,const QString &screens,int cycles) {
    bool all=true;int checks=0;QElapsedTimer elapsed;elapsed.start();
    auto check=[&](bool good,const QString &name){++checks;all&=good;qInfo().noquote()<<(good?"PASS":"FAIL")<<name;return good;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(160);w.statusBar()->clearMessage();QApplication::processEvents();
        QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);};
    QTemporaryDir temp;
    if(!check(temp.isValid()&&w.deviceWorkspaceMode()&&idle(w)&&w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty(),
              "ordinary workspace starts empty, offline and locked"))return 1;
    shot("01-empty-regression");
    QString why,can,uart,spare,eth;
    const auto setup=w.addWorkspaceDevice(DeviceKind::Zlg200U,QStringLiteral("台架 200U"),{},0,&can,&why)&&
        w.addWorkspaceDevice(DeviceKind::Serial,QStringLiteral("调试串口 A"),"COM3",0,&uart,&why)&&
        w.addWorkspaceDevice(DeviceKind::Serial,QStringLiteral("调试串口 B"),"COM4",0,&spare,&why)&&
        w.addWorkspaceDevice(DeviceKind::EthernetPlanned,QStringLiteral("Ethernet 规划"),{},0,&eth,&why);
    if(!check(setup,"four explicit offline profiles; no network or hardware scan"))return 1;
    bool added=true;
    for(auto kind:{ViewKind::Trace,ViewKind::Console,ViewKind::Log,ViewKind::Uart,ViewKind::Tx})added&=w.addWorkspaceView(kind,{}, {},nullptr,&why);
    added&=w.addWorkspaceView(ViewKind::Trace,"trace2",QStringLiteral("独立对比 Trace"),nullptr,&why);
    added&=w.addWorkspaceView(ViewKind::Timeline,"customTimeline",QStringLiteral("统一时间轴"),nullptr,&why);
    if(!check(added,"fixed primary and independent secondary views plus non-default timeline ID"))return 1;
    const auto bindAll=[&](const QString &id){
        return w.bindWorkspaceView("trace",id+"/can0",&why)&&w.bindWorkspaceView("trace2",id+"/can0",&why)&&
            w.bindWorkspaceView("consoleDock",id+"/can0",&why)&&w.bindWorkspaceView("logDock",id+"/can0",&why)&&
            w.bindWorkspaceView("tx",id+"/can1",&why);
    };
    check(bindAll(can)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why)&&idle(w),"same CAN0 independently bound without receiving or transmitting");
    auto *tree=w.findChild<QTreeWidget*>("projectTree");
    auto *edit=w.findChild<QAction*>("workspaceEditSelection");
    bool clicked=false;
    if(auto *item=treeItem(tree,"device:"+can);item&&edit){
        tree->setCurrentItem(item);
        QTimer::singleShot(40,&w,[&]{
            if(auto *d=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                auto *name=d->findChild<QLineEdit*>("editDeviceProfileName");
                auto *button=d->findChild<QPushButton*>("confirmEditDevice");
                if(name&&button){
                    auto *port=d->findChild<QLineEdit*>("editDevicePortName");
                    auto *index=d->findChild<QSpinBox*>("editDeviceIndex");
                    check(port&&!port->isVisible()&&index&&index->isVisible(),"CAN profile edit hides inapplicable serial field instead of overlapping help text");
                    name->setText(QStringLiteral("台架 CAN 适配器"));
                    if(!screens.isEmpty()){d->repaint();check(d->grab().save(QDir(screens).filePath("02a-edit-device-dialog.png")),"capture actual edit-device dialog");}
                    clicked=true;button->click();
                }
                else d->reject();
            }
        });
        edit->trigger();
    }
    check(clicked&&w.workspaceRegistry().device(can)&&w.workspaceRegistry().device(can)->label==QStringLiteral("台架 CAN 适配器")&&
          binding(w,"trace")==can+"/can0","actual device edit dialog label-only preserves stable UUID and bindings");
    check(w.renameWorkspaceView("trace2",QStringLiteral("独立对比 Trace"),&why)&&binding(w,"trace2")==can+"/can0","control rename preserves independent binding");
    auto *tabs=w.findChild<QTabWidget*>("primaryTabs");
    check(tabs&&tabIds(w).contains("trace2"),"renamed control remains the same native tab");
    // Confirm that a core fake session prevents physical identity edit or destructive
    // project actions; no controller or vendor library is opened.
    check(w.hub()->beginExternalCan({"CAN0"},false,&why),"explicit software-only CAN lifecycle fixture");
    QString result;
    check(!w.editWorkspaceDevice(can,"would replace",{},1,&result,&why)&&!w.removeWorkspaceDevice(can,&why)&&
          w.renameWorkspaceDevice(can,QStringLiteral("台架 CAN"),&why)&&binding(w,"trace")==can+"/can0",
          "active software session blocks replacement/removal but label edit stays safe");
    w.hub()->endExternalCan();settle();
    QString replacedCan;
    check(w.editWorkspaceDevice(can,QStringLiteral("台架 CAN #1"),{},1,&replacedCan,&why)&&replacedCan!=can&&
          !w.workspaceRegistry().device(can)&&binding(w,"trace").isEmpty()&&binding(w,"logDock").isEmpty()&&
          binding(w,"uartDock")==uart+"/uart","physical CAN address edit creates new UUID and clears only dependent bindings");
    can=replacedCan;check(bindAll(can),"explicit rebind to replacement controller required");
    const auto old=uart;QString replacementUart;
    check(!w.editWorkspaceDevice(uart,"Duplicate", "COM4",0,&replacementUart,&why)&&w.workspaceRegistry().device(old)&&binding(w,"uartDock")==old+"/uart",
          "invalid duplicate physical serial edit rejected atomically");
    check(w.editWorkspaceDevice(uart,QStringLiteral("调试串口 A"),"COM5",0,&replacementUart,&why)&&replacementUart!=uart&&binding(w,"uartDock").isEmpty()&&
          binding(w,"consoleDock")==can+"/can0","serial alias change invalidates only old endpoint");
    uart=replacementUart;check(w.bindWorkspaceView("uartDock",uart+"/uart",&why),"UART rebind explicit");
    // Read-only fake UART reservation: no real UART has been opened.
    check(w.hub()->beginExternalSerial("SERIAL:COM5",false),"software-only UART lifecycle fixture");
    check(!w.removeWorkspaceDevice(uart,&why)&&!w.editWorkspaceDevice(uart,"Change","COM6",0,&result,&why),"active UART identity cannot be replaced or removed");
    const auto connectedFile=temp.filePath(QStringLiteral("调试工程.rdp"));
    check(w.saveProject(connectedFile,&why)&&!w.openProject(connectedFile,&why)&&w.hub()->externalSerialEpoch("SERIAL:COM5")!=0,
          "opening another project refuses to silently close active UART fixture");
    w.hub()->endExternalSerial("SERIAL:COM5");settle();
    w.showWorkspaceView("trace");
    shot("02-edited-profiles-and-independent-controls");
    // Non-default Timeline ID works through its shared checkable action.
    auto *timeline=w.findChild<QWidget*>("unifiedTimeline");
    auto *timelineAction=w.findChild<QAction*>("toggleTimeline");
    if(timelineAction){timelineAction->setChecked(false);timelineAction->setChecked(true);}
    check(timeline&&timelineAction&&!timeline->isHidden(),"registered custom timeline ID can be toggled");
    w.hideWorkspaceView("customTimeline");
    // Layout A: reordered tabs, hidden secondary Trace, floating TX, hidden explorer.
    w.moveWorkspaceViewToDock("tx");settle();
    auto *txDock=w.findChild<QDockWidget*>("workspacePrimary_tx");
    if(txDock){
        txDock->setFloating(true);settle(30);
        // The offscreen backend can expose 640×640 logical pixels at 125%
        // even though the main test window is 1366×768. A valid same-screen
        // geometry must actually fit the monitor and the control minimum.
        const QRect available=txDock->screen()->availableGeometry();
        const QSize fitting=QSize(730,620).boundedTo(available.size()-QSize(16,16)).
                            expandedTo(txDock->minimumSizeHint()).expandedTo(txDock->minimumSize());
        txDock->resize(fitting);txDock->move(available.topLeft()+QPoint(8,8));settle(30);
    }
    const QSize floatingSize=txDock?txDock->size():QSize();
    auto *project=w.findChild<QDockWidget*>("projectDock");
    if(project)project->hide();
    w.hideWorkspaceView("trace2");w.showWorkspaceView("trace");
    check(w.saveNamedWorkspace("Layout A"),"save named layout A, floating TX and hidden tab/explorer");
    w.moveWorkspaceViewToTabs("tx");w.showWorkspaceView("trace2");
    if(project)project->show();
    w.hideWorkspaceView("logDock");
    if(tabs&&tabs->count()>1)tabs->tabBar()->moveTab(tabs->count()-1,0);
    const auto orderedB=tabIds(w);
    check(w.saveNamedWorkspace("Layout B"),"save named layout B with central tab order and hidden Log");
    const bool restoredA=w.applyNamedWorkspace("Layout A");settle();
    txDock=w.findChild<QDockWidget*>("workspacePrimary_tx");
    check(restoredA&&txDock&&txDock->isFloating()&&!w.workspaceViewVisible("trace2")&&w.workspaceViewVisible("logDock")&&project&&project->isHidden(),
          "named layout restores floating dock, hidden tab, Log and explorer exactly");
    if(txDock)qInfo()<<"fitting floating geometry saved"<<floatingSize<<"restored"<<txDock->size()<<"screen"<<txDock->screen()->availableGeometry()<<"DPR"<<txDock->devicePixelRatioF();
    check(txDock&&floatingSize.isValid()&&qAbs(txDock->width()-floatingSize.width())<=16&&qAbs(txDock->height()-floatingSize.height())<=16,
          "fitting floating dock geometry restored in same viewport");
    if(txDock&&!screens.isEmpty())check(txDock->grab().save(QDir(screens).filePath("03a-floating-TX-restored.png")),"capture restored native floating TX dock");
    // Separate regression for a layout recorded on a larger/different
    // desktop: Qt must recover an accessible title bar, clamping dimensions
    // where necessary without recreating controls or changing bindings.
    bool savedOutside=false;
    if(txDock){
        const auto screen=txDock->screen()->availableGeometry();
        txDock->resize(screen.width()+90,screen.height()+40);
        txDock->move(screen.bottomRight()+QPoint(90,90));settle(30);
        savedOutside=w.saveNamedWorkspace("Outside screen");
    }
    w.moveWorkspaceViewToTabs("tx");
    const bool outsideRestored=savedOutside&&w.applyNamedWorkspace("Outside screen");settle();
    txDock=w.findChild<QDockWidget*>("workspacePrimary_tx");
    bool accessible=false;
    if(txDock){
        const auto screen=txDock->screen()->availableGeometry();const auto frame=txDock->frameGeometry();
        const QRect titleBar(frame.topLeft(),QSize(qMin(frame.width(),screen.width()),qMin(24,frame.height())));
        const auto min=txDock->minimumSizeHint().expandedTo(txDock->minimumSize());
        accessible=screen.intersects(titleBar)&&txDock->width()<=qMax(min.width(),screen.width())+24&&
                   txDock->height()<=qMax(min.height(),screen.height())+24;
        qInfo()<<"outside floating geometry recovered"<<txDock->geometry()<<"screen"<<screen<<"DPR"<<txDock->devicePixelRatioF();
    }
    check(outsideRestored&&txDock&&txDock->isFloating()&&accessible&&binding(w,"tx")==can+"/can1",
          "out-of-screen saved floating layout is clamped to reachable title bar with original bound view");
    check(w.applyNamedWorkspace("Layout B")&&tabIds(w)==orderedB&&!w.workspaceViewVisible("logDock")&&
          w.findChild<QDockWidget*>("workspacePrimary_tx")==nullptr&&project&&!project->isHidden(),
          "named layout reverses dock-to-tab placement and restores order without reopening hidden Log");
    check(binding(w,"trace")==can+"/can0"&&binding(w,"tx")==can+"/can1"&&idle(w),"named layouts never change subscriptions/authorization");
    shot("03b-restored-tab-layout");
    // Removed view identities must not be recreated or inherit stale placement.
    check(w.removeWorkspaceView("trace2")&&w.applyNamedWorkspace("Layout A")&&!w.workspaceRegistry().view("trace2"),
          "named layout cannot recreate removed control");
    check(w.addWorkspaceView(ViewKind::Trace,"trace2","New trace",nullptr,&why)&&
          w.applyNamedWorkspace("Layout B")&&w.workspaceViewVisible("trace2")&&binding(w,"trace2").isEmpty(),
          "re-added identical control ID remains new and unbound; old named geometry never applied");
    w.showWorkspaceView("trace");w.showWorkspaceView("tx");w.showWorkspaceView("trace2");
    if(tabs&&tabs->count()==3){tabs->tabBar()->moveTab(2,0);tabs->setCurrentIndex(1);}
    const auto savedOrder=tabIds(w);const auto saveFile=temp.filePath("layout.rdp");
    w.hideWorkspaceView("logDock");
    if(project)project->hide();
    check(w.saveProject(saveFile,&why),"save full v5 project with new presentation snapshot");
    const auto saved=readObject(saveFile);
    check(saved.value("workspacePresentation").isObject()&&saved.value("workspacePresentation").toObject().value("tabs").toArray().size()==savedOrder.size(),
          "persistence explicitly includes ordered central tabs");
    w.showWorkspaceView("logDock");w.moveWorkspaceViewToDock("trace2");if(project)project->show();
    const auto opened=w.openProject(saveFile,&why);settle();
    project=w.findChild<QDockWidget*>("projectDock");
    check(opened&&tabIds(w)==savedOrder&&!w.workspaceViewVisible("logDock")&&project&&project->isHidden()&&
          w.findChild<QDockWidget*>("workspacePrimary_trace2")==nullptr,"project reload restores tab order, hidden dock and collapsed explorer");
    check(w.applyNamedWorkspace("Layout A")&&w.workspaceRegistry().view("trace2")&&binding(w,"trace2").isEmpty(),
          "saved named layout subset remains meaningful after project reload");
    // Invalid v5 structure rejects before any project/model/layout mutation.
    const auto snapshot=w.workspaceRegistry().toJson();const auto beforeTabs=tabIds(w);
    auto rejectProject=[&](QJsonObject object,const QString &name){
        const auto p=temp.filePath(name+".rdp");
        return writeObject(p,object)&&!w.openProject(p,&why)&&w.workspaceRegistry().toJson()==snapshot&&tabIds(w)==beforeTabs&&idle(w);
    };
    auto invalid=saved;invalid["layout"]="%%%not-base64%%%";
    check(rejectProject(invalid,"bad-layout"),"invalid layout encoding rejected atomically");
    invalid=saved;invalid["layout"]=QString::fromLatin1(QByteArray("garbage qt state").toBase64());
    check(rejectProject(invalid,"bad-qt-state"),"invalid Qt layout bytes rejected without changing workspace");
    invalid=saved;auto presentation=invalid["workspacePresentation"].toObject();auto order=presentation["tabs"].toArray();
    if(!order.isEmpty())order.append(order.first());else order.append("unknown");
    presentation["tabs"]=order;invalid["workspacePresentation"]=presentation;
    check(rejectProject(invalid,"duplicate-tabs"),"duplicate/unknown central tab order rejected atomically");
    invalid=saved;auto managed=invalid["managedViewSettings"].toObject();managed["not-registered"]=QJsonObject{{"visible",true}};invalid["managedViewSettings"]=managed;
    check(rejectProject(invalid,"phantom-view"),"unknown managed control settings cannot create phantom control");
    invalid=saved;invalid["deviceSettings"]=QJsonArray{};
    check(rejectProject(invalid,"device-settings-type"),"malformed device metadata rejected without touching current layout");
    invalid=saved;auto named=invalid["namedLayouts"].toObject();auto corrupt=named.value("Layout A").toObject();corrupt["layout"]="invalid";named["Layout A"]=corrupt;invalid["namedLayouts"]=named;
    check(rejectProject(invalid,"invalid-named-layout"),"malformed named layout rejects entire v5 project before mutation");
    // Explicit TX control deletion also removes saved tasks; DBC mappings
    // live independently at project scope. Synthetic draft is never sent.
    auto draftCfg=w.txPanel()->config();
    draftCfg["jobs"]=QJsonArray{QJsonObject{{"name","Synthetic offline draft"},{"channel","CAN1"},{"id","0x321"},
        {"fd",true},{"extended",false},{"brs",false},{"data","01 02"},{"periodic",false},{"interval",100},
        {"sequence",false},{"offset",0},{"dbcDraft",false},{"dbcRevision",""}}};
    w.txPanel()->applyConfig(draftCfg);
    check(w.txPanel()->config().value("jobs").toArray().size()==1&&!w.hub()->txArmed(),"offline synthetic draft present but no authorization");
    check(w.removeWorkspaceView("tx")&&w.addWorkspaceView(ViewKind::Tx,"tx",{},nullptr,&why)&&
          w.txPanel()->config().value("jobs").toArray().isEmpty()&&binding(w,"tx").isEmpty()&&!w.hub()->txArmed(),
          "delete and recreate TX removes old plan rather than resurrecting a task");
    // Explicit removal instead of hiding clears fixed view-specific config.
    auto *tp=w.trace();
    auto traceCfg=tp->config();traceCfg["id"]="0x321";traceCfg["aggregate"]=true;tp->applyConfig(traceCfg);
    check(w.removeWorkspaceView("trace")&&w.addWorkspaceView(ViewKind::Trace,"trace",{},nullptr,&why)&&
          w.trace()->config().value("id").toString().isEmpty()&&!w.trace()->config().value("aggregate").toBool()&&binding(w,"trace").isEmpty(),
          "fixed Trace delete/readd clears old filter/preset state");
    auto *lp=w.findChild<QDockWidget*>("logDock");
    auto *terminal=lp?lp->findChild<TerminalPanel*>():nullptr;
    if(terminal){auto cfg=terminal->config();cfg["rx"]="0x777";cfg["filter"]="OLD";terminal->applyConfig(cfg);}
    const bool reLog=w.removeWorkspaceView("logDock")&&w.addWorkspaceView(ViewKind::Log,"logDock",{},nullptr,&why);
    settle();lp=w.findChild<QDockWidget*>("logDock");terminal=lp?lp->findChild<TerminalPanel*>():nullptr;
    check(reLog&&terminal&&terminal->config().value("rx").toString().toUpper()=="0X100"&&terminal->config().value("filter").toString().isEmpty()&&binding(w,"logDock").isEmpty(),
          "fixed Log delete/readd restores default ID and clears old text filter");
    // Replay reference is explicit and read-only. Retained project record can
    // be reopened, but exited replay is not represented as an active session.
    const auto traceFile=temp.filePath("isolated-history.jsonl");
    EventHub fixture;
    bool recorded=fixture.startRecording(traceFile,&why);
    if(recorded){RawEvent e;e.channel="CAN1";e.can.id=0x123;e.can.data=QByteArray::fromHex("01ab");e.data=e.can.data;
        fixture.injectMock(e);settle(90);fixture.stopRecording();}
    const auto traceHash=hashFile(traceFile);
    check(recorded&&!traceHash.isEmpty()&&w.openReplayAt(traceFile,&why),"explicit isolated fixture opens in normal read-only workspace");
    check(!w.saveProject(traceFile,&why)&&hashFile(traceFile)==traceHash&&!w.hub()->txArmed(),
          "project save cannot overwrite linked raw evidence");
    w.hub()->leaveReplay();settle();
    check(idle(w)&&treeItem(tree,"record:linked")&&treeItem(tree,"record:linked")->text(0).contains(QStringLiteral("未打开")),
          "exited replay keeps only inactive linked reference, no stale active session");
    check(w.saveProject(temp.filePath("linked.rdp"),&why)&&readObject(temp.filePath("linked.rdp")).value("recordPath").toString()=="isolated-history.jsonl",
          "explicit record reference remains portable and save-safe");
    const auto newEmpty=temp.filePath("fresh.rdp");
    const WorkspaceRegistry empty;
    check(writeObject(newEmpty,QJsonObject{{"version",5},{"deviceWorkspace",empty.toJson()},{"tx",draftCfg}})&&w.openProject(newEmpty,&why)&&
          !treeItem(tree,"record:linked")&&w.workspaceRegistry().views().isEmpty()&&w.workspaceRegistry().devices().isEmpty()&&
          w.txPanel()->config().value("jobs").toArray().isEmpty()&&idle(w),
          "new blank project clears old reference, panels, sample data and authority");
    shot("04-fresh-after-replay");
    // Real Qt window/control churn. Reuse stable names deliberately, move
    // panes between native central tabs/docks, and force deferred deletes.
    QString cycleDevice;check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Churn controller",{},0,&cycleDevice,&why),"offline churn fixture profile");
    const int count=qBound(100,cycles,512);
    int completed=0;
    for(int i=0;i<count;++i){
        if(!w.addWorkspaceView(ViewKind::Trace,"cycleTrace","Lifecycle Trace",nullptr,&why)||
           !w.bindWorkspaceView("cycleTrace",cycleDevice+"/can0",&why)||
           !w.addWorkspaceView(ViewKind::Log,"cycleLog","Lifecycle Log",nullptr,&why)||
           !w.bindWorkspaceView("cycleLog",cycleDevice+"/can0",&why))break;
        QPointer<SourcePane> tracePane=w.findChild<SourcePane*>("workspacePane_cycleTrace");
        QPointer<SourcePane> logPane=w.findChild<SourcePane*>("workspacePane_cycleLog");
        if(!tracePane||!logPane)break;
        w.moveWorkspaceViewToDock("cycleTrace");
        QPointer<QDockWidget> dock=w.findChild<QDockWidget*>("workspacePrimary_cycleTrace");
        if(!dock)break;
        if(i%16==0)dock->setFloating(true);
        w.hideWorkspaceView("cycleTrace");
        w.moveWorkspaceViewToTabs("cycleTrace");
        if(dock||!tracePane||!w.workspaceViewVisible("cycleTrace"))break;
        w.hideWorkspaceView("cycleLog");w.showWorkspaceView("cycleLog");
        if(!w.removeWorkspaceView("cycleLog")||!w.removeWorkspaceView("cycleTrace"))break;
        settle();
        if(tracePane||logPane||w.workspaceRegistry().view("cycleTrace")||w.workspaceRegistry().view("cycleLog")||!idle(w))break;
        ++completed;
    }
    check(completed==count,QStringLiteral("%1/%2 native add-bind-dock-float-hide-tab-remove cycles; both dynamic panes freed and zero events/TX").arg(completed).arg(count));
    int closed=0;
    for(int i=0;i<16;++i){
        auto child=std::make_unique<MainWindow>();child->resize(1090,610);child->show();
        if(!child->addWorkspaceView(ViewKind::Trace,"lifecycleTrace",{},nullptr,&why))break;
        child->moveWorkspaceViewToDock("lifecycleTrace");
        if(!idle(*child))break;
        if(i%2==0)child->close(); // alternate user close vs destruction while shown
        child.reset();settle();++closed;
    }
    check(closed==16,"16 complete QMainWindow close/destruction cycles including live dock layout; no scene or TX");
    w.removeWorkspaceDevice(cycleDevice,&why);
    check(w.workspaceRegistry().views().isEmpty()&&w.workspaceRegistry().devices().isEmpty()&&idle(w),"stress returns to true empty locked workspace");
    qInfo().noquote()<<"WORKSPACE LIFECYCLE checks"<<checks<<"pane cycles"<<completed<<"windows"<<closed<<"elapsed ms"<<elapsed.elapsed()<<(all?"ALL PASS":"FAILED");
    return all?0:1;
}
} // namespace rd
