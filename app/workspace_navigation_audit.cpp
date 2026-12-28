// SPDX-License-Identifier: MIT
#include "app/workspace_navigation_audit.h"
#include "app/mainwindow.h"
#include "ui/theme.h"
#include "ui/free_workspace_canvas.h"
#include "ui/workspace_chrome.h"
#include <QAction>
#include <QComboBox>
#include <QHeaderView>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMdiSubWindow>
#include <QStyleOptionTitleBar>
#include <QMouseEvent>
#include <QPointer>
#include <QProcess>
#include <QScreen>
#include <QStyleOptionToolButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QWindow>
#include <optional>
#include <QStyle>
#include <QScrollBar>
#include <QtMath>
#include <functional>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <qt_windows.h>
#include <atomic>
#include <thread>
#include <chrono>
#endif

namespace rd {
namespace {
void settle(int ms=0) {
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
    QApplication::processEvents();
}
struct Checks {
    int n=0;bool good=true;
    bool operator()(bool result,const QString &label){
        ++n;good&=result;qInfo().noquote()<<(result?"PASS":"FAIL")<<label;return result;
    }
};
QRect mapped(QWidget *outer,QWidget *inner) {
    return QRect(outer->mapFromGlobal(inner->mapToGlobal(QPoint())),inner->size());
}
bool reachable(QWidget *outer,QWidget *inner) {
    if(!outer||!inner||!inner->isVisible()||!outer->rect().contains(mapped(outer,inner)))return false;
    const auto pt=inner->mapTo(outer,inner->rect().center());
    auto *hit=outer->childAt(pt);
    return hit&&(hit==inner||inner->isAncestorOf(hit));
}
void mouse(QWidget *widget,QEvent::Type type,const QPoint &p,Qt::MouseButton button=Qt::LeftButton,Qt::KeyboardModifiers mods=Qt::NoModifier){
    QMouseEvent event(type,QPointF(p),QPointF(widget->mapToGlobal(p)),button,
        type==QEvent::MouseButtonRelease?Qt::NoButton:button,mods);
    QApplication::sendEvent(widget,&event);
}
bool click(QWidget *w,const QPoint &p) {
    if(!w||!w->isVisible()||!w->isEnabled()||!w->rect().contains(p))return false;
    mouse(w,QEvent::MouseButtonPress,p);mouse(w,QEvent::MouseButtonRelease,p);settle();
    return true;
}
void key(QWidget *w,int code,Qt::KeyboardModifiers mods=Qt::NoModifier) {
    QKeyEvent down(QEvent::KeyPress,code,mods);QApplication::sendEvent(w,&down);
    QKeyEvent up(QEvent::KeyRelease,code,mods);QApplication::sendEvent(w,&up);settle();
}
QToolButton *button(MainWindow &w,const QString &id) {
    auto *bar=w.findChild<QToolBar *>("mainToolbar");
    auto *a=w.findChild<QAction *>(id);
    return bar&&a?qobject_cast<QToolButton *>(bar->widgetForAction(a)):nullptr;
}
bool idle(const MainWindow &w) {
    const auto *h=w.hub();
    return !h->externalCanActive()&&!h->txArmed()&&!h->isMockRunning()&&h->health().txDepth==0;
}
bool capture(MainWindow &w,const QString &screens,const QString &name){
    if(screens.isEmpty())return true;
    return QDir().mkpath(screens)&&w.grab().save(QDir(screens).filePath(name+".png"));
}
QPoint toolPoint(QToolButton *b,bool arrow) {
    if(!b)return {};
    if(!b->menu())return b->rect().center();
    QStyleOptionToolButton opt;opt.initFrom(b);opt.rect=b->rect();
    opt.subControls=QStyle::SC_ToolButton|QStyle::SC_ToolButtonMenu;
    opt.features=QStyleOptionToolButton::HasMenu|QStyleOptionToolButton::MenuButtonPopup;
    const auto drop=b->style()->subControlRect(QStyle::CC_ToolButton,&opt,QStyle::SC_ToolButtonMenu,b);
    // Some styles return the whole button as SC_ToolButton. Exclude the
    // real menu sub-control explicitly, never click its center as "add".
    const bool rtl=b->layoutDirection()==Qt::RightToLeft;
    if(arrow)return drop.isValid()?drop.center():QPoint(rtl?3:b->width()-4,b->height()/2);
    QRect body=b->rect();
    if(drop.isValid()){
        if(rtl)body.setLeft(drop.right()+1);
        else body.setRight(drop.left()-1);
    }
    return body.isValid()?body.center():QPoint(rtl?b->width()-5:4,b->height()/2);
}
bool pickMenu(const std::function<bool()> &open,const QString &name,QPointer<QAction> *stale=nullptr) {
    QTimer poll,guard;poll.setInterval(35);guard.setSingleShot(true);
    bool seen=false,triggered=false,invoked=false;
    QObject::connect(&guard,&QTimer::timeout,&guard,[]{
        if(auto *popup=qobject_cast<QMenu *>(QApplication::activePopupWidget()))popup->hide();
    });
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if(!menu||!menu->isVisible())return;
        for(auto *a:menu->actions())if(a->objectName()==name&&a->isEnabled()){
            const QRect row=menu->actionGeometry(a);
            if(!row.isValid()||!menu->rect().contains(row))return;
            seen=true;poll.stop();
            if(stale){*stale=a;menu->hide();return;}
            QObject::connect(a,&QAction::triggered,&guard,[&]{triggered=true;});
            menu->setActiveAction(a);key(menu,Qt::Key_Return);return;
        }
    });
    poll.start();guard.start(1800);invoked=open();settle(60);poll.stop();guard.stop();
    return invoked&&seen&&(stale?bool(*stale):triggered)&&!QApplication::activePopupWidget();
}
QTreeWidgetItem *markItem(QTreeWidget *tree,quint64 seq) {
    if(tree)for(QTreeWidgetItemIterator it(tree);*it;++it)
        if((*it)->data(0,Qt::UserRole).toString()=="mark:"+QString::number(seq))return *it;
    return nullptr;
}
std::optional<QPoint> markPoint(QTreeWidget *tree,quint64 seq){
    auto *item=markItem(tree,seq);
    if(!item||!tree->isVisible())return {};
    for(auto *p=item->parent();p;p=p->parent())p->setExpanded(true);
    tree->scrollToItem(item);settle();
    item=markItem(tree,seq);
    if(!item)return {};
    auto rect=tree->visualItemRect(item).intersected(tree->viewport()->rect());
    if(!rect.isValid()||tree->itemAt(rect.center())!=item)return {};
    return rect.center();
}
bool markClick(QTreeWidget *tree,quint64 seq) {
    const auto point=markPoint(tree,seq);
    return point&&click(tree->viewport(),*point);
}
bool markContext(QTreeWidget *tree,quint64 seq){
    const auto p=markPoint(tree,seq);if(!p)return false;
    QContextMenuEvent event(QContextMenuEvent::Mouse,*p,tree->viewport()->mapToGlobal(*p));
    QApplication::sendEvent(tree->viewport(),&event);return true;
}
bool clickTrace(MainWindow &w,quint64 seq){
    auto *pane=w.findChild<QWidget *>("workspacePane_trace");
    auto *table=pane?pane->findChild<QTableView *>("traceTable"):nullptr;
    if(!table||!table->isVisible())return false;
    for(int i=0;i<table->model()->rowCount();++i){
        const auto idx=table->model()->index(i,0);
        if(idx.data(Qt::UserRole+1).toULongLong()!=seq)continue;
        table->scrollTo(idx);settle();
        const auto p=table->visualRect(idx).intersected(table->viewport()->rect());
        return p.isValid()&&click(table->viewport(),p.center())&&w.selectedSeq()==seq;
    }
    return false;
}
QByteArray sha(const QString &path) {
    QFile f(path);if(!f.open(QIODevice::ReadOnly))return {};
    return QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256);
}
QPoint blankCaption(QMenuBar *menu){
    if(!menu)return {-1,-1};
    for(int x=8;x<menu->width()-20;++x){
        const QPoint p(x,menu->height()/2);
        if(!menu->actionAt(p)&&!menu->childAt(p) &&
           !menu->actionAt(p+QPoint(15,0))&&!menu->childAt(p+QPoint(15,0)))return p;
    }
    return {-1,-1};
}
bool toolbarAudit(MainWindow &w,Checks &check,const QString &label,bool longLabels=false) {
    auto *bar=w.findChild<QToolBar *>("mainToolbar");
    auto *stop=button(w,"stopAllTx"),*arm=button(w,"workspaceArmAction");
    const QStringList ids{"workspaceNewProject","workspaceOpenProject","workspaceSaveProject","measurementToggle",
        "recordingToggle","workspaceReplayAction","workspaceBookmarkAction","workspacePreferences","workspaceArmAction",
        "stopAllTx","workspaceViewAction_tx","workspaceConfigureDevice","manageDbcMappings","workspaceViewAction_trace","workspaceViewAction_uartDock",
        "workspaceViewAction_scope","workspaceViewAction_stats"};
    QList<QRect> rectangles;bool all=true;
    for(const auto &id:ids){
        auto *b=button(w,id);const bool visible=reachable(bar,b)&&reachable(&w,b)&&
            b->focusPolicy()!=Qt::NoFocus&&(!b->toolTip().isEmpty()||!b->accessibleName().isEmpty());
        all&=visible;if(visible){const auto r=mapped(bar,b);for(const auto &prior:rectangles)all&=!prior.intersects(r);rectangles.append(r);}
        if(!visible)qInfo().noquote()<<"hidden or clipped"<<id<<(b?b->geometry():QRect());
    }
    int stopped=0;
    if(stop&&reachable(bar,stop)){
        const auto conn=QObject::connect(stop->defaultAction(),&QAction::triggered,[&]{++stopped;});
        click(stop,stop->rect().center());QObject::disconnect(conn);
    }
    const bool safe=stop&&arm&&stop->isEnabled()&&stop->toolButtonStyle()!=Qt::ToolButtonIconOnly&&
        arm->toolButtonStyle()!=Qt::ToolButtonIconOnly&&stopped==1&&idle(w);
    check(all&&bar&&bar->height()<= (w.height()>=800 ? 90 : 60),
          label+" all grouped command buttons visibly reachable and disjoint in a bounded row");
    check(safe, label+" written stop/lock and real pointer hit on emergency stop, no TX");
    if(!longLabels)return all&&safe;
    return all&&safe;
}
bool nativePaneTitleClick(MainWindow &owner, QMdiSubWindow *pane, QStyle::SubControl target) {
    if (!pane) return false;
    // Allow QMdiSubWindow's native resize-title hit regions to settle.
    settle(260);
    QStyleOptionTitleBar option;
    option.initFrom(pane);
    option.titleBarFlags = pane->windowFlags();
    option.titleBarState = int(pane->windowState());
    option.subControls = QStyle::SC_All;
    option.text = pane->windowTitle();
    const int border = pane->isMaximized() ||
                               pane->style()->styleHint(QStyle::SH_TitleBar_NoBorder, &option, pane)
                           ? 0 : 4;
    option.rect = QRect(border, border, pane->width() - 2 * border,
                        pane->style()->pixelMetric(QStyle::PM_TitleBarHeight, &option, pane));
    const auto local = pane->style()->subControlRect(QStyle::CC_TitleBar, &option, target, pane);
    const QRect onOwner(pane->mapTo(&owner, local.topLeft()), local.size());
    auto *hit = owner.childAt(onOwner.center());
    if (!local.isValid() || !pane->rect().contains(local) || !owner.rect().contains(onOwner) ||
        !hit || (hit != pane && !pane->isAncestorOf(hit)))
        return false;
    mouse(pane, QEvent::MouseMove, local.center(), Qt::NoButton);
    return click(pane, local.center());
}
bool mainChromeReachable(MainWindow &w, QWidget *left, QWidget *right) {
    auto *menu = w.menuBar();
    auto *wordmark = w.findChild<QLabel *>("workbenchWordmark");
    return menu->cornerWidget(Qt::TopLeftCorner) == left &&
           menu->cornerWidget(Qt::TopRightCorner) == right && wordmark &&
           wordmark->isVisible() && menu->rect().contains(mapped(menu, wordmark)) &&
           reachable(menu, w.findChild<QToolButton *>("workspaceMinimize")) &&
           reachable(menu, w.findChild<QToolButton *>("workspaceMaximize")) &&
           reachable(menu, w.findChild<QToolButton *>("workspaceClose"));
}
// Qt's default MDI maximization can replace both main-menu corner widgets.
// Require actual pane-local title buttons and independent application chrome
// across multiple panes, titleless presentation, restoration and close.
bool mdiChromeAudit(MainWindow &w, Checks &check, const QString &screens, bool leaveMaximized = false) {
    if (!w.workspaceFreeLayout()) w.setWorkspaceFreeLayout(true);
    auto *canvas = w.workspaceFreeCanvas();
    if (!check(canvas && w.workspaceFreeLayout() && idle(w), "MDI title audit starts on the idle free canvas")) return false;
    auto *left = w.menuBar()->cornerWidget(Qt::TopLeftCorner);
    auto *right = w.menuBar()->cornerWidget(Qt::TopRightCorner);
    if (!check(mainChromeReachable(w, left, right), "application title controls and wordmark present initially"))
        return false;
    w.showTrace();
    w.showDbcBrowser();
    canvas->setControlCompact("trace", false);
    canvas->setControlCompact("dbc", false);
    canvas->arrangeCascaded();
    w.showWorkspaceView("trace");
    settle(80);
    auto *trace = canvas->window("trace");
    auto *dbc = canvas->window("dbc");
    if (!check(trace && dbc && !trace->isMaximized() && !dbc->isMaximized(),
               "two real independent native subwindows")) return false;
    const Qt::WindowStates systemStates = Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen;
    const auto parentState = w.windowState() & systemStates;
    const auto parentRect = w.geometry();
    const auto traceRect = trace->geometry();
    if (!check(nativePaneTitleClick(w, trace, QStyle::SC_TitleBarMaxButton) && trace->isMaximized() &&
                   (w.windowState() & systemStates) == parentState && w.geometry() == parentRect &&
                   mainChromeReachable(w, left, right),
               "real maximize of a pane leaves the application window and its title controls independent"))
        return false;
    check(capture(w, screens, "mdi-trace-max-app-chrome"), "capture independent application and pane titles");
    if (!check(nativePaneTitleClick(w, trace, QStyle::SC_TitleBarNormalButton) && !trace->isMaximized() &&
                   trace->geometry() == traceRect && mainChromeReachable(w, left, right),
               "real pane restore returns its own normal rectangle, not the application"))
        return false;
    w.showWorkspaceView("dbc");
    settle();
    if (!check(nativePaneTitleClick(w, dbc, QStyle::SC_TitleBarMaxButton) && dbc->isMaximized() &&
                   mainChromeReachable(w, left, right),
               "second pane can maximize without taking application corners"))
        return false;
    if (!check(nativePaneTitleClick(w, dbc, QStyle::SC_TitleBarCloseButton) && !canvas->controlVisible("dbc") &&
                   w.isVisible() && mainChromeReachable(w, left, right) && idle(w),
               "pane-local close hides only that project control, never the application"))
        return false;
    w.showWorkspaceView("trace");
    settle();
    if (trace->isMaximized()) trace->showNormal();
    settle();
    if (!check(nativePaneTitleClick(w, trace, QStyle::SC_TitleBarMaxButton) && trace->isMaximized() &&
                   canvas->setControlCompact("trace", true) && trace->isMaximized() &&
                   mainChromeReachable(w, left, right),
               "compact presentation on a maximized pane never takes application corners"))
        return false;
    if (!check(canvas->setControlCompact("trace", false) && trace->isMaximized() &&
                   mainChromeReachable(w, left, right),
               "restore native pane title while maximized without losing system controls"))
        return false;
    if (!leaveMaximized) {
        if (!check(nativePaneTitleClick(w, trace, QStyle::SC_TitleBarNormalButton) && !trace->isMaximized() &&
                       mainChromeReachable(w, left, right) && idle(w),
                   "pane title restoration remains a real independent native control"))
            return false;
    }
    return true;
}

}
int runWorkspaceNavigationAudit(MainWindow &w,const QString &screens) {
    Checks check;settle(80);auto *bar=w.findChild<QToolBar *>("mainToolbar");
    auto *menu=w.findChild<QMenuBar *>("workspaceTitleMenu");
    const QSize original=w.size();
    if(!check(w.deviceWorkspaceMode()&&bar&&menu&&w.findChild<QToolButton *>("workspaceMaximize")&&idle(w),
              "real integrated caption and normal workbench, no hardware or TX"))return 1;
    const auto args=QCoreApplication::arguments();const int sizeArg=args.indexOf("--window-size");
    if(sizeArg>=0&&sizeArg+1<args.size()){
        const auto fields=args.at(sizeArg+1).split('x');
        if(fields.size()==2)check(w.size()==QSize(fields[0].toInt(),fields[1].toInt()),"actual requested logical size retained");
    }
    qInfo()<<"NAVIGATION viewport"<<w.size()<<"DPR"<<w.devicePixelRatioF()<<"font"<<qApp->font().pointSizeF();
    QAction *appearanceAction=nullptr;
    for(auto *top:menu->actions()) {
        if(auto *sub=top->menu()) for(auto *action:sub->actions())
            if(action->text()==QStringLiteral("切换浅色 / 深色")) appearanceAction=action;
    }
    auto *canvas=w.workspaceFreeCanvas();
    const auto canvasMatches=[&]{
        return canvas&&canvas->background().style()==Qt::SolidPattern&&
               canvas->background().color()==theme::tokens().canvas;
    };
    if(!check(appearanceAction&&canvasMatches(),"actual View appearance command exists and startup canvas brush matches theme"))return 1;
    const auto useAppearance=[&](theme::Appearance appearance){
        if(theme::currentAppearance()!=appearance)appearanceAction->trigger();
        settle(50);
        return theme::currentAppearance()==appearance&&canvasMatches()&&idle(w);
    };
    // A distinct dark-start case opens read-only replay before any appearance
    // transition; the normal matrix below uses the actual menu action.
    if(qEnvironmentVariableIsSet("RD_NAVIGATION_FRESH_DARK")){
        if(!check(theme::currentAppearance()==theme::Appearance::Dark,"fresh dark process before theme changes"))return 1;
        QTemporaryDir dir;QString error,device;
        EventHub fixture;const auto archive=dir.filePath("dark-replay.jsonl");
        if(!check(dir.isValid()&&fixture.startRecording(archive,&error),"isolated offline archive fixture"))return 1;
        RawEvent e;e.channel="CAN0";e.can.id=0x501;e.can.data=QByteArray(1,char(0));
        fixture.injectMock(e);settle(60);fixture.stopRecording();
        if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic offline CAN",{},0,&device,&error),
                  "offline profile without device connection"))return 1;
        auto *trace=button(w,"workspaceViewAction_trace");
        if(!check(trace&&click(trace,trace->rect().center())&&w.workspaceViewVisible("trace")&&
                  w.openReplayAt(archive,&error)&&w.bindWorkspaceView("trace","replay:CAN0",&error),
                  "open synthetic read-only replay without changing theme"))return 1;
        w.showWorkspaceView("trace");settle(80);
        check(w.hub()->replayMode()&&idle(w)&&canvasMatches()&&capture(w,screens,"fresh-dark-replay"),
              "fresh dark replay canvas background matches theme and remains TX locked");
        return check.good?0:1;
    }
    for(auto appearance:{theme::Appearance::Light,theme::Appearance::Dark}){
        check(useAppearance(appearance),"actual user appearance command refreshes workspace canvas");
        const QString label=appearance==theme::Appearance::Light?"light":"dark";
        toolbarAudit(w,check,label);
        const auto caption=blankCaption(menu);
        bool controls=caption.x()>=0;
        for(const auto &name:{"workspaceMinimize","workspaceMaximize","workspaceClose"}){
            auto *b=w.findChild<QToolButton *>(name);
            controls&=reachable(menu,b)&&!b->accessibleName().isEmpty()&&b->focusPolicy()==Qt::StrongFocus;
        }
        check(controls, label+" caption has a blank drag region and accessible distinct window controls");
        check(capture(w,screens,label+"-workspace"),label+" actual rendered full workspace capture");
    }
    // Worst-width active labels, purely QAction text fixtures, not an arm or
    // device open. Exercise the exact same QToolButton layout/no-overflow path.
    const QStringList labelIds{"measurementToggle","recordingToggle","workspaceReplayAction","workspaceArmAction"};
    const QStringList longTexts{QStringLiteral("停止采集"),QStringLiteral("停止记录"),QStringLiteral("退出回放"),QStringLiteral("CAN TX 已授权")};
    QStringList originals;
    for(int i=0;i<labelIds.size();++i){
        auto *action=w.findChild<QAction *>(labelIds[i]);if(!action)return 1;
        originals<<action->text();action->setText(longTexts[i]);
    }
    QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
    bool labels=true;for(int i=0;i<labelIds.size();++i)labels&=button(w,labelIds[i])->text()==longTexts[i];
    check(labels,"active-width label fixture applied to actual buttons without authorizing hardware");
    toolbarAudit(w,check,"active-width",true);
    for(int i=0;i<labelIds.size();++i)w.findChild<QAction *>(labelIds[i])->setText(originals[i]);
    settle();
    QString device,error;
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic offline CAN",{},0,&device,&error)&&idle(w),
               "offline profile for real device UI, not a device connection"))return 1;
    auto *measure=button(w,"measurementToggle");auto *dbc=button(w,"manageDbcMappings");
    auto *trace=button(w,"workspaceViewAction_trace");
    auto *dock=w.findChild<QDockWidget *>("canDeviceDock");
    if(!check(measure&&click(measure,measure->rect().center())&&dock&&dock->isVisible()&&idle(w),
               "actual measurement toolbar opens offline CAN settings without connecting"))return 1;
    for(auto appearance:{theme::Appearance::Light,theme::Appearance::Dark}){
        check(useAppearance(appearance),"actual user appearance command refreshes workspace canvas");
        check(dock->isVisible()&&idle(w)&&capture(w,screens,appearance==theme::Appearance::Light?"light-device":"dark-device"),
              "actual device settings in both themes remain offline");
    }
    dock->hide();settle();
    if(!check(dbc&&click(dbc,dbc->rect().center())&&w.workspaceViewVisible("dbc")&&idle(w),
               "actual DBC shortcut opens existing channel dictionary"))return 1;
    for(auto appearance:{theme::Appearance::Light,theme::Appearance::Dark}){
        check(useAppearance(appearance),"actual user appearance command refreshes workspace canvas");
        check(w.workspaceViewVisible("dbc")&&idle(w)&&capture(w,screens,appearance==theme::Appearance::Light?"light-dbc":"dark-dbc"),
              "actual DBC dictionary in both themes");
    }
    if(!check(trace&&click(trace,trace->rect().center())&&w.workspaceViewVisible("trace")&&idle(w),
               "actual Trace toolbar creates independent reader"))return 1;
    QTemporaryDir dir;const auto a=dir.filePath("a.jsonl"),b=dir.filePath("b.jsonl"),project=dir.filePath("bookmarks.rdp");
    EventHub fixture;
    if(!check(dir.isValid()&&fixture.startRecording(a,&error),"isolated synthetic archive fixture"))return 1;
    for(int i=0;i<3;++i){RawEvent e;e.channel="CAN0";e.can.id=0x501+(i+1)%3;e.can.data=QByteArray::fromHex("0010203040506070");e.can.data[1]=char(0x60+i);fixture.injectMock(e);settle(5);}
    settle(60);fixture.stopRecording();const auto originalHash=sha(a);
    if(!check(!originalHash.isEmpty()&&QFile::copy(a,b)&&sha(b)==originalHash,
              "two distinct archive paths with identical raw seq and timestamp"))return 1;
    const auto open=[&](const QString &p){
        if(!w.openReplayAt(p,&error)||!w.bindWorkspaceView("trace","replay:CAN0",&error))return false;
        w.showWorkspaceView("trace");settle(50);return w.hub()->snapshot().size()==3&&idle(w);
    };
    if(!check(open(a),"open first verified read-only replay"))return 1;
    auto *rxPane=w.findChild<QWidget *>("workspacePane_trace");
    auto *rxTable=rxPane?rxPane->findChild<QTableView *>("traceTable"):nullptr;
    auto *rxMode=rxPane?rxPane->findChild<QComboBox *>("traceView"):nullptr;
    auto *rxCount=rxPane?rxPane->findChild<QLabel *>("traceStatus"):nullptr;
    if(!check(rxMode&&rxTable&&rxCount&&rxTable->isVisible()&&trace->defaultAction()->iconText()=="CAN RX"&&
              rxCount->text().contains("RX 3 / TX 0"),"CAN RX toolbar reaches actual bound archive monitor with honest counts"))return 1;
    rxMode->setCurrentIndex(1);settle();
    check(rxTable->horizontalHeader()->sortIndicatorSection()==3&&rxTable->model()->rowCount()==3&&
          rxTable->model()->index(0,3).data().toString()==formatId(0x501)&&idle(w),
          "fixed-ID mode in real managed window uses numerical order, not arrival");
    // A full model row is insufficient evidence if its payload is off-screen.
    // In a regular-width receiver require all eight sample bytes, not arbitrary cells.
    const auto *head = rxTable->horizontalHeader();
    const int payloadLeft = head->sectionViewportPosition(8);
    const int exposed = qMax(0, qMin(head->viewport()->width() - payloadLeft, head->sectionSize(8)));
    const bool leftAligned = rxTable->model()->headerData(8,Qt::Horizontal,Qt::TextAlignmentRole).toInt() & Qt::AlignLeft;
    check(leftAligned && (exposed < rxTable->fontMetrics().horizontalAdvance("DATA HEX")+8 ||
                         (payloadLeft >= 0 && payloadLeft < head->viewport()->width())),
          "wide payload heading remains anchored to the first visible bytes instead of the off-screen column center");
    if (rxTable->viewport()->width() >= 665) {
        const auto bytes = rxTable->model()->index(0,8);
        const auto cell = rxTable->visualRect(bytes).intersected(rxTable->viewport()->rect());
        check(cell.isValid() && cell.width() >= rxTable->fontMetrics().horizontalAdvance(bytes.data().toString()) + 8,
              "eight actual hex bytes fit inside the default nonmaximized receive viewport without scrolling");
    }
    for(auto appearance:{theme::Appearance::Light,theme::Appearance::Dark}){
        w.setWorkbenchAppearance(appearance,false);settle(50);
        check(capture(w,screens,appearance==theme::Appearance::Light?"can-receive-fixed-light":"can-receive-fixed-dark"),
              "native receive page with synthetic frames, both themes");
    }
    rxMode->setCurrentIndex(0);settle();
    auto *tree=w.findChild<QTreeWidget *>("projectTree");
    auto *mark=button(w,"workspaceBookmarkAction");
    const auto seq1=w.hub()->snapshot()[0].seq,seq2=w.hub()->snapshot()[1].seq;
    const auto createMark=[&](quint64 seq){
        w.showWorkspaceView("trace");settle();
        if(!clickTrace(w,seq))return false;
        QTimer guard;guard.setSingleShot(true);bool unexpected=false;
        QObject::connect(&guard,&QTimer::timeout,&guard,[&]{
            if(auto *popup=qobject_cast<QMenu *>(QApplication::activePopupWidget())){
                unexpected=true;popup->hide();
            }
        });
        guard.start(900);
        const auto point=toolPoint(mark,false);
        qInfo()<<"bookmark main hit"<<mark->size()<<point<<"arrow"<<toolPoint(mark,true);
        const bool clicked=click(mark,point);guard.stop();
        return clicked&&!unexpected&&markItem(tree,seq);
    };
    if(!check(mark&&mark->menu()&&createMark(seq1)&&createMark(seq2),
              "actual bookmark split button main region adds first session raw marks"))return 1;
    for(auto appearance:{theme::Appearance::Light,theme::Appearance::Dark}){
        check(useAppearance(appearance),"actual user appearance command refreshes workspace canvas");
        check(w.hub()->replayMode()&&idle(w)&&capture(w,screens,appearance==theme::Appearance::Light?"light-replay":"dark-replay"),
              "native replay controls and bookmark tree in both themes remain TX locked");
    }
    if(!check(markClick(tree,seq1),"select first session tree bookmark"))return 1;
    QPointer<QAction> stale;
    if(!check(pickMenu([&]{return click(mark,toolPoint(mark,true));},"removeCurrentBookmark",&stale),
              "actual toolbar arrow opens bookmark dropdown, capture guarded stale action"))return 1;
    if(!check(open(b)&&createMark(seq1)&&createMark(seq2),"create identical seq/time marks in second independent archive"))return 1;
    const auto selectedMark=[&](quint64 seq){auto *m=markItem(tree,seq);
        return m && m==tree->currentItem() && m->isSelected() && tree->selectedItems().size()==1;};
    const auto treeDelete=[&]{w.activateWindow();tree->setFocus(Qt::OtherFocusReason);settle(60);key(tree,Qt::Key_Delete);};
    if(!check(markClick(tree,seq1) && selectedMark(seq1) && open(a) && !selectedMark(seq1) && markItem(tree,seq1),
             "distinct archives with identical raw bytes/sequence/time never inherit Explorer bookmark selection"))return 1;
    treeDelete();
    if(!check(markItem(tree,seq1)&&markItem(tree,seq2)&&idle(w),"Delete without a new selection cannot remove A's same-number bookmark"))return 1;
    if(!check(markClick(tree,seq2) && selectedMark(seq2),"explicit mark click still resolves A's row"))return 1;
    const auto same=w.hub()->replayArchive();
    w.hub()->seekReplay(w.hub()->replayDurationNs());settle(60);
    if(!check(same && w.hub()->replayArchive()==same && selectedMark(seq2) && clickTrace(w,seq1) && w.selectedSeq()==seq1,
          "same-archive seek preserves valid tree selection; a separate raw event can become current"))return 1;
    const auto where=markPoint(tree,seq2);if(!where)return 1;
    mouse(tree->viewport(),QEvent::MouseButtonPress,*where,Qt::LeftButton,Qt::ControlModifier);
    mouse(tree->viewport(),QEvent::MouseButtonRelease,*where,Qt::LeftButton,Qt::ControlModifier);settle(50);
    if(!check(tree->selectedItems().isEmpty() && w.selectedSeq()==seq1 && w.renameWorkspaceView("trace","Trace / 只读",&error) &&
              tree->selectedItems().isEmpty(),"Ctrl+deselect a bookmark: no seek or synthetic selection after rebuild"))return 1;
    treeDelete();
    if(!check(markItem(tree,seq2)&&markClick(tree,seq2)&&selectedMark(seq2)&&open(a)&&!selectedMark(seq2),
              "empty Delete is inert; even reopening the same path creates a distinct immutable archive"))return 1;
    const auto isolatedProject=dir.filePath("identity.rdp");
    if(!check(w.saveProject(isolatedProject,&error),"save independent operator bookmarks in the project: "+error))return 1;
    w.hub()->leaveReplay();settle();
    if(!check(w.openProject(isolatedProject,&error) && !w.hub()->replayMode(),"reopen saved project without starting playback: "+error))return 1;
    if(!check(open(a) && !selectedMark(seq1) && markItem(tree,seq1) && markItem(tree,seq2),
              "reopening A restores A's saved marks without an inherited selection"))return 1;
    if(!check(open(b) && !selectedMark(seq1) && markItem(tree,seq1) && markItem(tree,seq2) &&
              sha(a)==originalHash && sha(b)==originalHash && idle(w),
              "reopening B restores exactly B's saved marks with unchanged originals and TX locked"))return 1;
    // Late queued action from previous popup must not delete the new session.
    if(stale)stale->trigger();
    check(stale&&markItem(tree,seq1)&&markItem(tree,seq2),"stale first-session popup cannot delete same seq/time in second session");
    if(!check(pickMenu([&]{return markContext(tree,seq1);},"removeTreeBookmark")&&!markItem(tree,seq1)&&markItem(tree,seq2),
              "actual Explorer right-click removes only second-session selected bookmark"))return 1;
    // A synthetic QContextMenuEvent is not routed through a real window
    // manager click, so reactivate the same test window first. Then require
    // the real tree click itself to restore focused, selected row after
    // the nested popup and native MDI activation.
    w.activateWindow();settle(80);
    // Direct sendEvent does not reproduce QApplication's native mouse-focus
    // dispatch on offscreen. Establish the starting focus a real Explorer
    // pointer click would have, then require goMarker/MDI to preserve it.
    tree->setFocus(Qt::MouseFocusReason);settle();
    const bool picked=markClick(tree,seq2);settle(60);
    qInfo()<<"Delete focus after bookmark click"<<picked<<"active"<<w.isActiveWindow()
           <<"focus"<<(QApplication::focusWidget()?QApplication::focusWidget()->objectName():QStringLiteral("<none>"))
           <<"tree current"<<(tree->currentItem()?tree->currentItem()->data(0,Qt::UserRole).toString():QString())
           <<"selected event"<<w.selectedSeq();
    if(!check(picked&&tree->hasFocus()&&tree->currentItem()==markItem(tree,seq2)&&
              tree->currentItem()->isSelected()&&w.selectedSeq()==seq2,
              "tree click locates exact source and restores scoped keyboard focus"))return 1;
    key(tree,Qt::Key_Delete);
    if(!check(!markItem(tree,seq2)&&open(a)&&markItem(tree,seq1)&&markItem(tree,seq2),
              "tree Delete removes second-session mark; reopening first keeps both identical raw marks"))return 1;
    if(!check(markClick(tree,seq1)&&pickMenu([&]{return click(mark,toolPoint(mark,true));},"removeCurrentBookmark")&&
              !markItem(tree,seq1)&&markItem(tree,seq2),"actual toolbar dropdown removes only current first-session mark"))return 1;
    if(!check(w.saveProject(project,&error),"save project after bookmark deletions"))return 1;
    QFile saved(project);if(!saved.open(QIODevice::ReadOnly))return 1;
    const auto marks=QJsonDocument::fromJson(saved.readAll()).object().value("bookmarksV3").toArray();saved.close();
    check(marks.size()==1&&marks[0].toObject().value("seq").toString().toULongLong()==seq2&&
          marks[0].toObject().value("file").toString().endsWith("a.jsonl"),
          "persisted project contains exactly surviving first-session mark and correct archive reference");
    w.hub()->leaveReplay();settle();
    if(!check(w.openProject(project,&error)&&open(b)&&!markItem(tree,seq1)&&!markItem(tree,seq2)&&
              open(a)&&!markItem(tree,seq1)&&markItem(tree,seq2)&&sha(a)==originalHash&&sha(b)==originalHash&&idle(w),
              "reopen project and both archives; deletion persisted, raw files unchanged, TX locked"))return 1;
    check(w.size()==original && toolbarAudit(w,check,"final replay layout"),"logical viewport retained after device, DBC and replay navigation");
    w.hub()->leaveReplay();
    settle();
    if (!mdiChromeAudit(w, check, screens)) return 1;
    qInfo()<<"WORKSPACE NAVIGATION"<<check.n<<(check.good?"ALL PASS":"FAIL");return check.good?0:1;
}

