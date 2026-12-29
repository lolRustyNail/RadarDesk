// SPDX-License-Identifier: MIT
#pragma once
#include "app/mainwindow.h"
#include "tests/bookmark_identity_fixture.h"
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMenuBar>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QDebug>
namespace rd::csv_source_gate_audit {
inline bool run() {
    namespace fx=bookmark_identity_fixture;
    int checks=0,fails=0;
    const auto check=[&](bool v,const char *name) {
        ++checks;if(!v)++fails;qInfo().noquote()<<(v?"PASS":"FAIL")<<"CSV source gate:"<<name;return v;
    };
    const auto wait=[&](auto pred,int ms=5000) {
        QElapsedTimer t;t.start();
        while(!pred() && t.elapsed()<ms){qApp->processEvents();QThread::msleep(2);}
        return pred();
    };
    QTemporaryDir dir; QString error;
    const auto path=dir.filePath("original.jsonl"), parked=dir.filePath("moved-original.jsonl"), single=dir.filePath("one.jsonl");
    const auto orig=fx::sample(false,false);
    auto lines=orig.split('\n');const auto oneBody=lines[1]+'\n';
    auto foot=QJsonDocument::fromJson(lines[4]).object();foot["count"]="1";
    foot["sha256"]=QString::fromLatin1(QCryptographicHash::hash(oneBody,QCryptographicHash::Sha256).toHex());
    if(!check(dir.isValid() && fx::put(path,orig) && fx::put(single,lines[0]+'\n'+oneBody+fx::line(foot)),
              "create isolated read-only replay fixtures, one static and one playable"))return false;
    MainWindow w(nullptr,false,false);w.resize(1440,760);w.show();qApp->processEvents();
    auto *strip=w.findChild<QWidget*>("replayTransport");auto *button=w.findChild<QPushButton*>("exportCsv");
    auto *more=w.findChild<QToolButton*>("replayMore");auto *compact=w.findChild<QAction*>("replayExportCsvMenu");
    auto *play=w.findChild<QPushButton*>("replayPlayPause");
    const auto sessionAction=[](MainWindow &win)->QAction* {
        for(auto *top:win.menuBar()->actions()) {
            if(!top->menu() || top->text().remove('&')!=QStringLiteral("会话"))continue;
            for(auto *a:top->menu()->actions()) if(a->text()==QStringLiteral("导出 CSV…"))return a;
        }
        return nullptr;
    };
    auto *session=sessionAction(w);
    if(!check(strip && button && more && more->menu() && compact && play && session,"actual workbench, Session menu and both transport presentations"))return false;
    // Count and dismiss any picker opened by an action. No alternate file is accepted.
    auto pickerCount=[&](auto action) {
        int visits=0;QTimer t;t.setInterval(5);
        QObject::connect(&t,&QTimer::timeout,&w,[&] {
            if(auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){++visits;d->reject();}
            else if(auto *m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))m->accept();
        });
        t.start();action();t.stop();return visits;
    };
    const auto saveFromSession=[&](const QString &target) {
        bool accepted=false,failed=false;QTimer poll;poll.setInterval(5);
        QObject::connect(&poll,&QTimer::timeout,&w,[&] {
            if(auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());d && !accepted) {
                d->setDirectory(QFileInfo(target).absolutePath());
                auto *edit=d->findChild<QLineEdit*>("fileNameEdit");
                if(!edit){failed=true;d->reject();return;}
                edit->setFocus();edit->setText(QFileInfo(target).fileName());
                const auto chosen=d->selectedFiles();
                accepted=chosen.size()==1 && QFileInfo(chosen.first()).absoluteFilePath()==QFileInfo(target).absoluteFilePath();
                if(accepted)QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);else{failed=true;d->reject();}
            } else if(auto *m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){failed=true;m->accept();}
        });
        poll.start();session->trigger();poll.stop();
        return accepted && !failed && QFileInfo::exists(target);
    };
    check(!w.hub()->replayMode() && session->isEnabled() && pickerCount([&]{session->trigger();})==1,
          "empty but valid live workspace still offers the bounded snapshot picker");
    if(!check(w.openReplayAt(path,&error) && w.hub()->replayArchive() && button->isVisible() &&
              button->isEnabled() && session->isEnabled() && compact->isEnabled() && play->isEnabled(),
              "verified nonstatic archive enables wide, compact and Session exports")) return false;
    // A user can move a selected local recording outside the application.
    // Real playback encounters the changed path and invalidates only this replay.
    if(!check(QFile::rename(path,parked),"move only our disposable recording")) return false;
    play->click();
    if(!check(wait([&]{return w.hub()->replayMode() && !w.hub()->replayArchive();}) &&
              fx::bytes(parked)==orig,"real Play action observes unavailability; source bytes remain untouched"))return false;
    qApp->processEvents();
    check(button->isVisible() && !button->isEnabled() && !session->isEnabled() && !compact->isEnabled(),
          "lost archive disables wide export, Session menu export and compact action together");
    const auto dirName=qEnvironmentVariable("RADARDESK_TEST_CSV_GATE_SCREEN_DIR");
    if(!dirName.isEmpty()){QDir().mkpath(dirName);check(w.grab().save(QDir(dirName).filePath("lost-source-wide.png")),"actual lost-source wide screenshot");}
    check(pickerCount([&]{button->click();session->trigger();})==0,
          "disabled real button and Session action cannot open a misleading save dialog");
    // A callback delivered after source invalidation must also reject independently
    // of the menu presentation and before opening a target picker.
    w.statusBar()->clearMessage();
    check(pickerCount([&]{QMetaObject::invokeMethod(button,"clicked",Qt::DirectConnection,Q_ARG(bool,false));})==0 &&
          w.statusBar()->currentMessage().contains(QStringLiteral("失效")),
          "stale delivery rejected by the handler itself before choosing any file");
    strip->setMaximumWidth(420);w.resize(900,520);qApp->processEvents();
    if(check(wait([&]{return more->isVisible();}),"real compact transport available at narrow width")) {
        more->menu()->popup(more->mapToGlobal(QPoint(0,more->height())));qApp->processEvents();
        check(more->menu()->isVisible() && more->menu()->actions().contains(compact) && !compact->isEnabled(),
              "actual opened More menu keeps unavailable CSV disabled without disabling other information");
        if(!dirName.isEmpty())check(more->menu()->grab().save(QDir(dirName).filePath("lost-source-more.png")),"actual compact menu screenshot");
        more->menu()->hide();qApp->processEvents();
    }
    if(!check(QFile::rename(parked,path) && fx::bytes(path)==orig,"restore same source bytes without automatic reopening"))return false;
    check(!button->isEnabled() && !session->isEnabled(),"restoring the path alone does not claim that it was revalidated");
    check(w.openReplayAt(path,&error) && w.hub()->replayArchive() && button->isEnabled() && compact->isEnabled() && session->isEnabled(),
          "explicit strict reopen restores all three actions");
    check(w.openReplayAt(single,&error) && w.hub()->replayDurationNs()==0 && !play->isEnabled() &&
          button->isEnabled() && compact->isEnabled() && session->isEnabled() &&
          pickerCount([&]{session->trigger();})==1,"valid static observation can export even though playback is unavailable");
    const auto staticCsv=dir.filePath("verified-static.csv");
    check(saveFromSession(staticCsv) && fx::bytes(staticCsv).startsWith("seq,mono_ns,") &&
          fx::bytes(staticCsv).count("\r\n")==2 && fx::bytes(staticCsv).contains("\r\n1,"),
          "actual static observation save publishes its one real row and header");
    w.hub()->leaveReplay();qApp->processEvents();
    check(!w.hub()->replayMode() && !strip->isVisible() && session->isEnabled() && !compact->isEnabled() &&
          pickerCount([&]{session->trigger();})==1 && !w.hub()->externalCanActive() && !w.hub()->txArmed() && fx::bytes(path)==orig,
          "explicit return to live restores Session action, never stale transport or physical TX");
    w.hub()->setMockAllowed(true);RawEvent rx;rx.channel="CAN0";rx.can.id=0x411;rx.can.data=QByteArray::fromHex("41");
    rx.note="synthetic live CSV source";w.hub()->injectMock(rx);
    const auto liveCsv=dir.filePath("live-only.csv");
    check(saveFromSession(liveCsv) && fx::bytes(liveCsv).contains("synthetic live CSV source") &&
          fx::bytes(liveCsv).count("\r\n")==2 && !w.hub()->externalCanActive() && !w.hub()->txArmed(),
          "actual post-replay live save exports the new synthetic RX source only, not the old archive");
    // The alternate demo layout constructs a different Session menu.
    MainWindow demo(nullptr,false,true);auto *demoSession=sessionAction(demo);
    if(check(demoSession && demo.openReplayAt(single,&error) && demoSession->isEnabled(),"alternate layout's static observation remains exportable")) {
        const auto a=demo.hub()->replayArchive();
        demo.hub()->rejectPreparedReplayRead(a,QStringLiteral("fixture unavailable"));qApp->processEvents();
        check(!demoSession->isEnabled(),"the alternate Session menu respects the same unavailable state");
    }
    qInfo()<<"CSV_SOURCE_GATE"<<checks<<"checks"<<fails<<"failures";return fails==0;
}
} // namespace rd::csv_source_gate_audit
