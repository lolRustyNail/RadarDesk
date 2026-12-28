// SPDX-License-Identifier: MIT
#include "app/project_dbc_recovery_audit.h"
#include "app/mainwindow.h"
#include "ui/dbc_browser.h"
#include "ui/tx_panel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <functional>

namespace rd {
namespace {
void settle() {
    QEventLoop loop;
    QTimer::singleShot(40, &loop, &QEventLoop::quit);
    loop.exec();
}
bool put(const QString &path, const QByteArray &data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(data)==data.size() && f.flush();
}
bool mouseClick(QWidget *widget) {
    if (!widget || !widget->isVisible() || !widget->isEnabled()) return false;
    const auto local=widget->rect().center();
    const auto global=widget->mapToGlobal(local);
    QMouseEvent down(QEvent::MouseButtonPress,QPointF(local),QPointF(global),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease,QPointF(local),QPointF(global),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(widget,&down);
    QApplication::sendEvent(widget,&up);
    return true;
}
QTreeWidgetItem *item(QTreeWidget *tree,const QString &key) {
    if(!tree)return nullptr;
    for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==key)return *it;
    return nullptr;
}
// Drive the same native Qt menu and file chooser as the normal workbench.
// The audit requests the widget-based QFileDialog so tests do not interact with OS dialogs.
struct Interaction {
    QString channel, path, menuText;
    bool needMenu=false, expectNoAction=false, expectError=false;
    bool menuSeen=false, actionSeen=false, pickerSeen=false, warningSeen=false, unexpected=false;
    bool run(const std::function<bool()> &trigger) {
        QElapsedTimer deadline;deadline.start();
        QTimer poll;poll.setInterval(35);
        QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(deadline.elapsed()>6000){
                unexpected=true;
                if(dialog)dialog->reject();
                if(menu)menu->close();
                return;
            }
            if(dialog){
                if(auto *picker=qobject_cast<QFileDialog*>(dialog)){
                    if(pickerSeen)return;
                    pickerSeen=true;
                    if(!picker->windowTitle().endsWith(channel)||channel.isEmpty()||expectNoAction){
                        unexpected=true;picker->reject();return;
                    }
                    if(path.isEmpty()){picker->reject();return;}
                    auto *edit=picker->findChild<QLineEdit*>("fileNameEdit");
                    auto *buttons=picker->findChild<QDialogButtonBox*>();
                    auto *open=buttons?buttons->button(QDialogButtonBox::Open):nullptr;
                    if(!edit||!open){unexpected=true;picker->reject();return;}
                    picker->selectFile(path);
                    edit->setText(path);
                    QTimer::singleShot(75,picker,[open,picker,this]{
                        if(open->isEnabled())open->click();
                        else {unexpected=true;picker->reject();}
                    });
                } else if(auto *warning=qobject_cast<QMessageBox*>(dialog)){
                    warningSeen=true;
                    if(!expectError||!warning->windowTitle().contains(channel))unexpected=true;
                    warning->accept();
                } else {
                    unexpected=true;dialog->reject(); // includes an unwanted channel chooser
                }
                return;
            }
            if(menu && !menuSeen){
                menuSeen=true;
                QAction *a=nullptr;for(auto *x:menu->actions())if(x->objectName()=="endpointImportDbc"){a=x;break;}
                actionSeen=(a!=nullptr);
                if(!needMenu || (expectNoAction && a) || (!expectNoAction && !a))unexpected=true;
                if(expectNoAction || !a || !needMenu){menu->close();return;}
                menuText=a->text();
                if(!menuText.contains(channel))unexpected=true;
                menu->setActiveAction(a);
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(menu,&enter);
            }
        });
        poll.start();const bool invoked=trigger();poll.stop();
        return invoked && !unexpected && menuSeen==needMenu &&
               actionSeen==(needMenu && !expectNoAction) && pickerSeen==!expectNoAction && warningSeen==expectError;
    }
};
bool contextMenu(QTreeWidget *tree,const QString &key) {
    auto *node=item(tree,key);if(!node||!tree->isVisible())return false;
    tree->scrollToItem(node);settle();node=item(tree,key);if(!node)return false;
    const QRect rect=tree->visualItemRect(node).intersected(tree->viewport()->rect());
    if(rect.isEmpty()||tree->itemAt(rect.center())!=node)return false;
    QContextMenuEvent ev(QContextMenuEvent::Mouse,rect.center(),tree->viewport()->mapToGlobal(rect.center()));
    QApplication::sendEvent(tree->viewport(),&ev);return true;
}
}
int runDbcChannelUiAudit(MainWindow &w){
    int n=0;bool good=true;
    const auto check=[&](bool ok,const QString &s){++n;good&=ok;qInfo().noquote()<<(ok?"PASS":"FAIL")<<s;return ok;};
    const auto idle=[&]{const auto *h=w.hub();return !h->externalCanActive()&&!h->mockAllowed()&&!h->isMockRunning()&&
           !h->txArmed()&&!h->recording()&&!h->replayMode()&&h->health().txDepth==0&&h->health().accepted==0;};
    QTemporaryDir tmp;const QString a=tmp.filePath("Alpha.dbc"),b=tmp.filePath("Beta.dbc"),bad=tmp.filePath("Invalid.dbc");
    const QByteArray textA="BO_ 801 Offline_A: 1 Demo\n SG_ Value : 0|8@1+ (1,0) [0|255] \"V\" Demo\n";
    const QByteArray textB="BO_ 801 Offline_B: 1 Demo\n SG_ Value : 0|8@1+ (2,0) [0|510] \"V\" Demo\n";
    if(!check(tmp.isValid()&&put(a,textA)&&put(b,textB)&&put(bad,"not a database\n")&&idle()&&w.workspaceRegistry().devices().isEmpty(),
              "normal empty project and isolated fixtures; no acquisition or TX"))return 1;
    const auto hashA=QCryptographicHash::hash(textA,QCryptographicHash::Sha256),hashB=QCryptographicHash::hash(textB,QCryptographicHash::Sha256);
    auto *tx=w.txPanel();
    const auto matches=[&](const QString &ch,const QString &path,const QByteArray &hash){
        const auto *db=tx->databaseForChannel(ch);
        return db && db->fingerprint()==hash && QFileInfo(tx->dbcPathForChannel(ch))==QFileInfo(path);
    };
    auto *manage=w.findChild<QAction*>("manageDbcMappings");bool deviceMenu=false,fileClean=false;
    for(auto *m:w.menuBar()->actions())if(m->menu()){
        if(m->text()==QStringLiteral("设备"))deviceMenu=m->menu()->actions().contains(manage);
        if(m->text()==QStringLiteral("文件")){
            fileClean=true;for(auto *act:m->menu()->actions())if(act->text().contains("DBC"))fileClean=false;
        }
    }
    if(!check(manage && manage->isEnabled() && deviceMenu && fileClean,"Database management belongs to Device, not File; available offline"))return 1;
    manage->trigger();settle();
    auto *browser=w.findChild<DbcBrowser*>();auto *combo=browser?browser->findChild<QComboBox*>("dbcChannel"):nullptr;
    auto *import=browser?browser->findChild<QPushButton*>("dbcImportForChannel"):nullptr;
    auto *status=browser?browser->findChild<QLabel*>("dbcMappingStatus"):nullptr;
    if(!check(browser&&browser->isVisible()&&combo&&import&&import->isVisible()&&status,"existing dictionary is opened; channel-specific import visible"))return 1;
    combo->setCurrentText("CAN0");Interaction dict;dict.channel="CAN0";dict.path=a;
    if(!check(dict.run([&]{return mouseClick(import);})&&matches("CAN0",a,hashA)&&!tx->databaseForChannel("CAN1")&&
              import->text().contains(QStringLiteral("更换"))&&status->text().contains("Alpha.dbc")&&idle(),
              "actual dictionary button and Open commit only CAN0; status and replace action refresh"))return 1;
    QString dev,dev2,serial,eth,e;
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Offline A",{},0,&dev,&e)&&
              w.addWorkspaceDevice(DeviceKind::Serial,"Offline UART","COM71",0,&serial,&e)&&
              w.addWorkspaceDevice(DeviceKind::EthernetPlanned,"Offline planned",{},0,&eth,&e)&&idle(),
              "offline CAN, serial and planned profiles; no opens: "+e))return 1;
    check(!w.addWorkspaceDevice(DeviceKind::Zlg200U,"Unsupported second adapter",{},1,&dev2,&e)&&idle(),
          "project still enforces its one-ZLG-profile limit");
    auto *tree=w.findChild<QTreeWidget*>("projectTree");
    if(tree&&!tree->isVisible()){if(auto *dock=w.findChild<QDockWidget*>("projectDock"))dock->show();}
    settle();
    const auto epKey=[&](const QString &id,const QString &channel){
        for(const auto &ep:w.workspaceRegistry().endpoints())if(ep.deviceId==id&&(channel.isEmpty()||ep.channel==channel))
            return QStringLiteral("endpoint:")+ep.id;
        return QString();
    };
    const auto k0=epKey(dev,"CAN0"),k1=epKey(dev,"CAN1");
    const auto choose=[&](Interaction &s,const QString &key){s.needMenu=true;return s.run([&]{return contextMenu(tree,key);});};
    Interaction can1;can1.channel="CAN1";can1.path=b;
    if(!check(choose(can1,k1)&&can1.menuText.contains(QStringLiteral("导入"))&&matches("CAN1",b,hashB)&&
              matches("CAN0",a,hashA)&&combo->currentText()=="CAN1"&&status->text().contains("Beta.dbc")&&idle(),
              "CAN1 real endpoint context menu directly opens CAN1 chooser; identical CAN IDs keep independent definitions"))return 1;
    auto *one=item(tree,k1),*zero=item(tree,k0);
    check(one&&zero&&one->text(0).contains("Beta.dbc")&&
          zero->text(0).contains("Alpha.dbc")&&one->data(0,Qt::AccessibleTextRole).toString().contains(b),
          "tree displays independent effective CAN0/CAN1 mappings; full path accessible");
    Interaction cancel;cancel.channel="CAN1";
    check(choose(cancel,k1)&&cancel.menuText.contains(QStringLiteral("更换"))&&matches("CAN1",b,hashB)&&matches("CAN0",a,hashA)&&idle(),
          "cancel on the mapped CAN1 endpoint preserves both definitions and idle state");
    Interaction invalid;invalid.channel="CAN1";invalid.path=bad;invalid.expectError=true;
    check(choose(invalid,k1)&&matches("CAN1",b,hashB)&&matches("CAN0",a,hashA)&&idle(),
          "malformed replacement reports CAN1 only; original definitions survive");
    Interaction replace;replace.channel="CAN1";replace.path=a;
    check(choose(replace,k1)&&matches("CAN1",a,hashA)&&matches("CAN0",a,hashA)&&item(tree,k1)&&
          item(tree,k1)->text(0).contains("Alpha.dbc")&&idle(),"successful endpoint replacement refreshes CAN1 immediately");
    for(const auto &key:{QStringLiteral("device:")+dev,epKey(serial,{}),QStringLiteral("device:")+eth}){
        Interaction non;non.expectNoAction=true;
        check(choose(non,key)&&idle(),"non-CAN-channel right-click has no DBC import: "+key);
    }
    check(w.removeWorkspaceDevice(dev,&e) && !item(tree,k1) && matches("CAN1",a,hashA) &&
          w.addWorkspaceDevice(DeviceKind::Zlg200U,"Replacement profile",{},1,&dev2,&e) &&
          dev2!=dev && item(tree,epKey(dev2,"CAN1")) && item(tree,epKey(dev2,"CAN1"))->text(0).contains("Alpha.dbc") && idle(),
          "replacing the sole offline adapter does not remove or silently move the logical CAN1 project mapping");
    qInfo()<<"DBC CHANNEL UI"<<n<<(good?"PASS":"FAIL");return good?0:1;
}
}
