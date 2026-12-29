// SPDX-License-Identifier: MIT
#include "app/fault_window_async_audit.h"
#include "app/mainwindow.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileDialog>
#include <QLineEdit>
#include <QJsonDocument>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QPixmap>
#include <QPointer>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <algorithm>

namespace rd {
namespace {
namespace af = archive_find_fixture;
namespace fx = bookmark_identity_fixture;
constexpr qint64 Anchor = 4000000000LL;
bool writeDense(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    const auto header = af::line({{"schema", 2}, {"source", "mock"}, {"type", "radardesk"}});
    if (file.write(header) != header.size()) return false;
    QCryptographicHash sum(QCryptographicHash::Sha256);
    for (int i = 0; i < af::Count; ++i) {
        auto row = af::event(i);
        const auto stamp = QString::number(qint64(i) * 200000);
        row["monoNs"] = stamp;
        row["captureMonoNs"] = stamp;
        const auto bytes = af::line(row);
        if (file.write(bytes) != bytes.size()) return false;
        sum.addData(bytes);
    }
    const auto footer = af::line({{"type", "footer"}, {"count", QString::number(af::Count)}, {"dropped", "0"},
                                 {"sha256", QString::fromLatin1(sum.result().toHex())}});
    return file.write(footer) == footer.size() && file.flush();
}
enum class Mode { Save, CancelAtStart, MenuCancel, DialogCancel, Scene, Collision, Change, Close, PickerCancel, PickerScene };
struct Result {
    bool picker{}, chosen{}, begun{}, saved{}, cancelled{}, warning{}, action{}, responsive{}, noFinalAtAction{},
         updaterBlocked{}, competingBlocked{}, competingFile{}, lateCancel{}, dialogSeen{}, nonmodal{}, timedOut{},
         shortDone{}, screenshot{}, newSourceInstalled{};
    int heartbeats{};
    qint64 elapsed{}, maxGap{}, cancelAt{};
};
QAction *sessionAction(MainWindow &w, const QString &label) {
    for (auto *top : w.menuBar()->actions()) if (top->menu() && top->text().remove('&') == QStringLiteral("会话"))
        for (auto *a : top->menu()->actions()) if (a->text().contains(label)) return a;
    return nullptr;
}
Result exercise(MainWindow &w, const QString &out, const QString &source, Mode mode, const QString &shot = {}, const std::function<void()> &during = {}) {
    Result r;
    auto *entry = sessionAction(w, QStringLiteral("故障片段"));
    auto *cancel = sessionAction(w,QStringLiteral("取消片段导出"));
    if (!entry) {
        qCritical()<<"missing actual Session action";
        for(auto *a:w.menuBar()->actions())if(a->menu())for(auto *b:a->menu()->actions())if(b->text().contains(QStringLiteral("片段")))qCritical()<<a->text()<<b->text();
        return r;
    }
    QObject scope;
    QElapsedTimer elapsed;
    QTimer poll;
    poll.setInterval(5); poll.setTimerType(Qt::PreciseTimer);
    qint64 previous = 0;
    const auto act = [&] {
        if (r.action || !r.begun || r.saved || r.cancelled) return;
        r.responsive = true;
        r.noFinalAtAction = !QFileInfo::exists(out);
        r.cancelAt = elapsed.elapsed();
        if (!w.property("faultWindowInProgress").toBool()) return;
        if (during) during(); // actual GUI tick in the outstanding private transaction
        if (mode == Mode::MenuCancel) {
            r.action = cancel && cancel->isVisible() && cancel->isEnabled();
            if (r.action) cancel->trigger();
        } else if (mode == Mode::Scene) {
            r.action = true;
            w.hub()->leaveReplay();
            r.updaterBlocked = !w.updateInstallIdle();
            entry->trigger();
            auto *csv = sessionAction(w, QStringLiteral("导出 CSV"));
            auto *recover = sessionAction(w, QStringLiteral("恢复中断记录"));
            if (csv) csv->trigger();
            if (recover) recover->trigger();
            r.competingBlocked = csv && recover && !QApplication::activeModalWidget();
            QString why;
            r.newSourceInstalled = w.openReplayAt(source,&why) &&
                EventHub::replayFilePath(w.hub()->replayArchive()) == QFileInfo(source).absoluteFilePath();
        } else if (mode == Mode::Collision) {
            QFile other(out);
            r.action = true;
            r.competingFile = other.open(QIODevice::WriteOnly|QIODevice::NewOnly) &&
                              other.write("other-owner")==11 && other.flush();
        } else if (mode == Mode::Change) {
            r.action = af::corruptFirstBlock(source); // disposable synthetic copy only
        } else if (mode == Mode::Close) {
            r.action = w.close();
        }
    };
    QObject::connect(w.statusBar(), &QStatusBar::messageChanged, &scope, [&](const QString &message) {
        if (!r.begun && message.contains(QStringLiteral("正在导出可用原始故障片段"))) {
            r.begun = true; elapsed.start();
            if (mode==Mode::CancelAtStart && cancel && cancel->isVisible()) {
                r.action=true;
                cancel->trigger(); // direct observer before worker startup
            } else {
                QTimer::singleShot(0, &scope, act);
            }
        }
        if (r.begun && message.contains(QStringLiteral("故障片段已写入"))) {
            r.saved = true; r.elapsed = elapsed.elapsed();
            r.maxGap = qMax(r.maxGap,r.elapsed-previous); // include final blocked interval, also when zero ticks fired
            // Cancellation after the commit must not retract a successful file or report a failure.
            if (mode == Mode::Save && cancel && cancel->isVisible()) { cancel->trigger(); r.lateCancel = true; }
        }
        if (r.begun && message.contains(QStringLiteral("已取消故障片段"))) {
            r.cancelled = true; r.elapsed = elapsed.elapsed();
        }
    });
    QObject::connect(&poll, &QTimer::timeout, &scope, [&] {
        if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            r.warning |= m->windowTitle() == QStringLiteral("原始片段导出失败");
            m->accept(); return;
        }
        if (auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()); d && !r.picker) {
            r.picker = d->windowTitle().contains(QStringLiteral("故障片段"));
            if (!r.picker || mode == Mode::PickerCancel) {d->reject(); return;}
            if (mode == Mode::PickerScene) {w.hub()->leaveReplay(); return;}
            d->setDirectory(QFileInfo(out).absolutePath());
            auto *edit = d->findChild<QLineEdit *>("fileNameEdit");
            if (!edit) {d->reject();return;}
            edit->setFocus();
            edit->setText(QFileInfo(out).fileName());
            const auto paths = d->selectedFiles();
            r.chosen = paths.size()==1 && QFileInfo(paths.first()).absoluteFilePath()==QFileInfo(out).absoluteFilePath();
            if (r.chosen) QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);
            else d->reject();
            return;
        }
        if (!r.begun || r.saved || r.cancelled) return;
        ++r.heartbeats;
        const qint64 now = elapsed.elapsed();
        r.maxGap = qMax(r.maxGap, now-previous); previous=now;
        for (auto *top : QApplication::topLevelWidgets()) {
            if (top->objectName()!="faultWindowProgress" || !top->isVisible()) continue;
            r.dialogSeen = true;
            r.nonmodal = top->windowModality()==Qt::NonModal && w.isEnabled();
            if (mode!=Mode::DialogCancel || r.action) continue;
            auto *b = top->findChild<QPushButton *>("cancelFaultWindow");
            if (b && b->isEnabled() && b->isVisible()) {
                if (!shot.isEmpty()) r.screenshot = top->grab().save(shot);
                r.cancelAt = elapsed.elapsed(); r.noFinalAtAction = !QFileInfo::exists(out);
                r.action = true; b->click();
            }
        }
    });
    // Even the old blocking picker must eventually close on a failed assertion;
    // never leave CI stuck on a modal dialog opened by a regressed command.
    QTimer watchdog;
    watchdog.setInterval(6000);
    QObject::connect(&watchdog, &QTimer::timeout, &scope, [&] {
        r.timedOut = true;
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) d->reject();
    });
    watchdog.start();
    poll.start();
    entry->trigger();
    // The old version deferred its blocking write with a zero-timer. Drive it
    // too so this same UI audit can expose the baseline rather than skip it.
    if (r.begun && !r.saved && !r.cancelled && !r.warning && w.isVisible() &&
        mode!=Mode::Scene && mode!=Mode::Close) {
        QElapsedTimer wait; wait.start();
        while (!r.saved && !r.cancelled && !r.warning && wait.elapsed()<5000) {
            QApplication::processEvents(); QThread::msleep(1);
        }
        r.timedOut = wait.elapsed()>=5000;
    }
    poll.stop(); watchdog.stop();
    r.shortDone = !qApp->property("radarReplayFaultFileActive").toBool() && !w.property("faultWindowInProgress").toBool() && (!cancel || !cancel->isVisible());
    qInfo()<<"FAULT GUI scenario"<<int(mode)<<"picker/chosen/begun/saved/cancelled/warning/action/timeout"<<r.picker<<r.chosen<<r.begun<<r.saved<<r.cancelled<<r.warning<<r.action<<r.timedOut;
    return r;
}
// Deleting an owner is stronger than merely hiding it while the nested
// worker loop runs. The surviving window must see the global cleanup gate.
bool destroyOwnerDuringWrite(MainWindow &survivor, const QString &source, const QString &target) {
    survivor.hub()->leaveReplay();
    QPointer<MainWindow> victim = new MainWindow(nullptr,false,false);
    victim->setAttribute(Qt::WA_DeleteOnClose);
    victim->show();
    QString why;
    if (!victim->openReplayAt(source,&why)) {delete victim.data();return false;}
    victim->hub()->seekReplay(Anchor);
    const auto rows = victim->hub()->snapshot();
    const auto found = std::find_if(rows.cbegin(),rows.cend(),[](const RawEvent &e){return e.monoNs==Anchor;});
    if (found==rows.cend() || !QMetaObject::invokeMethod(victim,"chooseEvent",Qt::DirectConnection,Q_ARG(quint64,found->seq))) {
        delete victim.data();return false;
    }
    QAction *entry=sessionAction(*victim,QStringLiteral("故障片段"));
    if (!entry) {delete victim.data();return false;}
    QObject scope;
    bool chosen=false, began=false, guardedDuringDestruction=false;
    QObject::connect(victim,&QObject::destroyed,&scope,[&] {
        guardedDuringDestruction = qApp->property("radarReplayFaultFileActive").toBool() &&
                                   !survivor.updateInstallIdle() && !QFileInfo::exists(target);
    });
    QObject::connect(victim->statusBar(),&QStatusBar::messageChanged,&scope,[&](const QString &message) {
        if (began || !message.contains(QStringLiteral("正在导出可用原始故障片段"))) return;
        began=true;
        QTimer::singleShot(0,&scope,[&] {
            if (!victim) return;
            victim->close();
            if (victim) QApplication::sendPostedEvents(victim.data(),QEvent::DeferredDelete);
        });
    });
    QTimer choose;
    choose.setInterval(5);
    QObject::connect(&choose,&QTimer::timeout,&scope,[&] {
        auto *d=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!d || chosen) return;
        d->setDirectory(QFileInfo(target).absolutePath());
        auto *e=d->findChild<QLineEdit *>("fileNameEdit");
        if (!e) {d->reject();return;}
        e->setFocus();
        e->setText(QFileInfo(target).fileName());
        chosen=d->selectedFiles().size()==1 && QFileInfo(d->selectedFiles().first()).absoluteFilePath()==QFileInfo(target).absoluteFilePath();
        if (chosen) QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);
        else d->reject();
    });
    choose.start();
    entry->trigger(); // QAction may have been destroyed; do not dereference it afterwards
    choose.stop();
    const bool ok=chosen&&began&&!victim&&guardedDuringDestruction&&
                  !qApp->property("radarReplayFaultFileActive").toBool()&&!QFileInfo::exists(target);
    if (victim) delete victim.data();
    return ok;
}
} // namespace

