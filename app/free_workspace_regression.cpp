// SPDX-License-Identifier: MIT
#include "app/free_workspace_regression.h"
#include "app/mainwindow.h"
#include "ui/free_workspace_canvas.h"
#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QMdiSubWindow>
#include <QPointer>
#include <QSet>
#include <QScrollArea>
#include <QScrollBar>
#include <QStatusBar>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

namespace rd {
namespace {
void settle(int ms = 0) {
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    if(ms>0){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
QJsonObject readObject(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject();
}
bool writeObject(const QString &path,const QJsonObject &object) {
    QFile f(path);const auto bytes=QJsonDocument(object).toJson();
    return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(bytes)==bytes.size();
}
QString binding(const MainWindow &w,const QString &id) {
    const auto p=w.workspaceRegistry().view(id);return p?p->binding:QString();
}
bool idle(const MainWindow &w) {
    const auto *h=w.hub();
    return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&
           !h->externalSerialEpoch("SERIAL:COM3")&&!h->txArmed()&&!h->recording()&&
           !h->replayMode()&&h->snapshot().isEmpty();
}
// Send genuine Qt pointer input through the widget's event dispatcher. These
// helpers deliberately never call move(), resize() or setGeometry(): geometry
// changes must come from QMdiSubWindow's native hit-test and drag implementation.
void pointer(QWidget *target,QEvent::Type type,const QPoint &global,
             Qt::MouseButton button,Qt::MouseButtons buttons) {
    QMouseEvent ev(type,QPointF(target->mapFromGlobal(global)),
                   QPointF(target->window()->mapFromGlobal(global)),QPointF(global),
                   button,buttons,Qt::NoModifier);
    QApplication::sendEvent(target,&ev);
    QApplication::processEvents();
}
void drag(QWidget *target,const QPoint &local,const QPoint &delta) {
    const QPoint from=target->mapToGlobal(local);
    // Model the cursor actually leaving and re-entering the frame; a
    // successive resize can otherwise start on the exact previous pixel.
    pointer(target,QEvent::MouseMove,target->mapToGlobal(target->rect().center()),Qt::NoButton,Qt::NoButton);
    pointer(target,QEvent::MouseMove,from,Qt::NoButton,Qt::NoButton);
    pointer(target,QEvent::MouseButtonPress,from,Qt::LeftButton,Qt::LeftButton);
    for(int i=1;i<=6;++i)
        pointer(target,QEvent::MouseMove,from+QPoint(delta.x()*i/6,delta.y()*i/6),Qt::NoButton,Qt::LeftButton);
    pointer(target,QEvent::MouseButtonRelease,from+delta,Qt::LeftButton,Qt::NoButton);
    // Qt 6.8 QMdiSubWindow::resizeEvent recalculates native border hit
    // regions on a 200 ms timer. Wait for that real style event before the
    // next mouse gesture so it targets the updated frame rather than stale
    // corner hit regions. This is not a geometry fallback.
    settle(260);
}
void key(QWidget *target,int code) {
    QKeyEvent down(QEvent::KeyPress,code,Qt::NoModifier),up(QEvent::KeyRelease,code,Qt::NoModifier);
    QApplication::sendEvent(target,&down);QApplication::sendEvent(target,&up);settle();
}
bool click(QWidget *target) {
    if(!target||!target->isVisible()||!target->isEnabled())return false;
    const auto center=target->mapToGlobal(target->rect().center());
    pointer(target,QEvent::MouseButtonPress,center,Qt::LeftButton,Qt::LeftButton);
    pointer(target,QEvent::MouseButtonRelease,center,Qt::LeftButton,Qt::NoButton);settle(70);return true;
}
QRect mapped(QWidget *host,QWidget *child) {
    return host&&child?QRect(child->mapTo(host,QPoint()),child->size()):QRect();
}
QPoint titleHandle(QMdiSubWindow *window) {
    QStyleOptionTitleBar opt;opt.initFrom(window);
    const int h=window->style()->pixelMetric(QStyle::PM_TitleBarHeight,&opt,window);
    opt.rect=QRect(0,0,window->width(),qMax(16,h));
    opt.titleBarFlags=window->windowFlags();opt.titleBarState=int(window->windowState());
    opt.subControls=QStyle::SC_All;opt.text=window->windowTitle();
    const QRect label=window->style()->subControlRect(QStyle::CC_TitleBar,&opt,QStyle::SC_TitleBarLabel,window);
    return label.isValid()?label.center():QPoint(window->width()/3,qMax(9,h/2));
}
QJsonObject state(FreeWorkspaceCanvas *canvas,const QString &id) {
    return canvas->presentation().value("windows").toObject().value(id).toObject();
}
QStringList visibleOrder(const QJsonObject &saved) {
    QStringList order;
    const auto windows=saved.value("windows").toObject();
    for(const auto &value:saved.value("order").toArray()){
        const auto id=value.toString();
        if(windows.value(id).toObject().value("visible").toBool())order.append(id);
    }
    return order;
}
bool sameGeometry(const QJsonObject &a,const QJsonObject &b) {
    if(a.isEmpty()||b.isEmpty())return false;
    for(const char *key:{"x","y","w","h","visible","maximized"})if(a.value(key)!=b.value(key))return false;
    return true;
}
// Exercise the exposed native QAction rather than calling the implementation.
// Prefer clicking the actual visible QToolButton, including pointer input,
// where the current window width has room for it. Menu action invocation is
// Qt's same documented user entry path when the toolbar overflows.
bool toggleFromUi(MainWindow &w) {
    auto *action=w.findChild<QAction*>("workspaceFreeLayoutAction");
    if(!action||!action->isEnabled())return false;
    const bool before=w.workspaceFreeLayout();
    for(auto *button:w.findChildren<QToolButton*>())if(button->defaultAction()==action&&button->isVisible()){
        const QPoint p=button->mapToGlobal(button->rect().center());
        pointer(button,QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);
        pointer(button,QEvent::MouseButtonRelease,p,Qt::LeftButton,Qt::NoButton);
        settle(30);return w.workspaceFreeLayout()!=before;
    }
    action->trigger();settle(30);return w.workspaceFreeLayout()!=before;
}
}
int runFreeWorkspaceRegression(MainWindow &w,const QString &screens) {
    bool all=true;int checks=0;QElapsedTimer elapsed;elapsed.start();
    auto check=[&](bool good,const QString &name){++checks;all&=good;qInfo().noquote()<<(good?"PASS":"FAIL")<<name;return good;};
    auto shot=[&](const QString &name){
        if(screens.isEmpty())return;
        settle(100);w.statusBar()->clearMessage();QApplication::processEvents();
        QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);
    };
    auto *canvas=w.workspaceFreeCanvas();QTemporaryDir temp;
    if(!check(temp.isValid()&&w.deviceWorkspaceMode()&&w.workspaceFreeLayout()&&canvas&&
              w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty()&&
              canvas->controlIds().isEmpty()&&idle(w),"normal launch is clean, free-layout ready, offline and locked"))return 1;
    shot("01-clean-free-workspace");
    QString why,can,uart;
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,QStringLiteral("200U 离线配置"),{},0,&can,&why)&&
              w.addWorkspaceDevice(DeviceKind::Serial,QStringLiteral("串口离线配置"),"COM3",0,&uart,&why),
              "add two hardware profiles offline without opening or scanning"))return 1;
    const QList<QPair<ViewKind,QString>> views{{ViewKind::Trace,"trace"},{ViewKind::Trace,"trace2"},
        {ViewKind::Console,"consoleDock"},{ViewKind::Log,"logDock"},{ViewKind::Uart,"uartDock"},
        {ViewKind::Tx,"tx"},{ViewKind::Timeline,"customTimeline"}};
    const QStringList titles{QStringLiteral("CAN0 Trace A"),QStringLiteral("CAN0 Trace B"),QStringLiteral("CAN CLI"),
        QStringLiteral("CAN Log"),QStringLiteral("UART"),QStringLiteral("CAN TX"),QStringLiteral("统一时间轴")};
    bool created=true;
    for(int i=0;i<views.size();++i)created&=w.addWorkspaceView(views[i].first,views[i].second,titles[i],nullptr,&why);
    settle(50);
    QSet<QMdiSubWindow*> distinct;
    for(const auto &v:views)if(auto *win=canvas->window(v.second))distinct.insert(win);
    if(!check(created&&canvas->controlIds().size()==views.size()&&distinct.size()==views.size(),
              "every control, including project timeline, has a distinct internal native window"))return 1;
    bool bound=true;
    for(const auto &id:{QString("trace"),QString("trace2"),QString("consoleDock"),QString("logDock")})
        bound&=w.bindWorkspaceView(id,can+"/can0",&why);
    bound&=w.bindWorkspaceView("tx",can+"/can1",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why);
    check(bound&&idle(w),"shared CAN0 attachments remain independent; no traffic, no authorization, no physical connection");
    check(w.renameWorkspaceView("trace2",QStringLiteral("独立对比 Trace"),&why)&&
          canvas->window("trace2")->windowTitle()==QStringLiteral("独立对比 Trace")&&binding(w,"trace2")==can+"/can0",
          "renaming internal window preserves source binding and stable identity");
    // Deterministic initial geometry is merely a test fixture. All motion and
    // dimensions asserted below come only from actual mouse input handlers.
    for(const auto &v:views)if(v.second!="trace"&&v.second!="trace2")w.hideWorkspaceView(v.second);
    w.showWorkspaceView("trace");w.showWorkspaceView("trace2");settle(50);
    auto *a=canvas->window("trace"),*b=canvas->window("trace2");
    const auto viewport=canvas->viewport()->size();
    const QSize initial(qBound(280,viewport.width()/3,400),qBound(190,viewport.height()/2-28,270));
    if(!check(a&&b&&viewport.width()>=initial.width()+285&&viewport.height()>=initial.height()+80,
              "usable native workspace has space for two independent windows and a pointer drag"))return 1;
    a->setGeometry(QRect(QPoint(12,12),initial));
    b->setGeometry(QRect(QPoint(viewport.width()-initial.width()-16,24),initial));
    canvas->activateControl("trace");settle(260);
    canvas->horizontalScrollBar()->setValue(0);canvas->verticalScrollBar()->setValue(0);settle();
    const QRect a0=a->geometry(),b0=b->geometry();
    auto *snap=w.findChild<QAction*>("workspaceSnapEdges");
    if(!check(snap&&snap->isChecked()&&canvas->snappingEnabled(),"free layout enables snapping by default"))return 1;
    snap->trigger();
    check(!canvas->snappingEnabled(),"workspace menu disables snapping");
    snap->trigger();
    const QPoint join(b0.left()-a0.width(),b0.top());
    if(join.x()>16){
        drag(a,titleHandle(a),join-a0.topLeft()+QPoint(-5,3));
        check(a->geometry()==QRect(join,a0.size())&&b->geometry()==b0&&idle(w),
              "drag near a peer joins edges and aligns tops without moving the peer");
        shot("02-joined-window-edges");
        a->setGeometry(a0);settle(260);
    }
    shot("02-before-mouse-drag");
    drag(a,titleHandle(a),QPoint(52,35));
    const QRect moved=a->geometry();
    qInfo()<<"native title drag"<<a0<<"->"<<moved<<"second"<<b0<<"->"<<b->geometry();
    check(moved.topLeft()!=a0.topLeft()&&qAbs(moved.x()-a0.x()-52)<=4&&qAbs(moved.y()-a0.y()-35)<=4&&
          moved.size()==a0.size()&&b->geometry()==b0,"mouse title-bar drag moves only the selected control, no layout reflow");
    drag(a,a->rect().bottomRight()-QPoint(1,1),QPoint(64,45));
    const QRect grown=a->geometry();
    qInfo()<<"native edge resize"<<moved<<"->"<<grown<<"second"<<b->geometry();
    check(grown.width()>=moved.width()+45&&grown.height()>=moved.height()+30&&
          grown.topLeft()==moved.topLeft()&&b->geometry()==b0,"actual bottom-right pointer resize changes only selected dimensions");
    check(binding(w,"trace")==can+"/can0"&&binding(w,"trace2")==can+"/can0"&&idle(w),
          "mouse movement and resize preserve bindings and the offline guard");
    shot("03-after-mouse-drag-resize");
    // Confirm native shrink still preserves independent geometry and a pinned
    // source header. Trace now reflows its own low-frequency tools, so an
    // artificial outer body scrollbar is no longer required at this size.
    // Verify the real replacement data/tool path and separately exercise a
    // truly oversized non-adaptive body below.
    const QPoint shrink(qMin(-64,260-grown.width()),qMin(-45,175-grown.height()));
    drag(a,a->rect().bottomRight()-QPoint(1,1),shrink);
    const QRect compact=a->geometry();auto *scroll=a->findChild<QScrollArea*>("freeWorkspaceScroll_trace");
    auto *bodyScroll=a->findChild<QScrollArea*>("sourceBodyScroll");
    auto *header=a->findChild<QWidget*>("sourcePaneHeader");
    const QRect headerRect=header?QRect(header->mapTo(a,QPoint()),header->size()):QRect();
    qInfo()<<"native compact resize"<<grown<<"->"<<compact<<"outer scroll"<<(scroll?scroll->horizontalScrollBar()->maximum():-1)
           <<"body scroll"<<(bodyScroll?bodyScroll->horizontalScrollBar()->maximum():-1)<<"header"<<headerRect;
    auto *table=a->findChild<QTableView*>("traceTable");
    auto *tools=a->findChild<QPushButton*>("traceCompactTools");
    const QRect dataRegion=table&&bodyScroll?mapped(bodyScroll->viewport(),table->viewport()).intersected(bodyScroll->viewport()->rect()):QRect();
    check(compact.width()<grown.width()-40&&compact.height()<grown.height()-25&&b->geometry()==b0&&
          scroll&&scroll->horizontalScrollBar()->maximum()==0&&bodyScroll&&header&&header->isVisible()&&a->rect().contains(headerRect)&&
          table&&table->isVisible()&&dataRegion.height()>=table->verticalHeader()->defaultSectionSize()&&
          tools&&tools->isVisible()&&bodyScroll->viewport()->rect().contains(mapped(bodyScroll->viewport(),tools)),
          "native independent Trace shrink preserves pinned source, real data row capacity and physically reachable compact tools");
    auto *traceColumns=table?table->horizontalScrollBar():nullptr;
    bool columnScroll=false;
    if(traceColumns&&traceColumns->isVisible()&&traceColumns->maximum()>traceColumns->minimum()){
        key(traceColumns,Qt::Key_Home);const bool start=traceColumns->value()==traceColumns->minimum();
        key(traceColumns,Qt::Key_End);const bool end=traceColumns->value()==traceColumns->maximum()&&mapped(a,header)==headerRect;
        key(traceColumns,Qt::Key_Home);columnScroll=start&&end&&traceColumns->value()==traceColumns->minimum();
    }
    check(columnScroll&&mapped(a,header)==headerRect&&a->geometry()==compact&&b->geometry()==b0&&idle(w),
          "actual Trace data column scrollbar reaches hidden columns and returns, leaving source and independent layout pinned");
    auto *dialog=a->findChild<QDialog*>("traceCompactToolsDialog");
    auto *search=a->findChild<QLineEdit*>("traceSearch");
    const bool opened=click(tools)&&dialog&&dialog->isVisible()&&search&&search->isVisible()&&dialog->isAncestorOf(search);
    auto *buttons=dialog?dialog->findChild<QDialogButtonBox*>():nullptr;
    const bool toolsClosed=buttons&&click(buttons->button(QDialogButtonBox::Close))&&!dialog->isVisible();
    check(opened&&toolsClosed&&mapped(a,header)==headerRect&&a->geometry()==compact&&b->geometry()==b0&&idle(w),
          "real compact tools open the original Trace editor and close without moving the source, windows or authorization");
    drag(a,a->rect().bottomRight()-QPoint(1,1),QPoint(grown.width()-compact.width(),grown.height()-compact.height()));
    check(a->geometry().size()==grown.size()&&b->geometry()==b0,"mouse expands compact control back to prior size independently");

    // Preserve the original outer/body overflow gate with a genuinely large
    // non-adaptive bound panel. Only scroll the offline TX plan; do not edit
    // drafts, authorize, or invoke any transmit action.
    w.showWorkspaceView("tx");settle(70);auto *large=canvas->window("tx");
    const QRect traceBeforeLarge=a->geometry();
    if(large){large->setGeometry(QRect(22,20,qMax(400,initial.width()),qMax(265,initial.height())));canvas->activateControl("tx");settle(260);}
    const QRect largeBefore=large?large->geometry():QRect();
    if(large)drag(large,large->rect().bottomRight()-QPoint(1,1),QPoint(260-largeBefore.width(),175-largeBefore.height()));
    auto *largeOuter=large?large->findChild<QScrollArea*>("freeWorkspaceScroll_tx"):nullptr;
    auto *largeBody=large?large->findChild<QScrollArea*>("sourceBodyScroll"):nullptr;
    auto *largeHeader=large?large->findChild<QWidget*>("sourcePaneHeader"):nullptr;
    auto *largeBar=largeBody?largeBody->horizontalScrollBar():nullptr;
    const QRect largeCompact=large?large->geometry():QRect(),largeHeaderRect=mapped(large,largeHeader);
    qInfo()<<"native oversized TX panel shrink"<<largeBefore<<largeCompact<<"outer/body horizontal"<<(largeOuter?largeOuter->horizontalScrollBar()->maximum():-1)<<(largeBar?largeBar->maximum():-1);
    bool bodyJourney=false;
    if(largeBar&&largeBar->isVisible()&&largeBar->maximum()>largeBar->minimum()){
        key(largeBar,Qt::Key_Home);const bool start=largeBar->value()==largeBar->minimum();
        key(largeBar,Qt::Key_End);const bool end=largeBar->value()==largeBar->maximum()&&mapped(large,largeHeader)==largeHeaderRect;
        key(largeBar,Qt::Key_Home);bodyJourney=start&&end&&largeBar->value()==largeBar->minimum();
    }
    check(large&&largeCompact.width()<largeBefore.width()-40&&largeCompact.height()<largeBefore.height()-25&&
          largeOuter&&largeOuter->horizontalScrollBar()->maximum()==0&&bodyJourney&&largeHeader&&largeHeader->isVisible()&&
          large->rect().contains(largeHeaderRect)&&mapped(large,largeHeader)==largeHeaderRect&&a->geometry()==traceBeforeLarge&&
          b->geometry()==b0&&binding(w,"tx")==can+"/can1"&&idle(w),
          "genuinely oversized independent offline panel retains accessible body overflow, pinned source and no TX");
    w.hideWorkspaceView("tx");canvas->activateControl("trace");settle(50);
    const QRect normal=a->geometry();a->showMaximized();settle(40);
    check(a->isMaximized(),"native internal maximize works");
    a->showNormal();settle(40);
    check(!a->isMaximized()&&a->geometry()==normal&&b->geometry()==b0,
          "restore returns to independent pre-maximize geometry without shifting the second control");
    for(const auto &v:views)w.showWorkspaceView(v.second);
    canvas->arrangeTiled();settle(50);
    QSet<QPoint> corners;for(const auto &v:views)if(auto *win=canvas->window(v.second))corners.insert(win->geometry().topLeft());
    check(corners.size()==views.size()&&canvas->controlIds().size()==views.size(),"tile arranges all seven controls without merging their identities");
    shot("04-seven-controls-tiled");
    QPointer<QMdiSubWindow> closed=canvas->window("logDock");
    if(closed)closed->close();
    settle(20);
    check(closed&&!canvas->controlVisible("logDock")&&w.workspaceRegistry().view("logDock")&&
          binding(w,"logDock")==can+"/can0","native close event hides a control without deleting its identity or source binding");
    w.showWorkspaceView("logDock");settle(20);
    check(closed&&closed==canvas->window("logDock")&&canvas->controlVisible("logDock"),"show restores same native instance after close");
    // Named layout records visibility, per-window rectangles and stacking.
    w.hideWorkspaceView("tx");w.hideWorkspaceView("customTimeline");
    canvas->activateControl("trace2");canvas->activateControl("logDock");settle(40);
    const auto namedState=canvas->presentation();
    check(w.saveNamedWorkspace("Free A"),"save named free layout A");
    w.showWorkspaceView("tx");canvas->arrangeCascaded();canvas->activateControl("trace");settle(30);
    check(w.applyNamedWorkspace("Free A"),"restore named free layout A");settle(40);
    canvas=w.workspaceFreeCanvas();bool restored=true;
    for(const auto &v:views)restored&=sameGeometry(namedState.value("windows").toObject().value(v.second).toObject(),state(canvas,v.second));
    const auto namedRestored=canvas->presentation();
    check(restored&&!canvas->controlVisible("tx")&&!canvas->controlVisible("customTimeline")&&
          visibleOrder(namedState)==visibleOrder(namedRestored)&&namedRestored.value("active")==namedState.value("active"),
          "named layout restores exact rectangles, hidden controls, stacking and active identity");
    shot("05-restored-custom-layout");
    // A named layout can legitimately predate later controls. Restore it
    // without replacing the later control's live content, geometry or binding.
    const QString lateId="traceAddedAfterNamedLayout";
    bool lateReady=w.addWorkspaceView(ViewKind::Trace,lateId,QStringLiteral("后来添加的 Trace"),nullptr,&why)&&
                  w.bindWorkspaceView(lateId,can+"/can0",&why);
    auto *lateWindow=canvas->window(lateId);
    QPointer<QWidget> latePane=w.findChild<QWidget*>("workspacePane_"+lateId);
    if(lateWindow){lateWindow->setGeometry(31,71,319,214);canvas->activateControl(lateId);}
    settle(260);
    const auto lateState=state(canvas,lateId);
    const bool restoredOlder=w.applyNamedWorkspace("Free A");settle(50);
    canvas=w.workspaceFreeCanvas();bool restoredOriginals=true;
    for(const auto &v:views)restoredOriginals&=sameGeometry(namedState.value("windows").toObject().value(v.second).toObject(),state(canvas,v.second));
    const auto lateAfter=state(canvas,lateId);
    qInfo().noquote()<<"preexisting named layout leaves later view"<<QJsonDocument(lateState).toJson(QJsonDocument::Compact)<<"->"<<QJsonDocument(lateAfter).toJson(QJsonDocument::Compact);
    check(lateReady&&latePane&&restoredOlder&&restoredOriginals&&sameGeometry(lateState,lateAfter)&&
          canvas->controlVisible(lateId)&&latePane==w.findChild<QWidget*>("workspacePane_"+lateId)&&
          binding(w,lateId)==can+"/can0"&&idle(w),"older named layout restores original controls without moving, hiding or replacing a later control");
    QPointer<QMdiSubWindow> lateGuard=canvas->window(lateId);
    const bool lateRemoved=w.removeWorkspaceView(lateId);settle();
    check(lateRemoved&&!latePane&&!lateGuard&&!canvas->window(lateId)&&!w.workspaceRegistry().view(lateId),
          "later control removes safely without polluting older named layout");
    const auto beforeSwitch=canvas->presentation();
    auto *pane=w.findChild<QWidget*>("workspacePane_trace2");QPointer<QWidget> samePane=pane;
    check(toggleFromUi(w)&&!w.workspaceFreeLayout()&&w.workspaceViewVisible("trace")&&!w.workspaceViewVisible("tx"),
          "native UI layout command switches to dock/tab mode without reopening hidden controls");
    shot("06-native-dock-alternative");
    check(toggleFromUi(w)&&w.workspaceFreeLayout(),"same native UI layout command returns to free workspace");
    canvas=w.workspaceFreeCanvas();settle(40);
    bool unchanged=true;
    for(const auto &v:views)unchanged&=sameGeometry(beforeSwitch.value("windows").toObject().value(v.second).toObject(),state(canvas,v.second));
    check(unchanged&&samePane&&samePane==w.findChild<QWidget*>("workspacePane_trace2")&&
          binding(w,"trace2")==can+"/can0"&&idle(w),"mode round-trip restores individual rectangles and existing content instances and bindings");
    // Persist actual free layout with visibility and maximize state. Opening
    // a project must validate JSON before replacing the current registry.
    const QString savedPath=temp.filePath("free-layout.rdp");
    canvas->activateControl("trace2");canvas->window("trace2")->showMaximized();settle(30);
    check(canvas->window("trace2")->isMaximized(),"persist a deliberately maximized internal control");
    const auto fullCanvasState=canvas->presentation(),registry=w.workspaceRegistry().toJson();
    check(w.saveProject(savedPath,&why),"save full portable project with free-layout presentation");
    auto saved=readObject(savedPath);auto savedPresentation=saved.value("workspacePresentation").toObject();
    check(saved.value("version").toInt()==5&&savedPresentation.value("schema").toInt()>=2&&
          savedPresentation.value("canvas").isObject(),"v5 project contains explicit versioned canvas state");
    w.showWorkspaceView("tx");canvas->arrangeCascaded();w.hideWorkspaceView("trace2");
    check(w.openProject(savedPath,&why),"actual project reopen restores the free-layout format");settle(60);
    canvas=w.workspaceFreeCanvas();bool reloaded=true;
    for(const auto &v:views)reloaded&=sameGeometry(fullCanvasState.value("windows").toObject().value(v.second).toObject(),state(canvas,v.second));
    check(reloaded&&w.workspaceFreeLayout()&&registry==w.workspaceRegistry().toJson()&&
          visibleOrder(canvas->presentation())==visibleOrder(fullCanvasState)&&idle(w),
          "reopened project restores exact window rectangles/order/visibility, external profiles and zero TX");
    check(canvas->window("trace2")&&canvas->window("trace2")->isMaximized(),"project restores saved internal maximize state");
    if(canvas->window("trace2"))canvas->window("trace2")->showNormal();
    settle(30);
    // Corrupt only the new layout block. A rejection must not change active
    // workspace or profile identities and is tested before any actual driver.
    auto bad=saved;auto p=bad.value("workspacePresentation").toObject();auto c=p.value("canvas").toObject();
    auto windows=c.value("windows").toObject();auto node=windows.value("trace").toObject();node["w"]="invalid";
    windows["trace"]=node;c["windows"]=windows;p["canvas"]=c;bad["workspacePresentation"]=p;
    const QString malformed=temp.filePath("malformed-canvas.rdp");
    const auto beforeBad=canvas->presentation();const auto beforeBadRegistry=w.workspaceRegistry().toJson();
    check(writeObject(malformed,bad)&&!w.openProject(malformed,&why)&&w.workspaceFreeLayout()&&
          w.workspaceRegistry().toJson()==beforeBadRegistry&&canvas->presentation()==beforeBad&&idle(w),
          "malformed canvas geometry rejected atomically before modifying current project");
    // Smaller viewport, no destructive auto-fit; a native scrollable canvas
    // must preserve logical window geometry. Return to the original viewport.
    const QSize outer=w.size(),largeViewport=canvas->viewport()->size();const auto beforeSmall=canvas->presentation();
    w.resize(1080,610);settle(50);shot("07-small-viewport");
    const auto smallViewport=canvas->viewport()->size();
    check((outer.width()<=1160||smallViewport.width()<largeViewport.width()-20)&&
          (outer.height()<=690||smallViewport.height()<largeViewport.height()-20),
          "real smaller outer viewport does not get forced to the largest control minimum");
    check(canvas->window("trace")&&canvas->window("trace2")&&
          sameGeometry(beforeSmall.value("windows").toObject().value("trace").toObject(),state(canvas,"trace"))&&
          sameGeometry(beforeSmall.value("windows").toObject().value("trace2").toObject(),state(canvas,"trace2")),
          "reducing the viewport preserves independent logical window geometry");
    w.resize(outer);settle(40);
    // Produce an exact v0.9.1 presentation schema from today's actual dock
    // state (no invented external device or legacy file content). Strip only
    // new optional geometry fields; verify old projects stay usable in dock mode.
    w.setWorkspaceFreeLayout(false);settle(30);
    const auto dockPath=temp.filePath("dock-layout.rdp");
    bool legacySaved=w.saveProject(dockPath,&why);auto legacy=readObject(dockPath);
    auto legacyP=legacy.value("workspacePresentation").toObject();legacyP["schema"]=1;
    for(const auto &key:legacyP.keys())if(!QStringList{"schema","views","tabs","selected","explorer"}.contains(key))legacyP.remove(key);
    legacy["workspacePresentation"]=legacyP;legacy["namedLayouts"]=QJsonObject();
    const auto legacyPath=temp.filePath(QStringLiteral("离线调试工作台.rdp"));
    w.setWorkspaceFreeLayout(true);settle(20);
    check(legacySaved&&writeObject(legacyPath,legacy)&&w.openProject(legacyPath,&why)&&!w.workspaceFreeLayout()&&
          w.workspaceRegistry().toJson()==registry&&!w.workspaceViewVisible("tx")&&idle(w),
          "v0.9.1 schema-1 project migration keeps dock layout, binding metadata and hidden controls");
    w.setWorkspaceFreeLayout(true);settle(30);
    // Lifecycle stress uses transient view IDs and tests content survival
    // through both modes before destroying each widget. It never opens a device.
    int cycles=0;bool lifecycle=true;
    for(int i=0;i<32;++i){
        const QString id="free-cycle-"+QString::number(i);
        if(!w.addWorkspaceView(ViewKind::Log,id,id,nullptr,&why)||!w.bindWorkspaceView(id,can+"/can0",&why)){lifecycle=false;break;}
        auto *current=w.workspaceFreeCanvas();QPointer<QWidget> content=w.findChild<QWidget*>("workspacePane_"+id);
        QPointer<QMdiSubWindow> first=current->window(id);
        if(!content||!first||!current->controlVisible(id)){lifecycle=false;break;}
        w.hideWorkspaceView(id);w.showWorkspaceView(id);w.setWorkspaceFreeLayout(false);settle();
        if(!content||w.workspaceFreeLayout()||binding(w,id)!=can+"/can0"){lifecycle=false;break;}
        w.setWorkspaceFreeLayout(true);settle();
        current=w.workspaceFreeCanvas();QPointer<QMdiSubWindow> last=current->window(id);
        if(!last||!content||!current->controlVisible(id)||binding(w,id)!=can+"/can0"){lifecycle=false;break;}
        if(!w.removeWorkspaceView(id)){lifecycle=false;break;}settle();
        if(content||first||last||current->window(id)||w.workspaceRegistry().view(id)||!idle(w)){lifecycle=false;break;}
        ++cycles;
    }
    check(lifecycle&&cycles==32,"32 repeated real free/dock/hide/show/remove cycles destroy transient widgets, no TX or stale bindings");
    check(w.workspaceRegistry().views().size()==views.size()&&binding(w,"trace2")==can+"/can0"&&idle(w),
          "original independent controls remain bound and offline after lifecycle regression");
    // An explicit practical preset, not a claim that these rectangles came
    // from the preceding pointer gestures. This final genuine screenshot shows
    // the user how a larger Trace plus three separate terminals can coexist.
    canvas=w.workspaceFreeCanvas();
    const QStringList practical{"trace","consoleDock","logDock","uartDock"};
    for(const auto &v:views){if(practical.contains(v.second))w.showWorkspaceView(v.second);else w.hideWorkspaceView(v.second);}
    settle(50);
    if(canvas->viewport()->width()<790)if(auto *explorer=w.findChild<QDockWidget*>("projectDock"))explorer->hide();
    settle(30);
    canvas->horizontalScrollBar()->setValue(0);canvas->verticalScrollBar()->setValue(0);settle();
    constexpr int margin=6,gap=7,minW=252,minH=164;
    const auto area=canvas->viewport()->size();const int totalW=area.width()-2*margin,totalH=area.height()-2*margin;
    bool practicalFit=totalW>=3*minW+2*gap&&totalH>=2*minH+gap;
    if(practicalFit){
        const int topH=qBound(minH,(totalH-gap)*55/100,totalH-gap-minH);
        const int bottomH=totalH-gap-topH;
        const int spare=totalW-2*gap-3*minW;
        const int cliW=minW+spare*26/100,logW=minW+spare*40/100,uartW=totalW-2*gap-cliW-logW;
        const QRect traceRect(margin,margin,totalW,topH);
        const int bottomY=margin+topH+gap;
        const QRect cliRect(margin,bottomY,cliW,bottomH);
        const QRect logRect(margin+cliW+gap,bottomY,logW,bottomH);
        const QRect uartRect(margin+cliW+gap+logW+gap,bottomY,uartW,bottomH);
        const QList<QRect> fixtureRects{traceRect,cliRect,logRect,uartRect};
        for(int i=0;i<practical.size();++i){
            auto *win=canvas->window(practical[i]);
            if(!win){practicalFit=false;continue;}
            win->showNormal();win->setGeometry(fixtureRects[i]);
        }
        canvas->activateControl("trace");settle(260);
        const QRect bounds=canvas->viewport()->rect();QList<QRect> actual;
        for(const auto &id:practical){auto *win=canvas->window(id);
            if(!win){practicalFit=false;continue;}
            const QRect g=win->geometry();actual.append(g);practicalFit&=canvas->controlVisible(id)&&bounds.contains(g);
            qInfo()<<"practical native preset"<<id<<g<<"viewport"<<bounds;
        }
        for(int i=0;i<actual.size();++i)for(int j=i+1;j<actual.size();++j)practicalFit&=!actual[i].intersects(actual[j]);
        practicalFit&=actual.size()==4&&actual[0].width()>actual[1].width()&&
            binding(w,"trace")==can+"/can0"&&binding(w,"consoleDock")==can+"/can0"&&
            binding(w,"logDock")==can+"/can0"&&binding(w,"uartDock")==uart+"/uart"&&idle(w);
        for(const auto &id:{QString("trace2"),QString("tx"),QString("customTimeline")})
            practicalFit&=!canvas->controlVisible(id)&&w.workspaceRegistry().view(id).has_value();
    }
    check(practicalFit,"practical custom arrangement: wide Trace, independently sized CLI/Log/UART; no overlap and unused views only hidden");
    shot("08-practical-free-workbench");
    qInfo()<<"FREE WORKSPACE REGRESSION checks"<<checks<<"cycles"<<cycles<<"elapsed ms"<<elapsed.elapsed()<<(all?"ALL PASS":"FAILED");
    return all?0:1;
}
} // namespace rd
