// SPDX-License-Identifier: MIT
#include "app/replay_csv_audit.h"
#include "app/mainwindow.h"
#include "ui/session_manager.h"
#include "tests/archive_find_fixture.h"
#include "tests/csv_source_gate_audit.h"
#include "tests/replay_csv_fixture.h"
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
#include "tests/synthetic_update_transport.h"
#endif
#include <functional>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMessageBox>
#include <QMenuBar>
#include <QMenu>
#include <QLineEdit>
#include <QProcess>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QTableView>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>

namespace rd {
namespace {
QDialog *progressDialog() {
    for (auto *w : QApplication::topLevelWidgets())
        if (w->objectName() == QStringLiteral("replayCsvProgress") && w->isVisible())
            return qobject_cast<QDialog *>(w);
    return nullptr;
}
enum class Action { Save, Cancel, Collision, SwitchScene, SwitchInPicker, ChangeSource, Close };
struct Result {
    bool picker = false, progress = false, workbenchEnabled = false, noPartial = false, action = false,
         error = false;
    int ticks = 0;
};
Result exercise(MainWindow &w, const QString &target, const QString &source, Action action,
                const std::function<void(bool)> &onSwitch = {}) {
    Result result;
    auto *button = w.findChild<QPushButton *>(QStringLiteral("exportCsv"));
    auto *menu = w.findChild<QAction *>(QStringLiteral("replayExportCsvMenu"));
    if (!button || !button->isEnabled() || (!button->isVisible() && (!menu || !menu->isEnabled())))
        return result;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &w, [&] {
        if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            result.error = m->windowTitle() == QStringLiteral("CSV 导出失败");
            m->accept();
            return;
        }
        if (auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()); d && !result.picker) {
            result.picker = true;
            if (action == Action::SwitchInPicker) {
                result.action = true;
                w.hub()->leaveReplay();
            } else {
                d->selectFile(target);
                QMetaObject::invokeMethod(d, "accept", Qt::QueuedConnection);
            }
            return;
        }
        auto *d = progressDialog();
        if (!d)
            return;
        result.progress = true;
        result.workbenchEnabled |=
            w.isEnabled() && d->windowModality() == Qt::NonModal && !QApplication::activeModalWidget();
        ++result.ticks;
        if (result.ticks == 1)
            result.noPartial = !QFileInfo::exists(target);
        if (result.action || result.ticks < 2)
            return;
        result.action = true;
        if (action == Action::Save) {
            // The user can still invoke a workbench action. Starting a second full export
            // gets a status message, not a second file picker or a second writer.
            if (button->isVisible())
                button->click();
            else
                menu->trigger();
            result.action = w.statusBar()->currentMessage().contains(QStringLiteral("已有 CSV 导出正在进行"));
        } else if (action == Action::Cancel) {
            if (auto *cancel = d->findChild<QPushButton *>(QStringLiteral("cancelReplayCsv")))
                cancel->click();
            else
                result.action = false;
        } else if (action == Action::Collision) {
            QFile competing(target);
            result.action = competing.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                            competing.write("other owner's file") == 18 && competing.flush();
        } else if (action == Action::SwitchScene) {
            // Run an actual updater guard probe both before and immediately
            // after switching scene, while this export still owns its stage.
            if (onSwitch) { poll.stop(); onSwitch(false); }
            w.hub()->leaveReplay(); // external navigation; a stale completion must never publish
            if (onSwitch) { onSwitch(true); poll.start(); }
        } else if (action == Action::ChangeSource) {
            QFile modified(source); // disposable, synthetic copy only
            result.action = modified.open(QIODevice::WriteOnly | QIODevice::Append) &&
                            modified.write("!") == 1 && modified.flush();
        } else if (action == Action::Close) {
            w.close(); // close the actual owner window while worker uses only its private descriptor
        }
    });
    poll.start();
    if (button->isVisible())
        button->click();
    else
        menu->trigger();
    poll.stop();
    return result;
}
// Drive the real live Session menu/picker, not the replay-only transport button.
struct LiveMenuResult { bool picker=false, selected=false, error=false; };
LiveMenuResult liveMenu(MainWindow &w, const QString &path, bool cancel=false) {
    LiveMenuResult r;
    QAction *action=nullptr;
    for (auto *top:w.menuBar()->actions()) {
        if (!top->menu() || top->text().remove('&')!=QStringLiteral("会话")) continue;
        for (auto *a:top->menu()->actions())
            if (a->text()==QStringLiteral("导出 CSV…") && a->isEnabled()) action=a;
    }
    if (!action) return r;
    QTimer pulse;
    pulse.setInterval(5);
    QObject::connect(&pulse,&QTimer::timeout,&w,[&] {
        if(auto *err=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            r.error=err->windowTitle()==QStringLiteral("CSV 导出失败") && !err->text().isEmpty();err->accept();return;
        }
        auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if(!d || r.picker) return;
        r.picker=d->windowTitle().contains(QStringLiteral("当前有界内存历史"));
        if(!r.picker || cancel) {d->reject();return;}
        d->setDirectory(QFileInfo(path).absolutePath());
        auto *edit=d->findChild<QLineEdit*>("fileNameEdit");
        if(!edit){d->reject();return;}
        edit->setFocus();edit->setText(QFileInfo(path).fileName());
        const auto selection=d->selectedFiles();
        r.selected=selection.size()==1 && QFileInfo(selection.first()).absoluteFilePath()==QFileInfo(path).absoluteFilePath();
        if(r.selected)QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);else d->reject();
    });
    w.statusBar()->clearMessage();pulse.start();action->trigger();pulse.stop();return r;
}
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
bool chooseInstall(updates::UpdateDialog &dialog, bool expectBusy) {
    auto *install = dialog.findChild<QPushButton *>("updateInstall");
    if (!install || !install->isEnabled()) return false;
    bool matched = false;
    QTimer poll;
    poll.setInterval(15);
    QObject::connect(&poll,&QTimer::timeout,&dialog,[&] {
        for (auto *widget : QApplication::topLevelWidgets()) {
            auto *box = qobject_cast<QMessageBox *>(widget);
            if (!box || !box->isVisible() || box->parentWidget() != &dialog) continue;
            matched = expectBusy
                ? box->windowTitle() == QStringLiteral("工作台仍在使用")
                : box->windowTitle() == QStringLiteral("确认退出并安装");
            poll.stop();
            if (!expectBusy && matched && box->button(QMessageBox::Save))
                box->button(QMessageBox::Save)->click();
            else
                box->reject();
            return;
        }
    });
    QTimer fallback;
    fallback.setSingleShot(true);
    QObject::connect(&fallback,&QTimer::timeout,&dialog,[] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) box->reject();
    });
    dialog.show();qApp->processEvents();
    poll.start();fallback.start(1700);install->click();poll.stop();fallback.stop();
    if (expectBusy) dialog.hide();
    return matched;
}
#endif
} // namespace
int runReplayCsvAudit(MainWindow &w) {
    using namespace archive_find_fixture;
    qApp->setProperty("radarTestMode", true);
    qApp->setQuitOnLastWindowClosed(false);
    if (!csv_source_gate_audit::run()) return 1;
    if (qEnvironmentVariableIsSet("RADARDESK_TEST_CSV_GATE_ONLY")) return 0;
    w.show();
    QTemporaryDir dir;
    const auto original = dir.filePath(QStringLiteral("初始 合成记录.jsonl"));
    if (!dir.isValid() || !writeMixed(original))
        return 1;
    const auto before = hashFile(original);
    QString why;
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
    // Stage only the verified synthetic text fixture while truly idle. The
    // same production idle predicate will be evaluated inside both the busy
    // and completion Save/Install choices. Never set global pendingInstall.
    auto fake=std::make_unique<audit::SyntheticUpdateTransport>();
    auto *fakeState=fake.get();
    const auto updateProject=dir.filePath("after-csv-save.rdp");
    int updateSaves=0;
    auto update=std::make_unique<updates::UpdateDialog>(&w,[&]{return w.updateInstallIdle();},
        [&](QWidget *){++updateSaves;return w.saveProject(updateProject,&why);},std::move(fake),false);
    update->show();qApp->processEvents();
    auto *query=update->findChild<QPushButton *>("updateCheck");
    auto *download=update->findChild<QPushButton *>("updateDownload");
    auto *installer=update->findChild<QPushButton *>("updateInstall");
    if(!w.updateInstallIdle()||!query||!download||!installer||updates::pendingInstall)return 1;
    query->click();download->click();update->hide();qApp->processEvents();
    if(!installer->isEnabled()||fakeState->downloads!=1)return 1;
    const auto fixtureHash=hashFile(fakeState->stagedPath);
    if(fixtureHash.isEmpty())return 1;
#endif
    // Combine the real session-center model with the full replay/CSV entry.
    // The catalog retains only prior strict-open evidence; health and flag
    // provenance belongs to the exact currently installed archive.
    w.showSessions();qApp->processEvents();
    auto *catalog=w.findChild<SessionManager *>("sessionManagerPage");
    auto *catalogTable=catalog?catalog->findChild<QTableView *>("sessionTable"):nullptr;
    if(!catalog||!catalogTable||!catalog->setDirectory(dir.path()))return 1;
    QObject catalogLifetime;
    int catalogResets=0;
    QObject::connect(catalogTable->model(),&QAbstractItemModel::modelReset,&catalogLifetime,[&]{++catalogResets;});
    const auto statusFor=[&](const QString &path){
        const auto name=QFileInfo(path).fileName();
        auto *model=catalogTable->model();
        for(int r=0;r<model->rowCount();++r)
            if(model->index(r,0).data().toString()==name)return model->index(r,1).data().toString();
        return QString{};
    };
    const auto fdEvidence=[&](bool external){
        int fd=0;
        for(const auto &e:w.hub()->snapshot()) if(!e.serial&&e.can.fd){
            ++fd;
            if(e.archivedEsiDeclared!=external||e.can.esi!=external)return false;
        }
        return fd>0;
    };
    if (!w.openReplayAt(original, &why)) {
        qCritical() << why;
        return 1;
    }
    const auto archive = w.hub()->replayArchive();
    int failures = 0;
    const auto check = [&](bool yes, const char *text) {
        qInfo() << (yes ? "PASS" : "FAIL") << text;
        failures += !yes;
    };
    const auto nativeLoss=w.hub()->replayDeclaredLosses();
    check(catalogResets==1&&statusFor(original).contains(QStringLiteral("曾成功回放"))&&
          w.hub()->replayArchiveSchema()==2&&nativeLoss.archiveAvailable&&nativeLoss.record==std::optional<quint64>(0)&&
          !nativeLoss.ingress&&!nativeLoss.display&&!nativeLoss.externalCan&&fdEvidence(false),
          "single actual catalog refresh for native full open; mandatory zero vs undeclared loss and historical absent FD ESI are distinct");
    catalogResets=0;
    const auto noStages = [&] {
        return QDir(dir.path())
            .entryList({".radardesk-csv-*"}, QDir::Files | QDir::Hidden | QDir::System)
            .isEmpty();
    };
    const auto read = [](const QString &name) {
        QFile f(name);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const auto out = dir.filePath(QStringLiteral("中文 对照结果.csv"));
    const auto success = exercise(w, out, original, Action::Save);
    const auto contents = read(out);
    const auto expected =
        QByteArrayLiteral("a825e6226d809033ab365ef0282d0ad31138bb0791d7168ec6e332916a609409");
    check(success.picker && success.progress && success.workbenchEnabled && success.action &&
              success.noPartial && success.ticks >= 2 && !success.error &&
              w.statusBar()->currentMessage().contains(QStringLiteral("导出完成")),
          "real export action: no partial destination; interactive nonmodal progress and actual completion");
    check(contents.count("\r\n") == Count + 1 &&
              QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex() == expected,
          "all mixed CAN/CAN-FD/UART/TX-history rows exactly match independently recorded legacy CSV bytes");
    qInfo() << "CSV_UI_FIXTURE_SHA" << QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex()
            << "bytes" << contents.size() << "worker-time heartbeat ticks" << success.ticks;
    check(noStages() && w.hub()->replayArchive() == archive && !w.hub()->txArmed(),
          "successful export leaves no temp and no scene/TX mutation");
    check(catalogResets==0&&statusFor(original).contains(QStringLiteral("曾成功回放"))&&
          w.hub()->replayDeclaredLosses().record==nativeLoss.record&&fdEvidence(false),
          "background CSV does not republish catalog evidence or alter exact native health/FD provenance");
    const auto cancelOut = dir.filePath("cancel.csv");
    const auto cancel = exercise(w, cancelOut, original, Action::Cancel);
    check(cancel.action && !cancel.error && cancel.noPartial && !QFileInfo::exists(cancelOut) && noStages(),
          "clicking the live Cancel button removes private work and never publishes");
    const auto collisionOut = dir.filePath("racing.csv");
    const auto race = exercise(w, collisionOut, original, Action::Collision);
    check(race.action && race.noPartial && race.error &&
              read(collisionOut) == QByteArrayLiteral("other owner's file") && noStages(),
          "destination created while worker runs survives byte-for-byte, with explicit failure");
    const auto preexisting = exercise(w, collisionOut, original, Action::Save);
    check(preexisting.picker && !preexisting.progress && preexisting.error &&
              read(collisionOut) == QByteArrayLiteral("other owner's file"),
          "pre-existing target is rejected before worker starts");
    QTemporaryFile protectedStage;
    check(!EventHub::beginReplayCsv(original, protectedStage, &why) && !why.isEmpty() &&
              !protectedStage.isOpen(),
          "original source is not a permissible target");
    const auto switchedOut = dir.filePath("switched.csv");
    bool busyReplay=false,busyCleanup=false;
    const auto probeInstall=[&](bool afterSwitch) {
        const bool state=w.property("csvExportInProgress").toBool()&&w.hub()->replayMode()!=afterSwitch&&
                         !w.updateInstallIdle();
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
        const bool refused=state&&chooseInstall(*update,true)&&update->result()!=QDialog::Accepted&&
            !updates::pendingInstall&&!update->take()&&!updateSaves&&fakeState->downloads==1&&
            hashFile(fakeState->stagedPath)==fixtureHash;
#else
        const bool refused=state;
#endif
        (afterSwitch?busyCleanup:busyReplay)=refused;
    };
    const auto switched = exercise(w, switchedOut, original, Action::SwitchScene,probeInstall);
    check(switched.action && !switched.error && !w.hub()->replayMode() && !QFileInfo::exists(switchedOut) &&
              noStages(),
          "switching session during export cannot publish a stale file");
    check(busyReplay&&busyCleanup&&!w.property("csvExportInProgress").toBool()&&w.updateInstallIdle(),
          "installer idle gate refuses ongoing export and post-switch cancellation until worker/stage cleanup");
    check(!w.hub()->replayDeclaredLosses().archiveAvailable&&w.hub()->replayArchiveSchema()==-1&&
          statusFor(original).contains(QStringLiteral("曾成功回放"))&&hashFile(original)==before,
          "cancelled CSV and replay exit clear current archive provenance without erasing prior catalog result");
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
    const bool saved=chooseInstall(*update,false)&&update->result()==QDialog::Accepted&&updateSaves==1&&
        QFileInfo::exists(updateProject)&&!updates::pendingInstall&&hashFile(original)==before&&noStages();
    auto handoff=update->take();
    check(saved&&handoff&&handoff->folder&&handoff->folder->isValid()&&!update->take()&&!updates::pendingInstall,
          "actual fake UpdateDialog: busy and cancelled-but-not-unwound steps denied, post-cleanup Save yields one isolated handoff");
    handoff.reset();update.reset(); // never launch, close workbench, or retain an installer
#endif
    if (!w.openReplayAt(original, &why))
        return 1;
    const auto pickerOut = dir.filePath("stale-picker.csv");
    const auto stalePicker = exercise(w, pickerOut, original, Action::SwitchInPicker);
    check(stalePicker.picker && stalePicker.action && !stalePicker.progress && !w.hub()->replayMode() &&
              !QFileInfo::exists(pickerOut),
          "target selection is pinned even before the file picker returns");
    // ASC has its own external nanosecond clock, archived direction and ESI; it must never acquire TX or
    // accidentally get the native mono_ns column while being exported by the same worker.
    const auto asc = dir.filePath("synthetic.asc"), ascCsv = dir.filePath("external.csv"),
               ascCancel = dir.filePath("external-cancel.csv");
    catalogResets=0;
    if (!replay_csv_fixture::writeAsc(asc) || !w.openReplayAt(asc, &why)) {
        qCritical() << why;
        return 1;
    }
    const auto ascLoss=w.hub()->replayDeclaredLosses();
    check(catalogResets==1&&statusFor(asc).contains(QStringLiteral("曾只读打开"))&&
          statusFor(original).contains(QStringLiteral("曾成功回放"))&&w.hub()->replayArchiveSchema()==0&&
          ascLoss.archiveAvailable&&!ascLoss.record&&!ascLoss.ingress&&!ascLoss.display&&!ascLoss.externalCan&&
          fdEvidence(true),
          "single catalog publication of distinct ASC source; all file loss fields unknown, explicit FD ESI retained");
    const auto ascSource = hashFile(asc);
    const auto ascSaved = exercise(w, ascCsv, asc, Action::Save);
    const auto ascBytes = read(ascCsv);
    check(ascSaved.action && ascSaved.progress && !ascSaved.error && ascSaved.noPartial &&
              ascBytes.startsWith("seq,asc_time_ns,capture_ns,device_ns,") &&
              ascBytes.count("\r\n") == replay_csv_fixture::AscCount + 1 &&
              QCryptographicHash::hash(ascBytes, QCryptographicHash::Sha256).toHex() ==
                  replay_csv_fixture::AscCsvDigest,
          "ASC native export entry: file timestamps, RX/TX history, IDE, BRS and ESI match original CSV "
          "byte-for-byte");
    const auto ascStopped = exercise(w, ascCancel, asc, Action::Cancel);
    check(ascStopped.action && !ascStopped.error && !QFileInfo::exists(ascCancel) && noStages() &&
              hashFile(asc) == ascSource && !w.hub()->txArmed() && !w.hub()->externalCanActive(),
          "ASC cancellation is transactional; original external bytes intact, physical TX locked");
    const auto disposable = dir.filePath("disposable-copy.jsonl"), corruptOut = dir.filePath("invalid.csv");
    if (!QFile::copy(original, disposable) || !w.openReplayAt(disposable, &why))
        return 1;
    const auto altered = exercise(w, corruptOut, disposable, Action::ChangeSource);
    check(altered.action && altered.error && !QFileInfo::exists(corruptOut) && noStages(),
          "changed synthetic source fails final verification without exposing partial rows");
    if (!w.openReplayAt(original, &why))
        return 1;
    const auto closedOut = dir.filePath("closed.csv");
    const auto closed = exercise(w, closedOut, original, Action::Close);
    check(closed.action && !closed.error && !QFileInfo::exists(closedOut) && noStages() && !w.isVisible(),
          "closing workbench joins worker and does not publish");
    check(hashFile(original) == before && !w.hub()->txArmed() && !w.hub()->externalCanActive(),
          "original strict archive bytes unchanged across all paths; no physical connection or TX");
    // A host can destroy a workbench on close. An application-modal child on the stack would be
    // deleted by its QObject parent; the CSV progress has only transient window ownership instead.
    QPointer<MainWindow> transient = new MainWindow(nullptr, false, true);
    transient->setAttribute(Qt::WA_DeleteOnClose, true);
    transient->show();
    if (!transient->openReplayAt(original, &why))
        return 1;
    const auto destroyedOut = dir.filePath("deleted-owner.csv");
    const auto ended = exercise(*transient, destroyedOut, original, Action::Close);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(ended.action && !transient && !QFileInfo::exists(destroyedOut) && noStages() &&
              hashFile(original) == before,
          "destroyed close-on-exit owner cannot publish stale data or strand a worker");
    // Fresh, offline live scene; no producer thread, transmission or device access.
    MainWindow live(nullptr,false,false); live.show();
    live.hub()->setMockAllowed(true); RawEvent event;
    event.channel="CAN0";event.sourceKey="synthetic/live-csv";event.can.id=0x178;event.can.fd=true;
    event.can.data=QByteArray(64,'x');event.note=QString(96,'s');
    for(int i=0;i<26000;++i)live.hub()->injectMock(event);
    const auto retained=live.hub()->snapshot();
    check(retained.size()==25000 && retained.first().seq==1001 && retained.last().seq==26000,
          "real live scene has only its bounded latest 25,000 synthetic RX rows");
    const auto liveOut=dir.filePath(QStringLiteral("实际菜单 快照.csv"));
    const bool observe=qEnvironmentVariableIsSet("RADARDESK_TEST_LIVE_CSV_WATCH");
    QProcess child; QByteArray seen; bool ready=!observe;
    if(observe) {
        auto helper=QDir(QCoreApplication::applicationDirPath()).filePath("live_csv_atomic_tests");
#ifdef Q_OS_WIN
        helper+=QStringLiteral(".exe");
#endif
        child.start(helper,{"--observe",liveOut});QElapsedTimer watch;watch.start();
        while(watch.elapsed()<15000 && !seen.contains("READY")) {
            child.waitForReadyRead(100);seen+=child.readAllStandardOutput();
            if(child.state()==QProcess::NotRunning)break;
        }
        ready=seen.contains("READY");
    }
    const auto picked=liveMenu(live,liveOut);
    const auto liveBytes=read(liveOut);
    const auto contentHash=QCryptographicHash::hash(liveBytes,QCryptographicHash::Sha256);
    check(picked.picker && picked.selected && !picked.error && liveBytes.count("\r\n")==25001 &&
          liveBytes.contains("\r\n1001,") && !liveBytes.contains("\r\n1000,") && liveBytes.contains("\r\n26000,") &&
          live.statusBar()->currentMessage().contains(QStringLiteral("导出完成")),
          "real live Session menu and save picker export exactly the retained window, not all original history");
    if(observe) {
        const bool finished=child.state()==QProcess::NotRunning || child.waitForFinished(30000);
        if(!finished){child.kill();child.waitForFinished(5000);}
        seen+=child.readAllStandardOutput();qInfo().noquote()<<seen.trimmed();
        check(ready && finished && child.exitStatus()==QProcess::NormalExit && child.exitCode()==0 &&
              seen.contains("FULL_BYTES "+contentHash.toHex()),
              "separate process reading first published actual live-menu CSV saw complete final bytes");
    }
    const auto liveExisting=liveMenu(live,liveOut);
    const auto skipped=dir.filePath("live-cancel.csv");const auto liveCancel=liveMenu(live,skipped,true);
    check(liveExisting.picker && liveExisting.selected && liveExisting.error && hashFile(liveOut)==contentHash &&
          liveCancel.picker && !liveCancel.error && !QFileInfo::exists(skipped) && noStages() &&
          !live.hub()->replayMode() && !live.hub()->txArmed() && !live.hub()->externalCanActive() &&
          hashFile(original)==before,
          "real collision raises a useful warning, picker cancel does not publish, originals and idle devices unchanged");
    return failures ? 1 : 0;
}
} // namespace rd