// Exercise the shared production workbench in the *existing* replay, not a
// separately prepared source or time-only seek. This helper is audit-only.
bool auditFaultSliceOnCurrentCursor(MainWindow &w, const QString &source, const QString &target,
                                    qint64 center, const std::function<bool()> &callerState, QString *why) {
    const auto bad = [&](const char *reason) {
        if (why) *why=QString::fromLatin1(reason);
        qWarning()<<"Combined fault-window audit:"<<reason;
        return false;
    };
    auto *hub=w.hub();
    const auto archive=hub->replayArchive();
    const auto srcHash=fx::sha(source);
    const auto index=hub->replayCursorIndex(), selected=w.selectedSeq();
    const auto pos=hub->replayPositionNs();
    const bool confirmed=hub->replayCursorIndexConfirmed();
    const auto state=[&] {
        return hub->replayArchive()==archive && hub->replayMode() && hub->replayCursorIndex()==index &&
            hub->replayPositionNs()==pos && hub->replayCursorIndexConfirmed()==confirmed &&
            w.selectedSeq()==selected && !hub->externalCanActive() && !hub->txArmed() && !hub->recording() &&
            !w.updateInstallIdle() && callerState();
    };
    const auto initial = hub->snapshot();
    const auto retained=hub->retainedEventTime(selected);
    if (!archive || srcHash.isEmpty() || srcHash!=EventHub::replayFileSha256(archive) || initial.isEmpty() ||
        (selected ? (!retained || *retained!=center) : initial.last().monoNs!=center) ||
        QFileInfo::exists(target) || !state()) return bad("initial UI/archive/anchor mismatch");
    bool during=false, pinned=false;
    const auto r=exercise(w,target,source,Mode::Save,{},[&]{
        during=true; pinned=state() && w.property("faultWindowInProgress").toBool() &&
            qApp->property("radarReplayFaultFileActive").toBool() && !QFileInfo::exists(target);
    });
    if (!r.picker||!r.chosen||!r.begun||!r.saved||r.cancelled||r.warning||r.timedOut||!r.shortDone||
        !r.lateCancel||!during||!pinned||!state()||fx::sha(source)!=srcHash)
        return bad("actual save did not preserve the current source, ordinal, selected event, or transaction gates");

    // Independent oracle for these controlled schema2 fixtures. All selected
    // original line bytes must match, not just counts or a destination footer.
    const qint64 lo=qMax<qint64>(0,center-5000000000LL), hi=center+3000000000LL;
    struct Rows {qint64 count=0,first=-1,last=-1;QByteArray digest;QJsonObject header;};
    const auto scan=[&](const QString &p, bool original, Rows &result) {
        QFile f(p); if(!f.open(QIODevice::ReadOnly))return false;
        result.header=QJsonDocument::fromJson(f.readLine()).object();
        if(result.header["schema"].toInt()!=2 || result.header["type"]!="radardesk")return false;
        QCryptographicHash h(QCryptographicHash::Sha256);bool footer=false;
        while(!f.atEnd()){
            const auto line=f.readLine();QJsonParseError error;
            const auto e=QJsonDocument::fromJson(line,&error).object();
            if(error.error!=QJsonParseError::NoError||footer)return false;
            if(e["type"]=="footer"){footer=true;continue;}
            if(e["type"]!="event")return false;
            bool ok=false;const auto ns=e["monoNs"].toString().toLongLong(&ok);
            if(!ok||ns<0)return false;
            if(ns<lo||ns>hi){if(!original)return false;continue;}
            if(!result.count)result.first=ns;
            result.last=ns;++result.count;h.addData(line);
        }
        result.digest=h.result();
        return footer&&result.count>0;
    };
    Rows src,dst;EventHub independent;QString problem;
    if(!scan(source,true,src)||!scan(target,false,dst)||!independent.loadReplay(target,&problem) ||
       independent.replayArchiveEventCount()!=quint64(dst.count) || src.count!=dst.count ||
       src.digest!=dst.digest || src.first!=dst.first || src.last!=dst.last) return bad("saved range/line bytes/strict replay mismatch");
    const auto cfg=dst.header["config"].toObject();
    if (cfg["centerMonoNs"].toString()!=QString::number(center) ||
        cfg["requestedStartNs"].toString()!=QString::number(lo)||cfg["requestedEndNs"].toString()!=QString::number(hi)||
        cfg["actualFirstEventNs"].toString()!=QString::number(src.first)||cfg["actualLastEventNs"].toString()!=QString::number(src.last)||
        cfg["sourceSha256"].toString().toLatin1()!=srcHash.toHex()||!state()||fx::sha(source)!=srcHash)
        return bad("derived window metadata, source identity, or final GUI state changed");
    qInfo()<<"COMBINED FAULT source rows in requested range"<<src.count<<"selected seq"<<selected
           <<"unchanged cursor ordinal"<<index<<"position ns"<<pos<<"confirmed"<<confirmed;
    return true;
}

