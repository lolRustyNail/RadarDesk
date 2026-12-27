// SPDX-License-Identifier: MIT
#include "app/terminal_highlight_regression.h"
#include "app/mainwindow.h"
#include "app/terminal_view_test_helpers.h"
#include "ui/trace_terminal.h"
#include "ui/terminal_highlight_dialog.h"
#include "ui/terminal_highlight_delegate.h"
#include "ui/free_workspace_canvas.h"
#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTextCursor>
#include <QTimer>
namespace rd {
namespace {
void settle(int ms=0) {
    if(ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
    QApplication::processEvents();
}
void click(QWidget *w) {
    if(!w)return;
    const auto p=w->rect().center(),g=w->mapToGlobal(p);
    QMouseEvent movement(QEvent::MouseMove,QPointF(p),QPointF(w->window()->mapFromGlobal(g)),QPointF(g),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(w,&movement);
    QMouseEvent down(QEvent::MouseButtonPress,QPointF(p),QPointF(w->window()->mapFromGlobal(g)),QPointF(g),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease,QPointF(p),QPointF(w->window()->mapFromGlobal(g)),QPointF(g),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(w,&down);QApplication::sendEvent(w,&up);settle();
}
void space(QWidget *w) {
    w->setFocus(Qt::TabFocusReason);QKeyEvent press(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier," ");QApplication::sendEvent(w,&press);
    QKeyEvent release(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier," ");QApplication::sendEvent(w,&release);settle();
}
void enterText(QLineEdit *editor, const QString &s) {
    editor->setFocus();editor->selectAll();
    for(const auto ch:s){
        QKeyEvent press(QEvent::KeyPress,int(ch.toUpper().unicode()),Qt::NoModifier,QString(ch));QApplication::sendEvent(editor,&press);
        QKeyEvent release(QEvent::KeyRelease,int(ch.toUpper().unicode()),Qt::NoModifier,QString(ch));QApplication::sendEvent(editor,&release);
    }
    settle();
}
TerminalPanel *terminal(MainWindow &w,const QString &id){
    auto *pane=w.findChild<QWidget*>("workspacePane_"+id);
    return pane?pane->findChild<TerminalPanel*>():nullptr;
}
QListWidget *lines(TerminalPanel *p){return p?p->findChild<QListWidget*>("terminalLines"):nullptr;}
QJsonArray rules(TerminalPanel *p){return p?TerminalHighlightEngine::toJson(p->highlightRules()):QJsonArray{};}
bool offline(MainWindow &w){const auto *h=w.hub();return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&!h->externalSerialEpoch("SERIAL:COM3")&&!h->txArmed()&&!h->recording()&&!h->replayMode()&&h->snapshot().isEmpty();}
QByteArray hash(const QString &p){QFile f(p);return f.open(QIODevice::ReadOnly)?QCryptographicHash::hash(f.readAll(),QCryptographicHash::Sha256):QByteArray();}
QJsonObject loadJson(const QString &p){QFile f(p);return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject{};}
bool saveJson(const QString &p,const QJsonObject &o){QFile f(p);const auto b=QJsonDocument(o).toJson();return f.open(QIODevice::WriteOnly)&&f.write(b)==b.size();}
QStringList textRows(TerminalPanel *p,bool payloadOnly=true){
    QStringList out;const auto *l=lines(p);if(!l)return out;
    for(int i=0;i<l->count();++i){auto *item=l->item(i);out<<(payloadOnly?item->data(Qt::UserRole+3).value<TerminalLine>().text:item->text());}
    return out;
}
bool testDialog(TerminalPanel *p, bool commit, const QString &screen, bool *invalidBlocked, bool *colorPreview) {
    auto *open=p?p->findChild<QPushButton*>("terminalHighlightRules"):nullptr;
    qInfo()<<"Aa dialog attempt"<<commit<<"button"<<open<<"visible"<<(open&&open->isVisible())<<"enabled"<<(open&&open->isEnabled())<<"panel visible"<<(p&&p->isVisible());
    if(!open||!open->isEnabled())return false;
    if(open->isVisible())makeTerminalWidgetReachable(open);
    settle(40);
    bool acted=false,closed=false,clicked=false;QTimer poll,timeout;
    QObject::connect(open,&QPushButton::clicked,&poll,[&]{clicked=true;});poll.setInterval(40);timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,&timeout,[]{if(auto *d=qobject_cast<TerminalHighlightDialog*>(QApplication::activeModalWidget()))d->reject();});
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        auto *dialog=qobject_cast<TerminalHighlightDialog*>(QApplication::activeModalWidget());if(!dialog)return;
        qInfo()<<"real modal active"<<dialog->objectName()<<dialog->size();
        auto *add=dialog->findChild<QPushButton*>("highlightAdd");
        auto *table=dialog->findChild<QTableWidget*>("highlightRuleTable");
        auto *pattern=dialog->findChild<QLineEdit*>("highlightPattern");
        auto *regex=dialog->findChild<QCheckBox*>("highlightRegex");
        auto *bold=dialog->findChild<QCheckBox*>("highlightBold");
        auto *previewInput=dialog->findChild<QLineEdit*>("highlightPreviewInput");
        auto *preview=dialog->findChild<QTextEdit*>("highlightPreview");
        auto *box=dialog->findChild<QDialogButtonBox*>("highlightButtons");
        if(!add||!table||!pattern||!regex||!bold||!previewInput||!preview||!box)return;
        poll.stop();const int initial=table->rowCount();
        click(add);if(!regex->isChecked())space(regex);
        enterText(pattern,"[");*invalidBlocked=!box->button(QDialogButtonBox::Ok)->isEnabled()&&pattern->text()=="[";
        enterText(pattern,"CODE-[0-9]+");if(!bold->isChecked())space(bold);
        enterText(previewInput,"CODE-42 ready");
        const int at=preview->toPlainText().lastIndexOf("CODE-42");
        if(at>=0){QTextCursor cursor(preview->document());cursor.setPosition(at+1);cursor.setPosition(at+2,QTextCursor::KeepAnchor);
            const auto format=cursor.charFormat();*colorPreview=format.foreground().style()!=Qt::NoBrush&&format.fontWeight()>=QFont::Bold;}
        acted=table->rowCount()==initial+1&&regex->isChecked()&&bold->isChecked()&&pattern->text()=="CODE-[0-9]+"&&box->button(QDialogButtonBox::Ok)->isEnabled();
        qInfo()<<"Aa modal edit"<<table->rowCount()<<initial<<"pattern"<<pattern->text()<<"regex"<<regex->isChecked()<<"bold"<<bold->isChecked()<<"invalid blocked"<<*invalidBlocked<<"preview colored"<<*colorPreview<<"preview input"<<previewInput->text()<<"OK enabled"<<box->button(QDialogButtonBox::Ok)->isEnabled();
        if(!screen.isEmpty()&&acted&&!dialog->grab().save(screen))acted=false;
        QObject::connect(dialog,commit?&QDialog::accepted:&QDialog::rejected,&poll,[&]{closed=true;});
        click(box->button(commit&&acted?QDialogButtonBox::Ok:QDialogButtonBox::Cancel));
    });
    timeout.start(4500);poll.start();
    const bool reached=withTerminalViewControls(p,open,[&]{click(open);return clicked;});
    settle(80);poll.stop();timeout.stop();
    qInfo()<<"Aa actual button clicked"<<clicked<<"modal edited"<<acted<<"closed signal"<<closed<<"active modal"<<QApplication::activeModalWidget();
    return reached&&clicked&&acted&&closed&&!QApplication::activeModalWidget();
}
void injectLine(EventHub &hub, bool serial, quint32 id, const QByteArray &line, QVector<QByteArray> *expected=nullptr){
    QByteArray bytes=line+"\r\n";
    for(const auto &part:serial?QVector<QByteArray>{bytes}:fragmentConsole(bytes)){
        RawEvent event;event.serial=serial;event.channel=serial?"COM7":"CAN0";event.note="Synthetic terminal highlight acceptance";event.data=part;event.can.id=id;event.can.fd=!serial;event.can.data=serial?QByteArray():part;
        hub.injectMock(event);if(expected)expected->append(part);
    }
}
}
int runTerminalHighlightRegression(MainWindow &w,const QString &screens){
    bool all=true;int count=0;auto check=[&](bool pass,const QString &why){++count;all&=pass;qInfo().noquote()<<(pass?"PASS":"FAIL")<<why;return pass;};
    auto shot=[&](const QString &name){if(screens.isEmpty())return;settle(100);QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath(name+".png")),"capture "+name);};
    QTemporaryDir temp;QString can,uart,why;
    if(!check(temp.isValid()&&w.deviceWorkspaceMode()&&offline(w)&&w.workspaceRegistry().views().isEmpty(),"fresh normal workspace empty and locked"))return 1;
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Synthetic offline CAN",{},0,&can,&why)&&w.addWorkspaceDevice(DeviceKind::Serial,"Synthetic UART","COM3",0,&uart,&why)&&
        w.addWorkspaceView(ViewKind::Console,"consoleDock","CAN CLI",nullptr,&why)&&w.addWorkspaceView(ViewKind::Log,"logDock","CAN Log",nullptr,&why)&&w.addWorkspaceView(ViewKind::Uart,"uartDock","UART",nullptr,&why)&&
        w.bindWorkspaceView("consoleDock",can+"/can0",&why)&&w.bindWorkspaceView("logDock",can+"/can0",&why)&&w.bindWorkspaceView("uartDock",uart+"/uart",&why)&&offline(w),"three separately bound offline controls"))return 1;
    auto *cli=terminal(w,"consoleDock"),*log=terminal(w,"logDock"),*serial=terminal(w,"uartDock");
    if(!check(cli&&log&&serial&&lines(cli)&&lines(log)&&lines(serial),"actual three managed TerminalPanel widgets"))return 1;
    const auto defaults=TerminalHighlightEngine::toJson(TerminalHighlightEngine::defaults());
    check(defaults.size()>=6&&rules(cli)==defaults&&rules(log)==defaults&&rules(serial)==defaults,"six default severities on every fresh terminal");
    auto *canvas=w.workspaceFreeCanvas();if(!canvas)return 1;
    canvas->arrangeTiled();canvas->activateControl("consoleDock");settle(80);
    bool invalidBlocked=false,previewColored=false;
    check(testDialog(cli,false,{},&invalidBlocked,&previewColored)&&invalidBlocked&&previewColored&&rules(cli)==defaults,
          "actual Aa dialog adds rule by keyboard, invalid regex disables OK, preview format is colored, Cancel preserves previous rules");
    const QString dialogShot=screens.isEmpty()?QString():QDir(screens).filePath("02-highlight-rule-dialog.png");
    if(!screens.isEmpty())QDir().mkpath(screens);
    invalidBlocked=previewColored=false;
    check(testDialog(cli,true,dialogShot,&invalidBlocked,&previewColored)&&invalidBlocked&&previewColored&&rules(cli).size()==defaults.size()+1&&rules(log)==defaults&&rules(serial)==defaults,
          "actual Aa dialog explicit OK commits valid regex and changes only selected CLI");
    if(!screens.isEmpty())check(QFile::exists(dialogShot),"capture actual open modal dialog and formatted preview");
    const auto cliRules=rules(cli);
    auto uartRules=serial->highlightRules();HighlightRule custom;custom.pattern="READY";custom.wholeWord=true;custom.wholeLine=true;custom.bold=true;custom.foregroundLight=QColor("#075e39");custom.foregroundDark=QColor("#81edaa");uartRules.append(custom);
    check(serial->setHighlightRules(uartRules,&why)&&rules(cli)==cliRules&&rules(log)==defaults&&rules(serial)!=defaults,"UART custom whole-word/line rule independent of CLI and Log");
    const auto serialRules=rules(serial);
    auto bad=uartRules;bad.last().regex=true;bad.last().pattern="[";
    check(!serial->setHighlightRules(bad,&why)&&!why.isEmpty()&&rules(serial)==serialRules,"invalid runtime rules reject atomically");
    // Explicit isolated synthetic capture; normal workspace never produces data.
    const QString capture=temp.filePath("synthetic-terminal.jsonl");
    const QStringList samples{"FATAL system failure","ERROR RX timeout","WARN deadline missed","INFO initialized","DEBUG sample=42","TRACE tick=7","CODE-42 ready","READY link"};
    QVector<QByteArray> expected;
    EventHub fixture;bool recorded=fixture.startRecording(capture,&why);
    if(recorded){for(const auto &sample:samples){
        injectLine(fixture,false,0x580,sample.toUtf8(),&expected);injectLine(fixture,false,0x100,sample.toUtf8(),&expected);injectLine(fixture,true,0,sample.toUtf8(),&expected);
    }settle(120);fixture.stopRecording();}
    const auto fileHash=hash(capture);
    check(recorded&&fileHash.size()==32&&fixture.health().recorded==quint64(expected.size())&&!fixture.health().recordDropped,"fixture capture records every synthetic fragment without loss");
    bool opened=recorded&&w.openReplayAt(capture,&why)&&w.bindWorkspaceView("consoleDock","replay:CAN0",&why)&&w.bindWorkspaceView("logDock","replay:CAN0",&why)&&w.bindWorkspaceView("uartDock","replay:COM7",&why)&&w.seekReplayAt(w.hub()->replayDurationNs(),&why);
    settle(200);
    qInfo()<<"replay reason"<<why<<"expected frames"<<expected.size()<<"actual"<<w.hub()->snapshot().size()<<"rows"<<lines(cli)->count()<<lines(log)->count()<<lines(serial)->count();
    check(opened&&textRows(cli)==samples&&textRows(log)==samples&&textRows(serial)==samples,"actual independent CLI Log UART replay reconstructs each exact original severity and custom text");
    const auto raw=w.hub()->snapshot();bool rawExact=raw.size()==expected.size();
    for(int i=0;i<qMin(raw.size(),expected.size());++i)rawExact&=raw[i].data==expected[i]&&!raw[i].tx;
    auto *cliSend=cli->findChild<QPushButton*>("consoleSend");auto *uartPane=w.findChild<QWidget*>("workspacePane_uartDock");auto *uartSend=uartPane?uartPane->findChild<QPushButton*>("workspaceUartSend"):nullptr;
    check(rawExact&&w.hub()->replayMode()&&!w.hub()->mockAllowed()&&!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&cliSend&&!cliSend->isEnabled()&&(!uartSend||!uartSend->isEnabled())&&!log->findChild<QPushButton*>("consoleSend"),"raw fragment bytes preserved; replay and receive-only Log prohibit all transmission");
    const auto cliText=textRows(cli,false);auto *list=lines(cli);
    canvas->activateControl("consoleDock");settle(80);
    const auto highlighted=list->viewport()->grab().toImage();
    const auto savedRules=cli->highlightRules();bool paintChanged=cli->setHighlightRules({},&why);settle(80);
    paintChanged&=highlighted!=list->viewport()->grab().toImage()&&textRows(cli,false)==cliText;
    paintChanged&=cli->setHighlightRules(savedRules,&why);settle(80);
    auto *delegate=dynamic_cast<TerminalHighlightDelegate*>(list->itemDelegate());
    check(paintChanged&&delegate&&delegate->cacheBytes()<=512*1024&&rules(cli)==cliRules,"real delegate viewport changes pixels only, retaining item DisplayRole and bounded match cache");
    auto *filter=cli->findChild<QLineEdit*>("terminalFilter");bool filterOk=filter!=nullptr;
    if(filter){filter->setText("CODE-42");settle(160);int shown=0;for(int i=0;i<list->count();++i)shown+=!list->item(i)->isHidden();filterOk&=shown==1&&list->count()==samples.size()&&textRows(log)==samples;filter->clear();settle(160);}
    auto *hex=cli->findChild<QCheckBox*>("terminalHex");bool hexOk=hex!=nullptr;
    if(hex){hex->setChecked(true);settle(160);hexOk&=textRows(cli)!=samples&&textRows(log)==samples&&textRows(serial)==samples;hex->setChecked(false);settle(160);hexOk&=textRows(cli)==samples;}
    check(filterOk&&hexOk&&rules(cli)==cliRules&&hash(capture)==fileHash&&w.hub()->snapshot().size()==raw.size(),"independent filter and HEX restore exact text, rules and original capture bytes");
    if(w.workspaceRegistry().view("trace"))w.removeWorkspaceView("trace");
    canvas->arrangeTiled();settle(80);
    shot("01-three-terminal-highlights");
    w.hub()->leaveReplay();settle(120);
    check(offline(w)&&rules(cli)==cliRules&&rules(log)==defaults&&rules(serial)==serialRules&&hash(capture)==fileHash,"leaving replay never rewrites capture or changes selected rules");
    const QString project=temp.filePath("highlight-project.rdp");
    const bool saved=w.saveProject(project,&why);auto json=loadJson(project);auto managed=json.value("managedViewSettings").toObject();
    check(saved&&managed.value("consoleDock").toObject().value("terminal").toObject().value("highlightRules").toArray()==cliRules&&managed.value("uartDock").toObject().value("terminal").toObject().value("highlightRules").toArray()==serialRules,"actual project persists per-view rules");
    check(w.openProject(project,&why)&&offline(w),"reopen project stays offline");settle(80);
    cli=terminal(w,"consoleDock");log=terminal(w,"logDock");serial=terminal(w,"uartDock");
    if(!check(cli&&log&&serial&&rules(cli)==cliRules&&rules(log)==defaults&&rules(serial)==serialRules,"reopen restores rule priority and independent custom settings"))return 1;
    const auto registry=w.workspaceRegistry().toJson();
    auto invalid=json;auto invalidManaged=managed;auto v=invalidManaged.value("consoleDock").toObject();auto c=v.value("terminal").toObject();c["highlightRules"]=QJsonArray{QJsonObject{{"pattern","["}}};v["terminal"]=c;invalidManaged["consoleDock"]=v;invalid["managedViewSettings"]=invalidManaged;
    const auto invalidPath=temp.filePath("invalid-highlight.rdp");
    check(saveJson(invalidPath,invalid)&&!w.openProject(invalidPath,&why)&&w.workspaceRegistry().toJson()==registry&&rules(terminal(w,"consoleDock"))==cliRules&&rules(terminal(w,"uartDock"))==serialRules&&offline(w),"malformed persisted rules reject entire project atomically");
    for(auto it=managed.begin();it!=managed.end();++it){auto setting=it.value().toObject();auto term=setting.value("terminal").toObject();term.remove("highlightRules");setting["terminal"]=term;it.value()=setting;}
    json["managedViewSettings"]=managed;const auto legacy=temp.filePath("previous-version-project.rdp");
    check(saveJson(legacy,json)&&w.openProject(legacy,&why)&&rules(terminal(w,"consoleDock"))==defaults&&rules(terminal(w,"logDock"))==defaults&&rules(terminal(w,"uartDock"))==defaults&&offline(w),"older saved project without rule field migrates to default severity palette");
    // Bounded actual application pipeline stress with the production terminal
    // and recorder. No wall-clock pass threshold; report elapsed and losses.
    QElapsedTimer time;time.start();EventHub stress;TerminalPanel stressPanel(&stress,TerminalPanel::Kind::Uart);stressPanel.resize(440,350);stressPanel.setChannel("COM7");
    stressPanel.setHighlightRules(uartRules,&why);auto *stressFilter=stressPanel.findChild<QLineEdit*>("terminalFilter");if(stressFilter)stressFilter->setText("WARN");
    bool stressRecord=stress.startRecording(temp.filePath("stress.jsonl"),&why);constexpr int n=2505;
    if(stressRecord){for(int i=0;i<n;++i){injectLine(stress,true,0,QByteArray("WARN READY line ")+QByteArray::number(i));if(i%100==99)settle(40);}settle(250);stress.stopRecording();}
    const auto health=stress.health();auto *stressLines=lines(&stressPanel);const auto retained=stress.snapshot();auto *stressDelegate=stressLines?dynamic_cast<TerminalHighlightDelegate*>(stressLines->itemDelegate()):nullptr;
    qInfo()<<"highlight sustained synthetic lines"<<n<<"elapsed ms"<<time.elapsed()<<"accepted"<<health.accepted<<"recorded"<<health.recorded<<"ingress dropped"<<health.ingressDropped<<"record dropped"<<health.recordDropped<<"view retained"<<(stressLines?stressLines->count():0)<<"raw retained"<<retained.size();
    check(stressRecord&&health.accepted==n&&health.recorded==n&&!health.ingressDropped&&!health.recordDropped&&!health.displayDropped&&retained.size()==n&&stressLines&&stressLines->count()==2000&&stressDelegate&&stressDelegate->cacheBytes()<=512*1024&&stressLines->item(stressLines->count()-1)->text().contains("2504"),"2505-line synthetic stress preserves all raw records, bounded 2000 visible history and cache");
    qInfo()<<"TERMINAL HIGHLIGHT AUDIT checks"<<count<<(all?"ALL PASS":"FAILED");return all?0:1;
}
} // namespace rd
