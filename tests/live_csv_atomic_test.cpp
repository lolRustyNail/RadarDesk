// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/resource.h>
#endif
using namespace rd;
namespace fx = bookmark_identity_fixture;
namespace {
const QByteArray columns =
    "seq,mono_ns,capture_ns,device_ns,source,source_seq,epoch,channel,direction,id,fd,extended,"
    "brs,len,hex,note,tx_owner,esi\r\n";
void fill(EventHub &h, const QString &note) {
    h.setMockAllowed(true);
    RawEvent e;
    e.channel="CAN0"; e.sourceKey="synthetic/live-csv"; e.can.id=0x178; e.can.fd=true;
    e.can.data=QByteArray(64,'x'); e.note=note;
    for(int i=0;i<26000;++i) h.injectMock(e);
}
bool ready(QProcess &p) {
    QElapsedTimer clock; clock.start(); QByteArray buf;
    while(!buf.contains("READY") && clock.elapsed()<20000) {
        p.waitForReadyRead(100); buf+=p.readAllStandardOutput(); if(p.state()==QProcess::NotRunning) break;
    }
    return buf.contains("READY");
}
bool finish(QProcess &p) {
    if(p.state()==QProcess::NotRunning || p.waitForFinished(30000)) return p.exitStatus()==QProcess::NormalExit;
    p.kill(); p.waitForFinished(5000); return false; // test-owned helper only
}
} // namespace
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()==3 && args[1]=="--observe") {
        std::puts("READY"); std::fflush(stdout);
        QElapsedTimer wait; wait.start();
        while(wait.elapsed()<25000) {
            QFile f(args[2]);
            if(!f.open(QIODevice::ReadOnly)) {QThread::usleep(100); continue;}
            // Size on this first successful open matters, even if the writer subsequently appends.
            const auto size=f.size(); const auto captured=f.read(size);
            const int rows=int(captured.count("\n"));
            std::printf("FIRST_OPEN %lld bytes %d lines\n",(long long)size,rows);
            if(size<=0 || captured.size()!=size || !captured.startsWith(columns+"1001,") ||
               !captured.endsWith("\r\n") || rows!=25001 || !captured.contains("\r\n26000,"))return 5;
            std::printf("FULL_BYTES %s\n",QCryptographicHash::hash(captured,QCryptographicHash::Sha256).toHex().constData());
            return 0;
        }
        return 6;
    }
#ifdef Q_OS_LINUX
    if(args.size()==3 && args[1]=="--limited-child") {
        EventHub h; fill(h,"test-owned quota");
        // Only lower this disposable child's limit. No user files, disk quota,
        // other processes or system-wide settings change.
        struct rlimit limit{4096,4096};
        if(std::signal(SIGXFSZ,SIG_IGN)==SIG_ERR || setrlimit(RLIMIT_FSIZE,&limit)!=0) return 4;
        QString why; const bool saved=h.exportCsv(args[2],&why);
        return !saved && !why.isEmpty() && !QFileInfo::exists(args[2]) ? 0:5;
    }
