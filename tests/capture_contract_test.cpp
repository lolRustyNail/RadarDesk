// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "core/session_catalog.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <QJsonDocument>
#include <QDebug>
#include <algorithm>
using namespace rd;
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    app.setApplicationName("RadarDeskCaptureContractTest");
    int failed=0, passed=0;
    const auto check=[&](bool ok,const char *name) { qInfo().noquote()<<(ok?"PASS":"FAIL")<<name;ok?++passed:++failed; };
    const auto wait=[&](int ms) { QElapsedTimer timer;timer.start();do {app.processEvents();QThread::msleep(1);}while(timer.elapsed()<ms); };
    const auto await=[&](auto ready,int timeout) { QElapsedTimer timer;timer.start();while(!ready()&&timer.elapsed()<timeout)wait(2);return ready(); };
    QTemporaryDir tmp;
    check(tmp.isValid(),"temporary synthetic workspace");
    QString error;
    {
        EventHub hub;
        check(!hub.startRecordingBounded(tmp.filePath("bad.jsonl"),{},EventHub::ReplayMaxFileBytes+1,1,&error),"writer rejects budget beyond reader");
        const auto path=tmp.filePath("count-limit.jsonl");
        check(hub.startRecordingBounded(path,{},2*1024*1024,100,&error),"bounded recorder event limit");
        RawEvent e;e.channel="CAN0";e.can.id=0x123;e.can.data=QByteArray::fromHex("0011223344556677");
        for(int i=0;i<250;++i)hub.injectMock(e);
        check(await([&]{return !hub.recording();},5000),"event budget self-stops recording");
        hub.stopRecording();
        auto hs=hub.health();
        check(hs.recorded==100&&hs.recordDropped==150&&hs.lastRecordedSequence==100,"exact event cap, drops and last recorded sequence");
        QFile f(path);f.open(QIODevice::ReadOnly);const auto raw=f.readAll();f.close();
        check(raw.contains("\"terminationReason\":\"file-or-event-budget\""),"complete footer explicitly labels limit");
        check(hub.loadReplay(path,&error)&&hub.totalCount()==100,"capped output reopens strictly: event budget");
    }
    {
        EventHub hub;const auto path=tmp.filePath("file-limit.jsonl");
        constexpr qint64 budget=160*1024;
        check(hub.startRecordingBounded(path,{},budget,100000,&error),"bounded recorder byte limit");
        RawEvent e;e.serial=true;e.channel="COM7";e.data=QByteArray(2000,'x');
        for(int i=0;i<200;++i)hub.injectMock(e);
        check(await([&]{return !hub.recording();},5000),"byte budget self-stops");
        hub.stopRecording();
        const auto hs=hub.health();
        check(hs.recorded>10&&hs.recorded<200&&hs.recordDropped+hs.recorded==200&&QFileInfo(path).size()<=budget,"writer reserves footer and never exceeds file budget");
        check(hub.loadReplay(path,&error)&&hub.totalCount()==hs.recorded,"capped output reopens strictly: byte budget");
    }
    {
        EventHub hub;const auto path=tmp.filePath("actual-writer-above-64MiB.jsonl");
        check(hub.startRecording(path,&error),"actual recorder long file default budget");
        RawEvent e;e.serial=true;e.channel="COM7";e.note="SYNTHETIC long writer fixture";e.data=QByteArray(2048,0);
        constexpr int count=26000;
        QElapsedTimer wall;wall.start();
        bool paced=true;
        for(int i=0;i<count;++i){
            e.data[0]=char(i&255);e.data[1]=char((i>>8)&255);
            hub.injectMock(e);
            if(i%128==127){
                app.processEvents();
                if(!await([&]{return hub.health().recordDepth<1024;},5000)){paced=false;break;}
            }
        }
        hub.stopRecording();
        const auto elapsed=wall.elapsed();const auto hs=hub.health();const auto bytes=QFileInfo(path).size();
        qInfo()<<"LONG WRITER"<<hs.recorded<<"events"<<bytes<<"bytes"<<elapsed<<"ms"<<"record drops"<<hs.recordDropped;
        check(paced&&hs.recorded==count&&hs.recordDropped==0&&bytes>64LL*1024*1024,"actual writer produces valid >64MiB with no recording drops");
        check(SessionCatalog::inspect(path).status==SessionStatus::FooterPresent,"session catalog recognizes above-old-limit file");
        wall.restart();
        check(hub.loadReplay(path,&error)&&hub.totalCount()==count,"strict indexed load exact count");
        const auto loadMs=wall.elapsed();
        auto events=hub.snapshot();
        QByteArray last(2048,0);last[0]=char((count-1)&255);last[1]=char(((count-1)>>8)&255);
        check(!events.isEmpty()&&events.last().seq==count&&events.last().data==last,"exact last sequence and embedded binary payload");
        wall.restart();hub.seekReplay(0);
        events=hub.snapshot();
        check(!events.isEmpty()&&events.first().seq==1&&events.first().data==QByteArray(2048,0),"exact early sequence and embedded binary payload");
        qInfo()<<"LONG REPLAY load ms"<<loadMs<<"early seek ms"<<wall.elapsed()<<"retained count"<<events.size();
        check(!hub.txArmed()&&!hub.enqueueCan("CAN0",CanPacket{},&error),"replay never transmits");
    }
    {
        EventHub hub;CanPacket p;p.id=0x321;p.fd=true;p.brs=true;p.data=QByteArray::fromHex("000102030405060708090A0B");
        check(hub.beginExternalCan({"CAN0"},&error),"default physical RX-only session");
        hub.setExternalCanTxAuthorized(true);
        check(!hub.txArmed()&&!hub.enqueueCan("CAN0",p,&error),"listen-only cannot arm even by callback");
        hub.endExternalCan();
        check(hub.beginExternalCan({"CAN0","CAN1"},true,&error),"explicit active bench session (no hardware)");
        check(!hub.txArmed()&&!hub.enqueueCan("CAN1",p,&error),"active bench default lock");
        const auto path=tmp.filePath("physical-active-synthetic.jsonl");
        check(hub.startRecording(path,&error),"record active bench context");
        quint64 id=0;QString channel;CanPacket handed;
        QObject::connect(&hub,&EventHub::physicalCanTxRequested,&hub,[&](quint64 token,const QString &c,const CanPacket &pkt){id=token;channel=c;handed=pkt;});
        hub.setExternalCanTxAuthorized(true);
        check(hub.txArmed()&&hub.enqueueCanOwned("CAN1",p,9,&error),"explicit controller-confirmed active arm permits validated enqueue");
        check(await([&]{return id!=0;},1000)&&channel=="CAN1"&&handed.data==p.data,"central queue exact one request to controller");
        check(hub.totalCount()==0,"request enqueue never claims actual TX");
        hub.stopAllTx();
        const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        hub.completeExternalCanTx(id,channel,handed,true,now,"synthetic SDK acceptance");
        auto es=hub.snapshot();
        check(!hub.txArmed()&&es.size()==1&&es.last().tx&&es.last().sourceKey=="physical/CAN1/tx"&&es.last().txOwner==9&&es.last().data==p.data&&es.last().deviceTimestampNs==-1,"accepted in-flight completion preserved after stop, distinct physical TX source, not wire timestamp");
        check(!hub.enqueueCan("CAN1",p,&error),"stop prevents further sends");
        check(hub.beginExternalSerial("SYNTH_PTY",false)&&!hub.injectExternalSerialTx("SYNTH_PTY","x",&error),"passive UART cannot inject TX completion");
        hub.endExternalSerial("SYNTH_PTY");
        check(hub.beginExternalSerial("SYNTH_PTY",true)&&hub.injectExternalSerialTx("SYNTH_PTY",QByteArray::fromHex("00FF"),&error),"explicit serial TX lifecycle exact accepted binary");
        hub.endExternalSerial("SYNTH_PTY");
        check(!hub.injectExternalSerialTx("SYNTH_PTY","x",&error),"closed port rejects TX completion");
        hub.endExternalCan();hub.stopRecording();
        check(hub.loadReplay(path,&error)&&hub.replayCanMode()=="physical-active"&&hub.totalCount()==2,"strict replay understands distinct active CAN and real UART TX evidence");
        check(!hub.txArmed()&&!hub.injectExternalSerialTx("SYNTH_PTY","x",&error),"replay physically read-only");
    }
    qInfo()<<"CAPTURE CONTRACT"<<passed<<"PASS"<<failed<<"FAIL";
    return failed?1:0;
}
