// SPDX-License-Identifier: MIT
#include "app/compact_workspace_regression.h"
#include "app/mainwindow.h"
#include "app/terminal_view_test_helpers.h"
#include "ui/free_workspace_canvas.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QImage>
#include <QPixmap>
#include <QtMath>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
namespace rd {
namespace {
void settle(int ms=0){
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
void pointer(QWidget *target,QEvent::Type type,const QPoint &global,Qt::MouseButton b,Qt::MouseButtons buttons){
    QMouseEvent event(type,QPointF(target->mapFromGlobal(global)),QPointF(target->window()->mapFromGlobal(global)),QPointF(global),b,buttons,Qt::NoModifier);
    QApplication::sendEvent(target,&event);QApplication::processEvents();
}
void click(QWidget *target,const QPoint &local){
    const auto p=target->mapToGlobal(local);
    pointer(target,QEvent::MouseMove,p,Qt::NoButton,Qt::NoButton);
    pointer(target,QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);
    pointer(target,QEvent::MouseButtonRelease,p,Qt::LeftButton,Qt::NoButton);settle();
}
void key(QWidget *target,int k,Qt::KeyboardModifiers modifiers=Qt::NoModifier,const QString &text={}){
    QKeyEvent down(QEvent::KeyPress,k,modifiers,text);QApplication::sendEvent(target,&down);
    QKeyEvent up(QEvent::KeyRelease,k,modifiers,text);QApplication::sendEvent(target,&up);settle();
}
void drag(QWidget *target,const QPoint &local,const QPoint &delta){
    const auto start=target->mapToGlobal(local);
    pointer(target,QEvent::MouseMove,target->mapToGlobal(target->rect().center()),Qt::NoButton,Qt::NoButton);
    pointer(target,QEvent::MouseMove,start,Qt::NoButton,Qt::NoButton);
    pointer(target,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
    for(int i=1;i<=6;++i)pointer(target,QEvent::MouseMove,start+QPoint(delta.x()*i/6,delta.y()*i/6),Qt::NoButton,Qt::LeftButton);
    pointer(target,QEvent::MouseButtonRelease,start+delta,Qt::LeftButton,Qt::NoButton);settle(260);
}
QString binding(const MainWindow &w,const QString &id){const auto profile=w.workspaceRegistry().view(id);return profile?profile->binding:QString();}
bool idle(MainWindow &w){const auto *h=w.hub();return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&!h->externalSerialEpoch("SERIAL:COM3")&&!h->txArmed()&&!h->recording()&&!h->replayMode()&&h->snapshot().isEmpty();}
QWidget *pane(MainWindow &w,const QString &id){return w.findChild<QWidget*>("workspacePane_"+id);}
TerminalPanel *terminal(MainWindow &w,const QString &id){auto *p=pane(w,id);return p?p->findChild<TerminalPanel*>():nullptr;}
QJsonObject readJson(const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject();}
bool writeJson(const QString &path,const QJsonObject &obj){QFile f(path);const auto bytes=QJsonDocument(obj).toJson();return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();}
QTreeWidgetItem *treeItem(QTreeWidget *tree,const QString &key){if(!tree)return nullptr;for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==key)return *it;return nullptr;}
bool contextToggle(MainWindow &w,const QString &id,bool expectedChecked){
    auto *tree=w.findChild<QTreeWidget*>("projectTree");auto *item=treeItem(tree,"view:"+id);
    if(!tree||!item||!tree->isVisible())return false;
    tree->scrollToItem(item);settle(30);const auto r=tree->visualItemRect(item);
    if(!r.isValid()||!tree->viewport()->rect().contains(r.center()))return false;
    // Select actual tree row, then send the native mouse context event.
    click(tree->viewport(),r.center());
    bool emitted=false,matched=false,chosen=false;QTimer timing,timeout;timing.setInterval(35);timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,&timeout,[]{if(auto *m=qobject_cast<QMenu*>(QApplication::activePopupWidget()))m->hide();});
    QObject::connect(&timing,&QTimer::timeout,&timing,[&]{
        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu)return;
        QAction *action=nullptr;for(auto *a:menu->actions())if(a->objectName()=="workspaceCompactTitleAction"){action=a;break;}
        if(!action)return;
        timing.stop();matched=action->isCheckable()&&action->isEnabled()&&action->isChecked()==expectedChecked;
        QObject::connect(action,&QAction::triggered,&timing,[&]{emitted=true;});
        for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)key(menu,Qt::Key_Down);
        chosen=menu->activeAction()==action;if(chosen)key(menu,Qt::Key_Return);else menu->hide();
    });
    timeout.start(3000);timing.start();QContextMenuEvent event(QContextMenuEvent::Mouse,r.center(),tree->viewport()->mapToGlobal(r.center()));
    QApplication::sendEvent(tree->viewport(),&event);settle(60);timing.stop();timeout.stop();
    qInfo()<<"actual compact context menu"<<id<<"checked matched"<<matched<<"key selected"<<chosen<<"trigger signal"<<emitted;
    return matched&&chosen&&emitted&&w.workspaceControlCompact(id)!=expectedChecked;
}
bool activeShortcut(MainWindow &w,const QString &id,bool expected){
    auto *action=w.findChild<QAction*>("workspaceCompactActiveAction");auto *canvas=w.workspaceFreeCanvas();
    if(!action||!canvas)return false;
    canvas->activateControl(id);settle(50);
    bool fired=false;QTimer context;QObject::connect(action,&QAction::triggered,&context,[&]{fired=true;});
    w.activateWindow();QWidget *focused=QApplication::focusWidget();if(!focused||!w.isAncestorOf(focused))focused=&w;
    key(focused,Qt::Key_T,Qt::ControlModifier|Qt::AltModifier);settle(80);
    qInfo()<<"actual compact active shortcut"<<id<<"trigger"<<fired<<"requested"<<expected<<"actual"<<w.workspaceControlCompact(id);
    return fired&&w.workspaceControlCompact(id)==expected;
}
QJsonArray ruleSet(TerminalPanel *panel){return panel?TerminalHighlightEngine::toJson(panel->highlightRules()):QJsonArray();}
QRect headerBounds(MainWindow &w,const QString &id){auto *p=pane(w,id);auto *c=w.workspaceFreeCanvas();auto *win=c?c->window(id):nullptr;auto *h=p?p->findChild<QWidget*>("sourcePaneHeader"):nullptr;return h&&win&&h->isVisible()?QRect(h->mapTo(win,QPoint()),h->size()):QRect();}

