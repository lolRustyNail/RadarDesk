// SPDX-License-Identifier: MIT
#include "app/workspace_regression.h"
#include "app/mainwindow.h"
#include "ui/device_workspace_widgets.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QDockWidget>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
namespace rd {
namespace {
void settle(int ms=0){
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    if(ms>0){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
QJsonObject readObject(const QString &path){
    QFile f(path);return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject();
}
QByteArray hashFile(const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256):QByteArray();}
QString binding(const MainWindow &w,const QString &id){const auto p=w.workspaceRegistry().view(id);return p?p->binding:QString();}
QTreeWidgetItem *treeItem(QTreeWidget *tree,const QString &key) {
    if(!tree)return nullptr;
    for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==key)return *it;
    return nullptr;
}
QByteArray jsonLine(const QJsonObject &o){return QJsonDocument(o).toJson(QJsonDocument::Compact)+'\n';}
}
int runReplaySourcesAudit(MainWindow &w,const QString &screens){
    bool all=true;
    auto check=[&](bool good,const QString &name){all&=good;qInfo().noquote()<<(good?"PASS":"FAIL")<<name;return good;};
    auto shot=[&](const QString &name){if(!screens.isEmpty()){QDir().mkpath(screens);
        check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);}};
    QTemporaryDir temp;
    QString why,can,uart;
    const auto during=temp.filePath("during-replay.rdp");
    w.setWorkspaceFreeLayout(false);
    if(!check(temp.isValid()&&w.deviceWorkspaceMode()&&!w.hub()->mockAllowed()&&
        w.addWorkspaceDevice(DeviceKind::Zlg200U,"Bench CAN",{},0,&can,&why)&&
        w.addWorkspaceDevice(DeviceKind::Serial,"Bench UART","COM5",0,&uart,&why)&&
        w.addWorkspaceView(ViewKind::Trace,{}, {},nullptr,&why)&&
        w.addWorkspaceView(ViewKind::Tx,{}, {},nullptr,&why)&&
        w.addWorkspaceView(ViewKind::Uart,{}, {},nullptr,&why)&&
        w.bindWorkspaceView("trace",can+"/can0",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why),
        "create offline physical profiles and independent widgets"))return 1;
    auto *project=w.findChild<QDockWidget*>("projectDock");
    auto *tree=w.findChild<QTreeWidget*>("projectTree");
    auto pane=[&](const QString &id){return w.findChild<SourcePane*>("workspacePane_"+id);};
    auto source=[&](const QString &id)->QComboBox*{auto *p=pane(id);return p?p->findChild<QComboBox*>("sourceBindingCombo"):nullptr;};
    // Schema 1 is deliberate: old files have no mandatory source manifest.
    const auto path=temp.filePath("old-long-mixed.jsonl");
    QFile file(path);
    bool wrote=file.open(QIODevice::WriteOnly|QIODevice::NewOnly);
    const auto put=[&](const QJsonObject &o){const auto b=jsonLine(o);return file.write(b)==b.size();};
    if(wrote)wrote=put({{"type","radardesk"},{"schema",1},{"source","mock"},
        {"config",QJsonObject{{"profiles",QJsonObject{{"uartDock",QJsonObject{{"channel","COM88"}}}}}}}});
    const auto early64=QString::fromLatin1(QByteArray("EARLY\n").toBase64());
    const auto late64=QString::fromLatin1(QByteArray("LATE\n").toBase64());
    for(int i=0;wrote&&i<25003;++i){
        const bool serial=i==0||i==25002;
        QJsonObject e{{"type","event"},{"channel",i==0?"SERIAL:COM7":"CAN0"},{"seq",QString::number(i+1)},
            {"monoNs",QString::number(qint64(i+1)*1000000)},{"serial",serial},{"tx",false},{"note","synthetic"},
            {"data64",i==0?early64:serial?late64:QStringLiteral("AQ==")}};
        if(!serial){e["id"]=256;e["extended"]=false;e["fd"]=false;e["brs"]=false;}
        wrote=put(e);
    }
    file.close();
    const auto before=hashFile(path);
    w.showWorkspaceView("uartDock");
    if(project)project->show();
    bool nestedBlocked=false;
    QTimer nestedTimer;nestedTimer.setSingleShot(true);
    QObject::connect(&nestedTimer,&QTimer::timeout,&w,[&]{
        QString nested;nestedBlocked=!w.openReplayAt(path,&nested)&&nested.contains(QStringLiteral("正在进行"));
    });
    nestedTimer.start(0);
    if(!check(wrote&&!before.isEmpty()&&w.openReplayAt(path,&why)&&w.hub()->snapshot().size()==25000,
          "open legacy whole-file recording at EOF through the native workbench"))return 1;
    check(nestedBlocked,"a nested open during asynchronous validation cannot install competing sources");
    auto *uc=source("uartDock"),*cc=source("trace"),*tc=source("tx");
    const QString historical="replay:SERIAL:COM7";
    const int hint=uc?uc->findText("COM88",Qt::MatchContains):-1;
    check(uc&&cc&&tc&&uc->findData(historical)>=0&&uc->findData("replay:COM88")<0&&
          hint>=0&&!(uc->model()->flags(uc->model()->index(hint,0))&Qt::ItemIsEnabled)&&
          cc->findData("replay:CAN0")>=0&&cc->findData("replay:CAN1")<0&&tc->findData("replay:CAN0")<0&&
          !w.bindWorkspaceView("uartDock","replay:COM88",&why),
          "only observed sources selectable; declared-but-unobserved profile is disabled and TX has no replay options");
    auto *upane=pane("uartDock");
    auto *lines=upane?upane->findChild<QListWidget*>("terminalLines"):nullptr;
    const auto exactLine=[&](const QString &channel,quint64 seq){
        if(!lines||lines->count()!=1)return false;
        const auto line=lines->item(0)->data(Qt::UserRole+3).value<TerminalLine>();
        return line.serial&&line.replay&&!line.tx&&line.channel==channel&&line.firstSeq==seq&&line.lastSeq==seq;
    };
    check(uc&&uc->findData("replay:CAN0")>=0&&w.bindWorkspaceView("uartDock","replay:CAN0",&why)&&
          exactLine("CAN0",25003),"UART named CAN0 renders only the late UART event, not same-named CAN frames");
    if(uc){
        uc->setFocus();
        for(int i=0;i<uc->count()&&uc->currentData().toString()!=historical;++i){
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);QApplication::sendEvent(uc,&key);
        }
    }
    auto *matched=treeItem(tree,"view:trace");
    check(matched&&matched->text(0).startsWith("CAN0")&&matched->toolTip(0).contains(QStringLiteral("匹配工程通道名"))&&
          cc&&cc->currentText().contains(QStringLiteral("同名回放")),
          "implicit historical CAN0 is labelled as matched replay, not a physical connection");
    auto *search=w.findChild<QLineEdit*>("projectSearch");auto *uartItem=treeItem(tree,"view:uartDock");
    check(uc&&uc->currentData().toString()==historical&&uartItem&&uartItem->text(0).startsWith("COM7")&&
          uartItem->text(0).contains(QStringLiteral("回放"))&&uartItem->toolTip(0).contains("SERIAL:COM5")&&
          uartItem->toolTip(0).contains("SERIAL:COM7")&&binding(w,"uartDock")==uart+"/uart",
          "keyboard selects recorded UART without relabelling the physical port; short tree row keeps COM7 first");
    if(search)search->setText("serial:com7");
    uartItem=treeItem(tree,"view:uartDock");auto *traceItem=treeItem(tree,"view:trace");
    check(search&&uartItem&&!uartItem->isHidden()&&traceItem&&traceItem->isHidden(),
          "case-insensitive Explorer search finds full canonical replay alias, not unrelated controls");
    if(search)search->clear();
    if(project)w.resizeDocks({project},{205},Qt::Horizontal);
    settle(80);
    uartItem=treeItem(tree,"view:uartDock");
    if(uartItem){tree->scrollToItem(uartItem);tree->setCurrentItem(uartItem);}
    const int labelWidth=uartItem?tree->viewport()->width()-tree->visualItemRect(uartItem).left()-tree->iconSize().width()-8:0;
    check(uartItem&&labelWidth>=tree->fontMetrics().horizontalAdvance("COM7")&&
          tree->fontMetrics().elidedText(uartItem->text(0),Qt::ElideRight,labelWidth).startsWith(QStringLiteral("COM7 回放")),
          "full COM7 alias and replay marker fit the real narrow native tree before truncation");
    check(w.seekReplayAt(0,&why)&&w.hub()->snapshot().size()==1&&w.hub()->snapshot().first().data=="EARLY\n"&&
          uc&&uc->currentData().toString()==historical&&cc&&cc->findData("replay:CAN0")>=0&&cc->findData("replay:CAN1")<0,
          "seeking exact early raw UART keeps whole-archive CAN and UART choices stable");
    settle(100);
    check(exactLine("SERIAL:COM7",1),"actual bound terminal renders precisely the early serial event");
    if(!screens.isEmpty()){
        check(w.seekReplayAt(2000000,&why),"capture a shared time window containing the UART and two synthetic CAN rows");
        settle(100);w.statusBar()->clearMessage();shot("03c-replay-source-explorer");
    }
    check(!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&!w.hub()->externalSerialEpoch("SERIAL:COM7")&&
          !w.hub()->externalSerialEpoch("SERIAL:COM5")&&!w.hub()->isMockRunning()&&
          !w.hub()->health().txDepth&&hashFile(path)==before,
          "read-only selection/search/seek leaves original bytes unchanged and sends nothing");
    const bool savedReplay=w.saveProject(during,&why);
    const auto result=readObject(during);
    check(savedReplay&&result.value("deviceWorkspace").toObject()==w.workspaceRegistry().toJson()&&
          result.value("managedViewSettings").toObject().value("uartDock").toObject().value("terminal").toObject().value("channel").isUndefined()&&
          !result.value("terminals").toObject().value("uartDock").toObject().contains("channel"),
          "project saved in replay preserves registry endpoints, never serializes transient channel as a live binding");
    const auto other=temp.filePath("only-can1.jsonl");
    QFile otherFile(other);
    bool second=otherFile.open(QIODevice::WriteOnly|QIODevice::NewOnly);
    if(second){const QByteArray bytes=jsonLine({{"type","radardesk"},{"schema",1},{"source","mock"}})+
        jsonLine({{"type","event"},{"seq","1"},{"monoNs","3"},{"serial",false},{"tx",false},{"channel","CAN1"},
                  {"id",256},{"extended",false},{"fd",false},{"brs",false},{"data64","AQ=="},{"note","synthetic"}});
        second=otherFile.write(bytes)==bytes.size();otherFile.close();}
    check(second&&w.openReplayAt(other,&why),"replace current archive directly with pure CAN1");
    {
        auto *p=pane("uartDock");auto *c=source("uartDock");auto *node=treeItem(tree,"view:uartDock");
        check(c&&c->currentData().toString()==binding(w,"uartDock")&&c->findData(historical)<0&&
              node&&node->text(0).contains(QStringLiteral("无回放来源"))&&!node->text(0).contains("COM7")&&node->toolTip(0).contains("SERIAL:COM5")&&
              p&&p->content()&&!p->content()->isEnabled(),
              "opening pure CAN1 drops prior UART override and preserves offline physical identity");
    }
    {
        const auto many=temp.filePath("many-uart.jsonl");QFile f(many);
        bool ok=f.open(QIODevice::WriteOnly|QIODevice::NewOnly);
        auto write=[&](const QJsonObject &o){auto b=jsonLine(o);return f.write(b)==b.size();};
        if(ok)ok=write({{"type","radardesk"},{"schema",1},{"source","mock"}});
        for(int i=0;ok&&i<=ReplaySources::MaxUartAliases;++i){
            const QString n=QString::number(i+1);
            ok=write({{"type","event"},{"channel","COM"+QString::number(i)},{"seq",n},{"monoNs",n},
                      {"serial",true},{"tx",false},{"note","synthetic"},{"data64","QQo="}});
        }
        f.close();
        auto *p=pane("uartDock");auto *c=source("uartDock");
        auto *chip=p?p->findChild<QLabel*>("sourceBindingStatus"):nullptr;auto *canSource=source("trace");
        check(ok&&w.openReplayAt(many,&why)&&c&&canSource&&chip&&
              c->findData("replay:COM"+QString::number(ReplaySources::MaxUartAliases))<0&&
              c->findText(QStringLiteral("原始文件未改动"),Qt::MatchContains)>=0&&
              chip->accessibleName().contains(QStringLiteral("仅列前"))&&
              canSource->findData("replay:CAN0")<0&&canSource->findData("replay:CAN1")<0,
              "pure UART never invents CAN; capped selector and status visibly disclose limit");
    }
    w.hub()->leaveReplay();settle();
    check(!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&!w.hub()->isMockRunning()&&
          binding(w,"uartDock")==uart+"/uart","exit is offline and restores only stored physical endpoint");
    check(w.openProject(during,&why)&&!w.hub()->replayMode()&&!w.hub()->txArmed()&&binding(w,"uartDock")==uart+"/uart"&&
          w.hub()->snapshot().isEmpty(),"reopening project saved during replay restores only offline physical identities; no source opens automatically");
    return all?0:1;
}
} // namespace rd
