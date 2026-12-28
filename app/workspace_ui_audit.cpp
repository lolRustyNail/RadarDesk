// SPDX-License-Identifier: MIT
#include "app/workspace_ui_audit.h"
#include "app/mainwindow.h"
#include "app/terminal_view_test_helpers.h"
#include "ui/free_workspace_canvas.h"
#include "ui/theme.h"
#include <QtMath>
#include <QImage>
#include <QPixmap>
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
#include <QFile>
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
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <functional>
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
void chord(QWidget *target,int k,Qt::KeyboardModifiers modifiers){
    const auto text=QString(QChar(k)).toLower();
    QKeyEvent press(QEvent::KeyPress,k,modifiers,text);QApplication::sendEvent(target,&press);
    QKeyEvent release(QEvent::KeyRelease,k,modifiers,text);QApplication::sendEvent(target,&release);settle(40);
}
bool useCreationDialog(const QString &name,bool accept,const std::function<void()> &open){
    bool used=false;
    QTimer guard,pick;guard.setSingleShot(true);
    QObject::connect(&guard,&QTimer::timeout,[]{
        if(auto *d=qobject_cast<QDialog*>(QApplication::activeModalWidget()))d->reject();
    });
    QObject::connect(&pick,&QTimer::timeout,[&]{
        auto *d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!d||d->objectName()!=name)return;
        auto *box=d->findChild<QDialogButtonBox*>();
        auto *button=box?box->button(accept?QDialogButtonBox::Ok:QDialogButtonBox::Cancel):nullptr;
        if(!button||!inside(d,button))return;
        pick.stop();used=true;click(button,button->rect().center());
    });
    guard.start(1800);pick.start(50);open();settle(60);
    return used&&!QApplication::activeModalWidget();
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
    // Fallback for headless Windows builds where the Qt GUI process can lose
    // the stderr stream even though its exit status is correctly observed.
    const auto logPath=qEnvironmentVariable("RADARDESK_UI_AUDIT_LOG");
    QFile auditLog(logPath);
    if(!logPath.isEmpty()&&!auditLog.open(QIODevice::WriteOnly|QIODevice::Text)){
        qCritical().noquote()<<"Cannot open UI audit diagnostic log:"<<auditLog.errorString();
        return 1;
    }
    const auto report=[&](const QString &line){
        qInfo().noquote()<<line;
        if(auditLog.isOpen()){auditLog.write(line.toUtf8()+"\n");auditLog.flush();}
    };
    const auto check=[&](bool ok,const QString &what){
        ++checks;all&=ok;report(QStringLiteral("%1 %2").arg(ok?"PASS":"FAIL",what));return ok;};
    const auto rectText=[](const QRect &r){return QStringLiteral("%1,%2 %3×%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(120);w.statusBar()->clearMessage();QApplication::processEvents();QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);};
    // Assert the state before any periodic refresh. The first 50 ms timer
    // previously raced this audit on Windows, leaving unsafe-looking enabled
    // buttons for an empty project until the first tick.
    auto *bar=w.findChild<QToolBar*>("mainToolbar");
    bool coldLocked=true;
    for(const auto &id:{"measurementToggle","recordingToggle","workspaceArmAction","stopAllTx"}){
        auto *a=w.findChild<QAction*>(id);
        auto *b=actionButton(w,bar,id);
        const bool shouldEnable=QString::fromLatin1(id)=="stopAllTx";
        const bool state=a&&b&&a->isEnabled()==shouldEnable&&b->isEnabled()==shouldEnable;
        coldLocked&=state;
        report(QStringLiteral("cold action %1 · expected enabled %2 · actual %3 · text %4")
               .arg(QString::fromLatin1(id)).arg(shouldEnable).arg(a&&a->isEnabled())
               .arg(b?b->text():QStringLiteral("missing")));
    }
    const auto *coldArm=actionButton(w,bar,"workspaceArmAction");
    check(coldLocked&&coldArm&&coldArm->text()==QStringLiteral("CAN TX 锁定")&&idle(w),
          "before any event-loop tick: empty source disables acquisition, record and CAN authorization; global stop remains enabled");
    settle(50);auto *canvas=w.workspaceFreeCanvas();
    auto *layouts=w.findChild<QToolButton*>("workspaceLayoutMenu");
    if(!check(w.deviceWorkspaceMode()&&w.workspaceFreeLayout()&&canvas&&bar&&layouts&&idle(w)&&w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty(),"fresh UI audit is empty, offline and free-layout enabled"))return 1;
    report(QStringLiteral("viewport %1×%2 · toolbar %3 · DPR %4 · font pt %5 · font %6")
           .arg(w.width()).arg(w.height()).arg(rectText(bar->geometry())).arg(w.devicePixelRatioF())
           .arg(qApp->font().pointSizeF()).arg(qApp->font().family()));
    QSize expected=w.size();const auto args=QCoreApplication::arguments();const int sizeArg=args.indexOf("--window-size");
    if(sizeArg>=0&&sizeArg+1<args.size()){
        const auto parts=args.at(sizeArg+1).toLower().split('x');
        if(parts.size()==2)expected=QSize(parts[0].toInt(),parts[1].toInt());
    }
    report(QStringLiteral("requested logical viewport %1×%2").arg(expected.width()).arg(expected.height()));
    check(w.size()==expected,"actual top-level viewport is the requested logical size, not inflated by toolbar or controls");
    auto *desktopStrip=w.findChild<QWidget*>("workspaceDesktopStrip");
    auto *desktop=w.findChild<QTabBar*>("workspaceDesktopTabs");
    auto *desktopSave=w.findChild<QWidget*>("workspaceDesktopSave");
    bool visible=true;
    QList<QRect> commandRects;
    const bool grouped = bar->property("commandGroups").toBool();
    const bool expanded = grouped && w.height() >= 800 &&
                          w.width() * 9 >= 1130 * qMax(9, bar->font().pointSize());
    const auto commandArea = bar->rect().adjusted(0, 0, 0, -bar->contentsMargins().bottom());
    for(const auto &id:{"workspaceNewProject","workspaceOpenProject","workspaceSaveProject","measurementToggle","recordingToggle",
                        "workspaceReplayAction","workspaceBookmarkAction","workspacePreferences","workspaceArmAction","stopAllTx"}){
        auto *b=actionButton(w,bar,id);
        const bool hit=b&&inside(bar,b)&&inside(&w,b)&&named(b)&&b->focusPolicy()!=Qt::NoFocus;
        visible&=hit;
        if (hit) {
            const auto r = mapped(bar, b);
            visible &= commandArea.contains(r);
            for (const auto &prior : commandRects)
                visible &= !r.intersects(prior);
            commandRects.append(r);
        }
        report(QStringLiteral("toolbar %1 · rect %2 · visible/reachable %3")
               .arg(QString::fromLatin1(id),b?rectText(mapped(bar,b)):QStringLiteral("missing"))
               .arg(hit));
    }
    // Expanded groups deliberately use icons above their labels; at the
    // comfortable font size their footer and native controls occupy exactly
    // 90 logical pixels (60 in compact mode). Keep the same strict bounds as
    // the navigation audit, without treating a valid equality as overflow.
    const int rowLimit = grouped ? (expanded ? 90 : 60) : 50;
    const bool presentation = !grouped ||
        (bar->toolButtonStyle() == Qt::ToolButtonTextUnderIcon) == expanded;
    check(visible && presentation && bar->height() <= rowLimit &&
              !w.findChild<QToolBar *>("workspaceRibbonToolbar"),
          "single bounded global command row retains disjoint reachable actions above its group footer");
    auto *arm=actionButton(w,bar,"workspaceArmAction"),*stop=actionButton(w,bar,"stopAllTx");
    auto *measure=actionButton(w,bar,"measurementToggle");
    check(arm&&stop&&measure&&!measure->isEnabled()&&!arm->isEnabled()&&stop->isEnabled()&&
          arm->toolButtonStyle()!=Qt::ToolButtonIconOnly&&stop->toolButtonStyle()!=Qt::ToolButtonIconOnly&&
          arm->text().contains(QStringLiteral("锁定"))&&stop->text().contains(QStringLiteral("停止")),
          "empty workspace has no measurement source, written TX lock and enabled emergency stop");
    int stopSignals=0;
    if(stop&&inside(bar,stop)){
        const QPoint hit=stop->mapTo(bar,stop->rect().center());
        auto *target=bar->childAt(hit);
        if(target&&(target==stop||stop->isAncestorOf(target))){
            auto connection=QObject::connect(stop->defaultAction(),&QAction::triggered,[&]{++stopSignals;});
            click(target,target->mapFrom(bar,hit));QObject::disconnect(connection);
        }
    }
    check(stopSignals==1&&idle(w),"real pointer hits the global stop button itself (not overflow or an overlay) and preserves safe idle state");
    check(!actionButton(w,bar,"workspaceAddDevice")&&!actionButton(w,bar,"workspaceAddView")&&!actionButton(w,bar,"workspaceTileAction")&&
          desktopStrip&&desktop&&inside(desktopStrip,desktop)&&inside(desktopStrip,layouts)&&inside(desktopStrip,desktopSave)&&tabFor(desktop,QString())>=0,
          "no duplicate object/layout actions on top; native layout commands and named tabs are adjacent below canvas");
    if(!desktopStrip||!desktop||!desktopSave||!layouts)return 1;
    auto *openLayoutAction=w.findChild<QAction*>("workspaceOpenLayoutCommands");
    auto *tileShortcut=w.findChild<QAction*>("workspaceTileAction");auto *cascadeShortcut=w.findChild<QAction*>("workspaceCascadeAction");
    w.activateWindow();layouts->setFocus(Qt::TabFocusReason);settle();
    check(layouts->hasFocus()&&openLayoutAction&&openLayoutAction->shortcut()==QKeySequence("Ctrl+Shift+Y")&&
          tileShortcut&&tileShortcut->shortcut()==QKeySequence("Ctrl+Shift+G")&&cascadeShortcut&&cascadeShortcut->shortcut()==QKeySequence("Ctrl+Shift+J"),
          "bottom layout menu accepts keyboard focus; established open/tile/cascade shortcuts preserved");
    auto *projectDock=w.findChild<QDockWidget*>("projectDock");auto *tree=w.findChild<QTreeWidget*>("projectTree");
    auto *welcomeDevice=w.findChild<QPushButton*>("welcomeAddDevice");auto *welcomeView=w.findChild<QPushButton*>("welcomeAddView");
    auto *demo=w.findChild<QPushButton*>("welcomeDemo");
    auto *mode=w.findChild<QWidget*>("modeStrip");
    auto *safety=w.findChild<QLabel*>("simulationStatus");
    check(mode&&!mode->isVisible()&&safety&&safety->text().contains(QStringLiteral("TX 锁定")),
          "offline canvas reclaims mode row and retains TX lock status");
    auto treeEntry=[&](const QString &id)->QTreeWidgetItem*{
        if(tree)for(QTreeWidgetItemIterator i(tree);*i;++i)if((*i)->data(0,Qt::UserRole).toString()==id)return *i;
        return nullptr;
    };
    auto clickEntry=[&](const QString &id){
        if(auto *item=treeEntry(id)){tree->scrollToItem(item);settle();auto r=tree->visualItemRect(item);
            if(r.isValid()&&tree->viewport()->rect().contains(r.center()))click(tree->viewport(),r.center());}
    };
    check(tree&&inside(&w,tree)&&treeEntry("add-device")&&treeEntry("add-view")&&
          welcomeDevice&&!welcomeDevice->isVisible()&&welcomeView&&!welcomeView->isVisible()&&demo&&inside(&w,demo),
          "visible tree owns both creation routes; welcome offers a real standalone offline demo without duplicate add buttons");
    // Use the actual Explorer and its platform-rendered pixels rather than a
    // QSS string assertion or a mock tree. Check both edges at every physical
    // pixel down the selected row, not just a pixel above/below the highlight.
    if (tree && projectDock && treeEntry("group:devices") && treeEntry("group:views")) {
        const int savedWidth = projectDock->width();
        int narrowWidth = 0;
        for (const int requested : {194, 300}) {
            w.resizeDocks({projectDock}, {requested}, Qt::Horizontal);
            settle(70);
            if (!narrowWidth) narrowWidth = tree->width();
            else check(tree->width() > narrowWidth + 20, "Explorer audit exercised distinct narrow and wide dock allocations");
            tree->setFocus(Qt::MouseFocusReason);
            clickEntry("group:devices");
            const auto row = tree->visualItemRect(treeEntry("group:devices"));
            const auto hoverRow = tree->visualItemRect(treeEntry("group:views"));
            check(tree->hasFocus() && tree->currentItem() == treeEntry("group:devices") &&
                  treeEntry("group:devices")->isSelected(), "mouse selected the requested native Explorer item");
            const auto focusedViewport = mapped(tree, tree->viewport());
            const auto inspectPixels = [&](bool focused, const QString &state) {
                const auto &t = theme::tokens();
                const auto image = tree->grab().toImage();
                const qreal dpr = image.devicePixelRatio();
                const auto vp = mapped(tree, tree->viewport());
                const int top = qCeil((vp.y() + row.top() + 1) * dpr);
                const int bottom = qFloor((vp.y() + row.bottom() - 1) * dpr);
                const int ref = qBound(0, qFloor((vp.y() + vp.height() - 3) * dpr), image.height() - 1);
                const QColor expected = focused ? t.focus : t.line;
                bool both = !image.isNull() && top >= 0 && top <= bottom && bottom < image.height();
                QString diagnostic;
                if (both) {
                    for (const int edge : {0, image.width() - 1}) {
                        const auto blank = image.pixelColor(edge, ref);
                        // At fractional scaling the outer physical pixel may
                        // blend with the adjoining surface. Its colour must
                        // still match the frame above/below the selected row.
                        // e.g. 294 logical px at 125% ends at 367.5
                        // physical px: Qt blends half the very last pixel
                        // with the tree surface. Predict that coverage;
                        // do not relax the per-row equality check below.
                        const qreal coverage = qBound(qreal(0), tree->width() * dpr - edge, qreal(1));
                        const auto blend = [coverage](int ink, int paper) {
                            return qRound(ink * coverage + paper * (1 - coverage));
                        };
                        const QColor antialiased(blend(expected.red(), t.surface.red()),
                                                 blend(expected.green(), t.surface.green()),
                                                 blend(expected.blue(), t.surface.blue()));
                        const auto difference = [&blank](const QColor &target) {
                            return qMax(qAbs(blank.red() - target.red()), qMax(qAbs(blank.green() - target.green()),
                                                                                qAbs(blank.blue() - target.blue())));
                        };
                        const int err = qMin(difference(expected), difference(antialiased));
                        bool continuous = err <= 3;
                        for (int y = top; y <= bottom; ++y)
                            continuous &= image.pixelColor(edge, y) == blank;
                        both &= continuous;
                        diagnostic += QStringLiteral(" x%1 ref=%2 row=%3 err=%4").arg(edge).arg(blank.name(),
                            image.pixelColor(edge, (top + bottom) / 2).name()).arg(err);
                    }
                }
                int fill = 0;
                if (top >= 0 && bottom < image.height() && top <= bottom) {
                    // Count real selection fill in the row without relying on
                    // any font, text width, indent, or native pixel alignment.
                    for (int x = 2; x < image.width() - 2; ++x) {
                        const auto color = image.pixelColor(x, (top + bottom) / 2);
                        fill += color == t.selection || color == t.selectionInactive;
                    }
                }
                report(QStringLiteral("Explorer %1 DPR %2 width %3 vp=%4 fill=%5 expected=%6%7")
                       .arg(state).arg(dpr).arg(tree->width()).arg(rectText(vp)).arg(fill)
                       .arg(expected.name(), diagnostic));
                check(vp.left() >= 1 && vp.right() <= tree->width()-2 && both && fill >= 8 &&
                      vp == focusedViewport,
                      QStringLiteral("Explorer %1: both sides of real mouse-selected row keep the visible frame, selection fill and stable viewport").arg(state));
            };
            inspectPixels(true, "selected/focus");
            if (hoverRow.isValid()) {
                mouse(tree->viewport(), QEvent::MouseMove, tree->viewport()->mapToGlobal(hoverRow.center()),
                      Qt::NoButton, Qt::NoButton);
                settle();
                inspectPixels(true, "selected/pointer-moved");
            }
            if (requested == 300) shot("00-explorer-selected-frame");
            layouts->setFocus(Qt::TabFocusReason);
            settle();
            check(!tree->hasFocus() && tree->currentItem() == treeEntry("group:devices"),
                  "moving keyboard focus away retains the same selected resource-tree row");
            inspectPixels(false, "selected/unfocused");
        }
        w.resizeDocks({projectDock}, {savedWidth}, Qt::Horizontal);
        settle(50);
    } else check(false, "actual visible project Explorer is required for border regression");
    check(useCreationDialog("addWorkspaceDeviceDialog",false,[&]{clickEntry("add-device");})&&w.workspaceRegistry().devices().isEmpty()&&idle(w),
          "click real tree Add Device and cancel native dialog: zero devices, no opens or TX");
    check(useCreationDialog("addWorkspaceViewDialog",true,[&]{clickEntry("add-view");}),"click real tree Add Control and confirm default Trace");
    const auto created=w.workspaceRegistry().views();
    if(!check(created.size()==1&&created.first().kind==ViewKind::Trace&&created.first().binding.isEmpty()&&canvas->controlIds().size()==1&&idle(w),
              "tree creation opens exactly one unbound native Trace with no hardware or authorization"))return 1;
    check(w.removeWorkspaceView(created.first().id)&&canvas->controlIds().isEmpty()&&idle(w),"remove isolated tree-created control");
    auto sendProjectShortcut=[&](int k,Qt::KeyboardModifiers mod){
        w.activateWindow();settle(60); // A closed native dialog can return activation asynchronously.
        QWidget *target=QApplication::focusWidget();if(!target||!w.isAncestorOf(target))target=&w;
        chord(target,k,mod);
    };
    w.activateWindow();layouts->setFocus();sendProjectShortcut(Qt::Key_B,Qt::ControlModifier);
    check(projectDock&&projectDock->isHidden()&&inside(&w,welcomeDevice)&&inside(&w,welcomeView)&&inside(&w,demo),"Ctrl+B closes resource tree and exposes fallback creation and offline demo in the empty canvas");
    shot("00-collapsed-tree-audit");
    check(useCreationDialog("addWorkspaceDeviceDialog",false,[&]{sendProjectShortcut(Qt::Key_D,Qt::ControlModifier|Qt::ShiftModifier);})&&idle(w),
          "actual Ctrl+Shift+D opens device dialog while tree is hidden without opening hardware");
    check(useCreationDialog("addWorkspaceViewDialog",false,[&]{sendProjectShortcut(Qt::Key_W,Qt::ControlModifier|Qt::ShiftModifier);})&&idle(w),
          "actual Ctrl+Shift+W opens view dialog while tree is hidden without creating controls on cancel");
    sendProjectShortcut(Qt::Key_B,Qt::ControlModifier);
    check(tree&&tree->isVisible()&&welcomeView&&!welcomeView->isVisible()&&welcomeDevice&&!welcomeDevice->isVisible()&&idle(w),
          "Ctrl+B restores the tree, removing both fallback buttons once it is visible");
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
    check(w.size()==expected&&w.findChild<QToolButton*>("workspaceDesktopFocus")&&w.findChild<QToolButton*>("workspaceDesktopFocus")->isEnabled(),"adding controls preserves requested viewport and enables focus action");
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
    auto *focusButton=w.findChild<QToolButton*>("workspaceDesktopFocus");auto *traceWin=canvas->window("trace");
    if(focusButton&&traceWin){canvas->activateControl("trace");click(focusButton,focusButton->rect().center());settle(40);}
    check(traceWin&&traceWin->isMaximized(),"actual desktop focus button maximizes the selected internal control");
    if(focusButton&&traceWin){click(focusButton,focusButton->rect().center());settle(40);}
    check(traceWin&&!traceWin->isMaximized(),"same actual desktop focus button restores the native control");
    check(tile&&cascade&&pickLayoutAction(layouts,tile),"click actual desktop layout popup and choose tile");
    QSet<QPoint> positions;for(const auto &v:controls)if(auto win=canvas->window(v.second))positions.insert(win->pos());check(positions.size()==4,"tile command separates all four independent controls");
    check(pickLayoutAction(layouts,cascade),"click actual desktop layout popup and choose cascade");settle();shot("02-native-cascade-audit");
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
    auto *data=logPane->findChild<QListWidget*>("terminalLines");
    auto *settings=logPane->findChild<QPushButton*>("terminalViewSettings");
    check(data&&settings&&inside(bodyScroll->viewport(),settings)&&
          mapped(bodyScroll->viewport(),data->viewport()).intersected(bodyScroll->viewport()->rect()).height()>=data->fontMetrics().height(),
          "narrow terminal prioritizes an actual data row and keeps its settings reachable within the body viewport");
    const bool edited=withTerminalViewControls(logPane,filter,[&]{
        filter->setFocus();key(filter,Qt::Key_A,"a");key(filter,Qt::Key_U,"u");key(filter,Qt::Key_D,"d");settle(150);
        return filter->isVisible()&&filter->text()=="aud"&&mapped(logWin,header)==beforeHeader;
    });
    check(edited&&mapped(logWin,header)==beforeHeader&&idle(w),"actual compact filter popup edits the original control while pinned source/header and TX lock stay unchanged");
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
    sendProjectShortcut(Qt::Key_B,Qt::ControlModifier);
    check(projectDock&&projectDock->isHidden()&&desktop->tabData(desktop->currentIndex()).toString()=="Audit offline layout"&&idle(w),
          "hiding navigation preserves the selected named desktop and safety state");
    sendProjectShortcut(Qt::Key_B,Qt::ControlModifier);
    shot("06-named-desktop-audit");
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
        check(mode&&mode->isVisible()&&safety&&safety->text().contains(QStringLiteral("禁发")),
              "replay restores mode row with explicit TX prohibition");
        if(populated&&replayLabels)shot("07-synthetic-offline-replay");
        if(w.hub()->replayMode())w.hub()->leaveReplay();
        settle(80);
        check(mode&&!mode->isVisible()&&idle(w)&&binding(w,"trace")==can+"/can0"&&binding(w,"consoleDock")==can+"/can0"&&binding(w,"logDock")==can+"/can0",
              "exiting explicit synthetic replay clears scene and restores original offline device bindings with zero TX");
    }
    report(QStringLiteral("UI AUDIT checks %1 %2").arg(checks).arg(all?"ALL PASS":"FAILED"));
    return all?0:1;
}
} // namespace rd
