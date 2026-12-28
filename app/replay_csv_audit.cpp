// SPDX-License-Identifier: MIT
#include "app/replay_csv_audit.h"
#include "app/mainwindow.h"
#include "tests/archive_find_fixture.h"
#include "tests/replay_csv_fixture.h"
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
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
Result exercise(MainWindow &w, const QString &target, const QString &source, Action action) {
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
            w.hub()->leaveReplay(); // external navigation; a stale completion must never publish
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
} // namespace
int runReplayCsvAudit(MainWindow &w) {
    using namespace archive_find_fixture;
    qApp->setProperty("radarTestMode", true);
    qApp->setQuitOnLastWindowClosed(false);
    w.show();
    QTemporaryDir dir;
    const auto original = dir.filePath(QStringLiteral("初始 合成记录.jsonl"));
    if (!dir.isValid() || !writeMixed(original))
        return 1;
    const auto before = hashFile(original);
    QString why;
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
    const auto switched = exercise(w, switchedOut, original, Action::SwitchScene);
    check(switched.action && !switched.error && !w.hub()->replayMode() && !QFileInfo::exists(switchedOut) &&
              noStages(),
          "switching session during export cannot publish a stale file");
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
    if (!replay_csv_fixture::writeAsc(asc) || !w.openReplayAt(asc, &why)) {
        qCritical() << why;
        return 1;
    }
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
    return failures ? 1 : 0;
}
} // namespace rd
