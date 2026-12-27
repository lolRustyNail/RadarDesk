// SPDX-License-Identifier: MIT
#include "ui/channel_stats.h"
#include "ui/theme.h"
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSizePolicy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>

using namespace rd;
namespace {
int checks = 0;
bool okay = true;
bool check(bool pass, const QString &name) {
    ++checks;
    okay &= pass;
    qInfo().noquote() << (pass ? "PASS" : "FAIL") << name;
    return pass;
}
void wait(int ms = 300) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}
QByteArray jsonLine(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'; }
QByteArray fileHash(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!f.atEnd()) {
        const auto chunk = f.read(1024 * 1024);
        if (chunk.isEmpty()) return {};
        hash.addData(chunk);
    }
    return hash.result();
}
RawEvent sample(quint64 seq, qint64 ns, QString source = QStringLiteral("mock/CAN0/rx")) {
    RawEvent e;
    e.seq = seq;
    e.monoNs = ns;
    e.channel = "CAN0";
    e.sourceKey = std::move(source);
    e.can.id = 0x100;
    e.can.data = QByteArray(8, 'X');
    e.data = e.can.data;
    e.sourceSeq = seq;
    e.epoch = 1;
    return e;
}
// Exact local schema2 event-stream checksum. Global seq deliberately has
// gaps, so subtracting seq would be wrong. All raw inputs are synthetic RX.
bool fixture(const QString &path, int count, bool uart = false, quint64 archiveDisplayDrops = 0) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    const auto header = jsonLine({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    if (file.write(header) != header.size()) return false;
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    const QString payload = QString::fromLatin1(QByteArray(uart ? 64 * 1024 : 8, 'X').toBase64());
    for (int i = 0; i < count; ++i) {
        const bool firstCan = i < 5000;
        const QString channel = uart ? QStringLiteral("SERIAL:StatsFixture")
                                    : firstCan ? QStringLiteral("CAN0") : QStringLiteral("CAN1");
        const auto source = uart ? QStringLiteral("serial/") + channel : QStringLiteral("mock/") + channel + "/rx";
        const auto ns = qint64(i) * (uart ? 5000000LL : 250000LL);
        QJsonObject e{{"type", "event"}, {"seq", QString::number(quint64(i) * 2 + 7)},
                      {"monoNs", QString::number(ns)}, {"captureMonoNs", QString::number(ns)}, {"deviceTimestampNs", "-1"},
                      {"channel", channel}, {"sourceKey", source}, {"sourceSeq", QString::number(uart || firstCan ? i + 1 : i - 4999)},
                      {"epoch", "1"}, {"serial", uart}, {"tx", false}, {"txOwner", "0"},
                      {"data64", payload}, {"note", "SYNTHETIC coverage"}};
        if (!uart) {
            e["id"] = firstCan ? 0x100 : 0x321;
            e["fd"] = false; e["extended"] = false; e["brs"] = false;
        }
        const auto row = jsonLine(e);
        if (file.write(row) != row.size()) return false;
        checksum.addData(row);
    }
    const auto footer = jsonLine({{"type", "footer"}, {"count", QString::number(count)}, {"dropped", "0"},
        {"ingressDropped", "0"}, {"displayDropped", QString::number(archiveDisplayDrops)},
        {"sha256", QString::fromLatin1(checksum.result().toHex())}});
    return file.write(footer) == footer.size() && file.flush();
}
QString cell(QTableWidget *t, int r, int c) {
    return t && t->item(r,c) ? t->item(r,c)->text() : QString();
}
QLabel *labelContaining(QWidget &w, const QString &needle) {
    for (auto *label : w.findChildren<QLabel *>()) if (label->text().contains(needle)) return label;
    return nullptr;
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const bool hidpi = qEnvironmentVariableIntValue("RADARDESK_EXPECT_HIDPI") != 0;
    theme::apply(app, theme::Density::Compact, hidpi ? theme::Appearance::Dark : theme::Appearance::Light);
    if (hidpi) { auto font = app.font(); font.setPointSize(11); app.setFont(font); }
    ChannelStatsModel model;
    auto a = sample(101, 1000000000LL);
    auto b = sample(10001, 1000000000LL);
    model.ingest({a,b,b}); // noncontiguous sequence values, duplicate after valid data
    auto snap = model.snapshot(2900000000LL, 2); // window begins exactly at first retained timestamp
    auto cover = assessChannelStatsCoverage(snap, true, true, 3, true);
    check(snap.observedEvents == 2 && cover.counted == 2 && cover.unobservedPrefix == 1 &&
          snap.firstObservedNs == 1000000000LL && snap.windowStartNs == 1000000000LL,
          "prefix denominator uses deduplicated event COUNT, not arbitrary sequence gaps");
    check(cover.windowLeftUncertain && !cover.recordedWindowCovered && !cover.cumulativePrefixCovered,
          "equal-time cutoff may include omitted equal-time events, conservatively unknown");
    snap = model.snapshot(3000000000LL, 2);
    cover = assessChannelStatsCoverage(snap, true, true, 3, true);
    check(snap.windowStartNs == 1100000000LL && cover.recordedWindowCovered && !cover.cumulativePrefixCovered,
          "strictly earlier first observation proves omitted prefix outside this delivered window, not cumulative full archive");
    check(!assessChannelStatsCoverage(snap, true, true, 2, false).recordedWindowCovered &&
          !assessChannelStatsCoverage(snap, true, true, 1, true).prefixConsistent &&
          assessChannelStatsCoverage(snap, true, true, 1, true).unobservedPrefix == 0 &&
          !assessChannelStatsCoverage(snap, false, false, 0, false).recordedWindowCovered,
          "unconfirmed cursor, inconsistent count and live mode cannot claim recorded window coverage");
    model.clear(); snap = model.snapshot(3000000000LL, 2);
    check(snap.observedEvents == 0 && snap.firstObservedNs < 0 &&
          assessChannelStatsCoverage(snap, true, true, 3, true).windowLeftUncertain,
          "empty observation following clear is not a full-archive zero");
    QVector<RawEvent> sources;
    for (int i=0; i<65; ++i) sources.append(sample(i+1, 2000000000LL, QStringLiteral("synthetic/%1").arg(i)));
    model.ingest(sources); snap = model.snapshot(2100000000LL, 2);
    cover = assessChannelStatsCoverage(snap, true, true, 65, true);
    check(snap.observedEvents == 65 && cover.counted == 64 && cover.unobservedPrefix == 0 &&
          cover.sourceWindowLimited && !cover.cumulativePrefixCovered && !cover.recordedWindowCovered,
          "ignored source already delivered, distinct from omitted archive prefix and prevents covered-window claim");
    snap = model.snapshot(5000000000LL, 2);
    cover = assessChannelStatsCoverage(snap, true, true, 65, true);
    check(cover.recordedWindowCovered && !cover.cumulativePrefixCovered,
          "old source-limit events expired from current bins but cumulative still limited");

    QTemporaryDir temp;
    QString why;
    const auto path = temp.filePath("stats-cross-channel.jsonl");
    if (!check(temp.isValid() && fixture(path, 30000), "write deterministic checksummed 30k strict cross-channel RX fixture")) return 1;
    const auto original = fileHash(path);
    EventHub hub;
    hub.setMockAllowed(false);
    ChannelStatsPanel panel(&hub);
    panel.resize(620, 520); panel.show(); wait(100);
    auto *stats = panel.findChild<QTableWidget *>("channelStatsTable");
    auto *talkers = panel.findChild<QTableWidget *>("channelStatsTalkers");
    auto *scope = panel.findChild<QLabel *>("channelStatsCoverage");
    auto *window = panel.findChild<QComboBox *>("channelStatsWindow");
    auto *clear = panel.findChild<QPushButton *>("channelStatsClear");
    if (!check(stats && talkers && scope && window && clear && !original.isEmpty(), "actual native statistics widget/coverage/clear controls")) return 1;
    if (!check(hub.loadReplay(path,&why), "strictly reopen 30k synthetic events: " + why)) return 1;
    window->setCurrentIndex(window->findData(10)); wait();
    const auto health = hub.health();
    check(hub.replayCursorIndexConfirmed() && hub.totalCount() == 30000 && hub.snapshot().size() == 25000 &&
          health.historyBytes <= 24*1024*1024 && !health.ingressDropped && !health.displayDropped && !health.recordDropped &&
          hub.replaySources().can.contains("CAN0") && hub.replaySources().can.contains("CAN1") && !hub.txArmed(),
          "whole archive knows both channels and exact 30k count; retained suffix 25k / 24MiB bound with zero original loss");
    check(stats->rowCount() == 1 && cell(stats,0,0).startsWith("CAN1") && cell(stats,0,1)=="25000" &&
          cell(stats,0,3)=="25000" && cell(stats,0,5)=="2500.0" &&
          scope->text().contains("25000 / 前缀 30000") && scope->text().contains("累计非全档") &&
          scope->text().contains("窗覆盖未知") && scope->toolTip().contains("前缀 5000") && scope->toolTip().contains("不是事件序号"),
          "EOF 10s native table keeps actual observed25k and explicitly reports missing prefix coverage; missing CAN0 not falsely a full-archive zero");
    check(talkers->rowCount() == 1 && cell(talkers,0,3).contains("100.0%") &&
          talkers->horizontalHeaderItem(3)->text() == QStringLiteral("观测占比") &&
          talkers->item(0,3)->toolTip().contains("不代表整档占比") && !cell(talkers,0,3).startsWith("≥"),
          "hotspot share is exact relative to observed denominator only, not asserted full-archive lower bound");
    const auto rect = QRect(scope->mapTo(&panel, QPoint()), scope->size());
    const int requiredHeight = scope->heightForWidth(scope->width());
    qInfo() << "native coverage geometry" << panel.size() << rect << "requiredHeight" << requiredHeight << "DPR" << panel.devicePixelRatioF();
    check((!hidpi || panel.devicePixelRatioF()>1.0) && scope->isVisible() && panel.rect().contains(rect) &&
          scope->sizePolicy().horizontalPolicy() == QSizePolicy::Ignored && requiredHeight > 0 &&
          scope->height() >= requiredHeight, "narrow native coverage label remains visible with full wrapped height and no added minimum width");
    if (argc > 1) check(panel.grab().save(QString::fromLocal8Bit(argv[1])), "native partial-coverage screenshot");
    window->setCurrentIndex(window->findData(2)); wait();
    check(cell(stats,0,1)=="25000" && cell(stats,0,3)=="8000" && cell(stats,0,5)=="4000.0" &&
          scope->text().contains("累计非全档") && scope->text().contains("档案窗无已知截断") &&
          !scope->text().contains("窗覆盖未知"), "same EOF 2s from fully retained range keeps correct fixed numerator/rate and distinguishes incomplete cumulative");
    clear->click(); wait();
    check(stats->rowCount()==0 && scope->text().contains("观测 0 / 前缀 30000") &&
          scope->text().contains("窗覆盖未知") && hub.totalCount()==30000 && fileHash(path)==original,
          "button clears only statistics, not current replay count or original file; empty observation explicitly unknown");
    hub.seekReplay(1000000000LL); wait();
    check(hub.replayCursorIndexConfirmed() && hub.totalCount()==4001 && stats->rowCount()==1 && cell(stats,0,0).startsWith("CAN0") &&
          scope->text().contains("4001 / 前缀 4001") && scope->text().contains("档案窗无已知截断") &&
          !scope->text().contains("累计非全档"), "earlier exact seek resets observation and proves full recorded prefix without inventing future CAN1");
    hub.seekReplay(6500000000LL); window->setCurrentIndex(window->findData(10)); wait();
    check(hub.totalCount()==26001 && stats->rowCount()==2 && cell(stats,0,1)=="3999" && cell(stats,1,1)=="21001" &&
          scope->text().contains("25000 / 前缀 26001") && scope->toolTip().contains("前缀 1001") && scope->text().contains("窗覆盖未知"),
          "second seek computes current omitted count, not cumulative history eviction or global seq");
    // Deliberately outrun the existing 256-event replay batch at 16x. No
    // additional archive scan, transport change, or transmitted frame.
    bool sawUnconfirmed = false;
    const auto conn = QObject::connect(&hub, &EventHub::replayPositionChanged, &panel, [&](qint64, qint64){
        if (hub.replayPlaying() && !hub.replayCursorIndexConfirmed()) sawUnconfirmed = true;
    });
    hub.seekReplay(0); hub.setReplaySpeed(16.0); hub.playReplay(); wait(250); hub.pauseReplay(); wait();
    QObject::disconnect(conn);
    check(sawUnconfirmed && !hub.replayPlaying() && !hub.replayCursorIndexConfirmed() &&
          scope->text().contains("游标分发待确认") && !scope->text().contains("档案窗无已知截断") && !hub.txArmed(),
          "actual batched replay at high speed marks prefix not yet confirmed; pause does not fabricate coverage");
    hub.seekReplay(2000000000LL); wait();
    check(hub.replayCursorIndexConfirmed() && hub.totalCount()==8001 && !scope->text().contains("游标分发待确认") &&
          scope->text().contains("8001 / 前缀 8001"), "explicit validated seek resolves pending prefix uncertainty without scanning extra blocks");
    hub.rejectPreparedReplayRead(hub.replayArchive(), QStringLiteral("Synthetic unavailable archive fixture")); wait();
    check(hub.replayMode() && !hub.replayArchive() && !hub.replayCursorIndexConfirmed() &&
          scope->text().contains("回放源不可用") && stats->rowCount()==0 && !hub.txArmed() && fileHash(path)==original,
          "invalid replay remains locked, coverage explicitly unavailable, file unchanged");
    hub.leaveReplay(); wait();
    check(!hub.replayMode() && !hub.replayCursorIndexConfirmed() && scope->text().contains("统计仅本面板观测"),
          "exit replay clears coverage context and restores live observation wording");

    const auto uartPath = temp.filePath("stats-byte-bound.jsonl");
    if (!check(fixture(uartPath,390,true,9), "write synthetic byte-budget UART fixture with original display drop metadata")) return 1;
    const auto uartHash = fileHash(uartPath);
    check(hub.loadReplay(uartPath,&why) && hub.totalCount()==390, "strict byte-bound fixture opens");
    window->setCurrentIndex(window->findData(10)); wait();
    const auto uartN = hub.snapshot().size();
    check(uartN>0 && uartN<390 && hub.health().historyBytes<=24*1024*1024 && hub.health().displayDropped==9 &&
          stats->rowCount()==1 && cell(stats,0,1).toULongLong()==quint64(uartN) && scope->text().contains("窗覆盖未知") &&
          labelContaining(panel,"原档声明丢弃") && !scope->text().contains("有显示丢弃（系统累计）"),
          "24MiB cap truncates before event cap, prefix coverage explicit; recorded display loss distinct from replay dispatch");
    hub.leaveReplay(); wait();
    ChannelStatsPanel live(nullptr);
    HealthStats liveHealth;
    liveHealth.displayDropped=5;
    live.setHealth(liveHealth); live.ingest({a,b}); live.resize(620,520); live.show(); wait();
    auto *liveScope = live.findChild<QLabel *>("channelStatsCoverage");
    auto *liveStats = live.findChild<QTableWidget *>("channelStatsTable");
    const auto *loss = labelContaining(live,"系统级累计");
    check(liveScope && liveScope->text().contains("有显示丢弃（系统累计）") &&
          liveScope->toolTip().contains("不等于录制丢失") && loss && loss->text().contains("显示丢弃 5") &&
          loss->text().contains("记录丢弃 0") && cell(liveStats,0,1)=="2" && !liveScope->text().contains("前缀"),
          "live cumulative display drops visible separately from recorded loss and actual observed counters; no archive coverage claim");
    check(fileHash(path)==original && fileHash(uartPath)==uartHash && !hub.txArmed() && !hub.externalCanActive(),
          "both original synthetic captures byte-identical, no hardware or TX");
    qInfo() << "STATS COVERAGE" << (okay ? "PASS" : "FAIL") << checks << "checks";
    return okay ? 0 : 1;
}
