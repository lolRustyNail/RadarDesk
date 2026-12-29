// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "archive_find_fixture.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDateTime>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <atomic>
#include <thread>

using namespace rd;
namespace {
int failures=0, checks=0;
void check(bool yes, const char *label) {
    ++checks;
    if (!yes) { ++failures; qCritical() << "FAIL" << label; }
}
bool interrupted(const QString &path,int count,QByteArray *eventBytes) {
    using namespace archive_find_fixture;
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return false;
    const auto header=line({{"type","radardesk"},{"schema",2},{"source","mock"}});
    if (out.write(header)!=header.size()) return false;
    QByteArray bytes;
    for(int i=0;i<count;++i) bytes+=line(event(i));
    if (eventBytes) *eventBytes=bytes;
    return out.write(bytes)==bytes.size() && out.write("{interrupted")==12 && out.flush();
}
QByteArray data(const QString &path) {
    QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv); QTemporaryDir dir;
    const auto p=[&](const char *name){return dir.filePath(QString::fromLatin1(name));};
    const auto raw=p("raw.jsonl"), target=p("new.jsonl");QByteArray events;QString why;
    if(!dir.isValid()||!interrupted(raw,4800,&events))return 2;
    const auto original=archive_find_fixture::hashFile(raw);
    RecoverySource source;
    check(EventHub::inspectRecoverySource(raw,&source,&why)&&!source.identity.isEmpty(),"capture source observation");
    {
        QTemporaryFile stage;RecoveryResult recovered;
        check(EventHub::beginRecoveredPrefix(target,stage,&why),"open private staging output");
        bool privateUntilDone=true;int callbacks=0;qint64 last=0;
        check(EventHub::writeRecoveredPrefix(source,stage.handle(),&recovered,&why,{},[&](qint64 now,qint64 all){
            privateUntilDone &= !QFileInfo::exists(target) && now>=last && all>0 && now<=all;
            last=now;++callbacks;
        }) && privateUntilDone && callbacks>=4 && recovered.eventCount==4800 &&
              recovered.prefixBytes==events.size() && !QFileInfo::exists(target),"monotonic worker progress, no final name before commit");
        check(EventHub::publishRecoveredPrefix(source,stage,target,&why),"owner commits once to unused target");
    }
    const auto saved=data(target);const auto head=saved.indexOf('\n'),end=saved.lastIndexOf('\n',saved.size()-2);
    const auto header=QJsonDocument::fromJson(saved.left(head)).object();
    const auto meta=header["config"].toObject()["recovery"].toObject();
    const auto footer=QJsonDocument::fromJson(saved.mid(end+1)).object();
    check(head>0&&end>head&&saved.mid(head+1,end-head)==events,"all original event bytes preserved exactly");
    check(meta["prefixEventCount"]=="4800" && meta["originalLossUnknown"].toBool() &&
          meta["originalIntegrityUnverified"].toBool() && footer["count"]=="4800" &&
          footer["sha256"].toString().toLatin1()==QCryptographicHash::hash(events,QCryptographicHash::Sha256).toHex(),
          "new checksum and count cover prefix only; original completeness and losses unknown");
    EventHub strict;check(strict.loadReplay(target,&why)&&strict.totalCount()==4800&&!strict.txArmed(),"strict offline replay accepts derived file");
    check(archive_find_fixture::hashFile(raw)==original,"source untouched");
    for(int where=0;where<4;++where){
        QTemporaryFile stage;RecoveryResult result;bool stop=where==0;const auto path=p("cancelled.jsonl");
        check(EventHub::beginRecoveredPrefix(path,stage,&why),"create cancellation test stage");
        const auto ran=EventHub::writeRecoveredPrefix(source,stage.handle(),&result,&why,[&]{return stop;},
            [&](qint64 now,qint64 all) {
                if ((where==1&&now>0&&now<source.bytes)||(where==2&&now>=source.bytes)||
                    (where==3&&now==all)) stop=true;
            });
        check(!ran&&stop&&!why.isEmpty()&&result.eventCount==0&&!QFileInfo::exists(path),"pre-start/read/copy/pre-publish cancellation has no result");
    }
    {
        const auto replaced=p("same-name.jsonl"), displaced=p("old-identity.jsonl");
        check(QFile::copy(raw,replaced),"create independent source");RecoverySource token;
        check(EventHub::inspectRecoverySource(replaced,&token,&why),"observe first identity");
        const auto stamp=QFileInfo(replaced).lastModified();
        QTemporaryFile stage;RecoveryResult result;const auto output=p("identity-result.jsonl");
        check(EventHub::beginRecoveredPrefix(output,stage,&why)&&EventHub::writeRecoveredPrefix(token,stage.handle(),&result,&why),
              "complete private output before simulated file replacement");
        check(QFile::rename(replaced,displaced)&&QFile::copy(displaced,replaced),"replace same name with distinct identical copy");
        {QFile restore(replaced);check(restore.open(QIODevice::ReadWrite)&&restore.setFileTime(stamp,QFileDevice::FileModificationTime),"restore replacement mtime");}
        check(!EventHub::publishRecoveredPrefix(token,stage,output,&why)&&!QFileInfo::exists(output),"same name/size/bytes/mtime but different object rejected before publish");
        QTemporaryFile retry;check(EventHub::beginRecoveredPrefix(output,retry,&why)&&!EventHub::writeRecoveredPrefix(token,retry.handle(),&result,&why),"stale observation refused at worker open");
    }
    {
        QTemporaryFile stage;RecoveryResult got;const auto dst=p("claimed.jsonl");
        check(EventHub::beginRecoveredPrefix(dst,stage,&why)&&EventHub::writeRecoveredPrefix(source,stage.handle(),&got,&why),"complete worker before race");
        {QFile claimant(dst);check(claimant.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&claimant.write("existing")==8,"other caller claims final name");}
        check(!EventHub::publishRecoveredPrefix(source,stage,dst,&why)&&data(dst)=="existing","late independent target is never overwritten");
        check(!EventHub::recoverPrefix(raw,target,&got,&why)&&data(target)==saved&&got.eventCount==0,"sync compatibility API also never overwrites or leaks result on failure");
    }
    {
        const auto dst=p("race.jsonl");std::atomic<int> ready{0},wins{0};std::atomic<bool> go{false};
        auto job=[&]{QTemporaryFile stage;RecoveryResult rr;QString err;bool ok=EventHub::beginRecoveredPrefix(dst,stage,&err)&&
                        EventHub::writeRecoveredPrefix(source,stage.handle(),&rr,&err);
            ++ready;while(!go.load())std::this_thread::yield();
            if(ok&&EventHub::publishRecoveredPrefix(source,stage,dst,&err))++wins;};
        std::thread a(job),b(job);while(ready.load()!=2)std::this_thread::yield();go.store(true);a.join();b.join();
        EventHub verify; check(wins==1&&verify.loadReplay(dst,&why)&&verify.totalCount()==4800,"two simultaneous completions publish exactly one complete output");
    }
    check(archive_find_fixture::hashFile(raw)==original&&QDir(dir.path()).entryList({".radardesk-recovery-*"},QDir::Files|QDir::Hidden|QDir::System).isEmpty(),"original unchanged and no private stage remains");
    qInfo()<<"RECOVERY_TRANSACTION"<<checks<<"checks"<<failures<<"failures";return failures?1:0;
}
