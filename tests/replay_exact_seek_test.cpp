// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "tests/dense_replay_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
using namespace rd;
namespace fx=rd::dense_replay_fixture;
namespace af=rd::archive_find_fixture;
namespace sf=rd::bookmark_identity_fixture;
namespace {
int failures=0;
bool check(bool value,const char *message) {
    std::fprintf(stderr,"%s %s\n",value?"PASS":"FAIL",message);
    if(!value)++failures;
    return value;
}
bool runUntil(const std::function<bool()> &condition,int timeoutMs) {
    QElapsedTimer t;t.start();
    while(!condition()&&t.elapsed()<timeoutMs){
        QEventLoop wait;QTimer::singleShot(15,&wait,&QEventLoop::quit);wait.exec();
    }
    return condition();
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir tmp;
    using Status=EventHub::ExactSeekStatus;
    QString why;
    const auto path=tmp.filePath("dense.jsonl");
    if(!check(tmp.isValid()&&fx::write(path),"write strict synthetic 30000 equal-time frames"))return 1;
    const auto identity=af::hashFile(path);
    const auto archive=EventHub::prepareReplay(path,&why);
    EventHub hub;
    int tx=0,maxBatch=0,resets=0;
    QObject::connect(&hub,&EventHub::physicalCanTxRequested,&app,[&](quint64,const QString &,const CanPacket &){++tx;});
    QObject::connect(&hub,&EventHub::eventBatch,&app,[&](const QVector<RawEvent>& rows){maxBatch=qMax(maxBatch,int(rows.size()));});
    QObject::connect(&hub,&EventHub::reset,&app,[&]{++resets;});
    if(!check(archive&&hub.installPreparedReplay(archive,&why)&&hub.replayCursorIndex()==fx::Count&&
              !hub.retainedEventTime(fx::seq(1))&&EventHub::replayFileSha256(archive)==identity,
              "verified EOF tail has bounded history, excludes early dense frame"))return 1;
    RawEvent inspected;
    check(EventHub::inspectReplayEvent(archive,fx::seq(1),fx::ClusterNs,&inspected,&why)&&
              fx::matches(inspected,1,fx::Timeline::TrailingTime),
          "independent target block inspection verifies original identity and bytes");
    const auto timeSeek=EventHub::prepareReplaySeek(archive,fx::ClusterNs-fx::FirstNs,&why);
    if(!check(timeSeek&&hub.applyPreparedReplaySeek(timeSeek,&why)&&hub.replayCursorIndex()==fx::Dense+1&&
                hub.replayCursorIndexConfirmed()&&!hub.retainedEventTime(fx::seq(1))&&hub.snapshot().size()==25000,
                "ordinary time seek still includes whole equal-time prefix and caps history"))return 1;
    const auto beforeIndex=hub.replayCursorIndex();const auto beforeTime=hub.replayPositionNs();
    Status status=Status::Missing;
    const auto exact=EventHub::prepareExactReplaySeek(archive,fx::seq(1),fx::ClusterNs,&status,&why);
    if(!check(exact&&status==Status::Prepared&&hub.replayCursorIndex()==beforeIndex&&hub.replayPositionNs()==beforeTime,
              "exact preparation verifies target without mutating hub"))return 1;
    if(!check(hub.applyPreparedReplaySeek(exact,&why)&&hub.replayCursorIndex()==2&&
              hub.replayPositionNs()==fx::ClusterNs-fx::FirstNs&&!hub.replayCursorIndexConfirmed()&&
              hub.snapshot().size()==2&&fx::matches(hub.snapshot().last(),1,fx::Timeline::TrailingTime)&&maxBatch<=256,
              "exact prefix ends at original frame; later same-time frames not claimed observed"))return 1;
    const int late=29000;
    const auto lateSeek=EventHub::prepareExactReplaySeek(archive,fx::seq(late),fx::ClusterNs,&status,&why);
    if(!check(lateSeek&&status==Status::Prepared&&hub.applyPreparedReplaySeek(lateSeek,&why)&&
              hub.replayCursorIndex()==quint64(late+1)&&hub.snapshot().size()==25000&&
              fx::matches(hub.snapshot().last(),late,fx::Timeline::TrailingTime)&&
              hub.health().historyBytes<=24LL*1024*1024&&maxBatch<=256&&!hub.replayCursorIndexConfirmed(),
              "late exact target retained within original row/byte limits; all emission batches retain cap"))return 1;
    const auto confirmedArchive=hub.replayArchive();
    const auto indexBeforeFailure=hub.replayCursorIndex();
    const auto posBeforeFailure=hub.replayPositionNs();
    const auto resetsBeforeFailure=resets;
    const auto unchanged=[&] {
        return hub.replayArchive()==confirmedArchive&&hub.replayCursorIndex()==indexBeforeFailure&&
               hub.replayPositionNs()==posBeforeFailure&&resets==resetsBeforeFailure&&!hub.replayPlaying();
    };
    check(!EventHub::prepareExactReplaySeek(archive,fx::seq(1)+1,fx::ClusterNs,&status,&why)&&
              status==Status::Missing&&unchanged(),
          "sparse missing sequence is Missing, no scene mutation");
    check(!EventHub::prepareExactReplaySeek(archive,fx::seq(1),fx::ClusterNs+1,&status,&why)&&
              status==Status::Missing&&unchanged(),
          "same sequence wrong original timestamp is Missing, valid archive retained");
    check(!EventHub::prepareExactReplaySeek(archive,fx::seq(1),fx::ClusterNs,&status,&why,[]{return true;})&&
              status==Status::Cancelled&&unchanged(),
          "exact preparation explicit cancellation before reading does not alter current state");
    bool cancelAfterBlock=false;
    check(!EventHub::prepareExactReplaySeek(archive,fx::seq(late),fx::ClusterNs,&status,&why,
              [&]{return cancelAfterBlock;},[&](qint64,qint64){cancelAfterBlock=true;})&&
              status==Status::Cancelled&&cancelAfterBlock&&unchanged(),
          "cancellation between verified bounded history blocks does not apply partial result");

    const auto otherPath=tmp.filePath("other-copy.jsonl");
    if(!check(QFile::copy(path,otherPath),"separate byte-identical original copy"))return 1;
    const auto other=EventHub::prepareReplay(otherPath,&why);
    if(!check(other&&hub.installPreparedReplay(other,&why)&&!hub.applyPreparedReplaySeek(exact,&why)&&
              hub.replayArchive()==other&&hub.replayCursorIndex()==fx::Count,
              "stale exact prepared result cannot be applied to different archive instance despite equal file bytes"))return 1;
    const auto badPath=tmp.filePath("bad-target.jsonl");
    if(!check(QFile::copy(path,badPath),"separate target-block corruption fixture"))return 1;
    const auto badArchive=EventHub::prepareReplay(badPath,&why);
    if(!check(badArchive&&hub.installPreparedReplay(badArchive,&why)&&af::corruptFirstBlock(badPath),
               "verify separate archive then modify exact target index block with same size/mtime"))return 1;
    const auto modified=af::hashFile(badPath);
    check(!EventHub::prepareExactReplaySeek(badArchive,fx::seq(1),fx::ClusterNs,&status,&why)&&
              status==Status::ReadFailure&&hub.replayArchive()==badArchive,
          "target block failure is typed ReadFailure, preparation itself never mutates hub");
    const auto rawProblem=why;
    hub.rejectPreparedReplayRead(badArchive,rawProblem);
    check(hub.replayMode()&&!hub.replayArchive()&&!hub.txArmed()&&af::hashFile(badPath)==modified,
          "ReadFailure invalidates only matching archive, keeps replay lock and does not repair original bytes");
    if(!check(hub.installPreparedReplay(other,&why),"replace damaged archive before late read-error rejection"))return 1;
    hub.rejectPreparedReplayRead(badArchive,rawProblem);
    check(hub.replayArchive()==other,"late ReadFailure cannot invalidate unrelated active archive");

    const auto changedAfterPath=tmp.filePath("changed-after-prepare.jsonl");
    if(!check(QFile::copy(path,changedAfterPath),"another disposable application-time proof fixture"))return 1;
    auto changedAfter=EventHub::prepareReplay(changedAfterPath,&why);
    if(!check(changedAfter&&hub.installPreparedReplay(changedAfter,&why),"open separate exact-apply source"))return 1;
    const auto preparedBeforeChange=EventHub::prepareExactReplaySeek(changedAfter,fx::seq(1),fx::ClusterNs,&status,&why);
    if(!check(preparedBeforeChange&&status==Status::Prepared&&af::corruptFirstBlock(changedAfterPath),
              "target initially prepared, then its exact indexed bytes changed"))return 1;
    check(!hub.applyPreparedReplaySeek(preparedBeforeChange,&why)&&hub.replayMode()&&!hub.replayArchive()&&!hub.txArmed(),
          "apply rechecks actual target suffix block; stale prepared exact event never published");

    const auto finalPath=tmp.filePath("dense-final.jsonl");
    if(!check(fx::write(finalPath,fx::Timeline::FinalCluster),"separate positive-duration archive with dense final timestamp"))return 1;
    const auto finalIdentity=af::hashFile(finalPath);
    auto finalArchive=EventHub::prepareReplay(finalPath,&why);
    if(!check(finalArchive&&hub.installPreparedReplay(finalArchive,&why),"verified final cluster"))return 1;
    const auto lastTimeEarly=EventHub::prepareExactReplaySeek(finalArchive,fx::seq(1),fx::ClusterNs,&status,&why);
    if(!check(lastTimeEarly&&hub.applyPreparedReplaySeek(lastTimeEarly,&why)&&hub.replayPositionNs()==hub.replayDurationNs()&&
              hub.replayCursorIndex()==2&&!hub.replayCursorIndexConfirmed(),
              "exact early event at final timestamp is not true EOF"))return 1;
    QVector<quint64> resumed;
    const auto watch=QObject::connect(&hub,&EventHub::eventBatch,&app,[&](const QVector<RawEvent>& rows){
        for(const auto &r:rows)resumed.append(r.seq);
    });
    hub.playReplay();
    const bool ended=runUntil([&]{return !hub.replayPlaying()&&hub.replayCursorIndex()==fx::Count;},18000);
    QObject::disconnect(watch);
    bool exactRemaining=ended&&resumed.size()==fx::Count-2;
    for(qsizetype i=0;exactRemaining&&i<resumed.size();++i)exactRemaining=resumed[i]==fx::seq(int(i)+2);
    check(exactRemaining&&hub.replayCursorIndexConfirmed()&&maxBatch<=256,
          "resume at final time consumes remaining equal-time ordinals once, no duplicate or skip");
    const auto restartCount=resets;
    hub.playReplay();
    check(hub.replayPlaying()&&hub.replayCursorIndex()==1&&hub.replayPositionNs()==0&&resets==restartCount+1,
          "only genuine positive-duration EOF restarts at ordinary inclusive start");
    hub.pauseReplay();

    const auto staticPath=tmp.filePath("dense-static.jsonl");
    if(!check(fx::write(staticPath,fx::Timeline::Static),"separate all-same-timestamp static archive"))return 1;
    const auto staticIdentity=af::hashFile(staticPath);
    auto staticArchive=EventHub::prepareReplay(staticPath,&why);
    if(!check(staticArchive&&hub.installPreparedReplay(staticArchive,&why),"strict valid zero-duration dense archive"))return 1;
    auto staticExact=EventHub::prepareExactReplaySeek(staticArchive,fx::seq(1),fx::ClusterNs,&status,&why);
    if(!check(staticExact&&hub.applyPreparedReplaySeek(staticExact,&why)&&hub.replayDurationNs()==0&&
              hub.replayPositionNs()==0&&hub.replayCursorIndex()==2&&!hub.replayCursorIndexConfirmed()&&
              fx::matches(hub.snapshot().last(),1,fx::Timeline::Static),
              "exact static archive target accessible without fabricated time"))return 1;
    const auto staticResets=resets;hub.playReplay();
    check(!hub.replayPlaying()&&hub.replayCursorIndex()==2&&resets==staticResets&&hub.replayPositionNs()==0,
          "zero-duration still static and exact cursor is preserved on Play attempt");

    for(bool asc:{false,true}){
        const auto small=tmp.filePath(asc?"exact.asc":"exact-native.jsonl");
        if(!check(sf::put(small,sf::sample(asc,false)),"tiny native/ASC exact seek fixture"))return 1;
        auto a=EventHub::prepareReplay(small,&why);
        if(!check(a&&hub.installPreparedReplay(a,&why),"strict native/ASC open"))return 1;
        auto s=EventHub::prepareExactReplaySeek(a,2,1000000,&status,&why);
        check(s&&status==Status::Prepared&&hub.applyPreparedReplaySeek(s,&why)&&hub.replayCursorIndex()==2&&
                  hub.replayCursorIndexConfirmed()&&hub.retainedEventTime(2)==1000000&&hub.snapshot().last().can.id==0x311,
              "exact original native/ASC sequence and timestamp use same verified ordinal contract");
    }
    const auto legacyPath=tmp.filePath("exact-schema1.jsonl");
    if(!check(af::writeLegacy(legacyPath,false),"small legacy schema1 fixture"))return 1;
    auto legacy=EventHub::prepareReplay(legacyPath,&why);
    if(!check(legacy&&hub.installPreparedReplay(legacy,&why),"strict legacy content validated"))return 1;
    auto leg=EventHub::prepareExactReplaySeek(legacy,77,5,&status,&why);
    check(leg&&status==Status::Prepared&&hub.applyPreparedReplaySeek(leg,&why)&&hub.replayCursorIndex()==1&&
              hub.replayCursorIndexConfirmed()&&hub.retainedEventTime(77)==5,
          "exact legacy event verified, no fabricated timestamp or schema upgrade");
    check(af::hashFile(path)==identity&&af::hashFile(otherPath)==identity&&af::hashFile(finalPath)==finalIdentity&&
            af::hashFile(staticPath)==staticIdentity&&!tx&&!hub.externalCanActive()&&!hub.txArmed(),
          "unchanged original files and hardware/TX locked throughout");
    std::fprintf(stderr,"EXACT REPLAY SEEK %s\n",failures?"FAILED":"ALL PASS");
    return failures?1:0;
}
