// SPDX-License-Identifier: MIT
#include "ui/channel_stats.h"
#include <QApplication>
#include "ui/theme.h"
#include <QTableWidget>
#include <QTimer>
#include <QEventLoop>
#include <QImage>
#include <QFileInfo>
#include <QDebug>
using namespace rd;
static RawEvent can(quint64 seq, qint64 ns, QString channel, quint32 id, bool tx = false, bool fd = true,
                    bool brs = false, bool ext = false, quint64 sourceSeq = 0, quint64 epoch = 1) {
    RawEvent e;
    e.seq = seq;
    e.monoNs = ns;
    e.channel = channel;
    e.sourceKey = "mock/" + channel;
    e.tx = tx;
    e.can.id = id;
    e.can.fd = fd;
    e.can.brs = brs;
    e.can.extended = ext;
    e.can.data = QByteArray(fd ? 12 : 8, 'x');
    e.data = e.can.data;
    e.sourceSeq = sourceSeq;
    e.epoch = epoch;
    return e;
}
static RawEvent uart(quint64 seq, qint64 ns, QString source, int bytes) {
    RawEvent e;
    e.seq = seq;
    e.monoNs = ns;
    e.channel = source;
    e.sourceKey = "serial/" + source;
    e.serial = true;
    e.data = QByteArray(bytes, 'z');
    e.sourceSeq = 1;
    e.epoch = 1;
    return e;
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    bool ok = true;
    auto check = [&](bool pass, const char *name) {
        ok &= pass;
        qInfo() << (pass ? "PASS" : "FAIL") << name;
    };
    ChannelStatsModel m;
    const QVector<RawEvent> first = {can(1, 0, "CAN0", 0x100, false, true, true, false, 1),
                                     can(2, 100000000, "CAN0", 0x100, true, false, false, false, 3),
                                     can(3, 200000000, "CAN0", 0x100, false, true, false, true, 2),
                                     can(4, 300000000, "CAN1", 0x321, false, false, false, false, 1),
                                     uart(5, 400000000, "SERIAL:V1", 5),
                                     uart(6, 500000000, "SERIAL:V2", 7),
                                     can(7, 600000000, "CAN0", 0x200, false, true, false, false, 1, 2)};
    m.ingest(first);
    m.ingest(first); // replayed pending event batch is ignored by global sequence
    auto s = m.snapshot(1000000000, 2);
    check(s.rows.size() == 4, "Separate CAN0/CAN1 and two UART channels");
    const auto &c = s.rows.at(0);
    check(c.total.rx == 3 && c.total.tx == 1 && c.total.payload == 44,
          "Exact cumulative RX/TX/payload with duplicate batch rejected");
    check(c.window.fd == 3 && c.window.classic == 1 && c.window.brs == 1 && c.window.standard == 3 &&
              c.window.extended == 1,
          "FD/Classic/BRS/STD/EXT counts");
    check(c.missing == 1 && c.nonIncreasing == 1, "Source-sequence gap/reorder; new epoch no false loss");
    check(c.recentIds == 3 && s.talkers.size() == 4, "Unique ID separates STD and EXT; UART excluded");
    check(s.talkers.at(0).id == 0x100 && s.talkers.at(0).rx == 1 && s.talkers.at(0).tx == 1,
          "Top talker exact RX/TX");
    check(c.peakOneSecond == 4 && c.window.rx + c.window.tx == 4,
          "Rolling one-second peak and window rate numerator");
    check(s.rows.at(2).serial && s.rows.at(2).total.payload == 5 && s.rows.at(3).total.payload == 7,
          "Independent UART exact payload");
    s = m.snapshot(12000000000LL, 2);
    check(s.rows[0].window.rx == 0 && s.rows[0].window.tx == 0 && s.rows[0].total.rx == 3 &&
              s.talkers.isEmpty(),
          "Idle window expires while total retained");
    m.clear();
    check(m.snapshot(0).rows.isEmpty() && m.idSampleCount() == 0, "Clear resets only statistical state");
    QVector<RawEvent> burst;
    burst.reserve(4096);
    quint64 next = 0;
    for (int j = 0; j < 20; ++j) {
        burst.clear();
        for (int i = 0; i < 4096; ++i) {
            ++next;
            burst.append(
                can(next, next * 1000, "CAN0", quint32(next % 2048), false, true, false, false, next));
        }
        m.ingest(burst);
    }
    s = m.snapshot(qint64(next * 1000), 2);
    check(s.rows[0].total.rx == next && s.rows[0].window.rx == next &&
              m.idSampleCount() == ChannelStatsModel::MaxIdSamples,
          "High-rate burst exact aggregate, bounded ID samples");
    check(s.idSampleLimited && s.rows[0].recentIdsLowerBound, "ID sample limitation explicit");
    m.clear();
    auto mr = can(1, 0, "CAN0", 0x100, false, true, false, false, 1);
    mr.sourceKey = "mock/CAN0/rx";
    auto mt = can(2, 1, "CAN0", 0x100, true, true, false, false, 1);
    mt.sourceKey = "local/CAN0/tx";
    auto mr2 = mr;
    mr2.seq = 3;
    mr2.monoNs = 2;
    mr2.sourceSeq = 2;
    m.ingest({mr, mt, mr2});
    s = m.snapshot(2, 2);
    check(s.rows.size() == 1 && s.rows[0].total.rx == 2 && s.rows[0].total.tx == 1 &&
              s.rows[0].nonIncreasing == 0 && s.talkers.size() == 1,
          "Mock channel merges RX/TX but preserves independent source sequence");
    m.clear();
    QVector<RawEvent> many;
    for (int i = 0; i < 70; ++i)
        many.append(uart(i + 1, 1000000, QString("SERIAL:%1").arg(i), 1));
    m.ingest(many);
    s = m.snapshot(1000000);
    check(m.sourceCount() == ChannelStatsModel::MaxSources && s.ignoredEvents == 6,
          "Source cap and ignored count");
    ChannelStatsPanel panel(nullptr);
    panel.resize(820, 520);
    panel.ingest(first);
    panel.show();
    auto wait = []() {
        QEventLoop loop;
        QTimer::singleShot(300, &loop, &QEventLoop::quit);
        loop.exec();
    };
    wait();
    auto *table = panel.findChild<QTableWidget *>("channelStatsTable");
    auto *talk = panel.findChild<QTableWidget *>("channelStatsTalkers");
    check(table && talk && table->rowCount() == 4 && talk->rowCount() == 4,
          "Native statistics table and hotspot delegate");
    const auto light = panel.grab();
    check(!light.isNull(), "Light themed stats rendered");
    if (argc > 1)
        check(light.save(QString::fromLocal8Bit(argv[1])), "Light stats screenshot");
    const auto lightShare = theme::tokens().teal;
    theme::setAppearance(app, theme::Appearance::Dark);
    wait();
    check(theme::tokens().teal != lightShare && table->rowCount() == 4 && talk->rowCount() == 4,
          "Dark theme retains real rows");
    const auto dark = panel.grab();
    check(!dark.isNull() && dark.toImage() != light.toImage(), "Dark themed stats rendered");
    if (argc > 1) {
        const QFileInfo file(QString::fromLocal8Bit(argv[1]));
        check(dark.save(file.absolutePath() + "/" + file.completeBaseName() + "-dark.png"),
              "Dark stats screenshot");
    }
    return ok ? 0 : 1;
}