int runFaultWindowAsyncAudit(MainWindow &w, const QString &captureDir) {
    QApplication::setQuitOnLastWindowClosed(false);
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
    const auto src = dir.filePath("dense.jsonl"), tiny = dir.filePath("tiny.jsonl");
    if (!writeDense(src) || !fx::put(tiny,fx::sample(false,false))) return 2;
    const auto initial = fx::sha(src);
    int checks=0, failed=0;
    const auto check = [&](bool ok,const char *why) { ++checks;if (!ok) {++failed;qCritical()<<"FAULT GUI FAIL"<<why;} };
    const auto clean = [&]{return QDir(dir.path()).entryList({".radardesk-fault-*.part"},QDir::Files|QDir::Hidden).isEmpty();};
    const auto open = [&](const QString &path, qint64 center) {
        QString why;
        if (!w.openReplayAt(path,&why)) {qCritical()<<why;return false;}
        w.hub()->seekReplay(center);
        const auto events=w.hub()->snapshot();
        const auto it=std::find_if(events.cbegin(),events.cend(),[&](const RawEvent &e){return e.monoNs==center;});
        return it!=events.cend() && QMetaObject::invokeMethod(&w,"chooseEvent",Qt::DirectConnection,Q_ARG(quint64,it->seq))
               && w.selectedSeq()==it->seq && !w.hub()->txArmed() && !w.hub()->externalCanActive();
    };
    const auto validRows=[&](const QString &path, quint64 count) {
        EventHub reader;QString why;
        return reader.loadReplay(path,&why) && reader.replayArchiveEventCount()==count;
    };
    w.show(); QApplication::processEvents();
    if (!open(tiny,1000000)) return 2;
    const auto tinyOut=dir.filePath("tiny-out.jsonl");
    auto r=exercise(w,tinyOut,tiny,Mode::Save);
    check(r.picker&&r.chosen&&r.saved&&!r.cancelled&&r.shortDone&&validRows(tinyOut,3),"tiny result genuine, source selection and transaction unwind");
    check(!r.dialogSeen || r.elapsed>=90, "quick output is not forced to flash a progress dialog");
    if (!open(src,Anchor)) return 2;
    const auto complete=dir.filePath("complete.jsonl");
    r=exercise(w,complete,src,Mode::Save);
    qInfo()<<"FAULT GUI actual committed rows"<<af::Count<<"ms"<<r.elapsed<<"real event loop heartbeats"<<r.heartbeats<<"max observed gap ms"<<r.maxGap;
    check(r.picker&&r.chosen&&r.saved&&!r.cancelled&&!r.warning&&r.shortDone&&validRows(complete,af::Count),"dense result strict and complete");
    check(r.heartbeats>0 && r.responsive && r.noFinalAtAction, "GUI processes user work before any final path exists");
    check(r.lateCancel && w.statusBar()->currentMessage().contains(QStringLiteral("故障片段已写入")),"late cancellation does not claim an already published file was cancelled");
    const auto immediate=dir.filePath("before-worker.jsonl");
    r=exercise(w,immediate,src,Mode::CancelAtStart);
    check(r.action&&r.cancelled&&!r.saved&&r.shortDone&&!QFileInfo::exists(immediate)&&clean(),"cancel during start notification wins before any worker or file");
    const auto before=dir.filePath("menu-cancel.jsonl");
    r=exercise(w,before,src,Mode::MenuCancel);
    qInfo()<<"FAULT GUI early Session cancel dispatched ms"<<r.cancelAt<<"rollback finished ms"<<r.elapsed;
    check(r.picker&&r.chosen&&r.action&&r.cancelled&&!r.saved&&r.shortDone&&r.noFinalAtAction&&!QFileInfo::exists(before)&&clean(),"actual early Session cancel, no publication or residue");
    const auto later=dir.filePath("dialog-cancel.jsonl");
    QString shot;
    if (!captureDir.isEmpty() && QDir().mkpath(captureDir)) shot=QDir(captureDir).filePath("offline-fault-export-progress.png");
    r=exercise(w,later,src,Mode::DialogCancel,shot);
    qInfo()<<"FAULT GUI progress visible"<<r.dialogSeen<<"clicked ms"<<r.cancelAt<<"outcome ms"<<r.elapsed;
    // A machine can finish before the delayed window is needed. It must still
    // keep the genuine early menu cancellation above available. Do not turn speed into a flaky failure.
    check(r.dialogSeen ? (r.nonmodal&&r.action&&r.cancelled&&!r.saved&&r.noFinalAtAction&&!QFileInfo::exists(later)&&
                          (shot.isEmpty()||r.screenshot)) : (r.saved&&validRows(later,af::Count)),
          "visible nonmodal progress is really cancellable; a legitimately quick completed file is fully valid");
    const auto other=dir.filePath("winner.jsonl");
    r=exercise(w,other,src,Mode::Collision);
    check(r.competingFile&&r.warning&&!r.saved&&!r.cancelled&&r.shortDone&&fx::bytes(other)=="other-owner"&&clean(),"destination race wins without replacement or false success");
    const auto switched=dir.filePath("switched.jsonl");
    r=exercise(w,switched,tiny,Mode::Scene);
    check(r.action&&r.updaterBlocked&&r.competingBlocked&&r.newSourceInstalled&&r.cancelled&&!r.saved&&r.shortDone&&clean()&&!QFileInfo::exists(switched),
          "leaving replay stops publisher; update/other file requests blocked until stage cleanup");
    if (!open(src,Anchor)) return 2;
    const auto pick=dir.filePath("picker.jsonl");
    r=exercise(w,pick,src,Mode::PickerCancel);
    check(r.picker&&!r.begun&&r.shortDone&&!QFileInfo::exists(pick)&&clean(),"picker cancel never enters writing");
    r=exercise(w,pick,src,Mode::PickerScene);
    check(r.picker&&!r.begun&&r.shortDone&&!QFileInfo::exists(pick)&&clean(),"switch in picker closes old request");
    const auto disposable=dir.filePath("source-copy.jsonl"), reject=dir.filePath("invalid.jsonl");
    if (!QFile::copy(src,disposable)||!open(disposable,Anchor)) return 2;
    r=exercise(w,reject,disposable,Mode::Change);
    check(r.action&&r.warning&&!r.saved&&!r.cancelled&&r.shortDone&&!QFileInfo::exists(reject)&&clean(),"body-only same-size/mtime source edit cannot publish");
    if (!open(src,Anchor)) return 2;
    const auto closing=dir.filePath("closing.jsonl");
    r=exercise(w,closing,src,Mode::Close);
    check(r.action&&!w.isVisible()&&r.shortDone&&!r.saved&&!QFileInfo::exists(closing)&&clean(),"closing real window cancels outstanding stage before cleanup");
    check(destroyOwnerDuringWrite(w,src,dir.filePath("destroyed.jsonl"))&&clean(),"actual owner deletion: global install gate outlives worker and stage; surviving window untouched");
    check(fx::sha(src)==initial && !w.hub()->externalCanActive() && !w.hub()->txArmed(),"original source byte exact; hardware/TX remain inactive");
    qInfo()<<"FAULT WINDOW GUI"<<(checks-failed)<<"/"<<checks;
    return failed?1:0;
}
} // namespace rd
