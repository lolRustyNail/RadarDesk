// SPDX-License-Identifier: MIT
#include "ui/signal_scope.h"
#include "ui/theme.h"
#include <QColor>
#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QLabel>
#include <QComboBox>
#include <QImage>
#include <cmath>
#include <cstdlib>
#include <limits>
using namespace rd;
static void check(bool ok, const char *text) {
    if (!ok) {
        qCritical() << "FAIL" << text;
        std::exit(1);
    }
    qInfo() << "PASS" << text;
}
static ScopeSample sample(QString ch, quint64 seq, qint64 ns, double value, QString sig = "Level",
                          QString unit = "%") {
    ScopeSample s;
    s.channel = ch;
    s.id = 0x321;
    s.signal = sig;
    s.unit = unit;
    s.seq = seq;
    s.monoNs = ns;
    s.epoch = 1;
    s.value = value;
    s.raw = qint64(value * 2);
    s.rawKnown = true;
    s.valid = true;
    s.sourceKey = ch + "/mock";
    s.sourceSeq = seq;
    return s;
}
static QByteArray bytes(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    SignalScope scope;
    scope.resize(880, 465);
    scope.setSeries({sample("CAN0", 0, 0, 0), sample("CAN1", 0, 0, 0)});
    check(scope.seriesCount() == 2, "independent CAN channels");
    quint64 emitted = 0;
    int eventSignals = 0, sampleSignals = 0;
    QObject::connect(&scope, &SignalScope::eventSelected, [&](quint64 seq) {
        emitted = seq;
        ++eventSignals;
    });
    QObject::connect(&scope, &SignalScope::sampleSelected, [&](quint64, qint64) { ++sampleSignals; });
    auto a = sample("CAN0", 1, 1000000, 12.5), b = sample("CAN1", 2, 2000000, 8.0);
    scope.ingest({a, b});
    check(scope.retainedSampleCount() == 2 && scope.retainedBytes() > 0,
          "distinct immutable sample retention");
    check(scope.selectNearest(1000000, "CAN0", "Level") == 1 && emitted == 1,
          "exact cursor sequence link CAN0");
    check(scope.selectNearest(2000000, "CAN1", "Level") == 2 && emitted == 2,
          "exact cursor sequence link CAN1");
    auto *cursor = scope.findChild<QLabel *>("scopeCursorSummary");
    auto *legend = scope.findChild<QTableWidget *>("scopeLegend");
    auto *mode = scope.findChild<QComboBox *>("scopeScaleMode");
    check(cursor && legend && mode, "native shared cursor and scale controls");
    check(scope.scaleMode() == 1, "physical tracks default for a new scope");
    const int eventsBefore = eventSignals, samplesBefore = sampleSignals;
    scope.syncExternalEvent(1, 1000000);
    check(eventSignals == eventsBefore && sampleSignals == samplesBefore,
          "cross-view exact selection is silent");
    check(cursor->text().contains(QStringLiteral("同帧 #1")) &&
              legend->item(0, 4)->text().contains(QStringLiteral("同帧 #1")) &&
              legend->item(1, 4)->text().contains(QStringLiteral("邻近 #2")) &&
              legend->item(1, 4)->text().contains(QStringLiteral("Δ1ms")),
          "exact seq + time versus nearby sample explicitly distinguished");
    scope.syncExternalEvent(1, 2000000);
    check(eventSignals == eventsBefore && sampleSignals == samplesBefore &&
              cursor->text().contains(QStringLiteral("无精确观测样本")) &&
              legend->item(1, 4)->text().contains(QStringLiteral("邻近 #2")) &&
              legend->item(1, 4)->text().contains(QStringLiteral("Δ0ms")),
          "matching timestamp alone is not exact");
    scope.syncExternalEvent(999, 12000000000LL);
    check(!scope.following() && cursor->text().contains(QStringLiteral("无精确观测样本")),
          "outside-window shared time freezes and recenters, without fabricated sample");
    check(eventSignals == eventsBefore && sampleSignals == samplesBefore, "cross-view no feedback loop");
    scope.setFollow(true);
    scope.setSeries({a, b});
    check(scope.retainedSampleCount() == 2, "same descriptor preserves samples");
    auto duplicate = sample("CAN0", 1, 3000000, 10);
    scope.ingest({duplicate});
    check(scope.droppedCount() == 1 && scope.retainedSampleCount() == 2, "duplicate seq rejected");
    auto c = sample("CAN0", 3, 4000000, 9);
    scope.ingest({c});
    auto d = sample("CAN0", 4, 5000000, 80);
    d.valid = false;
    d.gapReason = "mux inactive";
    auto e = sample("CAN0", 5, 6000000, 10);
    e.value = std::numeric_limits<double>::infinity();
    e.rawKnown = false;
    auto f = sample("CAN0", 6, 7000000, 13);
    f.sourceKey = "source/new";
    auto g = sample("CAN0", 7, 8000000, 14);
    g.sourceKey = "source/new";
    g.epoch = 2;
    scope.ingest({d, e, f, g});
    check(scope.retainedSampleCount() == 7, "invalid and discontinuity metadata retained");
    QTemporaryDir temp;
    check(temp.isValid(), "temporary output path");
    QString path = temp.filePath("scope.csv"), err;
    check(scope.exportCsv(path, &err), "CSV exported");
    const QByteArray csv = bytes(path);
    check(csv.contains("seq,host_mono_ns,epoch,source_key,source_seq,direction"),
          "CSV explicit provenance header");
    check(csv.contains("\"CAN0\",\"0x321\",standard,\"Level\",\"%\",1,1000000,1,\"CAN0/"
                       "mock\",1,RX,1,12.5,25,\"\",\"\",\"\"\r\n"),
          "CSV exact golden event row");
    check(csv.contains("mux inactive") && csv.contains(QStringLiteral("非有限工程值").toUtf8()),
          "CSV gap/invalid labels");
    check(csv.contains(QStringLiteral("数据源变更").toUtf8()) &&
              csv.contains(QStringLiteral("采集 epoch 变更").toUtf8()),
          "CSV source and epoch break provenance");
    check(csv.contains(QStringLiteral("重复/倒序事件被拒绝").toUtf8()), "rejected metadata continuity mark");
    check(!scope.exportCsv(path, &err) && bytes(path) == csv, "existing CSV never overwritten");
    scope.setFollow(false);
    scope.setWindowSeconds(30);
    check(!scope.following() && scope.windowSeconds() == 30, "freeze follow and duration");
    scope.setScaleMode(1);
    auto cfg = scope.config();
    scope.setScaleMode(0);
    scope.setFollow(true);
    scope.setWindowSeconds(2);
    scope.applyConfig(cfg);
    check(!scope.following() && scope.windowSeconds() == 30 && scope.scaleMode() == 1,
          "scope config restores physical scale");
    scope.applyConfig(QJsonObject{{"windowSeconds", 10}, {"follow", true}});
    check(scope.scaleMode() == 0, "legacy config retains normalized overlay");
    scope.setScaleMode(1);
    scope.setScaleMode(22);
    check(scope.scaleMode() == 1, "invalid scale mode ignored");
    scope.setSeries({sample("CAN0", 0, 0, 0, "Level", "m"), b});
    check(scope.retainedSampleCount() == 1, "unit change clears only affected series");
    b.definitionKey = "db-change";
    scope.setSeries({sample("CAN0", 0, 0, 0, "Level", "m"), b});
    check(scope.retainedSampleCount() == 0, "semantic DBC mapping change resets affected series");
    scope.clear();
    check(scope.retainedSampleCount() == 0 && scope.seriesCount() == 2, "clear retains selected descriptors");
    auto meta = sample("CAN0", 8, 0, 1, "=FORMULA", "@unit");
    meta.enumLabel = "+cmd";
    meta.gapReason = "-risk";
    meta.sourceKey = "=source";
    scope.setSeries({meta});
    scope.ingest({meta});
    QString safe = temp.filePath("safe.csv");
    check(scope.exportCsv(safe, &err) && bytes(safe).contains("\"'=FORMULA\"") &&
              bytes(safe).contains("\"'@unit\"") && bytes(safe).contains("\"'+cmd\"") &&
              bytes(safe).contains("\"'=source\""),
          "CSV formula-safe metadata");
    scope.clear();
    QVector<ScopeSample> descriptors;
    for (int i = 0; i < 18; ++i)
        descriptors.push_back(sample("CAN0", 0, 0, 0, QString("LongSignal_%1").arg(i)));
    scope.setSeries(descriptors);
    check(scope.seriesCount() == 16, "series cap");
    QVector<ScopeSample> batch;
    for (int i = 0; i < 3500; ++i) {
        for (int j = 0; j < 16; ++j) {
            auto q = sample("CAN0", quint64(i) * 16 + j + 1, qint64(i) * 1000000, 1,
                            QString("LongSignal_%1").arg(j));
            q.gapReason = QString(200, 'X');
            batch.push_back(q);
        }
    }
    scope.ingest(batch);
    check(scope.retainedSampleCount() <= 16000 && scope.retainedBytes() <= 8 * 1024 * 1024 &&
              scope.droppedCount() > 0,
          "global sample and memory caps");
    scope.clear();
    auto angle = sample("CAN1", 0, 0, 0, "Distance", "m");
    auto state = sample("CAN0", 0, 0, 0, "Mode", "");
    scope.setSeries({a, angle, state});
    scope.setFollow(true);
    scope.setScaleMode(1);
    scope.setWindowSeconds(10);
    QVector<ScopeSample> data;
    for (int i = 0; i < 120; ++i) {
        auto x = sample("CAN0", i * 3 + 1, qint64(i) * 80000000, 45 + 18 * std::sin(i * .09));
        auto y = sample("CAN1", i * 3 + 2, qint64(i) * 80000000 + 20000000, 2 + 0.8 * std::cos(i * .11),
                        "Distance", "m");
        auto z = sample("CAN0", i * 3 + 3, qint64(i) * 80000000 + 30000000, (i / 18) % 3, "Mode", "");
        z.enumLabel = z.value == 0 ? "IDLE" : z.value == 1 ? "READY" : "ACTIVE";
        if (i > 50 && i < 59) {
            x.valid = false;
            x.gapReason = "synthetic missing";
        }
        if (i == 85) {
            y.epoch = 2;
            y.gapReason = "synthetic epoch";
        } else if (i > 85)
            y.epoch = 2;
        data.push_back(x);
        data.push_back(y);
        data.push_back(z);
    }
    scope.ingest(data);
    check(scope.retainedSampleCount() == 360,
          "real synthetic multi-unit and state samples fed to actual plot");
    scope.resize(1100, 700);
    scope.show();
    app.processEvents();
    check(scope.selectNearest(4800000000, "CAN0", "Level") != 0, "cursor selects retained event");
    app.processEvents();
    QImage screen = scope.grab().toImage();
    check(!screen.isNull() && screen.width() >= 800, "actual native widget rendered");
    check(legend->rowCount() == 3 && legend->item(0, 1)->text() == "%" && legend->item(1, 1)->text() == "m",
          "separate engineering units retained");
    auto *canvas = scope.findChild<QWidget *>("signalScopeCanvas");
    check(canvas && canvas->minimumHeight() >= 3 * 56 + 57,
          "physical tracks allocate independent lane space");
    const int beforeClick = eventSignals;
    scope.syncExternalEvent(9999, 4800000000LL);
    check(eventSignals == beforeClick && cursor->text().contains(QStringLiteral("无精确观测样本")),
          "external unobserved cursor does not emit");
    scope.setScaleMode(0);
    app.processEvents();
    check(canvas->minimumHeight() == 150, "normalized overlay compact scale");
    scope.setScaleMode(1);
    app.processEvents();
    int curvePixels = 0;
    const QColor first = legend->item(0, 0)->foreground().color(),
                 second = legend->item(1, 0)->foreground().color(),
                 third = legend->item(2, 0)->foreground().color();
    for (int y = 0; y < screen.height(); ++y)
        for (int x = 0; x < screen.width(); ++x) {
            const auto px = screen.pixelColor(x, y);
            if (px == first || px == second || px == third)
                ++curvePixels;
        }
    check(curvePixels > 10 && curvePixels < screen.width() * screen.height() / 20,
          "actual curve colors visible without polygon fill");
    check(scope.minimumSizeHint().width() <= 750, "compact native scope minimum width");
    qInfo() << "Scope minimum logical / DPR" << scope.minimumSizeHint() << scope.devicePixelRatioF();
    scope.resize(qFuzzyCompare(scope.devicePixelRatioF(), 1.0) ? 895 : 790,
                 qFuzzyCompare(scope.devicePixelRatioF(), 1.0) ? 475 : 440);
    scope.syncExternalEvent(181, 4800000000LL);
    app.processEvents();
    if (argc > 1)
        check(scope.grab().save(QString::fromLocal8Bit(argv[1])), "native light scope screenshot");
    const auto light = canvas->grab().toImage();
    const QColor lightBg = light.pixelColor(1, 1);
    check(lightBg == theme::tokens().canvas, "light chart background uses theme token");
    int surfacePixels = 0;
    for (int y = 0; y < light.height(); ++y)
        for (int x = 0; x < light.width(); ++x)
            if (light.pixelColor(x, y) == theme::tokens().surface)
                ++surfacePixels;
    check(surfacePixels > light.width() * light.height() / 3,
          "compact physical chart has real unfilled lane backgrounds");
    const int selectionBefore = eventSignals;
    theme::setAppearance(app, theme::Appearance::Dark);
    scope.refreshTheme();
    app.processEvents();
    const auto dark = canvas->grab().toImage();
    const QColor darkBg = dark.pixelColor(1, 1);
    check(darkBg == theme::tokens().canvas && darkBg != lightBg,
          "dark chart background changes with actual theme");
    check(legend->item(0, 0)->foreground().color() != first &&
              legend->item(1, 0)->foreground().color() != second,
          "runtime curve palette and native legend refresh");
    check(eventSignals == selectionBefore && cursor->text().contains(QStringLiteral("同帧 #181")),
          "theme switch preserves exact cursor identity without signal feedback");
    if (argc > 2)
        check(scope.grab().save(QString::fromLocal8Bit(argv[2])), "native dark scope screenshot");
    theme::setAppearance(app, theme::Appearance::Light);
    scope.refreshTheme();
    // An epoch restart on a clock reset discards previous clock segment.
    auto reset = sample("CAN0", 1, 100, 1);
    reset.epoch = 4;
    scope.ingest({reset});
    check(scope.retainedSampleCount() == 1, "epoch clock reset clears incomparable old time base");
    return 0;
}