namespace {
bool closeGeometry(const QRect &a,const QRect &b,int tolerance=3){
    return qAbs(a.x()-b.x())<=tolerance&&qAbs(a.y()-b.y())<=tolerance&&
           qAbs(a.width()-b.width())<=tolerance&&qAbs(a.height()-b.height())<=tolerance;
}
// Only used in disposable native test runners. No injection is attempted
// unless our exact foreground test window owns the intended pointer target.
bool nativeGesture(MainWindow &w,QPoint local,QPoint delta){
    w.raise();w.activateWindow();settle(160);
    if(!w.isActiveWindow())return false;
#ifdef Q_OS_WIN
    const HWND hwnd=reinterpret_cast<HWND>(w.winId());
    if(GetForegroundWindow()!=hwnd)return false;
    RECT client{};if(!GetClientRect(hwnd,&client))return false;
    const qreal sx=qreal(client.right-client.left)/w.width(),sy=qreal(client.bottom-client.top)/w.height();
    POINT at{LONG(qRound(local.x()*sx)),LONG(qRound(local.y()*sy))};
    if(!ClientToScreen(hwnd,&at))return false;
    if(GetAncestor(WindowFromPoint(at),GA_ROOT)!=hwnd)return false;
    const LONG dx=LONG(qRound(delta.x()*sx)),dy=LONG(qRound(delta.y()*sy));
    std::atomic_bool done{false},success{true};
    std::thread pointer([&]{
        using namespace std::chrono_literals;
        const auto send=[&](DWORD flag){INPUT input{};input.type=INPUT_MOUSE;input.mi.dwFlags=flag;return SendInput(1,&input,sizeof(input))==1;};
        if(GetForegroundWindow()!=hwnd||!SetCursorPos(at.x,at.y)){success=false;done=true;return;}
        std::this_thread::sleep_for(70ms);
        if(!send(MOUSEEVENTF_LEFTDOWN)){success=false;done=true;return;}
        std::this_thread::sleep_for(130ms);
        if(!SetCursorPos(at.x+dx/2,at.y+dy/2))success=false;
        std::this_thread::sleep_for(180ms);
        if(!SetCursorPos(at.x+dx,at.y+dy))success=false;
        std::this_thread::sleep_for(150ms);
        if(!send(MOUSEEVENTF_LEFTUP))success=false;
        done=true;
    });
    QEventLoop loop;QTimer timer;timer.setInterval(30);
    QObject::connect(&timer,&QTimer::timeout,&loop,[&]{if(done)loop.quit();});
    timer.start();if(!done)loop.exec();pointer.join();settle(220);
    return success;
#else
    if(QGuiApplication::platformName()!="xcb")return false;
    const QPoint start=w.mapToGlobal(local),mid=start+delta/2,end=start+delta;
    QProcess pointer;QEventLoop loop;QTimer timer;timer.setSingleShot(true);
    QObject::connect(&pointer,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),&loop,&QEventLoop::quit);
    QObject::connect(&timer,&QTimer::timeout,&loop,[&]{pointer.kill();loop.quit();});
    pointer.start("xdotool",{"mousemove",QString::number(start.x()),QString::number(start.y()),"sleep","0.07","mousedown","1","sleep","0.13",
        "mousemove",QString::number(mid.x()),QString::number(mid.y()),"sleep","0.18",
        "mousemove",QString::number(end.x()),QString::number(end.y()),"sleep","0.15","mouseup","1"});
    timer.start(4000);if(pointer.state()!=QProcess::NotRunning)loop.exec();settle(220);
    return pointer.state()==QProcess::NotRunning&&pointer.exitStatus()==QProcess::NormalExit&&pointer.exitCode()==0;
#endif
}
}
int runWorkspaceNativeFrameAudit(MainWindow &w,const QString &screens) {
    Checks check;settle(200);
    const QString platform=QGuiApplication::platformName();
    auto *menu=w.findChild<QMenuBar *>("workspaceTitleMenu");
    auto *frame=w.findChild<QWidget *>("workspaceResizeFrame");
    auto *max=w.findChild<QToolButton *>("workspaceMaximize");
    auto *min=w.findChild<QToolButton *>("workspaceMinimize");
    auto *close=w.findChild<QToolButton *>("workspaceClose");
    if(!check((platform=="windows"||platform=="xcb")&&w.windowFlags().testFlag(Qt::FramelessWindowHint)&&menu&&frame&&max&&min&&close,
              "actual native titleless top-level window, custom controls and platform resize border"))return 1;
    auto *screen=w.windowHandle()?w.windowHandle()->screen():nullptr;
    if(!screen)return 1;
    const auto avail=screen->availableGeometry();
    qInfo()<<"native platform"<<platform<<"screen count"<<QGuiApplication::screens().size()
           <<"screen"<<screen->geometry()<<"work area"<<avail<<"DPR"<<w.devicePixelRatioF();
    w.resize(qMin(1100,qMax(900,avail.width()-120)),qMin(690,qMax(520,avail.height()-120)));
    w.move(avail.topLeft()+QPoint(22,28));w.raise();w.activateWindow();settle(250);
    const auto initial=w.geometry();
    const QPoint blank=blankCaption(menu);
    if(!check(blank.x()>=0&&frame->isVisible()&&frame->mask().contains(QPoint(w.width()-2,w.height()-2))&&
              !frame->mask().contains(w.rect().center()),"real blank drag region and eight-edge/corner overlay excludes workspace content"))return 1;
    // Actual pointer gestures on the disposable runner trigger QWindow's
    // system move/resize, not a programmatic setGeometry shortcut.
    const bool moved=nativeGesture(w,menu->mapTo(&w,blank),QPoint(42,34));
    const auto afterMove=w.geometry();
    check(moved&&(afterMove.topLeft()-initial.topLeft()).manhattanLength()>=10&&
          afterMove.size()==initial.size(),"native empty-title drag moves real window without changing size");
    const bool resized=nativeGesture(w,QPoint(w.width()-2,w.height()-2),QPoint(42,34));
    const auto restored=w.geometry();
    check(resized&&restored.width()>=afterMove.width()+8&&restored.height()>=afterMove.height()+8,
          "native bottom-right border drag actually resizes window");
    check(capture(w,screens,"native-normal-after-gesture"),"native restored geometry capture");
    if(!check(click(max,max->rect().center()),"real custom maximize button click"))return 1;
    settle(260);screen=w.windowHandle()->screen();
    const auto work=screen->availableGeometry(),maximized=w.geometry();
    const bool maximizedInWorkArea=w.isMaximized()&&!frame->isVisible()&&
      work.adjusted(-3,-3,3,3).contains(maximized)&&maximized.width()>=work.width()-6&&maximized.height()>=work.height()-6;
    check(maximizedInWorkArea&&max->accessibleName()==QStringLiteral("还原"),
          "native maximize fills available work area (not full-screen), hides resize mask and updates accessibility");
    check(capture(w,screens,"native-maximized"),"native maximized capture");
    check(click(max,max->rect().center()),"real restore button click");settle(260);
    check(!w.isMaximized()&&closeGeometry(w.geometry(),restored)&&frame->isVisible(),
          "native restore preserves normal position and size, resize border returns");
    // Titleless fallback menu uses the same ordinary Qt window state path.
    const QPoint point=blankCaption(menu);
    check(point.x()>=0&&pickMenu([&]{
        QContextMenuEvent e(QContextMenuEvent::Mouse,point,menu->mapToGlobal(point));
        QApplication::sendEvent(menu,&e);return true;
    },"workspaceWindowMaximize"),"actual empty-title context menu exposes and invokes window command");
    settle(220);check(w.isMaximized(),"window context menu maximizes natively");
    max->setFocus(Qt::TabFocusReason);key(max,Qt::Key_Space);settle(220);
    check(!w.isMaximized()&&closeGeometry(w.geometry(),restored),"keyboard focus and Space restore accessible maximize button");
    check(pickMenu([&]{key(menu,Qt::Key_Space,Qt::AltModifier);return true;},"workspaceWindowMaximize"),
          "Alt+Space keyboard route opens accessible window menu");
    settle(180);check(w.isMaximized(),"keyboard window menu maximizes");
    check(click(max,max->rect().center()),"restore after keyboard command");settle(180);
    check(click(min,min->rect().center()),"real minimize button click");settle(160);
    check(w.isMinimized(),"native minimize state reached");
    w.showNormal();w.raise();w.activateWindow();settle(220);
    check(!w.isMinimized()&&closeGeometry(w.geometry(),restored)&&idle(w),"native normal state restored after minimize; no device/TX");
    check(toolbarAudit(w,check,"native restored"),"actual native emergency stop remains reachable");
    // Repeat real system gestures with an actually maximized child. The
    // application and MDI window have different state/geometry and close paths.
    auto *left = menu->cornerWidget(Qt::TopLeftCorner);
    auto *right = menu->cornerWidget(Qt::TopRightCorner);
    if (!mdiChromeAudit(w, check, screens, true)) return 1;
    auto *trace = w.workspaceFreeCanvas()->window("trace");
    const auto beforeGesture = w.geometry();
    const QPoint title = blankCaption(menu);
    const bool draggedChild = title.x() >= 0 && nativeGesture(w, menu->mapTo(&w, title), QPoint(-18, -16));
    check(draggedChild && (w.geometry().topLeft() - beforeGesture.topLeft()).manhattanLength() >= 8 &&
              w.size() == beforeGesture.size() && trace->isMaximized() &&
              mainChromeReachable(w, left, right),
          "native application-title drag still moves the main window while a pane is maximized");
    const auto movedMain = w.geometry();
    const bool resizedChild = nativeGesture(w, QPoint(w.width() - 2, w.height() - 2), QPoint(16, 16));
    check(resizedChild && w.width() >= movedMain.width() + 5 && w.height() >= movedMain.height() + 5 &&
              trace->isMaximized() && mainChromeReachable(w, left, right),
          "native resize of application keeps the maximized pane and its title independent");
    const auto mainNormal = w.geometry();
    check(click(min, min->rect().center()), "actual application minimize while pane maximized");
    settle(200);
    check(w.isMinimized(), "operating-system minimize reached, rather than pane minimize");
    w.showNormal();
    w.raise();
    w.activateWindow();
    settle(240);
    check(!w.isMinimized() && trace->isMaximized() && closeGeometry(w.geometry(), mainNormal) &&
              mainChromeReachable(w, left, right),
          "restoring application after minimize preserves pane maximization and both title sets");
    check(click(max, max->rect().center()), "actual application maximize while pane maximized");
    settle(240);
    check(w.isMaximized() && trace->isMaximized() && mainChromeReachable(w, left, right),
          "operating-system window and pane maximized states coexist independently");
    check(click(max, max->rect().center()), "application restore independent of pane state");
    settle(240);
    check(!w.isMaximized() && trace->isMaximized() && closeGeometry(w.geometry(), mainNormal) &&
              mainChromeReachable(w, left, right),
          "application restore retains maximized pane");
    check(toolbarAudit(w, check, "native MDI-focused"), "reachable emergency stop while pane maximized");
    check(capture(w, screens, "native-mdi-independent-chrome"), "capture native independent application and pane controls");
    check(click(close, close->rect().center()), "actual application close remains reachable while pane maximized");
    settle(100);
    check(!w.isVisible() && idle(w), "application close closes the main window safely, unlike pane close");
    qInfo()<<"WORKSPACE NATIVE FRAME"<<check.n<<(check.good?"ALL PASS":"FAIL")
           <<"physical multi-monitor and OS hover snap flyout not exercised by single-screen runner";
    return check.good?0:1;
}
} // namespace rd
