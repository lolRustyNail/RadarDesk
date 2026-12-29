// SPDX-License-Identifier: MIT
#include "app/replay_transport_regression.h"
#include "app/mainwindow.h"
#include "ui/replay_transport_strip.h"
#include "ui/signal_scope.h"
#include "ui/tx_panel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSlider>
#include <QShortcutEvent>
#include <QStatusBar>
#include <QStyleOptionSlider>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QFontInfo>
#include <QAbstractButton>
#include <functional>

namespace rd {
namespace {
void settle(int ms = 0) {
    if (ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    }
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
}
QByteArray hash(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256)
                                       : QByteArray();
}
bool inside(QWidget *host, QWidget *w) {
    if (!host || !w || !w->isVisible() || !host->isAncestorOf(w)) return false;
    const QRect actual(w->mapToGlobal(QPoint()), w->size());
    for (auto *ancestor = w->parentWidget(); ancestor; ancestor = ancestor->parentWidget())
        if (!ancestor->isVisible() || !QRect(ancestor->mapToGlobal(QPoint()), ancestor->size()).contains(actual))
            return false;
    return true;
}
void mouse(QWidget *w, QEvent::Type type, QPoint local, Qt::MouseButton btn, Qt::MouseButtons buttons) {
    QMouseEvent e(type, QPointF(local), QPointF(w->mapToGlobal(local)), btn, buttons, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}
bool click(QWidget *w) {
    if (!w || !w->isVisible() || !w->isEnabled())
        return false;
    mouse(w, QEvent::MouseButtonPress, w->rect().center(), Qt::LeftButton, Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, w->rect().center(), Qt::LeftButton, Qt::NoButton);
    settle();
    return true;
}
void key(QWidget *w, int k) {
    QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier);
    QApplication::sendEvent(w, &release);
    settle();
}
bool popupItem(QToolButton *more, QAction *action, bool keyboard = false) {
    if (!more || !more->isVisible() || !action || !action->isEnabled() || !more->menu())
        return false;
    auto *menu = more->menu();
    bool selected = false, invoked = false;
    QTimer pick, guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, menu, &QMenu::hide);
    QObject::connect(action, &QAction::triggered, &pick, [&] { invoked = true; });
    QObject::connect(&pick, &QTimer::timeout, menu, [&] {
        if (!menu->isVisible() || !menu->rect().contains(menu->actionGeometry(action)))
            return;
        pick.stop();
        for (int i = 0; i <= menu->actions().size() && menu->activeAction() != action; ++i)
            key(menu, Qt::Key_Down);
        selected = menu->activeAction() == action;
        if (selected)
            key(menu, Qt::Key_Return);
        else
            pick.start(50);
    });
    guard.start(2000);
    pick.start(50);
    if (keyboard) {
        more->setFocus();
        key(more, Qt::Key_Return);
    } else
        click(more);
    settle(80);
    pick.stop();
    guard.stop();
    return selected && invoked && !menu->isVisible();
}
bool selectSaveFromUi(const QString &path, const std::function<bool()> &open,
                      bool expectFileNow = true, const std::function<void()> &whilePicking = {}) {
    QTimer pick, guard;
    bool dialogShown = false, accepted = false;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            if (auto *message = qobject_cast<QMessageBox *>(dlg)) qWarning().noquote()<<"native save dialog warning:"<<message->text();
            dlg->reject();
        }
    });
    QObject::connect(&pick, &QTimer::timeout, &pick, [&] {
        auto *dlg = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!dlg || dlg->acceptMode() != QFileDialog::AcceptSave)
            return;
        auto *box = dlg->findChild<QDialogButtonBox *>();
        auto *save = box ? box->button(QDialogButtonBox::Save) : nullptr;
        if (!save || !save->isVisible())
            return;
        dialogShown = true;
        pick.stop();
        const QFileInfo target(path);
        // Set the native file picker's directory first, then its actual
        // filename field. selectFile(absolutePath) can leave the default
        // typed name selected in the offscreen non-native Qt dialog.
        dlg->setDirectory(target.absolutePath());
        dlg->selectFile(target.fileName());
        if(auto *entry=dlg->findChild<QLineEdit*>("fileNameEdit")){entry->setFocus();entry->setText(target.fileName());}
        settle(50);
        const auto selected=dlg->selectedFiles();
        qInfo()<<"Native save dialog selected filename"<<selected<<target.absoluteFilePath()<<save->isEnabled();
        if(selected.size()!=1||QFileInfo(selected.first()).absoluteFilePath()!=target.absoluteFilePath()||!save->isEnabled()){
            dlg->reject();return;
        }
        QObject::connect(dlg, &QFileDialog::accepted, &pick, [&] { accepted = true; });
        if (whilePicking) whilePicking();
        click(save);
    });
    pick.start(75);
    guard.start(3500);
    const bool invoked = open();
    settle();
    guard.stop();
    pick.stop();
    qInfo() << "native save dialog invoked/shown/accepted/file" << invoked << dialogShown << accepted << QFile::exists(path);
    return invoked && dialogShown && accepted && (!expectFileNow || QFile::exists(path));
}
bool locked(const MainWindow &w) {
    const auto *h = w.hub();
    return !h->externalCanActive() && !h->txArmed() && !h->isMockRunning() &&
           !h->externalSerialEpoch("SERIAL:COM7") && h->health().txDepth == 0;
}
QString transportDensity(const ReplayTransportStrip &bar) {
    return bar.property("replayTransportDensity").toString();
}
bool narrowTransportDensity(const QString &density) {
    return density == "compact" || density == "stacked";
}
bool transportGeometry(ReplayTransportStrip &bar, const QString &expectedDensity) {
    auto *badge = bar.findChild<QLabel *>("replayReadOnly");
    auto *time = bar.findChild<QLabel *>("replayTime");
    auto *more = bar.findChild<QToolButton *>("replayMore");
    if (!badge || !time || !more || transportDensity(bar) != expectedDensity) {
        qWarning()<<"native replay geometry missing control or density"<<bool(badge)<<bool(time)<<bool(more)
                  <<"actual/expected"<<transportDensity(bar)<<expectedDensity;
        return false;
    }
    const bool wide = expectedDensity == "wide", stacked = expectedDensity == "stacked";
    QList<QWidget *> items{badge, bar.playPause(), bar.positionSlider(), time, bar.speedBox()};
    if(wide) items.append({bar.previousMarker(),bar.nextMarker(),bar.exportButton()});
    else items.append(more);
    bool allInside=true,nonOverlapping=true;
    for (auto *item : items) {
        if (!inside(&bar, item)) {
            qWarning()<<"replay control clipped"<<item->objectName()<<item->geometry()<<bar.size();allInside=false;
        }
    }
    for (qsizetype i = 0; i < items.size(); ++i)
        for (qsizetype j = i + 1; j < items.size(); ++j)
            if (items[i]->geometry().intersects(items[j]->geometry())) {
                nonOverlapping=false;
                qWarning()<<"native replay control overlap"<<items[i]->objectName()<<items[i]->geometry()
                          <<items[j]->objectName()<<items[j]->geometry()
                          <<"intersection"<<items[i]->geometry().intersected(items[j]->geometry());
            }
    const auto sameRow=[](QWidget *a,QWidget *b){return a->geometry().top()<b->geometry().bottom()&&b->geometry().top()<a->geometry().bottom();};
    const bool firstRow=sameRow(badge,bar.playPause())&&sameRow(badge,bar.positionSlider());
    const bool secondRow=sameRow(time,bar.speedBox())&&(wide||sameRow(time,more));
    const bool separated=bar.positionSlider()->geometry().bottom()<time->geometry().top();
    const bool sliderTimeSameRow=sameRow(bar.positionSlider(),time);
    const bool arrangement=stacked ? (separated && firstRow&&secondRow)
                                   : (sliderTimeSameRow && firstRow&&secondRow);
    const bool sliderUsable=bar.positionSlider()->width()>=90;
    const bool badgeExact=badge->text()==(wide?QStringLiteral("REPLAY · 只读"):QStringLiteral("只读"));
    const bool badgeFits=badge->fontMetrics().horizontalAdvance(badge->text())<=badge->contentsRect().width();
    const bool timeFits=time->fontMetrics().horizontalAdvance(time->text())<=time->width();
    const bool lowFrequency=wide ? more->isHidden() : bar.previousMarker()->isHidden()&&bar.nextMarker()->isHidden()&&bar.exportButton()->isHidden();
    const bool pass=allInside&&nonOverlapping&&arrangement&&sliderUsable&&badgeExact&&badgeFits&&timeFits&&lowFrequency;
    if(!pass){
        qWarning()<<"native replay geometry gate"<<"Qt"<<qVersion()<<"bar"<<bar.geometry()<<bar.minimumSizeHint()
                  <<"density"<<expectedDensity<<"inside"<<allInside<<"nonOverlapping"<<nonOverlapping
                  <<"arrangement"<<arrangement<<"first/second row"<<firstRow<<secondRow<<"separated/same row"<<separated<<sliderTimeSameRow
                  <<"sliderUsable"<<sliderUsable<<"badgeExact/Fits"<<badgeExact<<badgeFits<<"timeFits"<<timeFits<<"lowFrequency"<<lowFrequency;
        if(auto *grid=qobject_cast<QGridLayout*>(bar.layout()))
            qWarning()<<"native replay grid sizehint/minimum/geometry/margins/spacings"<<grid->sizeHint()<<grid->minimumSize()<<grid->geometry()
                      <<grid->contentsMargins()<<grid->horizontalSpacing()<<grid->verticalSpacing();
        for(auto *item:items){
            QString displayed;
            if(auto *l=qobject_cast<QLabel*>(item)){displayed=l->text();qWarning()<<"native replay label"<<l->objectName()<<"margin/indent/frame"<<l->margin()<<l->indent()<<l->frameWidth();}
            else if(auto *button=qobject_cast<QAbstractButton*>(item))displayed=button->text();
            else if(auto *combo=qobject_cast<QComboBox*>(item))displayed=combo->currentText();
            const auto font=QFontInfo(item->font());
            qWarning()<<"native replay control"<<item->objectName()<<"geometry/content"<<item->geometry()<<item->contentsRect()
                      <<"hints"<<item->sizeHint()<<item->minimumSizeHint()<<"limits"<<item->minimumSize()<<item->maximumSize()
                      <<"text/advance"<<displayed<<item->fontMetrics().horizontalAdvance(displayed)
                      <<"font/pt/px/bold"<<font.family()<<font.pointSizeF()<<font.pixelSize()<<font.bold();
        }
    }
    return pass;
}
// A host may legitimately have a larger native central minimum width (e.g.
// different Qt/font metrics). If a real side splitter cannot narrow the
// ordinary workspace any further, still require a real narrow native host,
// not a skipped density assertion or a forced change of production mode.
bool narrowNativeHost(qint64 position,qint64 duration,const QString &screens) {
    QWidget host;
    host.setObjectName("replayNarrowNativeHost");
    auto *layout=new QVBoxLayout(&host);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    auto *strip=new ReplayTransportStrip(&host);
    layout->addWidget(strip);
    strip->setTime(position,duration);strip->setReplayActive(true);strip->setBookmarkTargets(1, 3);
    host.ensurePolished();strip->ensurePolished();
    // Actual native allocation, not a density override. Use the existing
    // independently verified 356px stacked-host size; accommodate a greater
    // native minimum if the active font/style requires it.
    const int width=qMax(356,strip->minimumSizeHint().width()+8);
    host.setFixedWidth(width);host.resize(width,96);host.show();settle(150);
    qInfo()<<"Actual auxiliary narrow host geometry"<<host.size()<<strip->size()<<transportDensity(*strip);
    auto *menu=strip->findChild<QToolButton*>("replayMore");
    auto *previous=strip->findChild<QAction*>("replayPreviousMarkerMenu");
    int invoked=0;
    QObject::connect(strip->previousMarker(),&QPushButton::clicked,&host,[&]{++invoked;});
    const bool complete=strip->width()==width&&transportGeometry(*strip,"stacked");
    const bool forwarded=complete&&popupItem(menu,previous,true)&&invoked==1;
    const bool captured=screens.isEmpty()||host.grab().save(QDir(screens).filePath("replay-stacked-narrow-host.png"));
    host.close();settle(60);
    return complete&&forwarded&&captured;
}
}
int runReplayTransportRegression(MainWindow &w, const QString &screens) {
    bool ok = true;
    int checks = 0;
    auto check = [&](bool condition, const QString &label) {
        ++checks;
        ok &= condition;
        qInfo().noquote() << (condition ? "PASS" : "FAIL") << label;
        return condition;
    };
    settle(100);
    const bool narrow = qEnvironmentVariableIsSet("RADARDESK_EXPECT_COMPACT_REPLAY");
    check(w.deviceWorkspaceMode() && locked(w), "ordinary cold device-first workspace, TX locked");
    check(w.size() == (narrow ? QSize(900, 520) : QSize(1366, 768)), "actual requested workspace size retained");
    if (narrow)
        check(w.devicePixelRatioF() > 1.1 && qApp->font().pointSize() == 11,
              "actual fractional scale and 11pt font before replay");
    w.setWorkspaceFreeLayout(false);
    QTemporaryDir tmp;
    if (!check(tmp.isValid(), "isolated fixture workspace"))
        return 1;
    const auto path = tmp.filePath("synthetic-transport.jsonl");
    const auto dbcPath = tmp.filePath("synthetic-observation.dbc");
    const auto csvPath = tmp.filePath("entire-session.csv");
    QFile dbc(dbcPath);
    const QByteArray dbcText = "VERSION \"Synthetic observation only\"\nNS_ :\nBS_:\nBU_: DemoHost DemoNode\n"
                               "BO_ 801 Demo_Status: 12 DemoHost\n"
                               " SG_ DemoLevel : 0|8@1+ (0.5,0) [0|100] \"%\" DemoNode\n";
    QString why;
    if (!check(dbc.open(QIODevice::WriteOnly | QIODevice::NewOnly) && dbc.write(dbcText) == dbcText.size(),
               "synthetic local DBC created"))
        return 1;
    dbc.close();
    if (!check(w.txPanel()->loadDbc("CAN0", dbcPath, &why) &&
                   w.addWatch("CAN0", 0x321, false, "DemoLevel"),
               "explicit local DBC mapping and watch, no real hardware"))
        return 1;
    auto *watch = w.findChild<QTableWidget *>("signalWatchTable");
    if (!check(watch && watch->item(0, 1) &&
                   watch->horizontalHeaderItem(1)->text() == QStringLiteral("最新值") &&
                   watch->item(0, 1)->toolTip().contains(QStringLiteral("尚无")) &&
                   !watch->item(0, 1)->toolTip().contains("#0"),
               "Watch has explicit latest label and no fictional frame while waiting"))
        return 1;
    EventHub fixture;
    if (!check(fixture.startRecording(path, &why), "isolated synthetic RX recording"))
        return 1;
    constexpr int Count = 120;
    for (int i = 0; i < Count; ++i) {
        RawEvent event;
        event.channel = "CAN0";
        event.can.id = 0x321;
        event.can.fd = true;
        event.can.data = QByteArray(12, 0);
        // Two distinct historical values and deterministic final evidence.
        event.can.data[0] = i < Count / 2 ? char(50) : char(100);
        fixture.injectMock(event);
        settle(15);
    }
    settle(100);
    fixture.stopRecording();
    const auto before = hash(path);
    if (!check(!before.isEmpty() && fixture.health().recordDropped == 0 &&
                   w.openReplayAt(path, &why) && w.hub()->snapshot().size() == Count,
               "strict read-only replay opens all 120 original RX events"))
        return 1;
    w.showScope();
    settle(180);
    auto *barWidget = w.findChild<QWidget *>("replayTransport");
    auto *bar = barWidget ? static_cast<ReplayTransportStrip *>(barWidget) : nullptr;
    auto *scope = w.findChild<SignalScope *>("signalScopePage");
    auto *legend = scope ? scope->findChild<QTableWidget *>("scopeLegend") : nullptr;
    if (!check(bar && bar->isVisible() && scope && scope->isVisible() && legend &&
                   watch->item(0, 1) && scope->retainedSampleCount() == Count,
               "real read-only workspace contains native transport, Watch and decoded scope"))
        return 1;
    const auto events = w.hub()->snapshot();
    const quint64 earlier = events.at(20).seq, later = events.at(90).seq;
    QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, earlier));
    settle(60);
    check(w.selectedSeq() == earlier && legend->item(0, 4)->text().contains(QStringLiteral("同帧 #%1").arg(earlier)) &&
              legend->item(0, 3)->text().contains("25") && watch->item(0, 1)->text().contains("50") &&
              watch->item(0, 1)->toolTip().contains(QStringLiteral("原始事件 #%1").arg(events.last().seq)) &&
              watch->item(0, 1)->toolTip().contains(QStringLiteral("非曲线游标")),
          "older exact plotted value and latest RX Watch remain different with explicit event evidence");
    const auto info = bar->toolTip();
    check(info.contains("CAN0") && info.contains("CAN1") &&
              info.contains(QStringLiteral("录制开始 DBC")) &&
              info.contains(QStringLiteral("无法比较")) &&
              info.contains(QStringLiteral("非全程版本证明")),
          "transport retains both-channel recording-start provenance and honest legacy unknown status");
    auto *more = bar->findChild<QToolButton *>("replayMore");
    auto *previousAction = bar->findChild<QAction *>("replayPreviousMarkerMenu");
    auto *nextAction = bar->findChild<QAction *>("replayNextMarkerMenu");
    auto *exportAction = bar->findChild<QAction *>("replayExportCsvMenu");
    if (!check(more && previousAction && nextAction && exportAction && !previousAction->isEnabled() &&
                   !nextAction->isEnabled() && exportAction->isEnabled(),
               "new replay starts with unavailable bookmarks and available export"))
        return 1;
    qInfo() << "Actual replay geometry" << w.size() << bar->size() << bar->positionSlider()->size()
            << "density" << bar->property("replayTransportDensity") << "DPR" << w.devicePixelRatioF();
    if (narrow) {
        const auto actual=transportDensity(*bar);
        check(narrowTransportDensity(actual)&&transportGeometry(*bar,actual),
              "900x520 with both side docks chooses complete non-overlapping native compact or stacked rows by allocated width");
    } else
        check(transportGeometry(*bar,"wide"), "normal workspace shows every complete direct replay command");
    if (!screens.isEmpty()) {
        QDir().mkpath(screens);
        check(w.grab().save(QDir(screens).filePath(narrow ? "replay-watch-900-hidpi.png" :
                                                        "replay-watch-1366.png")),
              "actual native screenshot with distinct Watch and historical scope observations");
    }
    w.mark();
    QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, later));
    w.mark();
    QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, earlier));
    settle();
    check(!previousAction->isEnabled() && nextAction->isEnabled(), "first bookmark enables only the forward direction in both presentations");
    auto selectMarker = [&](bool next) {
        return bar->property("replayTransportDensity") == "wide"
                   ? click(next ? bar->nextMarker() : bar->previousMarker())
                   : popupItem(more, next ? nextAction : previousAction, !next);
    };
    check(selectMarker(true) && w.selectedSeq() == later &&
              selectMarker(false) && w.selectedSeq() == earlier,
          "actual mouse/keyboard navigation locates both exact original bookmarks");
    const quint64 between = events.at(55).seq;
    const auto chooseBetween = [&] {
        QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, between));
        settle();
        return w.selectedSeq() == between && previousAction->isEnabled() && nextAction->isEnabled();
    };
    check(chooseBetween() && selectMarker(true) && w.selectedSeq() == later && !nextAction->isEnabled() &&
              chooseBetween() && selectMarker(false) && w.selectedSeq() == earlier && !previousAction->isEnabled(),
          "wide and compact transport use nearest directional bookmarks from an unmarked original row, without wrapping");
    auto *project = w.findChild<QDockWidget *>("projectDock");
    auto *watchDock = w.findChild<QDockWidget *>("watchDock");
    if (narrow) {
        if(!check(project&&watchDock&&project->isVisible()&&watchDock->isVisible(),"both real native side docks are present and visible"))return 1;
        const auto pos=w.hub()->replayPositionNs();
        const auto selected=w.selectedSeq();
        const auto size=w.size();
        const auto originalState=w.saveState(2);
        const auto projectRect=project->geometry(),watchRect=watchDock->geometry(),barRect=bar->geometry();
        const auto originalDensity=transportDensity(*bar);
        auto unchanged=[&]{return w.size()==size&&w.selectedSeq()==selected&&w.hub()->replayPositionNs()==pos&&
                                  bar->toolTip()==info&&w.hub()->snapshot().size()==Count&&hash(path)==before&&locked(w);};
        auto restoreDocks=[&]{
            project->show();watchDock->show();
            const bool restored=w.restoreState(originalState,2);
            settle(180);
            qInfo()<<"Actual restored dock geometry"<<projectRect<<project->geometry()<<watchRect<<watchDock->geometry()
                   <<barRect<<bar->geometry()<<originalDensity<<transportDensity(*bar);
            const bool visible=project->isVisible()&&watchDock->isVisible();
            const bool sameGeometry=project->geometry()==projectRect&&watchDock->geometry()==watchRect&&bar->geometry()==barRect;
            const bool sameTransport=transportGeometry(*bar,originalDensity),sameEvidence=unchanged();
            if(!restored||!visible||!sameGeometry||!sameTransport||!sameEvidence)
                qWarning()<<"native replay restore gate"<<"state"<<restored<<"visible"<<visible<<"geometry"<<sameGeometry
                          <<"transport"<<sameTransport<<"evidence"<<sameEvidence;
            return restored&&visible&&sameGeometry&&sameTransport&&sameEvidence;
        };
        // Resize genuine native splitters at the same 900x520 outer window.
        // This exercises a stacked toolbar even on hosts whose original two
        // docks leave more space (393px compact versus 357px stacked in the
        // original integrated runs). Qt can clamp a request at a central
        // widget minimum; the actual allocated bar decides its presentation.
        const int requested=bar->minimumSizeHint().width()+8;
        const int delta=qMax(24,bar->width()-requested);
        w.resizeDocks({watchDock},{watchRect.width()+delta},Qt::Horizontal);
        settle(150);
        if(transportDensity(*bar)!="stacked"){
            w.resizeDocks({project},{projectRect.width()+qMax(24,bar->width()-requested)},Qt::Horizontal);
            settle(150);
        }
        qInfo()<<"Actual explicit narrower dock geometry"<<"target"<<requested<<bar->size()<<transportDensity(*bar)
               <<project->geometry()<<watchDock->geometry()<<"main"<<w.size();
        const auto allocatedDensity=transportDensity(*bar);
        check(narrowTransportDensity(allocatedDensity)&&transportGeometry(*bar,allocatedDensity)&&unchanged(),
              "actual side splitter resize preserves every allocated command, exact record, selection and locked replay");
        bool stacked=transportGeometry(*bar,"stacked");
        if(stacked){
            stacked=selectMarker(true)&&w.selectedSeq()==later&&selectMarker(false)&&w.selectedSeq()==earlier&&unchanged();
            if(!screens.isEmpty())check(w.grab().save(QDir(screens).filePath("replay-forced-stacked-900-hidpi.png")),"actual explicitly narrowed stacked main-window screenshot");
        }
        check(restoreDocks(),"restore saved state after native narrowing returns exact original two Dock geometries and density");
        if(allocatedDensity!="stacked") {
            qInfo()<<"Native central minimum kept the main strip at"<<allocatedDensity<<"; exercise the actual narrower native host";
            stacked=narrowNativeHost(pos,w.hub()->replayDurationNs(),screens)&&unchanged();
        }
        check(stacked,"genuinely allocated stacked native rows and actual keyboard menu command verified (main splitter or narrower host)");
        project->hide();settle(150);
        qInfo()<<"Actual one-dock replay geometry"<<bar->size()<<transportDensity(*bar);
        check(watchDock->isVisible()&&transportGeometry(*bar,"compact")&&unchanged(),
              "hiding only the Explorer yields one complete compact row, same time and provenance");
        if(!screens.isEmpty())check(w.grab().save(QDir(screens).filePath("replay-one-dock-900-hidpi.png")),"actual one-row compact transport screenshot");
        watchDock->hide();settle(150);
        check(transportGeometry(*bar,"wide")&&unchanged(),
              "both docks hidden expand every native command without seeking or changing main size");
        check(restoreDocks(),"both docks restored to the saved exact native geometry, original density, time and session provenance");
    }
    auto *slider = bar->positionSlider();
    const auto duration = w.hub()->replayDurationNs();
    QAction *playCommand = nullptr;
    for (auto *candidate : w.findChildren<QAction *>()) if (candidate->text() == QStringLiteral("播放 / 暂停回放")) {
        playCommand = candidate; break;
    }
    if (!check(playCommand && playCommand->shortcut()==QKeySequence("Ctrl+Shift+P") &&
              playCommand->isEnabled() && bar->playPause()->isEnabled(),
              "native direct play button and original configured shortcut both reachable on valid paused archive")) return 1;
    slider->setFocus();
    const auto oldEnd = w.hub()->replayPositionNs();
    for (auto type : {QEvent::KeyPress,QEvent::KeyRelease}) {
        QKeyEvent event(type,Qt::Key_Home,Qt::NoModifier);
        QApplication::sendEvent(slider,&event);
    }
    if (!check(slider->value()==0 && w.hub()->replayPositionNs()==oldEnd && !bar->playPause()->isEnabled(),
              "native Home is pending and transport button is disabled until exact position applies")) return 1;
    // Route the configured Qt shortcut event to its actual QAction. The menu
    // and native button must use the same gate, even before the timer fires.
    const bool blockedMenu = !playCommand->isEnabled();
    QShortcutEvent shortcut(playCommand->shortcut(),0,false);
    QApplication::sendEvent(playCommand,&shortcut);
    if (!check(blockedMenu && !w.hub()->replayPlaying() && w.hub()->replayPositionNs()==oldEnd,
              "pending seek blocks the real menu shortcut just like the native play button")) return 1;
    settle(180);
    if (!check(playCommand->isEnabled() && bar->playPause()->isEnabled() &&
                w.hub()->replayPositionNs()==0 && !w.hub()->replayPlaying(),
              "play action and configured shortcut re-enable together after genuine pending seek completes")) return 1;
    if (!check(w.seekReplayAt(duration,&why), "restore exact archive end before ordinary mouse drag")) return 1;
    settle();
    QStyleOptionSlider opt;
    opt.initFrom(slider);
    opt.orientation = slider->orientation();
    opt.minimum = slider->minimum();
    opt.maximum = slider->maximum();
    opt.sliderValue = slider->value();
    opt.sliderPosition = slider->sliderPosition();
    const auto handle = slider->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider).center();
    mouse(slider, QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton);
    check(slider->isSliderDown(), "actual pointer hits native replay slider handle");
    const QPoint mid(slider->width() / 3, handle.y());
    mouse(slider, QEvent::MouseMove, mid, Qt::NoButton, Qt::LeftButton);
    mouse(slider, QEvent::MouseButtonRelease, mid, Qt::LeftButton, Qt::NoButton);
    settle(160);
    const qint64 position = w.hub()->replayPositionNs();
    check(position > duration / 10 && position < duration * 7 / 10 && !w.hub()->replayPlaying() &&
              locked(w), "real drag seeks into archive and remains paused/TX locked");
    // Keyboard seek uses the same original slider and debounce. Home -> End
    // -> Home in one UI turn should commit only the final request.
    key(slider, Qt::Key_Home);
    key(slider, Qt::Key_End);
    key(slider, Qt::Key_Home);
    QElapsedTimer wait;
    wait.start();
    while (w.hub()->replayPositionNs() != 0 && wait.elapsed() < 3500)
        settle(40);
    check(w.hub()->replayPositionNs() == 0 && !w.hub()->replayPlaying(), "native keyboard seeks the latest requested start");
    auto *rate = bar->speedBox();
    rate->setFocus();
    key(rate, Qt::Key_Home);
    for (int i = 0; i < 3; ++i)
        key(rate, Qt::Key_Down);
    check(rate->currentData().toDouble() == 2.0 && w.hub()->replaySpeed() == 2.0,
          "original replay speed selected via real keyboard controls");
    check(playCommand->isEnabled() && bar->playPause()->isEnabled(),
          "actual native play button and menu shortcut both accessible");
    QShortcutEvent startShortcut(playCommand->shortcut(),0,false);
    QApplication::sendEvent(playCommand,&startShortcut);
    settle(100);
    const auto advanced = w.hub()->replayPositionNs();
    check(advanced > 0 && w.hub()->replayPlaying() && click(bar->playPause()), "native playback advances and pauses");
    const auto paused = w.hub()->replayPositionNs();
    settle(120);
    check(!w.hub()->replayPlaying() && paused == w.hub()->replayPositionNs() && locked(w),
          "paused position remains stable with TX still locked");
    const bool freshDestination=!QFileInfo::exists(csvPath);
    const bool saved = selectSaveFromUi(csvPath, [&] {
        return bar->property("replayTransportDensity") == "wide" ? click(bar->exportButton())
                                                                 : popupItem(more, exportAction, true);
    });
    QFile csv(csvPath);
    const QByteArray rows = csv.open(QIODevice::ReadOnly) ? csv.readAll() : QByteArray();
    const auto csvLines = rows.trimmed().split('\n');
    const bool lastExact=!csvLines.isEmpty()&&csvLines.last().startsWith(QByteArray::number(events.last().seq)+",");
    const bool unchanged=hash(path)==before;
    qInfo()<<"native CSV archive saved/paused/duration/rows/last/hash"<<saved<<paused<<duration<<rows.count('\n')<<lastExact<<unchanged;
    check(freshDestination&&saved&&paused<duration&&rows.count('\n')==Count+1&&lastExact&&unchanged,
          "actual export dialog writes a new complete archive, including future events, without modifying original");
    QString overwriteReason;
    check(saved&&!w.hub()->exportCsv(csvPath,&overwriteReason)&&!overwriteReason.isEmpty()&&hash(csvPath)==QCryptographicHash::hash(rows,QCryptographicHash::Sha256)&&hash(path)==before,
          "existing destination is refused by the same export path without overwriting CSV or original record");
    if (!screens.isEmpty()) {
        QDir().mkpath(screens);
        const auto name = narrow ? "replay-transport-900-hidpi.png" : "replay-transport-1366.png";
        check(w.grab().save(QDir(screens).filePath(name)), "actual native workspace screenshot");
    }
    w.hub()->leaveReplay();
    settle(100);
    check(!bar->isVisible() && !previousAction->isEnabled() && !nextAction->isEnabled() &&
              !exportAction->isEnabled() && locked(w) && hash(path) == before,
          "exit replay hides transport, invalidates menu and keeps raw data and safety gate unchanged");
    if (!narrow) {
        // This is the EventHub's receive-only input boundary. No driver,
        // adapter, serial port or actual bus is opened or transmitted to.
        auto *hub = w.hub();
        QString reason;
        auto input = [&](char value) {
            CanPacket p;
            p.id = 0x123;
            p.fd = false;
            p.data = QByteArray(1, value);
            const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            return hub->injectExternalCan("CAN0", p, -1, now, &reason);
        };
        QAction *fault = nullptr;
        for (auto *action : w.findChildren<QAction *>())
            if (action->shortcut() == QKeySequence("Ctrl+Shift+F") && action->isEnabled()) {
                fault = action;
                break;
            }
        const auto selectLatest = [&] {
            const auto seq = hub->snapshot().last().seq;
            return QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, seq)) &&
                   w.selectedSeq() == seq;
        };
        const auto invoke = [&] {
            if (!fault) return false;
            fault->trigger();
            return true;
        };
        if (check(fault && hub->beginExternalCan({"CAN0"}, &reason) && input('A'),
                  "offline feed starts synthetic RX at application boundary, no adapter or TX")) {
            check(selectLatest(), "select actual event in synthetic RX scene");
            const auto anchor = hub->snapshot().last().monoNs;
            const auto slice = tmp.filePath("synthetic-can-window.jsonl");
            const bool accepted = selectSaveFromUi(slice, invoke, false);
            const bool waiting = !QFile::exists(slice);
            settle(250);
            const bool laterFrame = input('B');
            check(selectLatest(), "select actual event in synthetic RX scene"); // must not retarget the pending selection
            settle(3200);
            EventHub review;
            const bool loaded = review.loadReplay(slice, &reason);
            const auto rows = review.snapshot();
            check(accepted && waiting && laterFrame && loaded && rows.size() == 2 &&
                      rows.first().data == "A" && rows.last().data == "B" &&
                      review.replayConfig().value("centerMonoNs").toString() == QString::number(anchor) &&
                      !hub->txArmed() && !review.txArmed(),
                  "CAN-only fault export waits for post-trigger RX and pins the original event");
            const auto stopped = tmp.filePath("cancelled-can-window.jsonl");
            const bool another = input('C');
            check(selectLatest(), "select actual event in synthetic RX scene");
            const bool picked = selectSaveFromUi(stopped, invoke, false);
            hub->endExternalCan();
            settle(3150);
            check(another && picked && !QFile::exists(stopped) &&
                      w.statusBar()->currentMessage().contains(QStringLiteral("取消")),
                  "disconnect during post-trigger window cancels rather than publishing incomplete capture");
            const auto replaced = tmp.filePath("replaced-can-window.jsonl");
            if (check(hub->beginExternalCan({"CAN0"}, &reason) && input('D'),
                      "start a new synthetic RX epoch for chooser lifecycle check")) {
                check(selectLatest(), "select actual event in synthetic RX scene");
                bool swapped = false;
                const bool chosen = selectSaveFromUi(replaced, invoke, false, [&] {
                    hub->endExternalCan();
                    swapped = hub->beginExternalCan({"CAN0"}, &reason) && input('E');
                });
                settle(80);
                check(chosen && swapped && !QFile::exists(replaced) &&
                          w.statusBar()->currentMessage().contains(QStringLiteral("取消")),
                      "replacing CAN epoch while file dialog is open cancels original export");
                hub->endExternalCan();
            }
        }
    }
    qInfo() << (ok ? "RADARDESK REPLAY TRANSPORT PASS" : "RADARDESK REPLAY TRANSPORT FAIL") << checks;
    return ok ? 0 : 1;
}
} // namespace rd
