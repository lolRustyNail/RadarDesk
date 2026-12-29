// SPDX-License-Identifier: MIT
#include "app/bookmark_window_regression.h"
#include "app/mainwindow.h"
#include "ui/free_workspace_canvas.h"
#include "ui/trace_terminal.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDebug>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QMouseEvent>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

namespace rd {
namespace {
void settle(int ms = 0) {
    if (ms) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); }
    QApplication::processEvents();
}
QByteArray bytes(const QString &path) {
    QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
void mouse(QWidget *w, QEvent::Type type, const QPoint &p, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QMouseEvent event(type, QPointF(p), QPointF(w->mapToGlobal(p)), Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
    QApplication::sendEvent(w, &event);
}
bool click(QWidget *w, const QPoint &p) {
    if (!w || !w->isVisible() || !w->rect().contains(p)) return false;
    mouse(w,QEvent::MouseButtonPress,p); mouse(w,QEvent::MouseButtonRelease,p); settle();
    return true;
}
bool clickSeq(QTableView *table, quint64 seq) {
    if (!table) return false;
    for (int row=0; row<table->model()->rowCount(); ++row) {
        const auto idx = table->model()->index(row,0);
        if (idx.data(Qt::UserRole+1).toULongLong() != seq) continue;
        table->scrollTo(idx); settle();
        return click(table->viewport(),table->visualRect(idx).center());
    }
    return false;
}
bool markFromUi(MainWindow &w) {
    auto *action=w.findChild<QAction *>("workspaceBookmarkAction");
    if (!action || !action->isEnabled()) return false;
    for (auto *button:w.findChildren<QToolButton *>())
        if (button->defaultAction()==action && button->isVisible())
            return click(button,button->rect().center());
    // The same action is used by the overflow menu and F8.
    action->trigger(); settle(); return true;
}
bool doubleBookmark(MainWindow &w, quint64 seq) {
    auto *tree=w.findChild<QTreeWidget *>("projectTree");
    if (!tree || !tree->isVisible()) return false;
    auto locate=[&]() -> QTreeWidgetItem * {
        for (QTreeWidgetItemIterator it(tree);*it;++it)
            if ((*it)->data(0,Qt::UserRole).toString()=="mark:"+QString::number(seq)) return *it;
        return nullptr;
    };
    auto *item=locate(); if (!item) return false;
    for (auto *p=item->parent();p;p=p->parent()) p->setExpanded(true);
    tree->scrollToItem(item); settle();
    const auto pt=tree->visualItemRect(item).center();
    if (!tree->viewport()->rect().contains(pt) || tree->itemAt(pt)!=item) return false;
    // Real click, then Qt's second press (double-click) and release.
    // Never hold an item pointer across the first action: revealing a hidden
    // view can synchronously rebuild the explorer.
    mouse(tree->viewport(),QEvent::MouseButtonPress,pt);
    mouse(tree->viewport(),QEvent::MouseButtonRelease,pt);
    mouse(tree->viewport(),QEvent::MouseButtonDblClick,pt);
    mouse(tree->viewport(),QEvent::MouseButtonRelease,pt);
    settle(60);
    return true;
}
// Open the visible linked-record row's actual actions, not private slots.
bool activateLinkedRecording(MainWindow &w,bool contextMenu) {
    auto *tree=w.findChild<QTreeWidget *>("projectTree");
    if(!tree||!tree->isVisible())return false;
    const auto linked=[&]() -> QTreeWidgetItem * {
        for(QTreeWidgetItemIterator it(tree);*it;++it)
            if((*it)->data(0,Qt::UserRole).toString()==QStringLiteral("record:linked"))return *it;
        return nullptr;
    };
    auto *item=linked();
    if(!item)return false;
    for(auto *p=item->parent();p;p=p->parent())p->setExpanded(true);
    tree->scrollToItem(item);settle(30);
    item=linked();
    const QRect row=item?tree->visualItemRect(item).intersected(tree->viewport()->rect()):QRect{};
    if(!row.isValid()||tree->itemAt(row.center())!=item)return false;
    bool warning=false,menuReached=false,commandReached=false,menuTimedOut=false;
    QTimer messages,poll,guard;
    messages.setInterval(20);poll.setInterval(25);guard.setSingleShot(true);
    QObject::connect(&messages,&QTimer::timeout,&messages,[&]{
        if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())){
            warning=true;box->reject();
        }
    });
    QObject::connect(&guard,&QTimer::timeout,&guard,[&]{
        if(auto *popup=qobject_cast<QMenu *>(QApplication::activePopupWidget())){
            menuTimedOut=true;popup->hide();
        }
    });
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if(!menu||!menu->isVisible())return;
        menuReached=true;
        for(auto *action:menu->actions())if(action->text()==QStringLiteral("打开只读回放")&&action->isEnabled()){
            const auto geometry=menu->actionGeometry(action);
            if(!geometry.isValid()||!menu->rect().contains(geometry))return;
            commandReached=true;poll.stop();
            menu->setActiveAction(action);
            QKeyEvent choose(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(menu,&choose);
            return;
        }
    });
    messages.start();
    bool clicked=false;
    if(contextMenu){
        poll.start();guard.start(3000);
        QContextMenuEvent event(QContextMenuEvent::Mouse,row.center(),tree->viewport()->mapToGlobal(row.center()));
        QApplication::sendEvent(tree->viewport(),&event);
        clicked=menuReached&&commandReached&&!menuTimedOut&&!QApplication::activePopupWidget();
    }else clicked=click(tree->viewport(),row.center());
    settle(80);
    poll.stop();guard.stop();messages.stop();
    return clicked&&!warning;
}
bool closeTab(MainWindow &w,const QString &id) {
    auto *tabs=w.findChild<QTabWidget *>("primaryTabs");
    auto *pane=w.findChild<QWidget *>("workspacePane_"+id);
    if (!tabs || !pane) return false;
    const int idx=tabs->indexOf(pane); if(idx<0) return false;
    auto *bar=tabs->tabBar();
    auto *button=bar->tabButton(idx,QTabBar::RightSide);
    if (!button) button=bar->tabButton(idx,QTabBar::LeftSide);
    return button && click(button,button->rect().center()) && !w.workspaceViewVisible(id);
}
}
int runBookmarkWindowRegression(MainWindow &w) {
    int checked=0;
    auto check=[&](bool ok,const QString &label) {
        ++checked; qInfo().noquote()<<(ok?"PASS":"FAIL")<<label; return ok;
    };
    QTemporaryDir dir; QString why;
    if (!check(dir.isValid() && w.deviceWorkspaceMode() && w.workspaceFreeLayout(),"clean default device workspace")) return 1;
    const auto archive=dir.filePath("synthetic.jsonl"), project=dir.filePath("windows.rdp");
    const QString first="trace", second="lab-second", uart="lab-uart";
    EventHub fixture;
    if (!fixture.startRecording(archive,&why)) return 1;
    for (int i=0;i<4;++i) {
        RawEvent e;
        if (i==2) { e.serial=true; e.channel="COM7"; e.data="UART test only\nSECOND UART test\n"; }
        else { e.channel="CAN0";e.can.id=0x321;e.can.data=QByteArray(1,char(i)); }
        fixture.injectMock(e);
        settle(8);
    }
    settle(80); fixture.stopRecording();
    const auto digest=QCryptographicHash::hash(bytes(archive),QCryptographicHash::Sha256);
    if (!check(w.addWorkspaceView(ViewKind::Trace,first,"Trace A",nullptr,&why) &&
               w.addWorkspaceView(ViewKind::Trace,second,"Trace B",nullptr,&why) &&
               w.addWorkspaceView(ViewKind::Uart,uart,"UART reader",nullptr,&why) &&
               w.openReplayAt(archive,&why) && w.hub()->snapshot().size()==4 &&
               w.bindWorkspaceView(first,"replay:CAN0",&why) && w.bindWorkspaceView(second,"replay:CAN0",&why) &&
               w.bindWorkspaceView(uart,"replay:COM7",&why), "two same-channel traces and UART on strict synthetic read-only replay: "+why)) return 1;
    const auto events=w.hub()->snapshot();
    const auto target=events.at(0).seq, other=events.at(1).seq, serial=events.at(2).seq;
    const auto tableFor=[&](const QString &id) -> QTableView * {
        auto *pane=w.findChild<QWidget *>("workspacePane_"+id);
        return pane ? pane->findChild<QTableView *>("traceTable") : nullptr;
    };
    auto selectedOn=[&](const QString &id) -> quint64 {
        auto *t=tableFor(id); return t ? t->currentIndex().data(Qt::UserRole+1).toULongLong() : 0;
    };
    auto *canvas=w.workspaceFreeCanvas(); w.showWorkspaceView(second); settle(100);
    if (!check(clickSeq(tableFor(second),target) && w.selectedSeq()==target && markFromUi(w),
               "select exact raw row in second Trace and use native bookmark action")) return 1;
    const auto *original=canvas->window(second); const auto geometry=original->geometry();
    if (!check(w.renameWorkspaceView(second,"Renamed trace B",&why),"rename same stable instance")) return 1;
    canvas->window(second)->close(); settle(50);
    w.showWorkspaceView(first); settle(30);
    if (!check(!w.workspaceViewVisible(second) && clickSeq(tableFor(first),other) && w.selectedSeq()==other,
               "native close hides original; independent first Trace selects another same-ID frame")) return 1;
    if (!check(doubleBookmark(w,target) && w.workspaceViewVisible(second) && canvas->activeControl()==second &&
               canvas->window(second)==original && original->geometry()==geometry && canvas->controlIds().size()==3 &&
               selectedOn(second)==target && selectedOn(first)==other && w.selectedSeq()==target,
               "tree double-click raises original renamed second Trace, exact row, no inspector/duplicate or sibling selection change")) return 1;
    if (!check(doubleBookmark(w,target) && canvas->activeControl()==second && canvas->window(second)==original &&
               canvas->controlIds().size()==3,"repeating on visible origin reuses the same native window")) return 1;

    // Ctrl+click only changes Explorer selection. Do not seek or run Delete on an old keyboard cursor.
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    w.showWorkspaceView(first);
    settle(60);
    if (!check(tree && clickSeq(tableFor(first), other) && w.selectedSeq() == other && tree->currentItem() &&
                   tree->currentItem()->isSelected() &&
                   tree->currentItem()->data(0, Qt::UserRole).toString() == "mark:" + QString::number(target),
               "choose another raw event while the previous Explorer bookmark remains selected"))
        return 1;
    tree->scrollToItem(tree->currentItem());
    settle();
    const auto pt = tree->visualItemRect(tree->currentItem()).intersected(tree->viewport()->rect()).center();
    mouse(tree->viewport(), QEvent::MouseButtonPress, pt, Qt::ControlModifier);
    mouse(tree->viewport(), QEvent::MouseButtonRelease, pt, Qt::ControlModifier);
    settle(60);
    if (!check(tree->selectedItems().isEmpty() && w.selectedSeq() == other &&
                   canvas->activeControl() == first &&
                   w.renameWorkspaceView(first, "Trace A retained", &why) &&
                   tree->selectedItems().isEmpty() && tree->currentItem() &&
                   tree->currentItem()->data(0, Qt::UserRole).toString() == "mark:" + QString::number(target),
               "deselecting a bookmark does not seek/switch windows; label refresh preserves unselected "
               "keyboard cursor"))
        return 1;
    tree->setFocus(Qt::OtherFocusReason);
    settle();
    QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(tree, &del);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(tree, &release);
    settle();
    if (!check(
            tree->selectedItems().isEmpty() && w.selectedSeq() == other && doubleBookmark(w, target) &&
                tree->currentItem() && tree->currentItem()->isSelected() && w.selectedSeq() == target &&
                canvas->activeControl() == second,
            "Delete on a deselected bookmark is inert; normal click still restores exact source and event"))
        return 1;

    // A UART row is not a CAN frame. Its bookmark must raise the exact
    // terminal rather than just moving a shared invisible cursor.
    w.showWorkspaceView(uart); settle(100);
    auto *uartPane=w.findChild<QWidget *>("workspacePane_"+uart);
    auto *lines=uartPane ? uartPane->findChild<QListWidget *>("terminalLines") : nullptr;
    auto *terminal=uartPane ? uartPane->findChild<TerminalPanel *>() : nullptr;
    QListWidgetItem *line=nullptr;
    if(lines)for(int i=0;i<lines->count();++i) {
        const auto evidence=lines->item(i)->data(Qt::UserRole+3).value<TerminalLine>();
        if(evidence.fragmentSeqs.contains(serial)||evidence.lastSeq==serial){line=lines->item(i);break;}
    }
    if (!check(lines && lines->count()==2 && line==lines->item(0) &&
               click(lines->viewport(),lines->visualItemRect(line).center()) &&
               lines->currentItem()==line && lines->selectedItems()==QList<QListWidgetItem*>{line} &&
               w.selectedSeq()==serial && markFromUi(w),
               "select first of two UART lines sharing a raw sequence; retain exact local row and bookmark the original window")) return 1;
    canvas->window(uart)->close(); settle(30);
    w.showWorkspaceView(first); settle(30);
    TerminalLine exact;
    if (!check(clickSeq(tableFor(first),other) && doubleBookmark(w,serial) && canvas->activeControl()==uart &&
               w.workspaceViewVisible(uart) && w.selectedSeq()==serial && terminal->currentLine(&exact) &&
               (exact.fragmentSeqs.contains(serial)||exact.lastSeq==serial),"closed UART reopens on its exact fragment without opening CAN Trace or inspector")) return 1;

    w.setWorkspaceFreeLayout(false); w.showWorkspaceView(second); settle(100);
    if (!check(closeTab(w,second) && w.saveProject(project,&why),"native tab close; save project with hidden origin")) return 1;
    bool savedUartOrigin=false;
    for(const auto &entry:QJsonDocument::fromJson(bytes(project)).object().value("bookmarksV3").toArray()){
        const auto m=entry.toObject();
        if(m.value("seq").toString().toULongLong()==serial && m.value("sourceView").toString()==uart)
            savedUartOrigin=true;
    }
    if(!check(savedUartOrigin,"UART selection-source integration retains the stable terminal origin in project metadata"))return 1;
    w.hub()->leaveReplay(); settle(50);
    if (!check(w.openProject(project,&why) && !w.workspaceViewVisible(second) && !w.hub()->replayMode() &&
               w.openReplayAt(archive,&why) && w.bindWorkspaceView(first,"replay:CAN0",&why) &&
               w.bindWorkspaceView(second,"replay:CAN0",&why),"reopen project then explicitly reopen verified archive and source")) return 1;
    if (!check(doubleBookmark(w,target) && !w.workspaceFreeLayout() && w.workspaceViewVisible(second) &&
               w.findChild<QTabWidget *>("primaryTabs")->currentWidget()==w.findChild<QWidget *>("workspacePane_"+second) &&
               selectedOn(second)==target && w.workspaceRegistry().views().size()==3,
               "source-window association survives save/load and restores correct closed dock-mode tab")) return 1;

    // A changed filter may hide the exact event. Do not reset it, open the
    // other trace, or select a neighbour that has the same ID.
    auto *filter=w.findChild<QWidget *>("workspacePane_"+second)->findChild<QLineEdit *>("traceIdFilter");
    if(!filter)return 1;
    filter->setText("0x222");settle(320);
    if (!check(closeTab(w,second) && doubleBookmark(w,target) && w.workspaceViewVisible(second) &&
               filter->text()=="0x222" && selectedOn(second)==0 && w.selectedSeq()==target &&
               w.statusBar()->currentMessage().contains(QStringLiteral("未选择替代事件")),
               "incompatible local filter preserved; exact shared event, no false local selection")) return 1;
    if (!check(w.removeWorkspaceView(second) && w.addWorkspaceView(ViewKind::Trace,second,"different window",nullptr,&why) &&
               w.bindWorkspaceView(second,"replay:CAN0",&why) && closeTab(w,second) && doubleBookmark(w,target) &&
               !w.workspaceViewVisible(second) && w.statusBar()->currentMessage().contains(QStringLiteral("来源窗口已删除")),
               "explicit removal plus ID reuse never resurrects unrelated replacement")) return 1;
    if (!check(!w.hub()->txArmed() && !w.hub()->externalCanActive() && !w.hub()->isMockRunning() &&
               w.hub()->replayMode() && QCryptographicHash::hash(bytes(archive),QCryptographicHash::Sha256)==digest,
               "original recording unchanged, no physical or TX activity")) return 1;
    // A direct import from a fresh blank workspace may create its convenient
    // reader. The linked-record command restores a source in an existing
    // project, not a different window or a new control.
    bool restoredLayout=true;
    const auto safe=[&](MainWindow &window) {
        const auto *hub=window.hub();
        return !hub->externalCanActive()&&!hub->txArmed()&&!hub->isMockRunning()&&hub->health().txDepth==0;
    };
    const auto leaveReplay=[&] {
        auto *action=w.findChild<QAction *>("workspaceReplayAction");
        if(!action||!action->isEnabled()||!w.hub()->replayMode())return false;
        action->trigger();settle(70);
        return !w.hub()->replayMode()&&safe(w);
    };
    const auto reopenProject=[&](const QString &file) {
        if(!leaveReplay()||!w.openProject(file,&why))return false;
        settle(80); // permit deferred old-pane deletion before identity checks
        return !w.hub()->replayMode()&&safe(w);
    };
    const auto pane=[&](const QString &id) {return w.findChild<QWidget *>("workspacePane_"+id);};
    const auto source=[&](const QString &id) {
        auto *p=pane(id);return p?p->findChild<QComboBox *>("sourceBindingCombo"):nullptr;
    };
    const auto selectedTab=[&](const QString &id) {
        auto *tabs=w.findChild<QTabWidget *>("primaryTabs");
        return tabs&&pane(id)&&tabs->currentWidget()==pane(id);
    };
    const auto verified=[&](MainWindow &window) {
        auto *hub=window.hub();
        return hub->replayMode()&&!hub->replayPlaying()&&hub->replayArchive()&&
               EventHub::replayFilePath(hub->replayArchive())==archive&&
               EventHub::replayFileSha256(hub->replayArchive())==digest&&hub->snapshot().size()==4&&
               QCryptographicHash::hash(bytes(archive),QCryptographicHash::Sha256)==digest&&safe(window);
    };
    const auto routeName=[](bool context) {
        return context?QStringLiteral("right-click menu"):QStringLiteral("left click");
    };
    const auto dualProject=dir.filePath("restore-two-traces.rdp");
    if(!check(w.removeWorkspaceView(uart)&&w.workspaceRegistry().views().size()==2,
              "prepare two existing offline Trace readers only"))return 1;
    w.showWorkspaceView(second);w.showWorkspaceView(first);w.showWorkspaceView(second);settle(60);
    if(!check(clickSeq(tableFor(second),other)&&w.selectedSeq()==other&&markFromUi(w)&&
              closeTab(w,first)&&selectedTab(second)&&w.saveProject(dualProject,&why),
              "real bookmark in selected second reader, native close first tab, save project"))return 1;
    const auto dualBytes=bytes(dualProject);
    const auto dualRegistry=w.workspaceRegistry().toJson();
    const auto dualPresentation=QJsonDocument::fromJson(dualBytes).object().value("workspacePresentation").toObject();
    if(!check(!dualBytes.isEmpty()&&dualPresentation.value("selected").toString()==second&&
              !dualPresentation.value("views").toObject().value(first).toObject().value("visible").toBool(),
              "own saved v5 metadata explicitly hides first Trace and selects second"))return 1;
    for(bool context:{false,true}){
        const auto route=routeName(context);
        if(!check(reopenProject(dualProject)&&w.workspaceRegistry().toJson()==dualRegistry&&
                  !w.workspaceViewVisible(first)&&w.workspaceViewVisible(second)&&selectedTab(second),
                  route+": actual project reopen restores hidden/selected Trace layout without opening archive"))return 1;
        const QPointer<QWidget> oldFirst=pane(first),oldSecond=pane(second);
        if(!check(oldFirst&&oldSecond&&activateLinkedRecording(w,context)&&verified(w),
                  route+": same original linked record strictly opens as read-only, without modifying original bytes"))return 1;
        // Check the product before any test selects a reader or rebinds its
        // per-archive alias. Report both routes independently on a red.
        const bool layout=w.workspaceRegistry().toJson()==dualRegistry&&!w.workspaceViewVisible(first)&&
             w.workspaceViewVisible(second)&&selectedTab(second)&&oldFirst==pane(first)&&oldSecond==pane(second);
        qInfo()<<"LINKED_RESTORE traces route/current/hidden/count"<<route
               <<(selectedTab(second)?QStringLiteral("second"):selectedTab(first)?QStringLiteral("first"):QStringLiteral("other"))
               <<!w.workspaceViewVisible(first)<<w.workspaceRegistry().views().size();
        restoredLayout&=check(layout,route+": linked archive reopen preserves both instances, hidden first Trace and active second");
        if(!check(source(first)&&source(second)&&source(first)->currentData().toString().isEmpty()&&
                  source(second)->currentData().toString().isEmpty()&&source(second)->findData("replay:CAN0")>=0&&
                  bytes(dualProject)==dualBytes,
                  route+": original replay alias stays transient; project is not silently rewritten"))return 1;
        if(!check(w.bindWorkspaceView(second,"replay:CAN0",&why)&&doubleBookmark(w,other)&&
                  selectedOn(second)==other&&w.selectedSeq()==other&&verified(w)&&bytes(dualProject)==dualBytes,
                  route+": explicit source choice still locates the saved second-reader bookmark with exact identity"))return 1;
    }

    // A valid UART-only project must not grow an unrequested Trace just
    // because the linked recording contains both CAN and serial data.
    const auto previousReaders=w.workspaceRegistry().views();
    for(const auto &v:previousReaders)
        if(!check(w.removeWorkspaceView(v.id),"remove test reader before independent UART-only fixture"))return 1;
    if(!check(w.workspaceRegistry().views().isEmpty(),"no unrelated controls remain"))return 1;
    const QString onlyUart=QStringLiteral("restore-uart-only");
    const auto uartProject=dir.filePath("restore-uart-only.rdp");
    w.setWorkspaceFreeLayout(true);
    if(!check(w.addWorkspaceView(ViewKind::Uart,onlyUart,"Only UART reader",nullptr,&why)&&
              w.bindWorkspaceView(onlyUart,"replay:COM7",&why)&&w.workspaceFreeCanvas()->activeControl()==onlyUart&&
              w.saveProject(uartProject,&why),
              "actual UART-only free-canvas project with its stored linked mixed recording"))return 1;
    const auto uartBytes=bytes(uartProject);
    const auto uartRegistry=w.workspaceRegistry().toJson();
    for(bool context:{false,true}){
        const auto route=routeName(context);
        if(!check(reopenProject(uartProject)&&w.workspaceRegistry().toJson()==uartRegistry&&w.workspaceFreeLayout()&&
                  w.workspaceFreeCanvas()->activeControl()==onlyUart&&w.workspaceViewVisible(onlyUart),
                  route+": actual saved UART-only project opens with exact active native window"))return 1;
        auto *canvas=w.workspaceFreeCanvas();
        const QPointer<QMdiSubWindow> originalUart=canvas->window(onlyUart);
        const QPointer<QWidget> originalPane=pane(onlyUart);
        const auto canvasBefore=canvas->presentation();
        if(!check(originalUart&&originalPane&&activateLinkedRecording(w,context)&&verified(w),
                  route+": explicitly reopen same strictly verified mixed archive in existing UART workspace"))return 1;
        const bool layout=w.workspaceRegistry().toJson()==uartRegistry&&canvas==w.workspaceFreeCanvas()&&
            originalUart==canvas->window(onlyUart)&&originalPane==pane(onlyUart)&&
            canvas->activeControl()==onlyUart&&canvas->activeSubWindow()==originalUart&&
            canvas->presentation()==canvasBefore&&w.workspaceViewVisible(onlyUart);
        qInfo()<<"LINKED_RESTORE uart route/active/count"<<route<<canvas->activeControl()<<w.workspaceRegistry().views().size();
        restoredLayout&=check(layout,route+": no new unbound Trace or geometry/focus change in UART-only project");
        if(!check(source(onlyUart)&&source(onlyUart)->currentData().toString().isEmpty()&&
                  source(onlyUart)->findData("replay:COM7")>=0&&bytes(uartProject)==uartBytes,
                  route+": file-only alias remains explicit, same saved project untouched"))return 1;
    }
    {
        MainWindow blank;
        blank.resize(w.size());blank.show();settle(50);
        if(!check(blank.workspaceRegistry().views().isEmpty()&&blank.openReplayAt(archive,&why)&&verified(blank)&&
                  blank.workspaceRegistry().views().size()==1&&
                  blank.workspaceRegistry().views().first().kind==ViewKind::Trace&&blank.workspaceViewVisible("trace"),
                  "ordinary first direct import in a genuinely new blank workbench still opens a convenient Trace"))return 1;
        blank.close();settle(40);
    }
    if(!restoredLayout)return 1;
    qInfo()<<"RADARDESK BOOKMARK WINDOW PASS"<<checked;
    return 0;
}
}
