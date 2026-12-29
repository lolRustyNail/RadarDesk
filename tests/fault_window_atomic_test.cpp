// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "core/session_catalog.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QDebug>
#include <QSysInfo>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <cstdio>
#include <limits>

using namespace rd;
namespace af = archive_find_fixture;
namespace fx = bookmark_identity_fixture;
constexpr qint64 allNs = std::numeric_limits<qint64>::max();

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--hold-private-stage") {
        // Child owns only its test stage, deliberately suspended before publication.
        EventHub child;
        QString error;
        if (!child.loadReplay(args[2], &error)) return 3;
        const bool ok = child.exportWindowCancellable(args[3], 0, 0, allNs, &error, {}, [](qint64 done,qint64 total) {
            if (done >= 512 && done < total) {
                std::fputs("PRIVATE_STAGE_READY\n", stdout); std::fflush(stdout);
                QThread::sleep(60);
            }
        });
        return ok ? 0 : 4;
    }
    QTemporaryDir dir;
    EventHub hub;
    QString error;
    int failed = 0, checks = 0, crashOrphans = -1;
    const auto require = [&](bool yes, const QString &why) {
        ++checks;
        qInfo().noquote() << (yes ? "PASS" : "FAIL") << why << (yes ? QString() : error);
        if (!yes) ++failed;
        return yes;
    };
    if (!dir.isValid()) return 2;
    const auto src = dir.filePath("original.jsonl");
    if (!require(af::writeMixed(src) && hub.loadReplay(src,&error),"33,017 synthetic indexed rows; no physical device")) return 1;
    const auto original = fx::sha(src);
    const auto parts = [&] {
        return QDir(dir.path()).entryList({".radardesk-fault-*.part"},QDir::Files|QDir::Hidden);
    };
    const auto snapshot = [&](const QString &name, EventHub::ReplayCancel cancel,
                              EventHub::ReplayProgress progress) {
        error.clear();
        return hub.exportWindowCancellable(dir.filePath(name),0,0,allNs,&error,std::move(cancel),std::move(progress));
    };
    {
        const auto name=QStringLiteral("complete.jsonl"), out=dir.filePath(name);
        bool hidden=true,first=false,late=false; int ticks=0;
        const bool ok=snapshot(name,{},[&](qint64 n,qint64 total) {
            ++ticks; first|=(n==0); late|=(n==total && total==af::Count);
            hidden&=!QFileInfo::exists(out);
        });
        require(ok && hidden && first && late && ticks>4 && parts().isEmpty(),
                "destination absent throughout writing and final progress; stage cleaned");
        const auto a=EventHub::prepareReplay(out,&error);
        require(a && fx::sha(src)==original,"published file strictly validates; original unchanged");
        EventHub reader;
        require(reader.loadReplay(out,&error) && reader.replayArchiveEventCount()==af::Count,
                "second reader sees all rows, not a partial capture");
        const auto saved=fx::sha(out);
        require(!snapshot(name,{},{}) && fx::sha(out)==saved && parts().isEmpty(),
                "existing destination is never replaced");
    }
    // Reopen the named input immediately before the GUI-only publication:
    // its immutable worker result may have been queued while the source changed.
    for (const bool replaceFile : {false, true}) {
        const auto copy = dir.filePath(replaceFile ? "identity-source.jsonl" : "revision-source.jsonl");
        const auto dest = dir.filePath(replaceFile ? "reject-identity.jsonl" : "reject-revision.jsonl");
        const auto kept = copy + ".original";
        QString why;
        require(QFile::copy(src, copy) && hub.loadReplay(copy, &why), "open synthetic post-worker revision source");
        const auto frozen = hub.captureReplayFaultWindowSource(&why);
        bool prepared = false, changed = false, rejected = false;
        {
            QTemporaryFile stage;
            prepared = frozen && EventHub::beginFaultWindow(dest, stage, &why) &&
                EventHub::writeFaultWindowStage(frozen, stage.handle(), af::StartNs, 0, 500000000LL, &why) &&
                !QFileInfo::exists(dest);
            const auto stamp = QFileInfo(copy).lastModified();
            if (replaceFile) {
                // Same bytes/size/mtime and name; the opened file identity differs.
                changed = QFile::rename(copy, kept) && QFile::copy(kept, copy);
                QFile replacement(copy);
                changed = changed && replacement.open(QIODevice::ReadWrite) &&
                          replacement.setFileTime(stamp, QFileDevice::FileModificationTime);
                replacement.close();
            } else {
                changed = af::corruptFirstBlock(copy); // same size/mtime; file change time differs
            }
            changed = changed && QFileInfo(copy).lastModified() == stamp && QFileInfo(copy).size() == QFileInfo(src).size();
            rejected = prepared && changed && !EventHub::publishFaultWindow(frozen, stage, dest, &why);
        }
        require(prepared && changed && rejected && !why.isEmpty() && !QFileInfo::exists(dest) &&
                parts().isEmpty() && fx::sha(src)==original, replaceFile ?
                "same-path byte-identical replacement between finished worker and commit rejected" :
                "same-size/mtime body-only edit between finished worker and commit rejected");
    }
    require(hub.loadReplay(src,&error),"restore original fixture after isolated revision probes");
    for (const QString when : {"before","middle","final"}) {
        const auto name="cancel-"+when+".jsonl";
        bool cancel=when=="before"; int ticks=0;
        const bool result=snapshot(name,[&]{return cancel;},[&](qint64 n,qint64 total){
            ++ticks;
            if ((when=="middle"&&n>=512&&n<total)||(when=="final"&&n==total)) cancel=true;
        });
        require(!result && (when=="before" ? ticks==0 : ticks>=2) && error.contains(QStringLiteral("取消")) &&
                    !QFileInfo::exists(dir.filePath(name)) && parts().isEmpty() && fx::sha(src)==original,
                when+": cancelled without a partial output or stage residue");
    }
    {
        const auto name=QStringLiteral("competing.jsonl"), out=dir.filePath(name);
        bool placed=false;
        const bool ok=snapshot(name,{},[&](qint64 n,qint64 total){
            if (!placed && n==total) {
                QFile other(out);
                placed=other.open(QIODevice::WriteOnly|QIODevice::NewOnly) && other.write("other export") == 12 && other.flush();
            }
        });
        require(!ok && placed && fx::bytes(out)=="other export" && parts().isEmpty() && fx::sha(src)==original,
                "independent creator arriving at the final gate keeps its complete file");
    }
    {
        const auto source=dir.filePath("changing-synthetic-copy.jsonl");
        const auto name=QStringLiteral("reject-change.jsonl");
        bool changed=false;
        if (!require(QFile::copy(src,source) && hub.loadReplay(source,&error),"separate mutable input fixture")) return 1;
        const bool ok=snapshot(name,{},[&](qint64 n,qint64 total){
            // This helper changes one byte in our own copied fixture while retaining size and mtime;
            // a stale identification is not enough to publish the buffered rows.
            if (n==total) changed=af::corruptFirstBlock(source);
        });
        require(changed && !ok && !QFileInfo::exists(dir.filePath(name)) && parts().isEmpty() && fx::sha(src)==original,
                "selected source block changed just before publication; refuse stale result");
        require(hub.loadReplay(src,&error),"reopen unchanged original");
    }
    {
        const auto name=QStringLiteral("replaced-scene.jsonl");
        bool switched=false;
        const bool ok=snapshot(name,{},[&](qint64 n,qint64 total){
            if(n==total){hub.leaveReplay();switched=true;}
        });
        require(switched && !ok && !QFileInfo::exists(dir.filePath(name)) && parts().isEmpty(),
                "leaving replay before commit cannot publish into the next scene");
        require(hub.loadReplay(src,&error),"original remains readable after a scene switch");
    }
    {
        const auto out=dir.filePath("interrupted-output.jsonl");
        const auto decoy=dir.filePath(".radardesk-fault-SAFE00.part");
        require(fx::put(decoy,"independent temporary file"),"another application owns its own similar staging name");
        QProcess child; child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(),{"--hold-private-stage",src,out});
        QByteArray seen; QElapsedTimer deadline; deadline.start();
        while (!seen.contains("PRIVATE_STAGE_READY") && deadline.elapsed()<30000) {
            child.waitForReadyRead(200);
            seen+=child.readAll();
            if (child.state()==QProcess::NotRunning) break;
        }
        const bool prepared=seen.contains("PRIVATE_STAGE_READY"), absent=!QFileInfo::exists(out);
        // Only terminate this test's own deliberately suspended helper. A process crash is not a power cut.
        child.kill(); const bool ended=child.waitForFinished(10000);
        auto orphans=parts();
        orphans.removeAll(QFileInfo(decoy).fileName());
        crashOrphans=int(orphans.size());
        qInfo()<<"INTERRUPTED_STAGE_ORPHANS"<<crashOrphans;
        QMap<QString,QByteArray> retained;
        for (const auto &p:orphans) retained.insert(p,fx::sha(dir.filePath(p)));
        require(prepared && absent && ended && !QFileInfo::exists(out) && fx::sha(src)==original,
                "process terminated mid-stage: no partial final path; source unchanged");
        SessionCatalog catalog;
        bool orphanVisible=false;
        require(catalog.setDirectory(dir.path(),&error),"normal session catalog opens after interruption");
        for(const auto &s:catalog.sessions()) orphanVisible|=s.path.endsWith(".part");
        require(!orphanVisible,"unpublished orphan, if the platform leaves one, is not a capture");
        require(hub.exportWindow(out,0,0,allNs,&error) && EventHub::prepareReplay(out,&error),
                "ordinary retry can publish the complete archive at the intended path");
        bool preserved=fx::bytes(decoy)=="independent temporary file";
        for (auto it=retained.cbegin();it!=retained.cend();++it)
            preserved&=QFileInfo::exists(dir.filePath(it.key())) && fx::sha(dir.filePath(it.key()))==it.value();
        require(preserved,"retry never deletes a similar user-owned file or an unidentified orphan");
    }
    if (args.size()==3 && args[1]=="--evidence-dir") {
        const QJsonObject report{{"syntheticOnly",true},{"platform",QSysInfo::productType()},
            {"qtVersion",QString::fromLatin1(qVersion())},{"rows",af::Count},
            {"casesBeforeSavingReport",checks},{"failures",failed},
            {"unpublishedPartFilesAfterTerminatingOnlyOurChild",crashOrphans},
            {"powerOrKernelFailureTested",false}};
        const QDir evidence(args[2]);
        require(QDir().mkpath(evidence.absolutePath()) &&
                    fx::put(evidence.filePath("atomic-publication.json"),QJsonDocument(report).toJson()),
                "save platform-specific synthetic crash observation (no raw data or user paths)");
    }
    qInfo()<<"FAULT_WINDOW_ATOMIC"<<checks<<"checks"<<failed<<"failures";
    return failed ? 1 : 0;
}