bool nearColor(const QColor &a,const QColor &b,int tolerance=9){
    return a.isValid()&&b.isValid()&&qAbs(a.red()-b.red())<=tolerance&&qAbs(a.green()-b.green())<=tolerance&&qAbs(a.blue()-b.blue())<=tolerance;
}
struct CompactPixelAudit {bool outline=false,hitRegions=false,seam=false;};
CompactPixelAudit inspectCompactPixels(MainWindow &w,const QString &id,const QString &state){
    CompactPixelAudit result;auto *canvas=w.workspaceFreeCanvas();auto *win=canvas?canvas->window(id):nullptr;
    auto *frame=win?win->findChild<QWidget*>("freeWorkspaceFrame_"+id):nullptr;
    auto *grip=win?win->findChild<QWidget*>("freeWorkspaceCompactGrip_"+id):nullptr;
    auto *header=win?win->findChild<QWidget*>("sourcePaneHeader"):nullptr;
    if(!frame||!grip||!header||!frame->isVisible()||!grip->isVisible()||!header->isVisible())return result;
    settle(50);const auto pix=frame->grab();const auto image=pix.toImage().convertToFormat(QImage::Format_RGB32);
    const qreal dpr=pix.devicePixelRatio();const int physicalMax=qMax(1,qCeil(dpr));
    if(image.width()<40||image.height()<40||dpr<=0)return result;
    const auto &t=theme::tokens();
    const auto first=image.pixelColor(image.width()/4,0);
    const auto expectedStroke=canvas->activeControl()==id?t.accent:t.line;
    bool outline=nearColor(first,expectedStroke);
    auto at=[&](int side,int pos,int depth){
        switch(side){case 0:return image.pixelColor(pos,depth);
            case 1:return image.pixelColor(image.width()-depth-1,pos);
            case 2:return image.pixelColor(pos,image.height()-depth-1);
            default:return image.pixelColor(depth,pos);}
    };
    QList<int> runs;QStringList innerColors;
    for(int side=0;side<4;++side){
        const int extent=(side%2==0)?image.width():image.height();
        for(const int fraction:{1,2,3}){
            const auto pos=extent*fraction/4;int run=0;const auto edge=at(side,pos,0);
            while(run<qCeil(4*dpr)+1&&nearColor(at(side,pos,run),edge))++run;
            const auto fill=at(side,pos,qMax(physicalMax+1,qRound(2.5*dpr)));
            runs.append(run);innerColors.append(fill.name());
            outline&=nearColor(edge,first)&&run>=1&&run<=physicalMax&&!nearColor(fill,edge)&&
                nearColor(fill,side==0?t.chrome:t.canvas);
        }
    }
    const QList<QPoint> corners{{0,0},{image.width()-1,0},{0,image.height()-1},{image.width()-1,image.height()-1}};
    for(const auto &corner:corners)outline&=nearColor(image.pixelColor(corner),first);
    result.outline=outline;
    bool hit=true;QStringList dimensions;
    for(const auto &suffix:{"tl","t","tr","l","r","bl","b","br"}){
        auto *handle=win->findChild<QWidget*>("freeWorkspaceCompactResize_"+id+"_"+suffix);
        if(!handle){hit=false;continue;}
        const QString edge=QString::fromLatin1(suffix);const bool dx=edge.contains('l')||edge.contains('r'),dy=edge.contains('t')||edge.contains('b');
        const auto mapped=QRect(handle->mapTo(frame,QPoint()),handle->size());
        dimensions<<QString("%1:%2x%3").arg(edge).arg(handle->width()).arg(handle->height());
        hit&=handle->isVisible()&&frame->rect().contains(mapped)&&(!dx||mapped.width()>=4)&&(!dy||mapped.height()>=4)&&handle->cursor().shape()!=Qt::ArrowCursor;
    }
    result.hitRegions=hit;
    const QRect gripRect(grip->mapTo(frame,QPoint()),grip->size()),headerRect(header->mapTo(frame,QPoint()),header->size());
    bool seam=gripRect.bottom()+1==headerRect.top()&&gripRect.left()==headerRect.left()&&gripRect.width()==headerRect.width();
    // Sample near the inset margin, away from text and icons. A continuous
    // grip/header seam should not paint a second outline-colored horizontal
    // stripe; an intentional fill change from chrome to surface is allowed.
    const auto px=qBound(1,qRound((gripRect.left()+1.5)*dpr),image.width()-2);
    const auto boundary=qBound(2,qRound(headerRect.top()*dpr),image.height()-3);
    const auto upper=image.pixelColor(px,boundary-1),lower=image.pixelColor(px,boundary);
    seam&=nearColor(upper,t.chrome)&&nearColor(lower,t.chrome)&&!nearColor(upper,expectedStroke)&&!nearColor(lower,expectedStroke);
    result.seam=seam;
    qInfo()<<"compact actual render audit"<<id<<state<<"DPR"<<dpr<<"physical image"<<image.size()<<"expected stroke"<<expectedStroke.name()<<"border"<<first.name()<<"stroke runs(px)"<<runs
        <<"inner edge colors"<<innerColors<<"corners continuous"<<outline<<"hit regions(logical)"<<dimensions<<"grip/header rect"<<gripRect<<headerRect
        <<"seam upper/lower"<<upper.name()<<lower.name()<<"seam continuous"<<seam;
    return result;
}
QJsonObject setCompactField(QJsonObject presentation,const QString &id,const QJsonValue &value,bool remove=false){
    auto views=presentation.value("views").toObject();auto node=views.value(id).toObject();
    if(remove)node.remove("compact");else node["compact"]=value;views[id]=node;presentation["views"]=views;
    auto canvas=presentation.value("canvas").toObject();auto windows=canvas.value("windows").toObject();auto win=windows.value(id).toObject();
    if(remove)win.remove("compact");else win["compact"]=value;windows[id]=win;canvas["windows"]=windows;presentation["canvas"]=canvas;
    return presentation;
}
}
int runCompactWorkspaceRegression(MainWindow &w,const QString &screens){
    bool all=true;int count=0;auto check=[&](bool ok,const QString &what){++count;all&=ok;qInfo().noquote()<<(ok?"PASS":"FAIL")<<what;return ok;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(120);QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);};
    QTemporaryDir temp;auto *canvas=w.workspaceFreeCanvas();QString why,can,uart;
    if(!check(temp.isValid()&&canvas&&w.workspaceFreeLayout()&&w.deviceWorkspaceMode()&&w.workspaceRegistry().views().isEmpty()&&idle(w),"normal startup empty and locked"))return 1;
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic offline 200U",{},0,&can,&why)&&w.addWorkspaceDevice(DeviceKind::Serial,"Synthetic UART","COM3",0,&uart,&why)&&
       w.addWorkspaceView(ViewKind::Console,"consoleDock","CAN CLI",nullptr,&why)&&w.addWorkspaceView(ViewKind::Log,"logDock","CAN Log",nullptr,&why)&&
       w.addWorkspaceView(ViewKind::Uart,"uartDock","UART",nullptr,&why)&&w.bindWorkspaceView("consoleDock",can+"/can0",&why)&&
       w.bindWorkspaceView("logDock",can+"/can0",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why)&&idle(w),"three independent offline terminal controls, no opened hardware"))return 1;
    auto *cli=terminal(w,"consoleDock"),*log=terminal(w,"logDock"),*serial=terminal(w,"uartDock");QPointer<TerminalPanel> originalCli=cli;
    if(!check(cli&&log&&serial&&canvas->window("consoleDock")&&canvas->window("logDock")&&canvas->window("uartDock"),"actual native terminal panels and free hosts exist"))return 1;
    auto rules=cli->highlightRules();HighlightRule sample;sample.pattern="SYNTHETIC";sample.bold=true;sample.foregroundLight=QColor("#075e39");sample.foregroundDark=QColor("#81edaa");rules.append(sample);
    check(cli->setHighlightRules(rules,&why),"explicit view-local synthetic rule configured");const auto savedRules=ruleSet(cli);
    canvas->arrangeTiled();canvas->activateControl("consoleDock");settle(100);
    const auto normalHeader=headerBounds(w,"consoleDock");const auto normalGeometry=canvas->window("consoleDock")->geometry();const auto neighbor=canvas->window("logDock")->geometry();
    check(!w.workspaceControlCompact("consoleDock")&&!w.workspaceControlCompact("logDock")&&!w.workspaceControlCompact("uartDock")&&normalHeader.isValid(),"new controls are independently normal by default");
    shot("01-normal-control-titles");
    if(!check(contextToggle(w,"consoleDock",false)&&w.workspaceControlCompact("consoleDock")&&canvas->controlCompact("consoleDock")&&!w.workspaceControlCompact("logDock")&&!w.workspaceControlCompact("uartDock"),"native project tree context menu checks and enables only selected control compact mode"))return 1;
    auto *compact=canvas->window("consoleDock");if(!compact)return 1;
    const auto compactHeader=headerBounds(w,"consoleDock"),compactGeometry=compact->geometry();
    qInfo()<<"actual title height recovery"<<normalHeader<<compactHeader<<"outer geometry"<<normalGeometry<<compactGeometry;
    check(compactHeader.isValid()&&compactHeader.top()<normalHeader.top()&&compact->rect().contains(compactHeader)&&canvas->window("logDock")->geometry()==neighbor&&idle(w),"compact title recovers usable source/header height and leaves neighboring rect unchanged");
    // Measure native painted edge pixels on the actual visible frame, not a
    // drawn reference. The archived v0.9.6 raster sampled four #C2C7CE
    // physical pixels per outer edge at DPR1; new chrome must use just one
    // logical pixel while keeping every four-pixel resize hit region.
    canvas->activateControl("consoleDock");settle(60);
    const auto paintedActive=inspectCompactPixels(w,"consoleDock","active");
    check(canvas->activeControl()=="consoleDock"&&paintedActive.outline&&paintedActive.hitRegions,"active compact frame has a single continuous one-logical-pixel outline at every edge/corner while preserving all eight four-pixel resize handles");
    check(paintedActive.seam,"compact grip and source header meet without gap or duplicate outline-colored horizontal seam");
    canvas->activateControl("logDock");settle(50);
    const auto paintedInactive=inspectCompactPixels(w,"consoleDock","inactive");
    check(canvas->activeControl()=="logDock"&&paintedInactive.outline&&paintedInactive.hitRegions&&paintedInactive.seam&&canvas->window("logDock")->geometry()==neighbor&&compact->geometry()==compactGeometry,
          "inactive compact frame remains coherent at native scale without shifting either neighboring rectangle");
    canvas->activateControl("consoleDock");settle(50);
    auto *filter=cli->findChild<QLineEdit*>("terminalFilter");auto *highlight=cli->findChild<QPushButton*>("terminalHighlightRules");
    const bool editor=withTerminalViewControls(cli,filter,[&]{
        click(filter,filter->rect().center());key(filter,Qt::Key_A,Qt::NoModifier,"a");key(filter,Qt::Key_U,Qt::NoModifier,"u");key(filter,Qt::Key_D,Qt::NoModifier,"d");
        settle(170);return filter->text()=="aud"&&highlight&&highlight->isVisible();
    });
    check(editor&&ruleSet(cli)==savedRules&&binding(w,"consoleDock")==can+"/can0"&&compact->geometry()==compactGeometry,"ordinary terminal text input still works through the reachable controls; compact chrome does not swallow child focus or change rule/binding/geometry");
    shot("02-mixed-normal-compact-controls");
    // Genuine mouse drag is routed exclusively through the dedicated compact
    // strip, never an arbitrary source header child.
    auto *grip=compact->findChild<QWidget*>("freeWorkspaceCompactGrip_consoleDock");
    if(!check(grip&&grip->isVisible()&&compact->rect().contains(QRect(grip->mapTo(compact,QPoint()),grip->size())),"compact window exposes a reachable dedicated drag grip"))return 1;
    const auto beforeDrag=compact->geometry();drag(grip,grip->rect().center(),QPoint(39,22));
    const auto afterDrag=compact->geometry();
    qInfo()<<"actual compact grip drag"<<beforeDrag<<afterDrag<<"neighbor"<<canvas->window("logDock")->geometry();
    check(afterDrag.topLeft()!=beforeDrag.topLeft()&&afterDrag.size()==beforeDrag.size()&&canvas->window("logDock")->geometry()==neighbor,"actual compact grip drag moves only the selected control");
    auto *corner=compact->findChild<QWidget*>("freeWorkspaceCompactResize_consoleDock_br");
    if(!check(corner&&corner->isVisible(),"compact native bottom-right resize handle reachable"))return 1;
    drag(corner,corner->rect().center(),QPoint(42,31));const auto resized=compact->geometry();
    qInfo()<<"actual compact corner resize"<<afterDrag<<resized;
    check(resized.width()>=afterDrag.width()+24&&resized.height()>=afterDrag.height()+18&&canvas->window("logDock")->geometry()==neighbor,"actual compact corner resize changes selected window and no neighbor");
    auto *restore=compact->findChild<QToolButton*>("freeWorkspaceCompactRestore_consoleDock");
    bool restoredByGrip=restore&&restore->isVisible();if(restoredByGrip){click(restore,restore->rect().center());settle(60);restoredByGrip&=!w.workspaceControlCompact("consoleDock");}
    check(restoredByGrip,"actual native grip restore button returns selected title to normal");
    check(contextToggle(w,"consoleDock",false),"same project tree menu re-enters compact display");
    check(activeShortcut(w,"logDock",true)&&w.workspaceControlCompact("consoleDock")&&!w.workspaceControlCompact("uartDock")&&idle(w),"actual global shortcut toggles active Log independently");
    check(contextToggle(w,"consoleDock",true)&&!w.workspaceControlCompact("consoleDock")&&w.workspaceControlCompact("logDock")&&headerBounds(w,"consoleDock").top()>=normalHeader.top(),"checked tree menu restores normal title and leaves Log compact");
    check(contextToggle(w,"consoleDock",false)&&w.workspaceControlCompact("consoleDock"),"selected CLI re-enters compact display");
    const auto mixedCanvas=canvas->presentation();
    check(w.saveNamedWorkspace("Mixed compact layout"),"save mixed compact named desktop");
    check(w.setWorkspaceControlCompact("consoleDock",false)&&w.setWorkspaceControlCompact("logDock",false)&&w.setWorkspaceControlCompact("uartDock",true),"change independent compact settings");
    check(w.applyNamedWorkspace("Mixed compact layout")&&w.workspaceControlCompact("consoleDock")&&w.workspaceControlCompact("logDock")&&!w.workspaceControlCompact("uartDock")&&idle(w),"named layout restores each independent compact preference");
    canvas=w.workspaceFreeCanvas();settle(60);
    bool sameRects=true;for(const auto &id:{"consoleDock","logDock","uartDock"}){
        const auto before=mixedCanvas.value("windows").toObject().value(id).toObject();const auto after=canvas->presentation().value("windows").toObject().value(id).toObject();
        for(const auto &key:{"x","y","w","h","visible","maximized"})sameRects&=before.value(key)==after.value(key);
    }
    check(sameRects&&ruleSet(terminal(w,"consoleDock"))==savedRules&&binding(w,"consoleDock")==can+"/can0","named desktop keeps exact rectangles, filters, source and highlight settings");
    QPointer<QMdiSubWindow> closed=canvas->window("logDock");if(closed)closed->close();settle(30);
    check(closed&&!w.workspaceViewVisible("logDock")&&w.workspaceRegistry().view("logDock")&&w.workspaceControlCompact("logDock"),"closing compact control hides rather than deletes its preference and identity");
    w.showWorkspaceView("logDock");settle(50);
    check(closed&&canvas->window("logDock")==closed&&w.workspaceViewVisible("logDock")&&canvas->controlCompact("logDock"),"show restores same compact native host");
    // Force real dock toolbar (terminal controls have native QDockWidget).
    w.setWorkspaceFreeLayout(false);settle(80);
    auto *dock=w.findChild<QDockWidget*>("consoleDock");auto *logDock=w.findChild<QDockWidget*>("logDock");
    check(!w.workspaceFreeLayout()&&dock&&logDock&&dock->titleBarWidget()&&logDock->titleBarWidget()&&w.workspaceControlCompact("consoleDock")&&w.workspaceControlCompact("logDock"),"free to dock keeps compact state with native dock custom title surfaces");
    const bool restoreDock=w.setWorkspaceControlCompact("consoleDock",false);settle(40);
    check(restoreDock&&dock&&!dock->titleBarWidget()&&logDock&&logDock->titleBarWidget()&&!w.workspaceControlCompact("consoleDock")&&w.workspaceControlCompact("logDock"),"restore one native dock title independently");
    shot("03-compact-dock-controls");
    check(w.setWorkspaceControlCompact("consoleDock",true),"set dock compact again");
    w.setWorkspaceFreeLayout(true);settle(80);canvas=w.workspaceFreeCanvas();
    check(w.workspaceFreeLayout()&&canvas->controlCompact("consoleDock")&&canvas->controlCompact("logDock")&&!canvas->controlCompact("uartDock")&&originalCli==terminal(w,"consoleDock")&&ruleSet(originalCli)==savedRules&&idle(w),"dock to free restores same content instance and compact mode");
    const QString project=temp.filePath("compact-workspace.rdp");check(w.saveProject(project,&why),"save full compact project");
    auto saved=readJson(project);auto presentation=saved.value("workspacePresentation").toObject();auto nodes=presentation.value("views").toObject();
    check(nodes.value("consoleDock").toObject().value("compact").toBool()&&nodes.value("logDock").toObject().value("compact").toBool()&&!nodes.value("uartDock").toObject().value("compact").toBool(),"actual saved per-view compact fields match mixed layout");
    w.setWorkspaceControlCompact("consoleDock",false);w.setWorkspaceControlCompact("logDock",false);w.setWorkspaceControlCompact("uartDock",true);
    check(w.openProject(project,&why)&&w.workspaceControlCompact("consoleDock")&&w.workspaceControlCompact("logDock")&&!w.workspaceControlCompact("uartDock")&&ruleSet(terminal(w,"consoleDock"))==savedRules&&binding(w,"consoleDock")==can+"/can0"&&idle(w),"reopening actual project restores independent compact preferences and rule/binding");
    const auto registry=w.workspaceRegistry().toJson();const auto stable=w.workspaceFreeCanvas()->presentation();
    auto invalid=saved;invalid["workspacePresentation"]=setCompactField(presentation,"consoleDock",QStringLiteral("invalid"));
    const auto invalidPath=temp.filePath("bad-compact.rdp");
    check(writeJson(invalidPath,invalid)&&!w.openProject(invalidPath,&why)&&w.workspaceRegistry().toJson()==registry&&w.workspaceFreeCanvas()->presentation()==stable&&w.workspaceControlCompact("consoleDock")&&idle(w),"malformed compact value rejected atomically without mutating current project");
    auto legacy=saved;for(const auto &id:{"consoleDock","logDock","uartDock"})presentation=setCompactField(presentation,id,QJsonValue(),true);
    legacy["workspacePresentation"]=presentation;legacy.remove("namedLayouts");const auto oldPath=temp.filePath("old-compact.rdp");
    check(writeJson(oldPath,legacy)&&w.openProject(oldPath,&why)&&!w.workspaceControlCompact("consoleDock")&&!w.workspaceControlCompact("logDock")&&!w.workspaceControlCompact("uartDock")&&idle(w),"legacy project lacking compact fields uses default normal title");
    canvas=w.workspaceFreeCanvas();QPointer<TerminalPanel> loopPanel=terminal(w,"consoleDock");bool cycles=true;
    for(int i=0;i<24;++i){
        const bool enable=(i%2)==0;cycles&=w.setWorkspaceControlCompact("consoleDock",enable)&&w.setWorkspaceControlCompact("logDock",!enable);
        if(i%4==0){w.setWorkspaceFreeLayout(false);settle();w.setWorkspaceFreeLayout(true);settle();}
        cycles&=w.workspaceControlCompact("consoleDock")==enable&&w.workspaceControlCompact("logDock")==!enable&&canvas->controlCompact("consoleDock")==enable&&canvas->controlCompact("logDock")==!enable&&loopPanel==terminal(w,"consoleDock")&&idle(w);
    }
    check(cycles,"24 mixed compact toggles and six free/dock transitions retain content and locked state");
    check(w.removeWorkspaceView("consoleDock")&&!w.workspaceRegistry().view("consoleDock")&&!canvas->window("consoleDock")&&!w.workspaceControlCompact("consoleDock")&&idle(w),"deleting compact-capable view removes stale preference");
    if(!screens.isEmpty()){
        // A separate synthetic recording is created after every original
        // acceptance assertion; never arm TX or open any physical device.
        bool created=w.addWorkspaceView(ViewKind::Console,"consoleDock","CAN CLI",nullptr,&why)&&w.bindWorkspaceView("consoleDock",can+"/can0",&why);
        for(const auto &id:{"consoleDock","logDock","uartDock"}){w.showWorkspaceView(id);created&=w.setWorkspaceControlCompact(id,false);}
        const QString capture=temp.filePath("compact-synthetic.jsonl");
        const QStringList samples{"FATAL system failure","ERROR RX timeout","WARN deadline missed","INFO link ready","DEBUG sample=42","TRACE tick=7","INFO frame accepted","READY complete"};
        EventHub fixture;QVector<QByteArray> expected;bool recorded=fixture.startRecording(capture,&why);
        auto inject=[&](bool serialLine,quint32 canId,const QByteArray &message){
            const auto bytes=message+"\r\n";
            const auto fragments=serialLine?QVector<QByteArray>{bytes}:fragmentConsole(bytes);
            for(const auto &fragment:fragments){
                RawEvent e;e.serial=serialLine;e.channel=serialLine?"COM7":"CAN0";e.note="Synthetic compact title acceptance";e.data=fragment;e.can.id=canId;e.can.fd=!serialLine;e.can.data=serialLine?QByteArray():fragment;
                fixture.injectMock(e);expected.append(fragment);
            }
        };
        if(recorded){for(const auto &line:samples){inject(false,0x580,line.toUtf8());inject(false,0x100,line.toUtf8());inject(true,0,line.toUtf8());}settle(100);fixture.stopRecording();}
        QFile original(capture);QByteArray originalBytes;
        if(original.open(QIODevice::ReadOnly)){originalBytes=original.readAll();original.close();}
        const bool replay=created&&recorded&&!originalBytes.isEmpty()&&fixture.health().recorded==quint64(expected.size())&&!fixture.health().recordDropped&&
            w.openReplayAt(capture,&why)&&w.bindWorkspaceView("consoleDock","replay:CAN0",&why)&&w.bindWorkspaceView("logDock","replay:CAN0",&why)&&
            w.bindWorkspaceView("uartDock","replay:COM7",&why)&&w.seekReplayAt(w.hub()->replayDurationNs(),&why);
        settle(180);if(w.workspaceRegistry().view("trace"))w.removeWorkspaceView("trace");
        canvas=w.workspaceFreeCanvas();canvas->arrangeTiled();settle(100);
        auto rows=[&](const QString &id){QStringList result;auto *p=terminal(w,id);auto *list=p?p->findChild<QListWidget*>("terminalLines"):nullptr;if(!list)return result;
            for (int i = 0; i < list->count(); ++i) {
                result.append(list->item(i)->data(Qt::UserRole + 3).value<TerminalLine>().text);
            }
            return result;
        };
        auto raw=w.hub()->snapshot();bool exact=raw.size()==expected.size();for(int i=0;i<qMin(raw.size(),expected.size());++i)exact&=raw[i].data==expected[i]&&!raw[i].tx;
        auto *cliP=terminal(w,"consoleDock");auto *logP=terminal(w,"logDock");auto *uartP=terminal(w,"uartDock");
        auto *cliSend=cliP?cliP->findChild<QPushButton*>("consoleSend"):nullptr;auto *uartPane=pane(w,"uartDock");auto *uartSend=uartPane?uartPane->findChild<QPushButton*>("workspaceUartSend"):nullptr;
        const bool safe=replay&&exact&&rows("consoleDock")==samples&&rows("logDock")==samples&&rows("uartDock")==samples&&w.hub()->replayMode()&&!w.hub()->mockAllowed()&&!w.hub()->externalCanActive()&&!w.hub()->txArmed()&&
            cliSend&&!cliSend->isEnabled()&&(!uartSend||!uartSend->isEnabled())&&logP&&!logP->findChild<QPushButton*>("consoleSend")&&uartP&&canvas->controlIds().size()==3;
        qInfo()<<"actual compact visual replay"<<why<<"raw expected"<<expected.size()<<"raw actual"<<raw.size()<<"rows"<<rows("consoleDock").size()<<rows("logDock").size()<<rows("uartDock").size();
        check(safe,"separately recorded synthetic replay visibly reconstructs three terminals with exact original bytes and no transmit authorization");
        if(safe){
            shot("04-synthetic-replay-normal");
            bool changed=true;QHash<QString,QRect> before;
            for(const auto &id:{"consoleDock","logDock","uartDock"}){before[id]=canvas->window(id)->geometry();changed&=w.setWorkspaceControlCompact(id,true);}
            settle(100);
            for(const auto &id:{"consoleDock","logDock","uartDock"})changed&=canvas->window(id)&&canvas->window(id)->geometry()==before[id]&&w.workspaceControlCompact(id)&&canvas->controlCompact(id)&&rows(id)==samples;
            check(changed&&!w.hub()->txArmed()&&w.hub()->snapshot().size()==expected.size(),"paired compact screenshot preserves all three terminal geometries, rows and raw capture identity");
            if(changed)shot("05-synthetic-replay-compact");
        }
        if (w.hub()->replayMode()) {
            w.hub()->leaveReplay();
        }
        settle(100);
        QByteArray reopened;if(original.open(QIODevice::ReadOnly))reopened=original.readAll();
        check(idle(w)&&reopened==originalBytes&&!originalBytes.isEmpty(),"explicit visual replay exits offline without modifying original capture");
    }
    qInfo()<<"COMPACT WORKSPACE AUDIT checks"<<count<<(all?"ALL PASS":"FAILED");return all?0:1;
}
} // namespace rd