#endif
    if(args.size()==4 && args[1]=="--writer") {
        EventHub h; fill(h,args[3]); std::puts("READY"); std::fflush(stdout);
        if(std::getchar()!='G') return 4;
        QString why;
        if (h.exportCsv(args[2],&why)) return 0;
        return why.isEmpty()?4:3;
    }
    QTemporaryDir dir; EventHub h; QString why; int checks=0, failures=0;
    const auto check=[&](bool v,const char *name){
        ++checks; if(!v)++failures; qInfo().noquote()<<(v?"PASS":"FAIL")<<name<<(v?QString():why);return v;
    };
    if(!dir.isValid())return 1;
    const auto empty=dir.filePath("empty.csv");
    check(h.exportCsv(empty,&why) && fx::bytes(empty)==columns,
          "empty live history keeps the exact legacy header and no fabricated data row");
    h.setMockAllowed(true);
    const auto original=dir.filePath(QStringLiteral("合成原始记录.jsonl"));
    if(!check(h.startRecording(original,&why),"start isolated mock recorder")) return 1;
    RawEvent e;e.channel="CAN0";e.can.id=0x101;e.can.data=QByteArray::fromHex("7f");
    e.note=QStringLiteral("=旧兼容,\"备注\""); h.injectMock(e);
    e.can.fd=true;e.can.brs=true;e.can.esi=true;e.note="field \r\n two";h.injectMock(e);
    e.can.esi=false;e.note="zero";h.injectMock(e);
    e=RawEvent{};e.channel="COM7";e.serial=true;e.data=QByteArray("hello");e.note="serial";h.injectMock(e);
    h.stopRecording();
    const auto saved=fx::sha(original);
    const auto live=dir.filePath("live.csv"), replay=dir.filePath("archive.csv");
    EventHub reference;
    if(!check(reference.loadReplay(original,&why) && reference.replayArchiveEventCount()==4 &&
              reference.exportCsv(replay,&why) && h.exportCsv(live,&why),"same four original events through live and strict offline exporters"))return 1;
    const auto bytes=fx::bytes(live);
    check(bytes==fx::bytes(replay) && bytes.startsWith(columns) && bytes.contains("\"'=旧兼容,\"\"备注\"\"\"") &&
          bytes.contains("\"field \r\n two\"") && bytes.contains(",0,1\r\n") && bytes.endsWith(",0,\r\n"),
          "byte-exact legacy header, order, CRLF, Chinese, embedded CRLF, quoting, compatibility flags and UART blanks");
    check(!h.exportCsv(live,&why) && !why.isEmpty() && fx::bytes(live)==bytes,
          "existing destination never replaced and useful error returned");
    const auto bad=dir.filePath("missing-parent/no.csv");
    check(!h.exportCsv(bad,&why) && !why.isEmpty() && !QFileInfo::exists(bad),"unwritable destination returns error, not success");
    EventHub large;fill(large,QString(96,'s'));
    const auto window=large.snapshot();
    if(!check(window.size()==25000 && window.first().seq==1001 && window.last().seq==26000,
              "live history evicted first 1000 mock events; export is not a complete recording"))return 1;
    for(int i=0;i<3;++i) {
        const auto target=dir.filePath(QString("observer-%1.csv").arg(i));
        QProcess child;child.start(app.applicationFilePath(),{"--observe",target});
        const bool observed=ready(child) && large.exportCsv(target,&why);
        const auto ended=finish(child);const auto report=child.readAllStandardOutput();
        qInfo().noquote()<<report.trimmed();
        check(observed && ended && child.exitCode()==0 && report.contains("FULL_BYTES "+fx::sha(target).toHex()),
              "independent process: first handle already contains all 25,000 retained rows and exact final bytes");
    }
#ifdef Q_OS_LINUX
    const auto limited=dir.filePath("limited.csv");
    QProcess limitedChild;limitedChild.start(app.applicationFilePath(),{"--limited-child",limited});
    check(finish(limitedChild) && limitedChild.exitCode()==0 && !QFileInfo::exists(limited),
          "real short-write limit in test-owned process returns error and publishes no CSV");
#endif
    const auto race=dir.filePath("race.csv");
    QProcess a,b;a.start(app.applicationFilePath(),{"--writer",race,"A-writer"});b.start(app.applicationFilePath(),{"--writer",race,"B-writer"});
    const bool started=ready(a)&&ready(b);
    a.write("G");b.write("G");a.closeWriteChannel();b.closeWriteChannel();
    const bool aDone=finish(a),bDone=finish(b);
    const auto winner=fx::bytes(race);
    check(started && aDone && bDone && ((a.exitCode()==0&&b.exitCode()==3)||(b.exitCode()==0&&a.exitCode()==3)) &&
          winner.count("\r\n")==25001 && (winner.contains("A-writer")!=winner.contains("B-writer")),
          "two independent writers start together; one whole winning snapshot, one explicit rejection");
    check(fx::sha(original)==saved && large.snapshot().first().seq==window.first().seq &&
          large.snapshot().last().seq==window.last().seq && !large.txArmed() && !large.externalCanActive() &&
          QDir(dir.path()).entryList({".radardesk-csv-*.part"},QDir::Files|QDir::Hidden).isEmpty(),
          "original archive SHA and bounded RX history unchanged; no partial files or hardware connection");
    qInfo()<<"LIVE_CSV_ATOMIC"<<checks<<"checks"<<failures<<"failures";return failures?1:0;
}
