// SPDX-License-Identifier: MIT
#include "app/workspace_ui_audit.h"
#include "app/mainwindow.h"
#include "ui/free_workspace_canvas.h"
#include "ui/device_workspace_widgets.h"
#include <QAction>
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStatusBar>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QSet>

namespace rd {
namespace {
void settle(int ms=0) {
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
void mouse(QWidget *w,QEvent::Type type,const QPoint &global,Qt::MouseButton button,Qt::MouseButtons buttons){
    QMouseEvent ev(type,QPointF(w->mapFromGlobal(global)),QPointF(w->window()->mapFromGlobal(global)),QPointF(global),button,buttons,Qt::NoModifier);
    QApplication::sendEvent(w,&ev);
}
void click(QWidget *w,QPoint p){
    if(!w)return;
    const auto global=w->mapToGlobal(p);
    mouse(w,QEvent::MouseMove,global,Qt::NoButton,Qt::NoButton);
    mouse(w,QEvent::MouseButtonPress,global,Qt::LeftButton,Qt::LeftButton);
    mouse(w,QEvent::MouseButtonRelease,global,Qt::LeftButton,Qt::NoButton);
    settle();
}
void key(QWidget *w,int k,const QString &text={}){
    QKeyEvent press(QEvent::KeyPress,k,Qt::NoModifier,text);QApplication::sendEvent(w,&press);
    QKeyEvent release(QEvent::KeyRelease,k,Qt::NoModifier,text);QApplication::sendEvent(w,&release);settle();
}
QRect mapped(QWidget *outer,QWidget *inner){return QRect(outer->mapFromGlobal(inner->mapToGlobal(QPoint())),inner->size());}
bool inside(QWidget *outer,QWidget *inner){return outer&&inner&&inner->isVisible()&&outer->rect().contains(mapped(outer,inner));}
bool named(QWidget *w){return w&&(!w->accessibleName().trimmed().isEmpty()||!w->toolTip().trimmed().isEmpty());}
QString binding(const MainWindow &w,const QString &id){const auto view=w.workspaceRegistry().view(id);return view?view->binding:QString();}
bool idle(const MainWindow &w){const auto *h=w.hub();return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&!h->externalSerialEpoch("SERIAL:COM3")&&!h->txArmed()&&!h->recording()&&!h->replayMode()&&h->snapshot().isEmpty();}
QComboBox *source(MainWindow &w,const QString &id){auto *pane=w.findChild<SourcePane*>("workspacePane_"+id);return pane?pane->findChild<QComboBox*>("sourceBindingCombo"):nullptr;}
QToolButton *actionButton(MainWindow &w,QToolBar *bar,const QString &id){const auto a=w.findChild<QAction*>(id);return a&&bar?qobject_cast<QToolButton*>(bar->widgetForAction(a)):nullptr;}
// The popup must really be visible and its action must occupy a selectable
// native menu rectangle. Real pointer and keyboard events, not QAction::trigger(), select it.
bool pickLayoutAction(QToolButton *button,QAction *target){
    if(!button||!button->isVisible()||!button->menu()||!target||!target->isEnabled())return false;
    auto *menu=button->menu();bool selected=false,triggered=false;QTimer timeout;timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,menu,&QMenu::hide);timeout.start(1500);
    QTimer pick;pick.setInterval(30);QObject::connect(target,&QAction::triggered,&pick,[&]{triggered=true;});QObject::connect(&pick,&QTimer::timeout,menu,[&]{
        if(!menu->isVisible()||!menu->actions().contains(target))return;
        const QRect r=menu->actionGeometry(target);if(!r.isValid()||!menu->rect().contains(r))return;
        // A real Windows popup can animate or gain focus after the first timer tick.
        // Keep a bounded wait for a selectable visible row, never trigger QAction directly.
        pick.stop();
        // Pointer opens the real menu, then native keys select the live item.
        // Require the actual signal; changing menu size after saving a layout
        // can make synthetic click positions stale on offscreen backends.
        for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=target;++i)key(menu,Qt::Key_Down);
        selected=menu->activeAction()==target;if(selected)key(menu,Qt::Key_Return);else if(menu->isVisible())pick.start(30);
    });
    pick.start(60);click(button,button->rect().center());settle(100);pick.stop();timeout.stop();
    qInfo()<<"layout command"<<target->objectName()<<"actual active item"<<selected<<"actual triggered"<<triggered;
    return selected&&triggered&&!menu->isVisible();
}
bool pickNamedLayout(QToolButton *button,const QString &name){
    if(!button||!button->isVisible()||!button->menu())return false;
    auto *menu=button->menu();bool selected=false,triggered=false;QTimer pick,timeout;
    pick.setSingleShot(true);timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,menu,&QMenu::hide);
    QObject::connect(&pick,&QTimer::timeout,menu,[&]{
        if(!menu->isVisible())return;
        // Named entries are populated by the actual menu aboutToShow signal.
        // Select the stable action only after its real hit rectangle exists.
        for(auto *action:menu->actions())if(action->objectName()=="workspaceRestoreNamedLayout"&&
            action->data().toString()=="custom:"+name&&action->text()==name&&action->isEnabled()){
            const QRect r=menu->actionGeometry(action);
            if(r.isValid()&&menu->rect().contains(r)){
                QObject::connect(action,&QAction::triggered,&pick,[&](bool checked){triggered=true;qInfo()<<"actual named restore QAction triggered"<<checked;});
                // The root popup was pointer-opened. Navigate its actual menu
                // using the keyboard; this avoids falsely counting a pointer
                // press at a stale compact popup position as a selected action.
                for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)key(menu,Qt::Key_Down);
                selected=menu->activeAction()==action;
                if(selected)key(menu,Qt::Key_Return);
            }
            return;
        }
    });
    pick.start(80);timeout.start(1500);click(button,button->rect().center());settle(100);pick.stop();timeout.stop();
    qInfo()<<"named restore menu selection"<<selected<<"actual triggered"<<triggered<<"popup still visible"<<menu->isVisible();
    return selected&&triggered&&!menu->isVisible();
}
bool selectPopup(QComboBox *combo,const QString &id){
    if(!combo||!combo->isVisible())return false;
    const int row=combo->findData(id);if(row<0)return false;
    click(combo,QPoint(combo->width()-9,combo->height()/2));settle(30);
    auto *view=combo->view();if(!view||!view->isVisible())return false;
    const auto index=combo->model()->index(row,combo->modelColumn(),combo->rootModelIndex());
    view->scrollTo(index);settle();const QRect r=view->visualRect(index);
    if(!r.isValid()||!view->viewport()->rect().intersects(r)){combo->hidePopup();return false;}
    click(view->viewport(),r.center());settle(60);
    return combo->currentData().toString()==id&&!view->isVisible();
}
QJsonObject windowState(FreeWorkspaceCanvas *c,const QString &id){return c->presentation().value("windows").toObject().value(id).toObject();}
int tabFor(QTabBar *tabs,const QString &data){
    if(!tabs)return -1;
    for(int i=0;i<tabs->count();++i)if(tabs->tabData(i).toString()==data)return i;
    return -1;
}
bool clickTab(QTabBar *tabs,const QString &data){
    const int i=tabFor(tabs,data);if(i<0||!tabs->isVisible()||!tabs->isTabEnabled(i))return false;
    const QRect rect=tabs->tabRect(i);if(!rect.isValid()||!tabs->rect().contains(rect.center()))return false;
    click(tabs,rect.center());settle(60);
    return tabs->currentIndex()>=0&&tabs->tabData(tabs->currentIndex()).toString()==data;
}
bool ribbonPage(QTabBar *tabs,QStackedWidget *pages,const QString &key){
    return tabs&&pages&&tabs->currentIndex()>=0&&tabs->tabData(tabs->currentIndex()).toString()==key&&
        pages->currentWidget()&&pages->currentWidget()->isVisible()&&pages->currentWidget()->objectName()=="workspaceRibbonPage_"+key;
}
QToolButton *ribbonTraceButton(QWidget *page){
    if(!page)return nullptr;
    for(auto *button:page->findChildren<QToolButton*>()){
        const auto *a=button->defaultAction();if(!a||!button->isVisible())continue;
        if(a->objectName()=="workspaceRibbonTraceAction")return button;
    }
    return nullptr;
}
bool saveDesktopFromUi(QWidget *button,const QString &name){
    if(!button||!button->isVisible()||!button->isEnabled())return false;
    bool entered=false,accepted=false;QTimer pick,timeout;pick.setInterval(60);timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,&timeout,[]{
        if(auto *dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget()))dialog->reject();
    });
    QObject::connect(&pick,&QTimer::timeout,&pick,[&]{
        auto *dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());if(!dialog)return;
        auto *editor=dialog->findChild<QLineEdit*>();auto *box=dialog->findChild<QDialogButtonBox*>();
        if(!editor||!box)return;
        auto *ok=box->button(QDialogButtonBox::Ok);if(!ok||!ok->isVisible())return;
        pick.stop();editor->setFocus();editor->selectAll();
        for(const auto ch:name)key(editor,ch.isSpace()?Qt::Key_Space:int(ch.toUpper().unicode()),QString(ch));
        entered=editor->text()==name;
        if(!entered||!ok->isEnabled()){dialog->reject();return;}
        QObject::connect(dialog,&QDialog::accepted,&pick,[&]{accepted=true;});
        click(ok,ok->rect().center());
    });
    timeout.start(2200);pick.start();click(button,button->rect().center());settle(80);pick.stop();timeout.stop();
    qInfo()<<"actual desktop save dialog typed"<<entered<<"accepted"<<accepted;
    return entered&&accepted&&!QApplication::activeModalWidget();
}
}
int runUiAuditRegression(MainWindow &w,const QString &screens){
    bool all=true;int checks=0;
    auto check=[&](bool ok,const QString &what){++checks;all&=ok;qInfo().noquote()<<(ok?"PASS":"FAIL")<<what;return ok;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(120);w.statusBar()->clearMessage();QApplication::processEvents();QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);};
    settle(50);auto *canvas=w.workspaceFreeCanvas();auto *bar=w.findChild<QToolBar*>("mainToolbar");
    auto *layouts=w.findChild<QToolButton*>("workspaceLayoutMenu");
    if(!check(w.deviceWorkspaceMode()&&w.workspaceFreeLayout()&&canvas&&bar&&layouts&&idle(w)&&w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty(),"fresh UI audit is empty, offline and free-layout enabled"))return 1;
    qInfo()<<"actual outer"<<w.size()<<"toolbar"<<bar->geometry()<<"DPR"<<w.devicePixelRatioF();
    QSize expected=w.size();const auto args=QCoreApplication::arguments();const int sizeArg=args.indexOf("--window-size");
    if(sizeArg>=0&&sizeArg+1<args.size()){
        const auto parts=args.at(sizeArg+1).toLower().split('x');
        if(parts.size()==2)expected=QSize(parts[0].toInt(),parts[1].toInt());
    }
    check(w.size()==expected,"actual top-level viewport is the requested logical size, not inflated by toolbar or controls");
    bool visible=true;
    for(const auto &id:{QString("workspaceAddDevice"),QString("workspaceAddView"),QString("measurementToggle"),QString("stopAllTx"),QString("workspaceFreeLayoutAction"),QString("workspaceFocusAction"),QString("workspaceTileAction")}){
        auto *b=actionButton(w,bar,id);const bool mayBeDisabled=id=="workspaceFocusAction"||id=="workspaceTileAction"||id=="stopAllTx";
        const bool ok=b&&inside(bar,b)&&inside(&w,b)&&(mayBeDisabled||b->isEnabled())&&(named(b)||!b->text().trimmed().isEmpty());
        qInfo()<<"actual toolbar action"<<id<<(b?mapped(bar,b):QRect())<<ok;visible&=ok;
    }
    check(visible&&inside(bar,layouts)&&inside(&w,layouts)&&named(layouts)&&layouts->isEnabled()&&layouts->menu(),"critical toolbar controls and the real layout popup button are visible, reachable and named");
    auto *openLayoutAction=w.findChild<QAction*>("workspaceOpenLayoutCommands");
    auto *tileShortcut=w.findChild<QAction*>("workspaceTileAction");auto *cascadeShortcut=w.findChild<QAction*>("workspaceCascadeAction");
    w.activateWindow();layouts->setFocus(Qt::TabFocusReason);settle();
    check(layouts->focusPolicy()!=Qt::NoFocus&&layouts->hasFocus()&&openLayoutAction&&openLayoutAction->shortcut()==QKeySequence("Ctrl+Shift+Y")&&
          tileShortcut&&tileShortcut->shortcut()==QKeySequence("Ctrl+Shift+G")&&cascadeShortcut&&cascadeShortcut->shortcut()==QKeySequence("Ctrl+Shift+J"),
          "actual layout button accepts keyboard focus and open/tile/cascade commands expose their declared native shortcuts");
    // The ribbon category is a presentation/navigation action, not a driver
    // operation. Exercise the actual tab hit rectangles and keyboard arrows.
    auto *ribbon=w.findChild<QTabBar*>("workspaceRibbonTabs");
    auto *ribbonPages=w.findChild<QStackedWidget*>("workspaceRibbonCommands");
    auto *desktop=w.findChild<QTabBar*>("workspaceDesktopTabs");
    auto *desktopSave=w.findChild<QWidget*>("workspaceDesktopSave");
    const QStringList categories{"home","devices","analysis","windows","sessions"};
    bool ribbonStructure=ribbon&&ribbonPages&&inside(&w,ribbon)&&inside(&w,ribbonPages)&&ribbon->count()==categories.size();
    for(const auto &category:categories)ribbonStructure&=tabFor(ribbon,category)>=0;
    check(ribbonStructure&&desktop&&inside(&w,desktop)&&tabFor(desktop,QString())>=0&&desktopSave&&inside(&w,desktopSave)&&named(desktopSave),
          "native five-category ribbon, live desktop tab and explicit desktop-save control are visible inside the actual viewport");
    if(!ribbonStructure||!desktop||!desktopSave)return 1;
    bool navigated=true,commandsAccessible=true;
    const QList<int> expectedCommands{5,4,8,4,5};
    for(int j=0;j<categories.size();++j){const auto category=categories[j];
        navigated&=clickTab(ribbon,category)&&ribbonPage(ribbon,ribbonPages,category);
        auto *page=ribbonPages->currentWidget();int available=0;
        if(page)for(auto *button:page->findChildren<QToolButton*>()){
            const bool accessible=button->defaultAction()&&inside(page,button)&&inside(ribbonPages,button)&&named(button);
            commandsAccessible&=accessible;if(accessible)++available;
        }
        commandsAccessible&=available>=expectedCommands[j];
        qInfo()<<"actual ribbon navigation"<<category<<ribbon->currentIndex()<<(page?page->objectName():QString())<<"reachable commands"<<available;}
    check(navigated&&w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty()&&idle(w),
          "actual pointer switches all ribbon categories and raises matching native command pages without data/device/TX effects");
    check(commandsAccessible,"all five contextual ribbon pages display their native accessible command buttons inside the actual viewport");
    check(clickTab(ribbon,"windows")&&ribbonPage(ribbon,ribbonPages,"windows"),"actual Window ribbon exposes project-navigation command");
    auto *projectDock=w.findChild<QDockWidget*>("projectDock");auto *rail=w.findChild<QToolBar*>("activityRail");QToolButton *explorerCommand=nullptr;
    for(auto *b:ribbonPages->currentWidget()->findChildren<QToolButton*>())if(b->defaultAction()&&b->defaultAction()->text()==QStringLiteral("项目导航")){explorerCommand=b;break;}
    const bool railHidden=!rail||rail->isHidden();
    if(explorerCommand&&projectDock&&railHidden)click(explorerCommand,explorerCommand->rect().center());
    check(railHidden&&projectDock&&projectDock->isHidden(),"actual Window ribbon hides project tree while classic navigation rail remains hidden");
    // Dispatch a real Ctrl+B key sequence to the currently focused widget,
    // not an QAction trigger. The global MainWindow shortcut must survive the
    // optional activity rail being hidden.
    if(projectDock&&projectDock->isHidden()){
        w.activateWindow();QWidget *focused=QApplication::focusWidget();if(!focused||!w.isAncestorOf(focused))focused=&w;
        QKeyEvent press(QEvent::KeyPress,Qt::Key_B,Qt::ControlModifier,"b");QApplication::sendEvent(focused,&press);
        QKeyEvent release(QEvent::KeyRelease,Qt::Key_B,Qt::ControlModifier,"b");QApplication::sendEvent(focused,&release);settle(60);
    }
    const bool shortcutRestored=projectDock&&!projectDock->isHidden()&&(!rail||rail->isHidden());
    check(shortcutRestored&&idle(w),"global actual Ctrl+B restores project tree with optional classic rail still hidden");
    if(projectDock&&projectDock->isHidden()&&explorerCommand)click(explorerCommand,explorerCommand->rect().center());
    bool keyboardRibbon=clickTab(ribbon,"devices");ribbon->setFocus(Qt::TabFocusReason);key(ribbon,Qt::Key_Right);settle();
    keyboardRibbon&=ribbonPage(ribbon,ribbonPages,"analysis");key(ribbon,Qt::Key_Left);settle();
    keyboardRibbon&=ribbonPage(ribbon,ribbonPages,"devices");
    check(keyboardRibbon&&idle(w),"actual native Left/Right keys navigate ribbon categories with no hardware or authorization effects");
    check(clickTab(ribbon,"analysis")&&ribbonPage(ribbon,ribbonPages,"analysis"),"actual Analysis ribbon becomes the active real command page");
    shot("00-analysis-ribbon-audit");
    auto *traceCommand=ribbonTraceButton(ribbonPages->currentWidget());
    bool ribbonTraceTriggered=false;QTimer ribbonSignalContext;
    if(traceCommand&&traceCommand->isEnabled()&&inside(ribbonPages,traceCommand)){
        QObject::connect(traceCommand->defaultAction(),&QAction::triggered,&ribbonSignalContext,[&]{ribbonTraceTriggered=true;});
        click(traceCommand,traceCommand->rect().center());settle(60);
    }
    const auto ribbonViews=w.workspaceRegistry().views();
    const bool createdTrace=ribbonTraceTriggered&&ribbonViews.size()==1&&ribbonViews.first().kind==ViewKind::Trace&&
        w.workspaceRegistry().devices().isEmpty()&&idle(w)&&canvas->controlIds().size()==1;
    check(createdTrace,"click actual Analysis ribbon Trace command emits QAction and opens exactly one unbound native control without hardware");
    if(createdTrace){const auto id=ribbonViews.first().id;check(w.removeWorkspaceView(id)&&!w.workspaceRegistry().view(id)&&canvas->controlIds().isEmpty()&&idle(w),
        "remove ribbon-created control, retaining clean isolated workspace for the original audit");}
    else return 1;
    check(clickTab(ribbon,"home")&&ribbonPage(ribbon,ribbonPages,"home")&&idle(w),"return to the actual Home ribbon and clean workspace");
    shot("01-clean-toolbar-audit");
    QString why,can,uart;
    const QString longCan=QStringLiteral("通用离线台架设备 长名称测试 独立控制器及诊断通道");
    const QString longSerial=QStringLiteral("通用串口调试设备 长名称测试 完整来源提示");
    const QString title=QStringLiteral("独立报文 Trace 长名称测试及工作区控件定位");
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,longCan,{},0,&can,&why)&&w.addWorkspaceDevice(DeviceKind::Serial,longSerial,"COM3",0,&uart,&why)&&idle(w),"add synthetic offline profiles with deliberately long display names; no connection"))return 1;
    const QList<QPair<ViewKind,QString>> controls{{ViewKind::Trace,"trace"},{ViewKind::Console,"consoleDock"},{ViewKind::Log,"logDock"},{ViewKind::Uart,"uartDock"}};
    const QStringList titles{title,QStringLiteral("CAN CLI"),QStringLiteral("CAN Log"),QStringLiteral("UART")};
    bool added=true;for(int i=0;i<controls.size();++i)added&=w.addWorkspaceView(controls[i].first,controls[i].second,titles[i],nullptr,&why);
    if(!check(added&&canvas->controlIds().size()==4,"create four independent native controls"))return 1;
    check(w.size()==expected&&actionButton(w,bar,"workspaceFocusAction")&&actionButton(w,bar,"workspaceFocusAction")->isEnabled(),"adding controls preserves requested viewport and enables focus action");
    w.showWorkspaceView("trace");settle(30);auto *traceSource=source(w,"trace");
    check(traceSource&&selectPopup(traceSource,can+"/can0")&&binding(w,"trace")==can+"/can0", "actual source popup click selects a CAN channel");
    if(traceSource){traceSource->setFocus();key(traceSource,Qt::Key_Down);}
    check(binding(w,"trace")==can+"/can1"&&idle(w),"native keyboard source selection switches binding to CAN1 without connecting");
    if(traceSource)key(traceSource,Qt::Key_Up);
    check(binding(w,"trace")==can+"/can0", "native keyboard source selection returns to CAN0");
    check(w.bindWorkspaceView("consoleDock",can+"/can0",&why)&&w.bindWorkspaceView("logDock",can+"/can0",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why)&&idle(w),"bind three additional subscriptions independently and stay locked/offline");
    bool full=true;for(const auto &c:controls){auto *combo=source(w,c.second);const auto endpoint=c.second=="uartDock"?QStringLiteral("COM3"):QStringLiteral("CAN0");const auto expected=c.second=="uartDock"?longSerial:longCan;
        full&=combo&&combo->toolTip().contains(expected)&&combo->toolTip().contains(endpoint)&&combo->accessibleDescription().contains(expected)&&combo->accessibleDescription().contains(endpoint);}
    const auto *titleWin=canvas->window("trace");
    check(full&&titleWin&&titleWin->windowTitle()==title&&titleWin->accessibleName()==title,
          "full selected device/channel and long control title remain available through native tooltip/accessibility despite visual ellipsis");
    bool safeStatus=true;for(const auto &c:controls){auto *pane=w.findChild<SourcePane*>("workspacePane_"+c.second);auto *chip=pane?pane->findChild<QLabel*>("sourceBindingStatus"):nullptr;
        const auto text=chip?chip->text()+chip->toolTip()+chip->accessibleName()+chip->accessibleDescription():QString();
        safeStatus&=chip&&text.contains(QStringLiteral("离线"))&&text.contains(c.second=="logDock"?QStringLiteral("只收"):QStringLiteral("锁定"));}
    auto *cliPane=w.findChild<SourcePane*>("workspacePane_consoleDock");auto *uartPane=w.findChild<SourcePane*>("workspacePane_uartDock");
    auto *cliSend=cliPane?cliPane->findChild<QPushButton*>("consoleSend"):nullptr;
    auto *uartSend=uartPane?uartPane->findChild<QPushButton*>("workspaceUartSend"):nullptr;
    check(safeStatus&&cliSend&&!cliSend->isEnabled()&&(!uartSend||!uartSend->isEnabled())&&idle(w),"all offline source chips keep full read-only or TX-locked semantics and actual send buttons disabled");
    const auto tile=w.findChild<QAction*>("workspaceTileAction"),cascade=w.findChild<QAction*>("workspaceCascadeAction");
    auto *focusButton=actionButton(w,bar,"workspaceFocusAction");auto *traceWin=canvas->window("trace");
    if(focusButton&&traceWin){canvas->activateControl("trace");click(focusButton,focusButton->rect().center());settle(40);}
    check(traceWin&&traceWin->isMaximized(),"actual toolbar focus button maximizes the selected internal control");
    if(focusButton&&traceWin){click(focusButton,focusButton->rect().center());settle(40);}
    check(traceWin&&!traceWin->isMaximized(),"same actual toolbar focus button restores the native control");
    check(tile&&cascade&&pickLayoutAction(layouts,tile),"click actual toolbar layout popup and choose tile");
    QSet<QPoint> positions;for(const auto &v:controls)if(auto win=canvas->window(v.second))positions.insert(win->pos());check(positions.size()==4,"tile command separates all four independent controls");
    check(pickLayoutAction(layouts,cascade),"click actual toolbar layout popup and choose cascade");settle();shot("02-native-cascade-audit");
    // Intentionally compact viewport: the source/status header must remain
    // pinned and wholly inside the subwindow while its actual terminal body scrolls.
    auto *logWin=canvas->window("logDock");auto *logPane=w.findChild<SourcePane*>("workspacePane_logDock");
    canvas->activateControl("logDock");if(logWin)logWin->setGeometry(15,12,260,175);settle(260);
    auto *header=logPane?logPane->findChild<QWidget*>("sourcePaneHeader"):nullptr;
    auto *logCombo=source(w,"logDock");auto *status=logPane?logPane->findChild<QLabel*>("sourceBindingStatus"):nullptr;
    auto *bodyScroll=logPane?logPane->findChild<QScrollArea*>("sourceBodyScroll"):nullptr;
    auto *filter=logPane?logPane->findChild<QLineEdit*>("terminalFilter"):nullptr;
    if(logWin&&header&&logCombo&&status&&bodyScroll&&filter)
        qInfo()<<"compact geometry"<<logWin->geometry()<<"header"<<mapped(logWin,header)<<"selector"<<mapped(header,logCombo)
               <<"status"<<mapped(header,status)<<"body viewport"<<bodyScroll->viewport()->size()
               <<"body ranges"<<bodyScroll->horizontalScrollBar()->maximum()<<bodyScroll->verticalScrollBar()->maximum();
    if(!check(logWin&&logPane&&header&&logCombo&&status&&bodyScroll&&filter&&inside(logWin,header)&&inside(header,logCombo)&&inside(header,status),"at a 260×175 free control the complete pinned source/status header physically fits inside its actual native frame")){
        shot("03-compact-header-failure");return 1;
    }
    const QRect beforeHeader=mapped(logWin,header);const auto statusDescription=status->toolTip()+status->accessibleName()+status->accessibleDescription()+status->text();
    check(statusDescription.contains(QStringLiteral("只收"))&&logCombo->toolTip().contains(longCan)&&logCombo->toolTip().contains("CAN0"),"narrow CAN Log still exposes read-only status and full selected source/channel");
    qInfo()<<"compact selector actually paints"<<logPane->displayedSourceText();
    check(logPane->displayedSourceText().contains("CAN0")&&logCombo->toolTip().contains(longCan),
          "narrow selector preserves complete visible channel CAN0 while full device identity remains in tooltip");
    check(bodyScroll->horizontalScrollBar()->maximum()>0||bodyScroll->verticalScrollBar()->maximum()>0,"narrow terminal body has real overflow scrollbar independent of pinned header");
    bodyScroll->ensureWidgetVisible(filter,0,0);settle(50);
    check(inside(bodyScroll->viewport(),filter)&&mapped(logWin,header)==beforeHeader,"scrolling to actual terminal filter keeps header pinned and input physically accessible");
    filter->setFocus();key(filter,Qt::Key_A,"a");key(filter,Qt::Key_U,"u");key(filter,Qt::Key_D,"d");settle(150);
    check(filter->text()=="aud"&&idle(w),"keyboard edits actual terminal filter in compact window without acquiring TX permission");
    shot("03-compact-pinned-source");
    // A stored custom arrangement looks like a practical workbench, not a
    // mockup. At smaller viewport sizes allow the canvas to scroll while the
    // four independent windows retain usable minimum geometry.
    for(const auto &v:controls)w.showWorkspaceView(v.second);
    settle(40);
    canvas->horizontalScrollBar()->setValue(0);canvas->verticalScrollBar()->setValue(0);
    const auto area=canvas->viewport()->size();const int margin=6,gap=7;
    const int availW=qMax(3*252+2*gap,area.width()-2*margin),availH=qMax(2*164+gap,area.height()-2*margin);
    const int topH=qBound(164,(availH-gap)*54/100,availH-gap-164),bottomH=availH-gap-topH;
    const int spare=availW-2*gap-3*252,w1=252+spare*26/100,w2=252+spare*40/100,w3=availW-2*gap-w1-w2;
    const QList<QRect> rects{{margin,margin,availW,topH},{margin,margin+topH+gap,w1,bottomH},{margin+w1+gap,margin+topH+gap,w2,bottomH},{margin+w1+gap+w2+gap,margin+topH+gap,w3,bottomH}};
    for(int i=0;i<controls.size();++i)if(auto *win=canvas->window(controls[i].second)){win->showNormal();win->setGeometry(rects[i]);}
    canvas->activateControl("trace");settle(260);
    QJsonObject practical=canvas->presentation().value("windows").toObject();
    bool independent=true;for(const auto &v:controls){auto *win=canvas->window(v.second);auto *pane=w.findChild<SourcePane*>("workspacePane_"+v.second);auto *h=pane?pane->findChild<QWidget*>("sourcePaneHeader"):nullptr;independent&=win&&canvas->controlVisible(v.second)&&h&&inside(win,h);}
    check(independent&&idle(w),"four-window practical layout retains pinned binding headers and independent controls");
    shot("04-practical-workbench-audit");
    check(w.saveNamedWorkspace("Audit offline layout"),"save practical independent named layout");
    w.hideWorkspaceView("logDock");check(pickLayoutAction(layouts,cascade),"layout popup remains reachable with long selected source labels");
    auto *templates=w.findChild<QComboBox*>("workspaceTemplates");
    // Compact mode intentionally replaces the redundant selector with a
    // real direct restore entries. Test the actual UI route at either density,
    // never bypassing it with the layout restoration API.
    if(templates&&inside(bar,templates)){
        check(selectPopup(templates,"device")&&selectPopup(templates,"custom:Audit offline layout"),"choose stored named layout from visible toolbar combo popup");
    }else{
        check(pickNamedLayout(layouts,"Audit offline layout"),"choose stored named layout from actual compact toolbar direct saved-layout menu action");
    }
    bool restored=true;for(const auto &v:controls){const auto previous=practical.value(v.second).toObject();const auto after=windowState(canvas,v.second);restored&=after==previous;
        if(after!=previous)qInfo().noquote()<<"named restore difference"<<v.second<<QJsonDocument(previous).toJson(QJsonDocument::Compact)<<"->"<<QJsonDocument(after).toJson(QJsonDocument::Compact);}
    qInfo()<<"named restore status"<<w.statusBar()->currentMessage()<<"visible Log"<<canvas->controlVisible("logDock")<<"bound unchanged"<<(binding(w,"logDock")==can+"/can0")<<"offline"<<idle(w);
    check(restored&&canvas->controlVisible("logDock")&&binding(w,"logDock")==can+"/can0"&&idle(w),"named layout restore returns all geometry and hidden Log without changing bindings or permission");
    shot("05-restored-layout-audit");
    // The saved desktop strip is an additional real navigation route, not
    // an alias in this regression for the direct restore API used by fixtures.
    desktop=w.findChild<QTabBar*>("workspaceDesktopTabs");
    check(desktop&&inside(&w,desktop)&&tabFor(desktop,QString())>=0&&tabFor(desktop,"Audit offline layout")>=0,
          "bottom native desktop strip lists Current and the explicitly saved named layout");
    const auto beforeCurrent=canvas->presentation().value("windows").toObject();
    const bool currentClicked=clickTab(desktop,QString());
    check(currentClicked&&canvas->presentation().value("windows").toObject()==beforeCurrent&&idle(w)&&binding(w,"logDock")==can+"/can0","actual Current desktop tab enters the live workspace without changing source binding or authorization");
    w.hideWorkspaceView("logDock");check(pickLayoutAction(layouts,cascade),"alter only the live desktop through real cascade command and hidden Log");
    check(!canvas->controlVisible("logDock"),"named desktop has a genuinely different live state before tab restoration");
    const bool desktopClicked=clickTab(desktop,"Audit offline layout");settle(60);
    bool desktopRestored=desktopClicked;
    for(const auto &v:controls){const auto before=practical.value(v.second).toObject();const auto after=windowState(canvas,v.second);desktopRestored&=before==after;
        if(before!=after)qInfo().noquote()<<"desktop tab restore difference"<<v.second<<QJsonDocument(before).toJson(QJsonDocument::Compact)<<"->"<<QJsonDocument(after).toJson(QJsonDocument::Compact);}
    check(desktopRestored&&canvas->controlVisible("logDock")&&binding(w,"trace")==can+"/can0"&&binding(w,"logDock")==can+"/can0"&&binding(w,"uartDock")==uart+"/uart"&&idle(w),
          "actual named desktop tab restores every stored window rectangle and visibility, preserving bindings and zero TX");
    // Exercise the genuine bottom Save command, native dialog text entry and
    // its explicit OK button, retaining the first saved layout independently.
    const QString secondDesktop="Audit desktop";
    const auto beforeSaveDesktop=canvas->presentation().value("windows").toObject();
    check(saveDesktopFromUi(desktopSave,secondDesktop)&&w.namedWorkspaces().contains(secondDesktop)&&w.namedWorkspaces().contains("Audit offline layout")&&
          tabFor(desktop,secondDesktop)>=0&&desktop->tabData(desktop->currentIndex()).toString()==secondDesktop&&
          canvas->presentation().value("windows").toObject()==beforeSaveDesktop&&idle(w),
          "actual bottom Save button opens native dialog, typed name/OK creates distinct desktop tab, and does not change current geometry or authorization");
    check(clickTab(desktop,"Audit offline layout")&&canvas->controlVisible("logDock")&&idle(w),"original named desktop still restores independently after saving a second layout");
    check(clickTab(ribbon,"analysis")&&ribbonPage(ribbon,ribbonPages,"analysis")&&desktop->tabData(desktop->currentIndex()).toString()=="Audit offline layout"&&idle(w),
          "ribbon navigation and named desktop selection remain independent");
    shot("06-ribbon-named-desktop-audit");
    if(!screens.isEmpty()){
        // User-facing populated screenshot must be actual data from an
        // explicitly opened, separately created synthetic history file. The
        // normal workspace never enables mock ingress or starts a device.
        QTemporaryDir history;
        const auto path=history.filePath("synthetic-ui-acceptance.jsonl");
        EventHub fixture;
        bool recorded=history.isValid()&&fixture.startRecording(path,&why);
        if(recorded){
            for(int i=0;i<36;++i){RawEvent e;e.channel="CAN0";e.note="Synthetic UI acceptance fixture";
                e.can.id=quint32(0x200+i%6);e.can.fd=true;e.can.brs=true;e.can.data=QByteArray::fromHex("0102030405060708");
                e.can.data[0]=char(i);e.can.data[1]=char((i*5)%256);
                if(i%9==2){e.can.id=0x100;e.can.data=QByteArray("audit\r\n");e.can.brs=false;}
                if(i%9==5){e.can.id=0x580;e.can.data=QByteArray("READY\r\n");e.can.brs=false;}
                e.data=e.can.data;fixture.injectMock(e);
            }
            settle(90);fixture.stopRecording();
        }
        bool replayOpened=recorded&&w.openReplayAt(path,&why);
        if(replayOpened)replayOpened=w.bindWorkspaceView("trace","replay:CAN0",&why)&&
            w.bindWorkspaceView("consoleDock","replay:CAN0",&why)&&w.bindWorkspaceView("logDock","replay:CAN0",&why)&&
            w.seekReplayAt(w.hub()->replayDurationNs(),&why);
        settle(200);
        auto *tracePane=w.findChild<SourcePane*>("workspacePane_trace");
        auto *table=tracePane?tracePane->findChild<QTableView*>("traceTable"):nullptr;
        auto *cliLines=cliPane?cliPane->findChild<QListWidget*>("terminalLines"):nullptr;
        auto *logLines=logPane?logPane->findChild<QListWidget*>("terminalLines"):nullptr;
        const int traceCount=table&&table->model()?table->model()->rowCount():0;
        const auto historyEvents=w.hub()->snapshot();bool allRx=!historyEvents.isEmpty();
        for(const auto &event:historyEvents)allRx&=!event.tx;
        qInfo()<<"explicit synthetic replay"<<replayOpened<<"trace rows"<<traceCount<<"CLI lines"<<(cliLines?cliLines->count():0)
               <<"Log lines"<<(logLines?logLines->count():0)<<"reason"<<why;
        const bool populated=replayOpened&&w.hub()->replayMode()&&!w.hub()->mockAllowed()&&!w.hub()->isMockRunning()&&
            !w.hub()->externalCanActive()&&!w.hub()->txArmed()&&allRx&&traceCount>=24&&cliLines&&cliLines->count()>0&&
            logLines&&logLines->count()>0&&cliSend&&!cliSend->isEnabled()&&(!uartSend||!uartSend->isEnabled());
        check(populated,"separately recorded synthetic read-only replay populates real Trace and CLI/Log while all TX remains locked and mock/live ingress disabled");
        auto *uartReplayPane=w.findChild<SourcePane*>("workspacePane_uartDock");
        auto *uartReplayCombo=source(w,"uartDock");auto *traceReplayCombo=source(w,"trace");
        auto *cliReplayCombo=source(w,"consoleDock");auto *logReplayCombo=source(w,"logDock");
        const bool replayLabels=uartReplayPane&&uartReplayCombo&&uartReplayPane->displayedSourceText().contains("COM3")&&
            uartReplayCombo->toolTip().contains("COM3")&&uartReplayCombo->toolTip().contains(longSerial)&&
            tracePane&&traceReplayCombo&&tracePane->displayedSourceText().contains("CAN0")&&traceReplayCombo->toolTip().contains("CAN0")&&
            cliPane&&cliReplayCombo&&cliPane->displayedSourceText().contains("CAN0")&&cliReplayCombo->toolTip().contains("CAN0")&&
            logPane&&logReplayCombo&&logPane->displayedSourceText().contains("CAN0")&&logReplayCombo->toolTip().contains("CAN0");
        qInfo()<<"replay endpoint painted labels"<<(uartReplayPane?uartReplayPane->displayedSourceText():QString())
               <<(tracePane?tracePane->displayedSourceText():QString())<<(cliPane?cliPane->displayedSourceText():QString())
               <<(logPane?logPane->displayedSourceText():QString());
        check(replayLabels,"actual source labels retain full COM3 and CAN0 during read-only replay, with original UART source and recorded channel tooltips");
        if(populated&&replayLabels)shot("07-synthetic-offline-replay");
        if(w.hub()->replayMode())w.hub()->leaveReplay();
        settle(80);
        check(idle(w)&&binding(w,"trace")==can+"/can0"&&binding(w,"consoleDock")==can+"/can0"&&binding(w,"logDock")==can+"/can0",
              "exiting explicit synthetic replay clears scene and restores original offline device bindings with zero TX");
    }
    qInfo()<<"UI AUDIT checks"<<checks<<(all?"ALL PASS":"FAILED");return all?0:1;
}
} // namespace rd
