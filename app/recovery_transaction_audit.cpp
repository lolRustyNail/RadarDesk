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
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

namespace rd {
namespace {
enum class Case { Save, Cancel, Collision, ReplaceAtPicker, Switch, Close, Delete, AbandonSource, AbandonTarget, ExistingTarget };
struct Seen {
    bool source=false, target=false, progress=false, responsive=false, privateTarget=false, acted=false,
         success=false, warning=false, updateBlocked=false;
    bool timeout=false, actualSource=false, actualTarget=false;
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
    QPointer<QFileDialog> activePicker;
    QElapsedTimer stable, lastClick;
    bool replacementAttempted=false;
    const auto matches=[](const QString &a,const QString &b){
        if(a.isEmpty()||b.isEmpty())return false;
        const auto normalized=[](const QString &s){return QDir::cleanPath(QFileInfo(QDir::fromNativeSeparators(s)).absoluteFilePath());};
#ifdef Q_OS_WIN
        return normalized(a).compare(normalized(b),Qt::CaseInsensitive)==0;
#else
        return normalized(a)==normalized(b);
#endif
    };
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
                seen.success=m->text().contains(QDir::toNativeSeparators(target))&&
                             m->text().contains(QStringLiteral("有效连续前缀"))&&
                             m->text().contains(QStringLiteral("遗失数据未知"));
                if(auto *b=m->button(QMessageBox::No))b->click();else m->reject();
            }else{seen.warning=true;m->accept();}
            return;
        }
        if(auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){
            const bool saving=d->windowTitle().contains(QStringLiteral("另建恢复"));
            if(!saving&&!d->windowTitle().contains(QStringLiteral("选择中断")))return;
            if ((!saving && op==Case::AbandonSource) || (saving && op==Case::AbandonTarget)) {
                auto *buttons=d->findChild<QDialogButtonBox*>();
                if(auto *cancel=buttons?buttons->button(QDialogButtonBox::Cancel):nullptr;cancel&&cancel->isEnabled()){
                    seen.acted=true;cancel->click();
                }
                return;
            }
            const QString path=saving?target:source;
            if(activePicker!=d){
                activePicker=d;stable.invalidate();lastClick.invalidate();
                // Verify what Qt actually accepted. selectFile() followed by a
                // queued accept() can race the Windows directory-model load.
                QObject::connect(d,&QDialog::accepted,&poll,[&,d,saving,path]{
                    const auto files=d->selectedFiles();
                    const bool exact=files.size()==1&&matches(files.first(),path);
                    if(saving){seen.target=true;seen.actualTarget=exact;if(op==Case::ExistingTarget)seen.acted=exact;}
                    else{seen.source=true;seen.actualSource=exact;}
                    if(!exact)qCritical()<<"RECOVERY_PICKER_MISMATCH"<<int(op)<<saving<<"observed"<<files<<"wanted"<<path;
                });
            }
            if(saving&&op==Case::ReplaceAtPicker&&!replacementAttempted){
                replacementAttempted=true;
                seen.acted=QFile::rename(source,source+".old")&&QFile::copy(source+".old",source);
            }
            auto *edit=d->findChild<QLineEdit*>("fileNameEdit");
            auto *buttons=d->findChild<QDialogButtonBox*>();
            if(!edit||!buttons)return;
            const QString entry=QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
            QString shown=edit->text();
            if(shown.size()>=2&&shown.startsWith('"')&&shown.endsWith('"')) shown=shown.mid(1,shown.size()-2);
            shown=QDir::fromNativeSeparators(shown);
            if(QDir::isRelativePath(shown))shown=d->directory().absoluteFilePath(shown);
            if(!matches(shown,entry)){
                stable.invalidate();edit->setFocus();edit->selectAll();
                QKeyEvent type(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,entry);
                QApplication::sendEvent(edit,&type);return;
            }
            const auto files=d->selectedFiles();
            if(files.size()!=1||!matches(files.first(),path)){stable.invalidate();return;}
            if(!stable.isValid()){stable.start();return;}
            if(stable.elapsed()<70||(lastClick.isValid()&&lastClick.elapsed()<200))return;
            // Press the enabled visible action just as a person would; don't
            // bypass QFileDialog's normal input/acceptance validation.
            auto *accept=buttons->button(saving?QDialogButtonBox::Save:QDialogButtonBox::Open);
            if(accept&&accept->isVisible()&&accept->isEnabled()){
                lastClick.start();accept->click();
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
    if(!dir.isValid()||!QDir(dir.path()).mkdir("custom destination")||
       !writeInterrupted(input,33017)||!archive_find_fixture::writeMixed(complete))return 1;
    const auto before=archive_find_fixture::hashFile(input);
    int checks=0,failures=0;
    auto check=[&](bool yes,const char *label){++checks;if(!yes){++failures;qCritical()<<"FAIL"<<label;}};
    for(const auto op:{Case::Save,Case::Cancel,Case::Collision,Case::ReplaceAtPicker,Case::Switch,Case::Close,Case::Delete,
                       Case::AbandonSource,Case::AbandonTarget,Case::ExistingTarget}){
        const auto dst=op==Case::Save ? dir.filePath(QStringLiteral("custom destination/我选的另存名称.jsonl"))
                                      : dir.filePath(QString("out-%1.jsonl").arg(int(op)));
        if(op==Case::ExistingTarget){QFile existing(dst);check(existing.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&
            existing.write("reserved")==8,"pre-existing protected destination");}
        const auto src=op==Case::ReplaceAtPicker ? dir.filePath("renamed.jsonl") : input;
        if(op==Case::ReplaceAtPicker)check(QFile::copy(input,src),"temporary replaceable source");
        QPointer<MainWindow> other;
        if(op==Case::Close||op==Case::Delete){other=new MainWindow(nullptr,false,true);other->show();}
        const auto saw=exercise(other ? other.data() : &w,op,src,dst,complete);
        if(op==Case::AbandonSource||op==Case::AbandonTarget){
            check(saw.acted&&!saw.actualTarget&&!saw.progress&&!saw.success&&!saw.warning&&!saw.timeout&&
                  saw.actualSource==(op==Case::AbandonTarget)&&!QFileInfo::exists(dst)&&
                  !w.property("recoveryInProgress").toBool(),"real Cancel in file picker never begins recovery");
            continue;
        }
        check(saw.source&&saw.target&&saw.actualSource&&saw.actualTarget&&!saw.timeout,
              "actual accepted source and destination both match user input (no watchdog)");
        if(op!=Case::ReplaceAtPicker&&op!=Case::ExistingTarget)
            check(saw.progress&&saw.privateTarget&&saw.responsive&&saw.updateBlocked&&saw.ticks>=2,"responsive nonmodal workbench, no visible partial output or installer handoff");
        check(saw.acted,"real intervention reached");
        if(op==Case::Save){
            QString why;EventHub replay;
            const bool opened=replay.loadReplay(dst,&why);
            if(!saw.success||saw.warning||!opened||replay.totalCount()!=33017)
                qCritical().noquote()<<"RECOVERY_UI_OPEN_DIAGNOSTIC"<<saw.notice<<"loader"<<why<<"rows"<<replay.totalCount()<<"files"<<QDir(dir.path()).entryList(QDir::Files);
            check(saw.success&&!saw.warning&&opened&&replay.totalCount()==33017&&!replay.txArmed()&&
                  !QFileInfo::exists(dir.filePath(QFileInfo(input).completeBaseName()+"_recovered.jsonl")),"completed full prefix admits strict offline replay");
        }else if(op==Case::ExistingTarget){
            QFile f(dst);check(!saw.success&&!saw.progress&&saw.warning&&f.open(QIODevice::ReadOnly)&&
                               f.readAll()=="reserved","existing destination refused before worker start");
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
