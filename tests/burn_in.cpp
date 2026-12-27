// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include "ui/theme.h"
#include "ui/signal_scope.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QStyleFactory>
#include <QFontDatabase>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QFile>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QTimer>
#include <QEventLoop>
#include <QTableView>
#include <QCheckBox>
#include <QDebug>
#include <QDir>
#include <algorithm>
#include <cmath>
namespace {
qint64 statusKiB(const char *name) {
    QFile f("/proc/self/status");
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    const QString t = QString::fromLocal8Bit(f.readAll());
    QRegularExpression re(QStringLiteral("^%1:\\s+(\\d+)\\s+kB").arg(QString::fromLatin1(name)),
                          QRegularExpression::MultilineOption);
    auto match = re.match(t);
    return match.hasMatch() ? match.captured(1).toLongLong() : -1;
}
void waitFor(int ms) {
    QEventLoop e;
    QTimer::singleShot(ms, &e, &QEventLoop::quit);
    e.exec();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("RadarDeskBurnIn");
    rd::theme::apply(app);
    const QStringList args = app.arguments();
    // Accounting and display-quality are intentionally separate: the
    // recorder must not be confused with the bounded display stream.
    const bool requireZeroLoss = args.contains("--require-zero-loss");
    const bool traceOnly = args.contains("--trace-only");
    const bool noFollow = args.contains("--no-follow"); // diagnostic only
    int seconds = 55;
    if (const int i = args.indexOf("--seconds"); i >= 0 && i + 1 < args.size()) {
        bool ok = false;
        seconds = args.at(i + 1).toInt(&ok);
        if (!ok || seconds < 55 || seconds > 600)
            return 2;
    }
    const int durationMs = seconds * 1000;
    const int captureIndex = args.indexOf("--screenshot-dir");
    const QString screenshots = captureIndex >= 0 && captureIndex + 1 < args.size() ? args.at(captureIndex + 1) : QString();
    QTemporaryDir tmp;
    rd::MainWindow w(nullptr, false, true);
    w.show();
    auto *hub = w.hub();
    QTimer::singleShot(650, &w, [&] {
        hub->stopMock();
        waitFor(120);
        w.addWatch("CAN0", 0x321, false, "DemoLevel");
        w.addWatch("CAN0", 0x321, false, "DemoValue");
        w.addWatch("CAN0", 0x321, false, "Mode");
        auto *scope = w.findChild<rd::SignalScope *>();
        if (scope)
            scope->setWindowSeconds(30);
        auto base = hub->health();
        quint64 observed = 0;
        const auto observer =
            QObject::connect(hub, &rd::EventHub::eventBatch, &w,
                             [&](const QVector<rd::RawEvent> &batch) { observed += batch.size(); });
        const auto path = tmp.filePath("synthetic-burn.jsonl");
        QString err;
        if (!tmp.isValid() || !w.startRecordingAt(path, &err)) {
            qCritical() << "Cannot start burn-in:" << err;
            QObject::disconnect(observer);
            app.exit(1);
            return;
        }
        auto *follow = w.findChild<QCheckBox *>("traceFollow");
        if (follow)
            follow->setChecked(!noFollow);
        QElapsedTimer elapsed, probeClock;
        elapsed.start();
        probeClock.start();
        QVector<qint64> intervals;
        qint64 last = 0;
        QTimer probe;
        probe.setTimerType(Qt::PreciseTimer);
        probe.setInterval(20);
        QObject::connect(&probe, &QTimer::timeout, &w, [&] {
            const qint64 now = probeClock.elapsed();
            intervals.append(now - last);
            last = now;
        });
        probe.start();
        QTimer sampler;
        sampler.setInterval(5000);
        QObject::connect(&sampler, &QTimer::timeout, &w, [&] {
            const auto x = hub->health();
            qInfo().noquote() << "sample ms" << elapsed.elapsed() << "accepted" << x.accepted - base.accepted
                              << "observed" << observed << "recorded" << x.recorded - base.recorded
                              << "drop ingress/display/record" << x.ingressDropped - base.ingressDropped
                              << x.displayDropped - base.displayDropped
                              << x.recordDropped - base.recordDropped << "depth ingress/display/record"
                              << x.ingressDepth << x.displayDepth << x.recordDepth
                              << "history events/bytes evicted" << hub->snapshot().size() << x.historyBytes
                              << x.historyEvicted << "rssKiB" << statusKiB("VmRSS") << "peakKiB"
                              << statusKiB("VmHWM");
        });
        sampler.start();
        hub->setMockRate(2400);
        hub->startMock();
        qInfo()
            << "START" << durationMs << "ms actual native Qt Widgets burn-in, synthetic target 2400/s, baseline RSS KiB"
            << statusKiB("VmRSS") << "profile" << (traceOnly ? "trace-only" : "mixed")
            << "follow" << !noFollow << "requireZeroLoss" << requireZeroLoss;
        auto stage = [&](const char *name) {
            const auto h = hub->health();
            qInfo().noquote() << "STAGE" << name << "ms" << elapsed.elapsed()
                              << "accepted" << h.accepted - base.accepted << "observed" << observed
                              << "recorded" << h.recorded - base.recorded
                              << "drop ingress/display/record" << h.ingressDropped - base.ingressDropped
                              << h.displayDropped - base.displayDropped << h.recordDropped - base.recordDropped;
        };
        stage("trace-start");
        if (!traceOnly) {
            QTimer::singleShot(durationMs * 44 / 100, &w, [&] { stage("scope-start"); w.showScope(); });
            QTimer::singleShot(durationMs * 66 / 100, &w, [&] { stage("stats-start"); w.showStats(); });
            QTimer::singleShot(durationMs * 84 / 100, &w, [&] { stage("trace-return"); w.showTrace(); });
        }
        waitFor(durationMs);
        const auto runMs = elapsed.elapsed();
        probe.stop();
        sampler.stop();
        hub->stopMock();
        w.stopRecording();
        for (int i = 0; i < 50 && hub->health().displayDepth > 0; ++i)
            waitFor(40);
        auto h = hub->health();
        const quint64 accepted = h.accepted - base.accepted, recorded = h.recorded - base.recorded;
        const quint64 ingress = h.ingressDropped - base.ingressDropped,
                      display = h.displayDropped - base.displayDropped,
                      record = h.recordDropped - base.recordDropped;
        std::sort(intervals.begin(), intervals.end());
        auto quantile = [&](double q) {
            return intervals.isEmpty()
                       ? qint64(-1)
                       : intervals.at(std::min(qsizetype(intervals.size() - 1),
                                               qsizetype(std::ceil(q * intervals.size()) - 1)));
        };
        auto *table = w.trace()->findChild<QTableView *>("traceTable");
        qInfo() << "FINAL ms" << runMs << "accepted" << accepted << "observed" << observed << "recorded"
                << recorded << "loss ingress/display/record" << ingress << display << record << "record bytes"
                << QFileInfo(path).size() << "retained events" << hub->snapshot().size() << "trace view rows"
                << (table ? table->model()->rowCount() : -1) << "history estimated bytes" << h.historyBytes
                << "history evictions" << h.historyEvicted << "rssKiB" << statusKiB("VmRSS") << "peakKiB"
                << statusKiB("VmHWM");
        qInfo() << "GUI precise 20ms intervals count" << intervals.size() << "p50" << quantile(.50) << "p95"
                << quantile(.95) << "p99" << quantile(.99) << "max" << quantile(1);
        bool okay = accepted > 80000 && recorded + record == accepted && observed + display == accepted &&
                    h.historyBytes <= 24 * 1024 * 1024 && h.historyEvicted > 0 &&
                    hub->snapshot().size() <= 25000 && intervals.size() > 300;
        const bool noLoss = ingress == 0 && display == 0 && record == 0 &&
                            recorded == accepted && observed == accepted;
        qInfo() << "ZERO-LOSS QUALITY" << (noLoss ? "PASS" : "FAIL")
                << (requireZeroLoss ? "(required)" : "(reported only)");
        if (requireZeroLoss)
            okay = okay && noLoss;
        qInfo() << "SCOPE series" << (scope ? scope->seriesCount() : -1) << "samples"
                << (scope ? scope->retainedSampleCount() : -1) << "retained bytes"
                << (scope ? scope->retainedBytes() : -1) << "evictions"
                << (scope ? scope->droppedCount() : 0);
        okay = okay && scope && scope->seriesCount() == 3 && scope->retainedSampleCount() > 1000 &&
               scope->retainedSampleCount() <= 16000 && scope->retainedBytes() <= 8 * 1024 * 1024;
        QElapsedTimer replayTimer;
        replayTimer.start();
        const bool loaded = w.openReplayAt(path, &err);
        const auto loadMs = replayTimer.elapsed();
        if (!loaded)
            qCritical() << "Replay failed:" << err;
        else {
            const auto loadedCount = hub->totalCount();
            qInfo() << "REPLAY validated count" << loadedCount << "duration ms"
                    << hub->replayDurationNs() / 1000000 << "load ms" << loadMs << "rssKiB"
                    << statusKiB("VmRSS") << "peakKiB" << statusKiB("VmHWM");
            okay = okay && loadedCount == recorded && hub->health().recordDropped == record;
            replayTimer.restart();
            if (!screenshots.isEmpty()) {
                QDir().mkpath(screenshots);
                w.grab().save(QDir(screenshots).filePath("RadarDesk_V080_Long_Replay_End.png"));
            }
            const bool seekOkay = w.seekReplayAt(hub->replayDurationNs() / 2, &err);
            qInfo() << "REPLAY midpoint seek ms" << replayTimer.elapsed() << "cursor count"
                    << hub->totalCount() << "TX armed" << hub->txArmed();
            okay = okay && seekOkay && !hub->txArmed() && hub->totalCount() < loadedCount;
            if (!screenshots.isEmpty())
                w.grab().save(QDir(screenshots).filePath("RadarDesk_V080_Long_Replay_Midpoint.png"));
            hub->leaveReplay();
        }
        qInfo() << (okay && loaded ? "BURN-IN PASS" : "BURN-IN FAIL");
        QObject::disconnect(observer);
        app.exit(okay && loaded ? 0 : 1);
    });
    return app.exec();
}
