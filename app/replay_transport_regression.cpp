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
#include <QStyleOptionSlider>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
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
bool saveCsvFromUi(const QString &path, const std::function<bool()> &open) {
    QTimer pick, guard;
    bool dialogShown = false, accepted = false;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            if (auto *message = qobject_cast<QMessageBox *>(dlg)) qWarning().noquote()<<"CSV native dialog warning:"<<message->text();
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
        qInfo()<<"CSV native dialog selected filename"<<selected<<target.absoluteFilePath()<<save->isEnabled();
        if(selected.size()!=1||QFileInfo(selected.first()).absoluteFilePath()!=target.absoluteFilePath()||!save->isEnabled()){
            dlg->reject();return;
        }
        QObject::connect(dlg, &QFileDialog::accepted, &pick, [&] { accepted = true; });
        click(save);
    });
    pick.start(75);
    guard.start(3500);
    const bool invoked = open();
    settle();
    guard.stop();
    pick.stop();
    qInfo() << "native CSV dialog invoked/shown/accepted/file" << invoked << dialogShown << accepted << QFile::exists(path);
    return invoked && dialogShown && accepted && QFile::exists(path);
}
bool locked(const MainWindow &w) {
    const auto *h = w.hub();
    return !h->externalCanActive() && !h->txArmed() && !h->isMockRunning() &&
           !h->externalSerialEpoch("SERIAL:COM7") && h->health().txDepth == 0;
}
bool transportGeometry(ReplayTransportStrip &bar, const QString &expectedDensity) {
    auto *badge = bar.findChild<QLabel *>("replayReadOnly");
    auto *time = bar.findChild<QLabel *>("replayTime");
    auto *more = bar.findChild<QToolButton *>("replayMore");
    if (!badge || !time || !more || bar.property("replayTransportDensity") != expectedDensity) return false;
    const bool wide = expectedDensity == "wide", stacked = expectedDensity == "stacked";
    QList<QWidget *> items{badge, bar.playPause(), bar.positionSlider(), time, bar.speedBox()};
    if(wide) items.append({bar.previousMarker(),bar.nextMarker(),bar.exportButton()});
    else items.append(more);
    for (auto *item : items)
        if (!inside(&bar, item)) return false;
    for (qsizetype i = 0; i < items.size(); ++i)
        for (qsizetype j = i + 1; j < items.size(); ++j)
            if (items[i]->geometry().intersects(items[j]->geometry())) return false;
    const auto sameRow=[](QWidget *a,QWidget *b){return a->geometry().top()<b->geometry().bottom()&&b->geometry().top()<a->geometry().bottom();};
    const bool firstRow=sameRow(badge,bar.playPause())&&sameRow(badge,bar.positionSlider());
    const bool secondRow=sameRow(time,bar.speedBox())&&(wide||sameRow(time,more));
    const bool arrangement=stacked ? (bar.positionSlider()->geometry().bottom()<time->geometry().top() && firstRow&&secondRow)
                                   : (sameRow(bar.positionSlider(),time) && firstRow&&secondRow);
    return arrangement && bar.positionSlider()->width()>=90 &&
           badge->text()==(wide?QStringLiteral("REPLAY · 只读"):QStringLiteral("只读")) &&
           time->fontMetrics().horizontalAdvance(time->text())<=time->width() &&
           (wide ? more->isHidden() : bar.previousMarker()->isHidden()&&bar.nextMarker()->isHidden()&&bar.exportButton()->isHidden());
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
    if (narrow)
        check(transportGeometry(*bar,"stacked"), "900x520 with both side docks has two complete non-overlapping native rows");
    else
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
    check(previousAction->isEnabled() && nextAction->isEnabled(), "actual scene bookmarks enable both presentations");
    auto selectMarker = [&](bool next) {
        return bar->property("replayTransportDensity") == "wide"
                   ? click(next ? bar->nextMarker() : bar->previousMarker())
                   : popupItem(more, next ? nextAction : previousAction, !next);
    };
    check(selectMarker(true) && w.selectedSeq() == later &&
              selectMarker(false) && w.selectedSeq() == earlier,
          "actual mouse/keyboard navigation locates both exact original bookmarks");
    auto *project = w.findChild<QDockWidget *>("projectDock");
    auto *watchDock = w.findChild<QDockWidget *>("watchDock");
    if (narrow && project && watchDock) {
        const auto pos = w.hub()->replayPositionNs();
        const auto size = w.size();
        project->hide();
        settle(150);
        qInfo()<<"Actual one-dock replay geometry"<<bar->size()<<bar->property("replayTransportDensity");
        check(w.size()==size&&watchDock->isVisible()&&transportGeometry(*bar,"compact")&&
                  w.hub()->replayPositionNs()==pos&&bar->toolTip()==info,
              "hiding only the Explorer yields one complete compact row, same time and provenance");
        if(!screens.isEmpty())check(w.grab().save(QDir(screens).filePath("replay-one-dock-900-hidpi.png")),"actual one-row compact transport screenshot");
        watchDock->hide();
        settle(150);
        check(w.size()==size&&transportGeometry(*bar,"wide")&&w.hub()->replayPositionNs()==pos&&bar->toolTip()==info,
              "both docks hidden expand every native command without seeking or changing main size");
        project->show();watchDock->show();
        settle(150);
        check(project->isVisible()&&watchDock->isVisible()&&transportGeometry(*bar,"stacked")&&
                  w.hub()->replayPositionNs()==pos&&bar->toolTip()==info,
              "both docks restored return to complete stacked rows, exact time and session provenance");
    }
    auto *slider = bar->positionSlider();
    const auto duration = w.hub()->replayDurationNs();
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
    check(click(bar->playPause()), "actual native play button accessible");
    settle(100);
    const auto advanced = w.hub()->replayPositionNs();
    check(advanced > 0 && w.hub()->replayPlaying() && click(bar->playPause()), "native playback advances and pauses");
    const auto paused = w.hub()->replayPositionNs();
    settle(120);
    check(!w.hub()->replayPlaying() && paused == w.hub()->replayPositionNs() && locked(w),
          "paused position remains stable with TX still locked");
    const bool freshDestination=!QFileInfo::exists(csvPath);
    const bool saved = saveCsvFromUi(csvPath, [&] {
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
    qInfo() << (ok ? "RADARDESK REPLAY TRANSPORT PASS" : "RADARDESK REPLAY TRANSPORT FAIL") << checks;
    return ok ? 0 : 1;
}
} // namespace rd
