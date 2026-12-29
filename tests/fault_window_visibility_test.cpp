// SPDX-License-Identifier: MIT
// A *separate process* observes the final name with no access to the writer or its
// callbacks. Its first successful open must already be a complete validated capture.
#include "core/engine.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>
#include <limits>
using namespace rd;
namespace af = archive_find_fixture;
namespace fx = bookmark_identity_fixture;
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    const auto args=app.arguments();
    if (args.size()==3 && args[1]=="--reader") {
        std::fputs("READER_READY\n",stdout); std::fflush(stdout);
        QElapsedTimer timer; timer.start();
        while(timer.elapsed()<40000) {
            QFile f(args[2]);
            if (!f.open(QIODevice::ReadOnly)) { QThread::msleep(1); continue; }
            const auto size=f.size();
            if (!size || !f.seek(qMax<qint64>(0,size-1024)) || !f.readAll().contains("\"type\":\"footer\"")) {
                std::printf("FIRST_OPEN_PARTIAL size=%lld\n",static_cast<long long>(size));
                return 4;
            }
            f.close();
            EventHub reader; QString error;
            if (!reader.loadReplay(args[2],&error) || reader.replayArchiveEventCount()!=af::Count) {
                std::printf("FIRST_OPEN_INVALID size=%lld\n",static_cast<long long>(size)); return 5;
            }
            std::printf("FIRST_OPEN_COMPLETE size=%lld rows=%d\n",static_cast<long long>(size),af::Count);
            return 0;
        }
        return 6;
    }
    QTemporaryDir dir; QString error; EventHub writer;
    const auto src=dir.filePath("synthetic.jsonl");
    if (!dir.isValid() || !af::writeMixed(src) || !writer.loadReplay(src,&error)) return 1;
    const auto original=fx::sha(src);
    int failures=0;
    for(int i=0;i<3;++i) {
        const auto output=dir.filePath(QString("export-%1.jsonl").arg(i));
        QProcess child; child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(),{"--reader",output});
        QElapsedTimer t; t.start(); QByteArray report;
        while(!report.contains("READER_READY") && t.elapsed()<15000) {
            child.waitForReadyRead(100); report+=child.readAll();
            if (child.state()==QProcess::NotRunning) break;
        }
        const bool started=report.contains("READER_READY");
        const bool saved=started && writer.exportWindow(output,0,0,std::numeric_limits<qint64>::max(),&error);
        const bool ended=child.state()==QProcess::NotRunning || child.waitForFinished(45000);
        if (!ended) { child.kill(); child.waitForFinished(5000); }
        report+=child.readAll();
        const bool valid=saved && EventHub::prepareReplay(output,&error) && fx::sha(src)==original;
        const bool pass=started && ended && child.exitStatus()==QProcess::NormalExit &&
                        child.exitCode()==0 && report.contains("FIRST_OPEN_COMPLETE") && valid;
        qInfo().noquote()<<(pass?"PASS":"FAIL")<<"independent-reader"<<(i+1)
                          <<report.trimmed()<<"final strictly valid and unchanged source"<<valid;
        if (!pass) ++failures;
    }
    return failures ? 1 : 0;
}
