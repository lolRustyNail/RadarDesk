// SPDX-License-Identifier: MIT
#include "app/terminal_density_audit.h"
#include "app/terminal_view_test_helpers.h"
#include "app/mainwindow.h"
#include "ui/free_workspace_canvas.h"
#include "ui/trace_terminal.h"
#include "ui/terminal_highlight_dialog.h"
#include "ui/device_workspace_widgets.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QMenu>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
namespace rd {
namespace {
void settle(int ms=0){
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
}
QByteArray hashFile(const QString &p){QFile f(p);return f.open(QIODevice::ReadOnly)?QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256):QByteArray();}
SourcePane *pane(MainWindow &w,const QString &id){return w.findChild<SourcePane*>("workspacePane_"+id);}
TerminalPanel *terminal(MainWindow &w,const QString &id){auto *p=pane(w,id);return p?p->findChild<TerminalPanel*>():nullptr;}
bool enterText(QLineEdit *line,const QString &value){
    if(!line||!line->isVisible()||!line->isEnabled())return false;
    const QPoint local=line->rect().center(),global=line->mapToGlobal(local);
    QMouseEvent down(QEvent::MouseButtonPress,QPointF(local),QPointF(global),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease,QPointF(local),QPointF(global),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(line,&down);QApplication::sendEvent(line,&up);
    line->setFocus(Qt::MouseFocusReason);
    if(!line->isVisible())return false;
    line->selectAll();
    for(const auto c:value){
        if(!line->isVisible())return false;
        QKeyEvent press(QEvent::KeyPress,int(c.toUpper().unicode()),Qt::NoModifier,QString(c));QApplication::sendEvent(line,&press);
        QKeyEvent release(QEvent::KeyRelease,int(c.toUpper().unicode()),Qt::NoModifier,QString(c));QApplication::sendEvent(line,&release);
    }
    return line->isVisible()&&line->text()==value;
}
QRect clippedRect(QWidget *viewport,const QRect &local){
    if(!viewport||!viewport->isVisible())return {};
    QRect visible(viewport->mapToGlobal(local.topLeft()),local.size());
    for(auto *parent=viewport;parent;parent=parent->parentWidget()){
        if(!parent->isVisible())return {};
        visible=visible.intersected(QRect(parent->mapToGlobal(QPoint()),parent->size()));
    }
    return visible;
}
QListWidgetItem *firstVisibleItem(QListWidget *lines){
    if(lines)for(int i=0;i<lines->count();++i)if(!lines->item(i)->isHidden())return lines->item(i);
    return nullptr;
}
bool realRow(TerminalPanel *p,const QByteArray &expected,bool allowScroll=false){
    auto *lines=p?p->findChild<QListWidget*>("terminalLines"):nullptr;
    auto *item=firstVisibleItem(lines);
    if(!item)return false;
    const auto line=item->data(Qt::UserRole+3).value<TerminalLine>();
    if(line.text.toUtf8()!=expected||!line.replay||line.tx)return false;
    auto visible=clippedRect(lines->viewport(),lines->visualItemRect(item));
    if(allowScroll&&visible.height()<lines->visualItemRect(item).height()){
        makeTerminalWidgetReachable(lines);lines->scrollToItem(item,QAbstractItemView::PositionAtTop);settle(30);
        visible=clippedRect(lines->viewport(),lines->visualItemRect(item));
    }
    qInfo()<<"row geometry"<<p->objectName()<<"list"<<lines->viewport()->size()
           <<"row"<<lines->visualItemRect(item)<<"actually visible"<<visible.size()
           <<"compact"<<p->property("terminalDataCompact").toBool();
    return visible.width()>=qMin(90,lines->visualItemRect(item).width())&&visible.height()>=lines->visualItemRect(item).height();
}
}
int runTerminalDensityAudit(MainWindow &w,const QString &screens){
    bool all=true;int checks=0;
    auto check=[&](bool pass,const QString &name){++checks;all&=pass;qInfo().noquote()<<(pass?"PASS":"FAIL")<<name;return pass;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(80);w.statusBar()->clearMessage();
        QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"actual Qt capture "+name);};
    const QStringList ids{"consoleDock","logDock","uartDock"};
    QTemporaryDir temp;QString can,uart,why;
    if(!check(temp.isValid()&&w.deviceWorkspaceMode()&&!w.hub()->mockAllowed()&&
        w.addWorkspaceDevice(DeviceKind::Zlg200U,"Bench CAN",{},0,&can,&why)&&
        w.addWorkspaceDevice(DeviceKind::Serial,"Bench UART","COM3",0,&uart,&why)&&
        w.addWorkspaceView(ViewKind::Console,{}, {},nullptr,&why)&&
        w.addWorkspaceView(ViewKind::Log,{}, {},nullptr,&why)&&
        w.addWorkspaceView(ViewKind::Uart,{}, {},nullptr,&why)&&
        w.bindWorkspaceView("consoleDock",can+"/can0",&why)&&
        w.bindWorkspaceView("logDock",can+"/can0",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why),
        "create ordinary offline terminal controls without opening devices"))return 1;
    // Synthetic capture, never the normal workspace producer.
    const auto file=temp.filePath("synthetic-terminal-density.jsonl");
    EventHub fixture;bool wrote=fixture.startRecording(file,&why);
    if(wrote){
        for(int i=0;i<3;++i){
            for(int stream=0;stream<3;++stream){
                RawEvent e;e.serial=stream==2;e.channel=e.serial?"COM7":"CAN0";
                e.note="Synthetic density audit";e.can.id=stream==0?0x580:0x100;
                const auto text=(i==0?QByteArray("OK "):i==1?QByteArray("WARN "):QByteArray("END "))+
                        (stream==0?"CLI":stream==1?"LOG":"UART")+"\r\n";
                const auto fragments=e.serial?QVector<QByteArray>{i==0 ? text+"SECOND UART\r\n" : text}:fragmentConsole(text);
                for(const auto &part:fragments){
                    e.data=part;e.can.data=e.serial?QByteArray():part;e.can.fd=true;fixture.injectMock(e);
                }
            }
            settle(25);
        }
        settle(100);fixture.stopRecording();
    }
    const auto original=hashFile(file);
    if(!check(wrote&&!original.isEmpty()&&w.openReplayAt(file,&why)&&
        w.bindWorkspaceView("consoleDock","replay:CAN0",&why)&&w.bindWorkspaceView("logDock","replay:CAN0",&why)&&
        w.bindWorkspaceView("uartDock","replay:COM7",&why)&&w.seekReplayAt(w.hub()->replayDurationNs(),&why),
        "strict replay binds real independent CAN CLI/Log and historical UART with TX locked"))return 1;
    if(w.workspaceRegistry().view("trace"))w.removeWorkspaceView("trace");
    w.setWorkspaceFreeLayout(true);
    auto *canvas=w.findChild<FreeWorkspaceCanvas*>();
    auto *cli=terminal(w,ids[0]),*log=terminal(w,ids[1]),*serial=terminal(w,ids[2]);
    if(!check(canvas&&cli&&log&&serial,"three real terminal widgets in native free workspace"))return 1;
    for(const auto &id:ids)w.showWorkspaceView(id);
    auto *rows=serial->findChild<QListWidget*>("terminalLines");
    if(!check(rows&&rows->count()==4,"one UART read can contain two displayed lines"))return 1;
    canvas->activateControl(ids[2]);
    settle(80);
    auto clickUart=[&](int row){
        auto *item=rows->item(row);
        rows->scrollToItem(item);
        settle(30);
        const auto point=rows->visualItemRect(item).center();
        if(!rows->viewport()->rect().contains(point))return false;
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent e(type,QPointF(point),QPointF(rows->viewport()->mapToGlobal(point)),Qt::LeftButton,
                          type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(rows->viewport(),&e);
        }
        settle(30);
        TerminalLine current;
        return rows->currentRow()==row && rows->selectedItems()==QList<QListWidgetItem*>{item} &&
               serial->currentLine(&current) && w.selectedSeq()==current.lastSeq;
    };
    check(!rows->alternatingRowColors()&&clickUart(1)&&clickUart(0)&&clickUart(2),
          "UART mouse clicks preserve the exact row, including shared sequences, with one selection");
    shot("uart-selection-warn");
    check(clickUart(0),"UART selection returns to the first line without retaining the old one");
    shot("uart-selection");
    auto *a=canvas->window(ids[0]),*b=canvas->window(ids[1]),*c=canvas->window(ids[2]);
    if(!check(a&&b&&c,"native independent panel windows"))return 1;
    a->setGeometry(4,5,277,130);b->setGeometry(288,5,277,130);
    settle(70);
    c->setGeometry(4,a->geometry().bottom()+7,277,130);
    settle(160);
    const auto bRect=b->geometry(),cRect=c->geometry(),aRect=a->geometry();
    for(int i=0;i<ids.size();++i){
        auto *p=terminal(w,ids[i]);auto *list=p->findChild<QListWidget*>("terminalLines");
        auto *combo=pane(w,ids[i])->findChild<QComboBox*>("sourceBindingCombo");
        auto *chip=pane(w,ids[i])->findChild<QLabel*>("sourceBindingStatus");
        const QByteArray text=i==0?"OK CLI":i==1?"OK LOG":"OK UART";
        if(list)list->scrollToTop();
        settle(20);
        check(p->property("terminalDataCompact").toBool()&&realRow(p,text,true)&&
              combo&&combo->isVisible()&&chip&&chip->accessibleName().contains(QStringLiteral("回放")),
              ids[i]+": compact real data row intersects viewport, pinned source and read-only chip remain");
    }
    auto *filter=cli->findChild<QLineEdit*>("terminalFilter");
    auto *follow=cli->findChild<QCheckBox*>("terminalFollow");
    auto *txid=cli->findChild<QLineEdit*>("consoleTxId");
    auto *pending=cli->findChild<QLabel*>("terminalPending");
    auto *cliSend=cli->findChild<QPushButton*>("consoleSend");
    auto *command=cli->findChild<QLineEdit*>("consoleCommand");
    auto *uartSend=pane(w,"uartDock")->findChild<QPushButton*>("workspaceUartSend");
    check(cliSend&&!cliSend->isEnabled()&&!cliSend->isVisible()&&(!uartSend||(!uartSend->isEnabled()&&!uartSend->isVisible())),
          "locked CLI and optional UART command rows consume no compact height and remain disabled");
    canvas->activateControl(ids[0]);settle(30);
    auto *list=cli->findChild<QListWidget*>("terminalLines");
    const bool popupEdited=filter&&follow&&txid&&withTerminalViewControls(cli,filter,[&]{
        const bool typed=enterText(filter,"WARN")&&enterText(txid,"0x5A0");
        if(follow->isVisible())follow->setChecked(false);
        settle(150);
        qInfo()<<"popup actual editors"<<filter->isVisible()<<txid->isVisible()<<filter->text()<<txid->text()<<follow->isChecked();
        if(!screens.isEmpty()){
            auto *button=cli->findChild<QPushButton*>("terminalViewSettings");QDir().mkpath(screens);
            check(button&&button->menu()&&button->menu()->isVisible()&&button->menu()->grab().save(QDir(screens).filePath("00-compact-settings-popup.png")),
                  "actual compact settings popup capture");
        }
        return typed&&filter->isVisible()&&txid->isVisible()&&pending&&pending->isVisible()&&
               pending->toolTip().contains(QStringLiteral("缓存 3 行"))&&filter->text()=="WARN"&&txid->text()=="0x5A0";
    });
    if(list)for(int i=0;i<list->count();++i)qInfo()<<"CLI row after real popup"<<i<<list->item(i)->isHidden()<<list->item(i)->data(Qt::UserRole+3).value<TerminalLine>().text;
    qInfo()<<"popupEdited"<<popupEdited;
    check(popupEdited&&list&&list->count()==3&&firstVisibleItem(list)&&
          firstVisibleItem(list)->data(Qt::UserRole+3).value<TerminalLine>().text=="WARN CLI",
          "actual compact settings popup filters original rows and retains independent TX ID/follow preferences");
    auto *aa=cli->findChild<QPushButton*>("terminalHighlightRules");
    const auto rules=TerminalHighlightEngine::toJson(cli->highlightRules());
    bool modal=false;QTimer poll,timeout;
    poll.setInterval(20);timeout.setSingleShot(true);
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        if(auto *dialog=qobject_cast<TerminalHighlightDialog*>(QApplication::activeModalWidget())){
            modal=dialog->isVisible();dialog->reject();poll.stop();
        }
    });
    QObject::connect(&timeout,&QTimer::timeout,&timeout,[]{if(auto *dialog=qobject_cast<TerminalHighlightDialog*>(QApplication::activeModalWidget()))dialog->reject();});
    poll.start();timeout.start(3000);
    const bool aaReached=withTerminalViewControls(cli,aa,[&]{aa->click();return modal;});
    poll.stop();timeout.stop();
    check(aaReached&&modal&&TerminalHighlightEngine::toJson(cli->highlightRules())==rules,
          "real Aa control in compact popup opens native highlighting dialog; cancel preserves rules");
    if(list&&firstVisibleItem(list))list->setCurrentItem(firstVisibleItem(list));
    settle(30);
    const auto cfg=cli->config();
    TerminalLine selected;const bool selectedBefore=cli->currentLine(&selected);
    int changes=0;QObject lifetime;
    QObject::connect(cli,&TerminalPanel::configChanged,&lifetime,[&]{++changes;});
    // Reproduce platforms that defer the editor's focus-out until resize.
    if(txid)QMetaObject::invokeMethod(txid,"editingFinished",Qt::DirectConnection);
    a->setGeometry(4,5,550,295);settle(100);
    TerminalLine expandedLine;
    const bool expandedHasSelection=cli->currentLine(&expandedLine);
    qInfo()<<"grow diagnostic"<<a->geometry()<<pane(w,ids[0])->size()<<cli->size()<<cli->property("terminalDataCompact").toBool()
           <<filter->isVisible()<<txid->isVisible()<<aa->isVisible()<<cliSend->isVisible()<<cliSend->isEnabled()
           <<(cli->config()==cfg)<<selectedBefore<<expandedHasSelection<<selected.lastSeq<<expandedLine.lastSeq
           <<(b->geometry()==bRect)<<(c->geometry()==cRect);
    check(!cli->property("terminalDataCompact").toBool()&&filter==cli->findChild<QLineEdit*>("terminalFilter")&&
          filter->isVisible()&&txid->isVisible()&&aa->isVisible()&&cliSend->isVisible()&&!cliSend->isEnabled()&&
          cli->config()==cfg&&selectedBefore&&expandedHasSelection&&expandedLine.lastSeq==selected.lastSeq&&
          b->geometry()==bRect&&c->geometry()==cRect,
          "grow one window restores normal original widgets, same selection/filter/config and unchanged neighbors");
    a->setGeometry(aRect);settle(120);
    TerminalLine narrowedLine;
    check(cli->property("terminalDataCompact").toBool()&&filter==cli->findChild<QLineEdit*>("terminalFilter")&&
          cli->config()==cfg&&cli->currentLine(&narrowedLine)&&narrowedLine.lastSeq==selected.lastSeq&&
          changes==0&&b->geometry()==bRect&&c->geometry()==cRect&&command&&command->text().isEmpty(),
          "round trip does not rebuild data, emit config edits, move neighbors, or restore locked command");
    withTerminalViewControls(cli,filter,[&]{filter->clear();settle(160);return true;});
    if(list)list->scrollToTop();
    settle(30);shot("01-free-compact-terminal-data");
    // Arrange only this fixture to expose all three terminals at 900x520.
    w.setWorkspaceFreeLayout(false);
    QList<QDockWidget*> docks;
    for(const auto &id:ids){
        auto *dock=w.findChild<QDockWidget*>(id);
        if(dock){w.addDockWidget(Qt::BottomDockWidgetArea,dock);dock->show();docks.append(dock);}
    }
    if(docks.size()==3){
        w.splitDockWidget(docks[0],docks[1],Qt::Horizontal);
        w.splitDockWidget(docks[1],docks[2],Qt::Horizontal);
        w.resizeDocks({docks[0]},{144},Qt::Vertical);
    }
    settle(160);
    for(int i=0;i<ids.size();++i){
        auto *p=terminal(w,ids[i]);auto *rows=p?p->findChild<QListWidget*>("terminalLines"):nullptr;
        if(rows)rows->scrollToTop();
        settle(20);
        check(docks.size()==3&&realRow(p,i==0?"OK CLI":i==1?"OK LOG":"OK UART",true),
              ids[i]+": docked actual row visible without changing source or authorization");
    }
    shot("02-docked-terminal-data");
    bool rxOnly=!w.hub()->snapshot().isEmpty();for(const auto &e:w.hub()->snapshot())rxOnly&=!e.tx;
    check(rxOnly&&hashFile(file)==original&&!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&
          !w.hub()->externalSerialEpoch("SERIAL:COM3")&&!w.hub()->isMockRunning()&&!w.hub()->health().txDepth&&
          !cliSend->isEnabled()&&(!uartSend||!uartSend->isEnabled()),
          "geometry/popup interactions preserve original recording bytes and replay lock; no device or TX");
    qInfo()<<"TERMINAL DENSITY checks"<<checks<<(all?"ALL PASS":"FAILED");
    return all?0:1;
}
} // namespace rd
