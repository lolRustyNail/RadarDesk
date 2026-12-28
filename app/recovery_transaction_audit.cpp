// SPDX-License-Identifier: MIT
#include "app/recovery_transaction_audit.h"
#include "app/mainwindow.h"
#include "tests/archive_find_fixture.h"
#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QPointer>
#include <QFileDialog>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

namespace rd {
namespace {
enum class Case { Save, Cancel, Collision, ReplaceAtPicker, Switch, Close, Delete };
struct Seen {
    bool source=false, target=false, progress=false, responsive=false, privateTarget=false, acted=false,
         success=false, warning=false, updateBlocked=false;
    bool timeout=false;
    QString notice;
    int ticks=0;
};
bool writeInterrupted(const QString &path,int count) {
    using namespace archive_find_fixture;
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly|QIODevice::NewOnly))return false;
    const auto header=line({{"type","radardesk"},{"schema",2},{"source","mock"}});
    if(f.write(header)!=header.size())return false;
    for(int i=0;i<count;++i){const auto bytes=line(event(i));if(f.write(bytes)!=bytes.size())return false;}
    return f.write("{unfinished")==11 && f.flush();
}
Seen exercise(MainWindow *w,Case op,const QString &source,const QString &target,const QString &complete) {
    Seen seen;
    QAction *action=nullptr;
    for(auto *a:w->findChildren<QAction*>())
        if(a->text().contains(QStringLiteral("恢复中断记录"))) {action=a;break;}
    if(!action || !action->isEnabled())return seen;
    QPointer<MainWindow> owner(w);
    QTimer poll, watchdog;poll.setInterval(5);
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog,&QTimer::timeout,&watchdog,[&]{
        seen.timeout=true;
        qWarning()<<"RECOVERY_UI_TIMEOUT"<<int(op)<<"paths"<<seen.source<<seen.target<<"action"<<seen.acted
                  <<"progress"<<seen.ticks<<"modal"<<(QApplication::activeModalWidget()?QApplication::activeModalWidget()->windowTitle():QString());
        if (auto *d=qobject_cast<QDialog*>(QApplication::activeModalWidget())) d->reject();
        for(auto *top:QApplication::topLevelWidgets())
            if(top->isVisible()&&top->objectName()=="recoverPrefixProgress")
                if(auto *b=top->findChild<QPushButton*>("cancelRecoverPrefix")) b->click();
    });
    watchdog.start(20000);
    qInfo()<<"RECOVERY_UI_BEGIN"<<int(op);
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        if(auto *m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
            seen.notice=m->windowTitle()+": "+m->text();
            qInfo().noquote()<<"RECOVERY_UI_DIALOG"<<int(op)<<seen.notice;
            if(m->windowTitle()==QStringLiteral("恢复前缀已写入独立文件")){
                seen.success=m->text().contains(QStringLiteral("有效连续前缀"))&&
                             m->text().contains(QStringLiteral("遗失数据未知"));
                if(auto *b=m->button(QMessageBox::No))b->click();else m->reject();
            }else{seen.warning=true;m->accept();}
            return;
        }
        if(auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){
            if(!seen.source && d->windowTitle().contains(QStringLiteral("选择中断"))){
                seen.source=true;d->selectFile(source);QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);
            }else if(!seen.target && d->windowTitle().contains(QStringLiteral("另建恢复"))){
                seen.target=true;
                if(op==Case::ReplaceAtPicker) seen.acted=QFile::rename(source,source+".old")&&QFile::copy(source+".old",source);
                d->selectFile(target);QMetaObject::invokeMethod(d,"accept",Qt::QueuedConnection);
            }
            return;
        }
        if(!owner)return;
        QDialog *progress=nullptr;
        for(auto *top:QApplication::topLevelWidgets())
            if(top->isVisible() && top->objectName()=="recoverPrefixProgress")progress=qobject_cast<QDialog*>(top);
        if(!progress)return;
        seen.progress=true;
        seen.responsive |= owner->isEnabled() && progress->windowModality()==Qt::NonModal && !QApplication::activeModalWidget();
        seen.updateBlocked |= owner->property("recoveryInProgress").toBool() && !owner->updateInstallIdle();
        if(!seen.ticks++)seen.privateTarget=!QFileInfo::exists(target);
        if(seen.acted || seen.ticks<2 || op==Case::ReplaceAtPicker)return;
        seen.acted=true;
        switch(op){
        case Case::Save:
            action->trigger();
            seen.acted=owner->statusBar()->currentMessage().contains(QStringLiteral("已有文件任务"));
            break;
        case Case::Cancel:
            if(auto *b=progress->findChild<QPushButton*>("cancelRecoverPrefix"))b->click();else seen.acted=false;
            break;
        case Case::Collision:{
            QFile claimed(target);
            seen.acted=claimed.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&claimed.write("other")==5;break;}
        case Case::Switch:{
            QString why;seen.acted=owner->openReplayAt(complete,&why);break;}
        case Case::Close: seen.acted=owner->close();break;
        case Case::Delete: owner->deleteLater();break;
        default: break;
        }
    });
    poll.start();action->trigger();poll.stop();watchdog.stop();
    qInfo()<<"RECOVERY_UI_END"<<int(op)<<seen.source<<seen.target<<seen.progress<<seen.acted<<seen.success<<seen.warning<<"ticks"<<seen.ticks<<"timeout"<<seen.timeout<<"target"<<QFileInfo(target).isFile()<<QFileInfo(target).size();
    return seen;
}
} // namespace
int runRecoveryTransactionAudit(MainWindow &w) {
    qApp->setQuitOnLastWindowClosed(false);
    qApp->setProperty("radarTestMode",true);
    w.show();
    QTemporaryDir dir;
    const auto input=dir.filePath("中断合成.jsonl"), complete=dir.filePath("valid.jsonl");
    if(!dir.isValid()||!writeInterrupted(input,33017)||!archive_find_fixture::writeMixed(complete))return 1;
    const auto before=archive_find_fixture::hashFile(input);
    int checks=0,failures=0;
    auto check=[&](bool yes,const char *label){++checks;if(!yes){++failures;qCritical()<<"FAIL"<<label;}};
    for(const auto op:{Case::Save,Case::Cancel,Case::Collision,Case::ReplaceAtPicker,Case::Switch,Case::Close,Case::Delete}){
        const auto dst=dir.filePath(QString("out-%1.jsonl").arg(int(op)));
        const auto src=op==Case::ReplaceAtPicker ? dir.filePath("renamed.jsonl") : input;
        if(op==Case::ReplaceAtPicker)check(QFile::copy(input,src),"temporary replaceable source");
        QPointer<MainWindow> other;
        if(op==Case::Close||op==Case::Delete){other=new MainWindow(nullptr,false,true);other->show();}
        const auto saw=exercise(other ? other.data() : &w,op,src,dst,complete);
        check(saw.source&&saw.target&&!saw.timeout,"actual source and new-destination pickers (no watchdog)");
        if(op!=Case::ReplaceAtPicker)
            check(saw.progress&&saw.privateTarget&&saw.responsive&&saw.updateBlocked&&saw.ticks>=2,"responsive nonmodal workbench, no visible partial output or installer handoff");
        check(saw.acted,"real intervention reached");
        if(op==Case::Save){
            QString why;EventHub replay;
            const bool opened=replay.loadReplay(dst,&why);
            if(!saw.success||saw.warning||!opened||replay.totalCount()!=33017)
                qCritical().noquote()<<"RECOVERY_UI_OPEN_DIAGNOSTIC"<<saw.notice<<"loader"<<why<<"rows"<<replay.totalCount()<<"files"<<QDir(dir.path()).entryList(QDir::Files);
            check(saw.success&&!saw.warning&&opened&&replay.totalCount()==33017&&!replay.txArmed(),"completed full prefix admits strict offline replay");
        }else if(op==Case::Collision){
            QFile f(dst);check(!saw.success&&saw.warning&&f.open(QIODevice::ReadOnly)&&f.readAll()=="other","concurrent target protected");
        }else{
            check(!saw.success&&!QFileInfo::exists(dst),"no stale publication or success message");
            if(op==Case::ReplaceAtPicker)check(saw.warning,"replaced source rejection is visible");
        }
        if(op==Case::Switch)check(w.hub()->replayMode()&&w.hub()->totalCount()==archive_find_fixture::Count,"new replay installed, recovery discarded");
        if(op==Case::Delete)check(!other,"deleting workbench unwinds worker safely");
        if(other)delete other.data();
        check(!w.property("recoveryInProgress").toBool()&&!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&
              QDir(dir.path()).entryList({".radardesk-recovery-*"},QDir::Files|QDir::Hidden|QDir::System).isEmpty(),
              "private files cleaned, owner idle, TX locked");
    }
    check(archive_find_fixture::hashFile(input)==before,"original interrupted recording unchanged");
    qInfo()<<"RECOVERY_GUI"<<checks<<"checks"<<failures<<"failures";return failures?1:0;
}
} // namespace rd
