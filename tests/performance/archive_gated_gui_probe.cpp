// SPDX-License-Identifier: MIT
// Runs via the native --archive-find-audit command in a private benchmark binary.
#include "app/archive_find_audit.h"
#include "app/mainwindow.h"
#include "ui/device_workspace_widgets.h"
#include "ui/trace_terminal.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QEventLoop>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QTimer>
#include <QScrollBar>
#include <map>
#include <tuple>
#include <QEvent>
#include <QDebug>
#include <functional>
#include <algorithm>
#include <cmath>
#include <ctime>

namespace rd {
namespace {
void settle(int ms) {
    QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec();
    QApplication::processEvents();
}
struct Heartbeat : QObject {
    QTimer timer;
    QElapsedTimer clock;
    qint64 last = 0, showAt = -1, hideAt = -1;
    std::clock_t hideCpu = std::clock_t(-1);
    QVector<double> gaps;
    QString phase;
    bool active = false;
    Heartbeat() {
        clock.start(); timer.setTimerType(Qt::PreciseTimer);timer.setInterval(10);
        connect(&timer,&QTimer::timeout,this,[&]{
            const auto now=clock.nsecsElapsed();if(active) gaps.append(double(now-last)/1e6);
            last=now;
        });
        timer.start();qApp->installEventFilter(this);
    }
    ~Heartbeat(){qApp->removeEventFilter(this);}
    bool eventFilter(QObject *obj, QEvent *e) override {
        if(active && (e->type()==QEvent::Show || e->type()==QEvent::Hide) && obj->objectName()=="indexedReplayProgress") {
            if(e->type()==QEvent::Show && showAt<0) showAt=clock.nsecsElapsed();
            if(e->type()==QEvent::Hide && hideAt<0){hideAt=clock.nsecsElapsed();hideCpu=std::clock();}
        }
        return QObject::eventFilter(obj,e);
    }
    void measure(const QString &name, const std::function<void()> &fn) {
        settle(25); gaps.clear();active=true;phase=name;last=clock.nsecsElapsed();const auto start=last;showAt=hideAt=-1;hideCpu=std::clock_t(-1);
        const auto cpuStart=std::clock();
        fn();
        const auto stop=clock.nsecsElapsed();
        const auto cpuStop=std::clock();
        settle(25);active=false;
        std::sort(gaps.begin(),gaps.end());
        const auto pct=[&](double p){if(gaps.isEmpty())return 0.;return gaps.at(qBound(qsizetype(0),qsizetype(std::ceil(p*gaps.size())-1),gaps.size()-1));};
        qInfo().noquote().nospace()<<"RDARCH\t"<<name<<"\t"<<(stop-start)/1e6<<"\t"<<gaps.size()<<"\t"<<pct(.95)<<"\t"<<pct(.99)<<"\t"<<pct(1)<<"\t"
          <<(showAt<0?-1.:(showAt-start)/1e6)<<"\t"<<(hideAt<0?-1.:(hideAt-start)/1e6)<<"\t"<<(hideAt<0?-1.:(stop-hideAt)/1e6)<<"\t"<<(double(cpuStop-cpuStart)*1000./CLOCKS_PER_SEC)<<"\t"<<(hideAt<0?-1.0:double(hideCpu-cpuStart)*1000./CLOCKS_PER_SEC)<<"\t"<<(hideAt<0?-1.0:double(cpuStop-hideCpu)*1000./CLOCKS_PER_SEC);
    }
};
}
int runArchiveFindAudit(MainWindow &w,const QString &) {
    const QString path=qEnvironmentVariable("RD_LARGE_ARCHIVE");
    bool countOk=false; const int n=qEnvironmentVariableIntValue("RD_LARGE_COUNT",&countOk);
    if(path.isEmpty()||!countOk||n<25000)return 2;
    qInfo().noquote()<<"PROFILE"<<path<<n<<QFileInfo(path).size()<<"DPI"<<qEnvironmentVariable("QT_SCALE_FACTOR");
    qInfo().noquote()<<"RDARCH columns: phase wall_ms timer_samples heartbeat95_ms heartbeat99_ms heartbeat_max_ms progress_show_ms progress_hide_ms after_hide_ms process_cpu_ms before_hide_cpu_ms after_hide_cpu_ms";
    bool ok=true;
    auto check=[&](bool b,const QString &what){qInfo().noquote()<<(b?"PASS":"FAIL")<<what;ok &= b;return b;};
    QString problem,dev;auto *hub=w.hub();
    int tx=0,batches=0,resets=0;quint64 delivered=0;QObject life;
    QObject::connect(hub,&EventHub::physicalCanTxRequested,&life,[&](quint64,const QString&,const CanPacket&){++tx;});
    QObject::connect(hub,&EventHub::reset,&life,[&]{++resets;});
    QObject::connect(hub,&EventHub::eventBatch,&life,[&](const QVector<RawEvent>&rows){++batches;delivered+=rows.size();});
    w.setWorkspaceFreeLayout(false);
    if(!check(w.addWorkspaceDevice(DeviceKind::Zlg200U,"Offline CAN",{},0,&dev,&problem)&&
      w.addWorkspaceView(ViewKind::Trace,"trace","RX chron",nullptr,&problem)&&
      w.addWorkspaceView(ViewKind::Trace,"trace2","RX groups",nullptr,&problem)&&
      w.bindWorkspaceView("trace",dev+"/can0",&problem)&&w.bindWorkspaceView("trace2",dev+"/can1",&problem),
      "two independent traces configured offline; hardware closed"))return 1;
    auto *p1=w.findChild<SourcePane*>("workspacePane_trace");
    auto *p2=w.findChild<SourcePane*>("workspacePane_trace2");
    auto *t1=p1?p1->findChild<TracePanel*>():nullptr;
    auto *t2=p2?p2->findChild<TracePanel*>():nullptr;
    if(!check(t1&&t2,"actual two Trace widgets"))return 1;
    auto *table=t1->findChild<QTableView*>("traceTable");
    auto *table2=t2->findChild<QTableView*>("traceTable");
    auto *idf=t1->findChild<QLineEdit*>("traceIdFilter");
    auto *hexf=t1->findChild<QLineEdit*>("traceHexFilter");
    if(!check(table&&table2&&idf&&hexf,"native table and actual ID/HEX fields"))return 1;
    t1->showAggregate(false);t2->showAggregate(true);
    w.showWorkspaceView("trace");settle(150);
    Heartbeat hb;
    bool loaded=false;hb.measure("open",[&]{loaded=w.openReplayAt(path,&problem);});
    if(!check(loaded&&hub->replayArchiveEventCount()==quint64(n)&&hub->snapshot().size()==25000&&hub->replayCursorIndex()==quint64(n),
      "complete validated archive count + exact bounded 25k tail; "+problem))return 1;
    qInfo()<<"OPEN delivery"<<batches<<delivered<<"resets"<<resets<<"cursor"<<hub->replayCursorIndex();
    qInfo().noquote()<<"ARCHIVE_SHA256"<<hub->replayFileSha256(hub->replayArchive()).toHex();
    hb.measure("bind",[&]{loaded=w.bindWorkspaceView("trace","replay:CAN0",&problem)&&w.bindWorkspaceView("trace2","replay:CAN1",&problem);});
    if(!check(loaded,"replay channel bindings active"))return 1;
    batches=resets=0;delivered=0;hb.measure("seek-EOF",[&]{loaded=w.seekReplayAt(hub->replayDurationNs(),&problem);});
    if(!check(loaded&&hub->snapshot().size()==25000&&delivered==25000&&hub->replayCursorIndex()==quint64(n),"actual indexed seek delivers exact bounded tail"))return 1;
    qInfo()<<"SEEK delivery"<<batches<<delivered<<"resets"<<resets<<"rows"<<table->model()->rowCount()<<table2->model()->rowCount();
    const auto archive=hub->replayArchive();
    const auto sourceRows=hub->snapshot();QHash<quint64,RawEvent> index;
    for(const auto &e:sourceRows)index.insert(e.seq,e);
    auto visibleFor=[](QTableView *tab){QVector<quint64> seqs;for(int i=0;i<tab->model()->rowCount();++i)seqs.append(tab->model()->index(i,0).data(Qt::UserRole+1).toULongLong());return seqs;};
    auto visible=[&]{return visibleFor(table);};
    const auto sorted=[](QVector<quint64> seqs){std::sort(seqs.begin(),seqs.end());return seqs;};
    const auto before=visible();
    const auto beforeGroups=visibleFor(table2);
    QVector<quint64> expectedCan0; QVector<RawEvent> expectedCan1;
    for(const auto &e:sourceRows)if(!e.serial){
        if(e.channel=="CAN0")expectedCan0.append(e.seq);
        else if(e.channel=="CAN1")expectedCan1.append(e);
    }
    if(expectedCan0.size()>10000)expectedCan0=expectedCan0.sliced(expectedCan0.size()-10000);
    if(expectedCan1.size()>10000)expectedCan1=expectedCan1.sliced(expectedCan1.size()-10000);
    std::map<std::tuple<QString,QString,quint32,bool,bool,bool>,quint64> groupLast;
    for(const auto &e:expectedCan1)groupLast[{e.sourceKey,e.channel,e.can.id,e.can.extended,e.can.fd,e.tx}]=e.seq;
    QVector<quint64> expectedGroupRows;for(const auto &kv:groupLast)expectedGroupRows.append(kv.second);
    if(!check(sorted(before)==expectedCan0&&sorted(beforeGroups)==sorted(expectedGroupRows),
              "exact chronological retained sequences and aggregate representative sequences match independently computed source rows"))return 1;
    QVector<quint64> filtered;
    for(auto seq:before){const auto e=index.value(seq);if(!e.serial&&e.channel=="CAN0"&&e.can.id==0x300&&e.can.data.contains(QByteArray::fromHex("8000ABFF")))filtered.append(seq);}
    if(!check(!before.isEmpty()&&!filtered.isEmpty()&&index.contains(before.first())&&index.contains(before.last()),"known actual display window and nonempty exact filter expectation"))return 1;
    hb.measure("trace-filter",[&]{idf->setText("0x300");hexf->setText("80 00 AB FF");settle(250);});
    check(visible()==filtered,"visible exact filter sequence agrees with original immutable bytes");
    t1->setFrozen(true);
    if(!filtered.isEmpty())table->selectRow(0);
    if(!beforeGroups.isEmpty())table2->selectRow(0);
    const auto local1=table->currentIndex().data(Qt::UserRole+1),local2=table2->currentIndex().data(Qt::UserRole+1);
    const int scroll1=table->verticalScrollBar()->value(),scroll2=table2->verticalScrollBar()->value();
    const auto config1=t1->config(),config2=t2->config(),registry=w.workspaceRegistry().toJson();
    const auto snapshotFirst=sourceRows.first().seq,snapshotLast=sourceRows.last().seq;
    const auto cursor=hub->replayCursorIndex(),selected=w.selectedSeq();
    batches=resets=0;delivered=0;
    auto *action=w.findChild<QAction*>("archiveCanSearchAction");
    if(!check(action&&action->isEnabled(),"actual Session whole-archive search command enabled while paused"))return 1;
    bool entered=false;
    QTimer::singleShot(30,&w,[&]{
        auto *d=w.findChild<QDialog*>("archiveCanSearchDialog");
        if(!d){check(false,"real modal search dialog missing");if(auto *modal=qobject_cast<QDialog*>(QApplication::activeModalWidget()))modal->reject();return;}
        entered=true;
        auto *channel=d->findChild<QComboBox*>("archiveSearchChannel");
        auto *format=d->findChild<QComboBox*>("archiveSearchFormat");
        auto *origin=d->findChild<QComboBox*>("archiveSearchOrigin");
        auto *id=d->findChild<QLineEdit*>("archiveSearchId");
        auto *hex=d->findChild<QLineEdit*>("archiveSearchHex");
        auto *next=d->findChild<QPushButton*>("archiveSearchNext");
        auto *previous=d->findChild<QPushButton*>("archiveSearchPrevious");
        auto *close=d->findChild<QPushButton*>("archiveSearchClose");
        auto *status=d->findChild<QLabel*>("archiveSearchStatus");
        auto *preview=d->findChild<QPlainTextEdit*>("archiveSearchPreview");
        if(!check(channel&&format&&origin&&id&&hex&&next&&previous&&close&&status&&preview,"real search controls")){d->reject();return;}
        auto query=[&](const QString &value,const QString &pattern,int start=1,int fmt=0){channel->setCurrentIndex(channel->findText("CAN0"));format->setCurrentIndex(fmt);origin->setCurrentIndex(start);id->setText(value);hex->setText(pattern);};
        auto shows=[&](int i){return preview->toPlainText().contains(QStringLiteral("档案第 %1 条 / #%2").arg(i+1).arg(7+quint64(i)*3));};
        auto examined=[&](int count){return status->text().contains(QStringLiteral("检查 %1 条").arg(count));};
        auto notFound=[&]{return status->text().contains(QStringLiteral("无更多匹配"))&&examined(n)&&preview->toPlainText().isEmpty();};
        query("0x7FE",{});hb.measure("miss-high",[&]{next->click();});
        check(notFound(),"missing high ID whole archive exact examined count");
        query("0x35E",{});hb.measure("miss-gap",[&]{next->click();});
        check(notFound(),"missing interior ID whole archive exact examined count");
        query("0x6AA","12 ?? 34");hb.measure("rare-first",[&]{next->click();});
        check(shows(n/4+1)&&examined(n/4+2)&&preview->toPlainText().contains("AA 12 AB 34 FF"),"rare exact standard ID+wildcard hit after quarter file, ignores same extended ID");
        hb.measure("rare-next",[&]{next->click();});
        check(shows(n*3/4+1)&&examined(n/2),"strict next rare hit at three quarters, sequence gaps honored");
        query("0x6AA","12 ?? 34",2);hb.measure("rare-reverse",[&]{previous->click();});
        check(shows(n-3)&&examined(3),"reverse search from EOF finds exact last rare match");
        query("0x300",{});hb.measure("dense-hit",[&]{next->click();});
        check(shows(0)&&examined(1),"frequent ID hit from first row");
        query("0x300","DE AD BE EF FE");hb.measure("payload-miss",[&]{next->click();});
        check(notFound(),"frequent ID impossible payload full scan with exact examined count");
        query("0x7FE",{});
        bool cancelled=false;QTimer cancel;cancel.setInterval(1);
        QObject::connect(&cancel,&QTimer::timeout,d,[&]{auto *button=d->findChild<QPushButton*>("cancelIndexedReplay");if(button&&button->isVisible()&&button->isEnabled()){cancelled=true;cancel.stop();button->click();}});
        hb.measure("cancel",[&]{cancel.start();next->click();cancel.stop();});
        check(cancelled&&status->text().contains(QStringLiteral("取消"))&&preview->toPlainText().isEmpty(),"actual modal cancel remains responsive; no speculative preview");
        close->click();
    });
    action->trigger();
    check(entered,"actual modal command completed");
    check(hub->replayArchive()==archive&&hub->replayCursorIndex()==cursor&&hub->snapshot().first().seq==snapshotFirst&&hub->snapshot().last().seq==snapshotLast&&resets==0&&batches==0&&delivered==0&&w.selectedSeq()==selected&&t1->config()==config1&&t2->config()==config2&&w.workspaceRegistry().toJson()==registry&&visible()==filtered&&visibleFor(table2)==beforeGroups&&table->currentIndex().data(Qt::UserRole+1)==local1&&table2->currentIndex().data(Qt::UserRole+1)==local2&&table->verticalScrollBar()->value()==scroll1&&table2->verticalScrollBar()->value()==scroll2&&!hub->txArmed()&&!tx&&!hub->externalCanActive(),"full search combination retains exact frozen filtered display, archive, cursor, bindings, selection and never accesses hardware");
    return ok?0:1;
}
}
