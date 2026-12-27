// SPDX-License-Identifier: MIT
#include "app/data_first_workspace_regression.h"
#include "app/mainwindow.h"
#include "ui/device_workspace_widgets.h"
#include "ui/free_workspace_canvas.h"
#include "ui/trace_terminal.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QRegion>
#include <QScrollBar>
#include <QStatusBar>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QAbstractItemDelegate>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

namespace rd {
namespace {
void settle(int ms=0) {
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);QApplication::processEvents();
}
QByteArray hash(const QString &p) {
    QFile f(p);return f.open(QIODevice::ReadOnly)?QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256):QByteArray{};
}
void key(QWidget *widget,int k) {
    if(!widget)return;
    QKeyEvent press(QEvent::KeyPress,k,Qt::NoModifier),release(QEvent::KeyRelease,k,Qt::NoModifier);
    QApplication::sendEvent(widget,&press);QApplication::sendEvent(widget,&release);settle();
}
bool click(QWidget *widget,QPoint local) {
    if(!widget||!widget->isVisible()||!widget->isEnabled()||!widget->rect().contains(local))return false;
    const QPoint global=widget->mapToGlobal(local);
    QMouseEvent press(QEvent::MouseButtonPress,QPointF(local),QPointF(global),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,QPointF(local),QPointF(global),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(widget,&press);QApplication::sendEvent(widget,&release);settle();return true;
}
bool chooseTile(MainWindow &w) {
    auto *button=w.findChild<QToolButton*>("workspaceLayoutMenu");auto *action=w.findChild<QAction*>("workspaceTileAction");
    if(!button||!button->menu()||!action||!action->isEnabled())return false;
    auto *menu=button->menu();bool picked=false,triggered=false;QTimer poll,guard;
    poll.setInterval(30);guard.setSingleShot(true);
    QObject::connect(&guard,&QTimer::timeout,menu,&QMenu::hide);
    QObject::connect(action,&QAction::triggered,&poll,[&]{triggered=true;});
    QObject::connect(&poll,&QTimer::timeout,menu,[&]{
        if(!menu->isVisible()||!menu->actions().contains(action)||!menu->rect().contains(menu->actionGeometry(action)))return;
        poll.stop();
        for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)key(menu,Qt::Key_Down);
        picked=menu->activeAction()==action;
        if(picked)key(menu,Qt::Key_Return);else if(menu->isVisible())poll.start();
    });
    poll.start(60);guard.start(1800);
    const bool pressed=click(button,button->rect().center());settle(120);poll.stop();guard.stop();
    return pressed&&picked&&triggered&&!menu->isVisible();
}
bool chooseTreeView(MainWindow &w,const QString &id) {
    auto *tree=w.findChild<QTreeWidget*>("projectTree");if(!tree||!tree->isVisible())return false;
    for(QTreeWidgetItemIterator it(tree);*it;++it){
        if((*it)->data(0,Qt::UserRole).toString()!="view:"+id)continue;
        tree->scrollToItem(*it);settle(30);const auto rect=tree->visualItemRect(*it);
        const bool pressed=click(tree->viewport(),rect.center());settle(80);return pressed;
    }
    return false;
}
SourcePane *pane(MainWindow &w,const QString &id){return w.findChild<SourcePane*>("workspacePane_"+id);}
TerminalPanel *terminal(MainWindow &w,const QString &id){auto *p=pane(w,id);return p?p->findChild<TerminalPanel*>():nullptr;}
QListWidget *lines(MainWindow &w,const QString &id){auto *p=terminal(w,id);return p?p->findChild<QListWidget*>("terminalLines"):nullptr;}
bool locked(const MainWindow &w) {
    auto *h=w.hub();return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&
        !h->externalSerialEpoch("SERIAL:COM3")&&!h->recording()&&!h->txArmed()&&!h->health().txDepth;
}
bool completeRow(QWidget *viewport,QRect local,int textWidth,const QString &label) {
    if(!viewport||!viewport->isVisible()||local.height()<=0||local.width()<textWidth||textWidth<=0)return false;
    local.setWidth(textWidth);
    const QRect wanted(viewport->mapToGlobal(local.topLeft()),local.size());
    // The real viewport's visible region plus every ancestor rectangle, not
    // only a pane-relative visualRect. Parents' paint-only visibleRegion can
    // exclude their opaque children, so intersect actual ancestor clips.
    QRegion clip=viewport->visibleRegion().translated(viewport->mapToGlobal(QPoint()));
    for(auto *p=viewport;p;p=p->parentWidget()){
        if(!p->isVisible())return false;
        clip &= QRegion(QRect(p->mapToGlobal(QPoint()),p->size()));
    }
    const QRegion shown=clip.intersected(QRegion(wanted));
    const bool full=QRegion(wanted).subtracted(shown).isEmpty();
    qInfo().noquote()<<"whole-window data row"<<label<<"wanted"<<wanted.size()<<"visible"<<shown.boundingRect().size()<<"complete"<<full;
    return full;
}
bool traceRow(QTableView *table,bool payload=false) {
    if(!table||!table->model()||table->model()->rowCount()==0)return false;
    const auto index=table->model()->index(0,3);
    if(index.data().toString().toUInt(nullptr,0)!=0x580||!index.data(Qt::UserRole+1).toULongLong())return false;
    const auto cell=table->visualRect(index);
    if(!completeRow(table->viewport(),cell,cell.width(),"Trace CAN ID"))return false;
    if(!payload)return true;
    const auto data=table->model()->index(0,8);const int textWidth=table->fontMetrics().horizontalAdvance(data.data().toString())+6;
    return !data.data().toString().isEmpty()&&completeRow(table->viewport(),table->visualRect(data),textWidth,"Trace DATA HEX");
}
bool terminalRow(MainWindow &w,const QString &id,const QString &expected) {
    auto *view=lines(w,id);if(!view||view->count()==0||view->item(0)->isHidden())return false;
    auto *item=view->item(0);const auto raw=item->data(Qt::UserRole+3).value<TerminalLine>();
    if(raw.text!=expected||!raw.replay||raw.tx||!raw.lastSeq)return false;
    // Native item style can take additional padding and focus margins even
    // when the model's raw text advance fits the viewport. Audit the natural
    // native text width as well as the whole-window clipped rectangle.
    const auto rect=view->visualItemRect(item);
    QStyleOptionViewItem option;
    option.initFrom(view);option.widget=view;option.font=view->font();
    option.fontMetrics=QFontMetrics(option.font);option.text=item->text();
    option.features=QStyleOptionViewItem::HasDisplay;
    option.rect=rect;
    const auto textRect=view->style()->subElementRect(QStyle::SE_ItemViewItemText,&option,view);
    const int margin=view->style()->pixelMetric(QStyle::PM_FocusFrameHMargin,&option,view)+1;
    const auto textWidth=qMax(view->fontMetrics().horizontalAdvance(item->text())+qMax(6,rect.width()-textRect.width()+2*margin),
                               view->itemDelegate()->sizeHint(option,view->model()->index(0,0)).width());
    qInfo()<<"native terminal item"<<id<<"row"<<rect<<"text"<<textRect<<"required"<<textWidth;
    return completeRow(view->viewport(),rect,textWidth,id);
}
QRect logicalRect(const QJsonObject &windows,const QString &id) {
    const auto o=windows.value(id).toObject();return QRect(o.value("x").toInt(),o.value("y").toInt(),o.value("w").toInt(),o.value("h").toInt());
}
}
int runDataFirstWorkspaceRegression(MainWindow &w,const QString &screens) {
    bool pass=true;int checks=0;
    auto check=[&](bool ok,const QString &what){pass&=ok;++checks;qInfo().noquote()<<(ok?"PASS":"FAIL")<<what;return ok;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(80);w.statusBar()->clearMessage();
        QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"actual window capture "+name);};
    settle(100);
    const bool narrow=qEnvironmentVariableIsSet("RADARDESK_EXPECT_MINIMUM_DATA_FIRST");
    const QSize requested=narrow?QSize(900,520):QSize(1366,768);
    if(!check(w.deviceWorkspaceMode()&&locked(w)&&w.size()==requested&&(!narrow||(w.devicePixelRatioF()>1.1&&qApp->font().pointSize()==11)),
        "actual ordinary viewport and intended logical size/density, no live device"))return 1;

    const QStringList ids{"trace","consoleDock","logDock","uartDock"};
    const QList<ViewKind> kinds{ViewKind::Trace,ViewKind::Console,ViewKind::Log,ViewKind::Uart};
    const QStringList expected{"OK CLI","OK LOG","OK UART"};
    QTemporaryDir temp;QString can,uart,why;
    if(!check(temp.isValid()&&w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic CAN",{},0,&can,&why)&&
        w.addWorkspaceDevice(DeviceKind::Serial,"Synthetic UART","COM3",0,&uart,&why),"offline synthetic profiles"))return 1;
    bool created=true;
    for(int i=0;i<4;++i){created&=w.addWorkspaceView(kinds[i],ids[i],{},nullptr,&why);
        created&=w.bindWorkspaceView(ids[i],i==3?uart+"/uart":can+"/can0",&why);}
    if(!check(created&&w.workspaceRegistry().views().size()==4&&locked(w),"four ordinary independent offline reader bindings"))return 1;

    const auto path=temp.filePath("synthetic-four-reader.jsonl");EventHub fixture;
    if(!check(fixture.startRecording(path,&why),"separate explicitly synthetic recording"))return 1;
    for(int n=0;n<3;++n){
        for(int stream=0;stream<3;++stream){
            // Existing explicit Mock only permits COM7; actual profile remains COM3.
            RawEvent e;e.serial=stream==2;e.channel=e.serial?"COM7":"CAN0";e.can.id=stream==0?0x580:0x100;
            const QByteArray prefix=n==0?"OK ":n==1?"A ":"B ";
            e.data=prefix+(stream==0?"CLI":stream==1?"LOG":"UART")+"\r\n";
            if(!e.serial)e.can.data=e.data;
            e.note="Synthetic four-reader data-first fixture";fixture.injectMock(e);
        }
        for(int i=0;i<2;++i){RawEvent e;e.channel="CAN0";e.can.id=quint32(0x120+2*n+i);e.can.data=QByteArray::fromHex("11223344");e.data=e.can.data;fixture.injectMock(e);}
        settle(15);
    }
    settle(100);fixture.stopRecording();const auto original=hash(path);
    const auto captureHealth=fixture.health();
    qInfo()<<"synthetic fixture accepted/recorded/dropped"<<captureHealth.accepted<<captureHealth.recorded
           <<captureHealth.ingressDropped<<captureHealth.displayDropped<<captureHealth.recordDropped;
    if(!check(captureHealth.accepted==15&&captureHealth.recorded==15&&!captureHealth.ingressDropped&&
        !captureHealth.displayDropped&&!captureHealth.recordDropped&&!original.isEmpty(),
        "synthetic fixture records exactly 15 events with no losses"))return 1;
    if(!check(w.openReplayAt(path,&why),"strict replay of complete 12 CAN and 3 UART synthetic RX events: "+why))return 1;
    bool bound=true;
    for(int i=0;i<4;++i)bound&=w.bindWorkspaceView(ids[i],i==3?"replay:COM7":"replay:CAN0",&why);
    if(!check(bound&&w.seekReplayAt(w.hub()->replayDurationNs(),&why)&&locked(w)&&w.hub()->snapshot().size()==15,
        "actual observed replay sources and retained exact events with TX locked"))return 1;
    int canRows=0,uartRows=0;bool onlyRx=true;
    for(const auto &event:w.hub()->snapshot()){
        onlyRx&=!event.tx;
        if(event.serial&&event.channel=="COM7")++uartRows;
        if(!event.serial&&event.channel=="CAN0")++canRows;
    }
    if(!check(onlyRx&&canRows==12&&uartRows==3,"actual typed raw event counts and zero TX"))return 1;
    w.setWorkspaceFreeLayout(true);auto *canvas=w.workspaceFreeCanvas();auto *trace=w.trace();
    auto *table=trace?trace->findChild<QTableView*>("traceTable"):nullptr;
    if(!check(canvas&&trace&&table&&table->model()&&terminal(w,ids[1])&&terminal(w,ids[2])&&terminal(w,ids[3]),
        "real four readers reused in ordinary canvas"))return 1;
    for(const auto &id:ids)w.showWorkspaceView(id);
    auto tc=trace->config();tc["follow"]=false;tc["aggregate"]=false;trace->applyConfig(tc);
    for(int i=1;i<4;++i){auto *t=terminal(w,ids[i]);auto cfg=t->config();cfg["follow"]=false;cfg["framing"]=1;cfg["hex"]=false;t->applyConfig(cfg);}
    settle(180);table->scrollToTop();table->setCurrentIndex(table->model()->index(0,0));
    bool exact=table->model()->rowCount()==12&&table->currentIndex().isValid();
    for(int i=1;i<4;++i){auto *list=lines(w,ids[i]);exact&=list&&list->count()==3;if(!list||!list->count())continue;
        list->scrollToTop();list->setCurrentRow(0);const auto line=list->item(0)->data(Qt::UserRole+3).value<TerminalLine>();
        exact&=line.text==expected[i-1]&&line.replay&&!line.tx&&line.lastSeq!=0;}
    settle(50);
    if(!check(exact,"all four native data models contain exact expected first RX and selections"))return 1;
    auto state=[&]{
        QJsonObject o{{"registry",w.workspaceRegistry().toJson()},{"trace",trace->config()},
            {"traceSelection",QString::number(table->currentIndex().data(Qt::UserRole+1).toULongLong())},
            {"globalSelection",QString::number(w.selectedSeq())},{"position",QString::number(w.hub()->replayPositionNs())}};
        for(int i=0;i<4;++i){auto *p=pane(w,ids[i]);auto *combo=p?p->findChild<QComboBox*>("sourceBindingCombo"):nullptr;
            o["source-"+ids[i]]=combo?combo->currentData().toString():QString();
            if(i){auto *t=terminal(w,ids[i]);TerminalLine selected;o["terminal-"+ids[i]]=t?t->config():QJsonObject{};
                o["selection-"+ids[i]]=QString::number(t&&t->currentLine(&selected)?selected.lastSeq:0);}}
        return o;
    };
    const auto before=state();
    auto unchanged=[&]{return state()==before&&locked(w)&&w.hub()->replayMode()&&w.hub()->snapshot().size()==15&&hash(path)==original;};
    auto row=[&](int i){return i==0?traceRow(table):terminalRow(w,ids[i],expected[i-1]);};
    if(!check(chooseTile(w),"actual existing desktop layout popup selects Tile"))return 1;
    settle(220);const auto geometry=canvas->presentation().value("windows").toObject();
    bool separated=true;
    for(int i=0;i<4;++i)for(int j=i+1;j<4;++j)separated&=logicalRect(geometry,ids[i]).isValid()&&
        logicalRect(geometry,ids[j]).isValid()&&!logicalRect(geometry,ids[i]).intersects(logicalRect(geometry,ids[j]));
    const auto a=logicalRect(geometry,ids[0]),b=logicalRect(geometry,ids[1]),c=logicalRect(geometry,ids[2]),d=logicalRect(geometry,ids[3]);
    check(separated&&(narrow?(a.top()==b.top()&&c.top()==d.top()&&c.top()>a.top()):
        (a.width()>b.width()*2&&b.top()==c.top()&&c.top()==d.top()&&b.top()>a.top())),
        "actual data-first layout adapts wide Trace+three terminals or narrow two rows");
    check(canvas->horizontalScrollBar()->maximum()==0&&unchanged(),"tile avoids horizontal canvas clipping, preserves source/data/selection");
    const bool aVisible=row(0),bVisible=row(1),cVisible=row(2),dVisible=row(3);
    if(!narrow){
        check(aVisible&&bVisible&&cVisible&&dVisible&&traceRow(table,true),"wide full viewport directly paints all four first rows including CAN payload");
        shot("01-four-reader-wide");
    }else{
        check(aVisible&&bVisible,"minimum directly paints Trace and CLI first data rows");shot("01-four-reader-minimum-top");
        if(!cVisible||!dVisible){
            auto *scroll=canvas->verticalScrollBar();
            check(scroll->isVisible()&&scroll->maximum()>0,"minimum actual vertical scrollbar is available");
            key(scroll,Qt::Key_End);settle(100);
            check(scroll->value()==scroll->maximum()&&row(2)&&row(3)&&unchanged(),"native scroll End exposes complete Log/UART rows");
            shot("02-four-reader-minimum-bottom");
            key(scroll,Qt::Key_Home);settle(70);
            check(scroll->value()==0&&row(0)&&row(1),"native scroll Home restores complete Trace/CLI rows");
        }else check(aVisible&&bVisible&&cVisible&&dVisible,"minimum already fits all four complete first rows");
    }
    auto *focus=w.findChild<QToolButton*>("workspaceDesktopFocus");
    for(int i=0;i<4;++i){
        const auto id=ids[i];auto *win=canvas->window(id);
        const bool selected=chooseTreeView(w,id)&&canvas->activeControl()==id;
        const bool focused=selected&&focus&&click(focus,focus->rect().center());settle(140);
        check(focused&&win&&win->isMaximized()&&row(i)&&unchanged(),id+": actual tree and Focus expose first row");
        if(narrow&&(i==0||i==3))shot("03-focused-"+id);
        const bool restored=focus&&click(focus,focus->rect().center());settle(140);
        bool sameGeometry=true;const auto now=canvas->presentation().value("windows").toObject();
        for(const auto &other:ids)sameGeometry&=logicalRect(now,other)==logicalRect(geometry,other)&&canvas->controlVisible(other)&&!canvas->window(other)->isMaximized();
        check(restored&&sameGeometry&&unchanged(),id+": Focus restore retains actual layout and exact independent state");
    }

    // Native docked alternative; explicitly size the bottom dock group and
    // use the existing primary-control Focus, not a new shortcut or fake row.
    w.setWorkspaceFreeLayout(false);for(const auto &id:ids)w.showWorkspaceView(id);
    QList<QDockWidget*> docks;
    for(int i=1;i<4;++i)if(auto *dock=w.findChild<QDockWidget*>(ids[i])){w.addDockWidget(Qt::BottomDockWidgetArea,dock);dock->show();docks.append(dock);}
    if(docks.size()==3){w.splitDockWidget(docks[0],docks[1],Qt::Horizontal);w.splitDockWidget(docks[1],docks[2],Qt::Horizontal);
        w.resizeDocks({docks.first()},{narrow?176:248},Qt::Vertical);}
    // In a 900 px dock workspace explicitly give the three terminals room
    // for native text padding as a user would by moving the Explorer splitter.
    // This is an ordinary native resize, not hidden or cropped test content.
    if(narrow)if(auto *explorer=w.findChild<QDockWidget*>("projectDock"))
        w.resizeDocks({explorer},{216},Qt::Horizontal);
    settle(220);
    check(docks.size()==3&&!w.workspaceFreeLayout()&&unchanged(),"same controls reparent to actual dock mode, preserving evidence");
    check(row(1)&&row(2)&&row(3),"actual explicit bottom dock sizing shows complete CLI, Log and UART rows");
    if(!narrow)check(row(0),"wide dock also directly shows complete first Trace row");
    shot("04-docked-reader-data");
    const bool selectedTrace=chooseTreeView(w,"trace");focus=w.findChild<QToolButton*>("workspaceDesktopFocus");
    // Capture the actual layout immediately before entering Focus, after
    // the preceding tree selection has completed its own native reflow.
    QList<QRect> dockRects;for(auto *dock:docks)dockRects.append(dock->geometry());
    const auto *explorer=w.findChild<QDockWidget*>("projectDock");
    const QRect explorerBefore=explorer?explorer->geometry():QRect();
    const bool dockFocus=selectedTrace&&focus&&click(focus,focus->rect().center());settle(140);
    check(dockFocus&&row(0)&&unchanged()&&w.workspaceViewVisible("uartDock",true),
          "actual dock primary Focus shows exact Trace row while terminal logical displays remain intact");
    if(narrow)shot("05-docked-trace-focused");
    const bool dockRestore=focus&&click(focus,focus->rect().center());settle(160);
    bool sameDocks=docks.size()==3;
    for(int i=0;i<docks.size();++i){
        qInfo()<<"dock Focus geometry"<<docks[i]->objectName()<<dockRects[i]<<docks[i]->geometry()<<docks[i]->isVisible();
        sameDocks&=docks[i]->isVisible()&&docks[i]->geometry()==dockRects[i];
    }
    if(explorer){
        qInfo()<<"dock Focus Explorer geometry"<<explorerBefore<<explorer->geometry();
        sameDocks&=explorer->isVisible()&&explorerBefore==explorer->geometry();
    }
    const bool restoredCli=row(1),restoredLog=row(2),restoredUart=row(3),restoredState=unchanged();
    qInfo()<<"dock Focus restore action/layout/rows/state"<<dockRestore<<sameDocks<<restoredCli<<restoredLog<<restoredUart<<restoredState;
    check(dockRestore&&sameDocks&&restoredCli&&restoredLog&&restoredUart&&restoredState,
          "actual dock Focus restore preserves visible terminal geometries, data and exact selections");
    if(narrow)shot("06-docked-restored-terminals");
    check(w.size()==requested&&unchanged(),"all layout routes preserve requested viewport and read-only recording");
    w.hub()->leaveReplay();settle(100);
    check(!w.hub()->replayMode()&&locked(w)&&hash(path)==original&&
          w.workspaceRegistry().toJson()==before.value("registry").toObject(),
          "replay exit restores only offline durable bindings, original recording untouched");
    qInfo().noquote()<<"DATA FIRST WORKSPACE checks"<<checks<<(pass?"ALL PASS":"FAILED");
    return pass?0:1;
}
} // namespace rd
