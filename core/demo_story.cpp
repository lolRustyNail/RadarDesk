// SPDX-License-Identifier: MIT
#include "core/demo_story.h"
#include <QRegularExpression>
#include <QUuid>

namespace rd {
namespace {
bool validToken(const QString &t) {
    return QRegularExpression(QStringLiteral("^[A-Za-z0-9_-]{1,48}$")).match(t).hasMatch();
}
QString prefix(const QString &token) {
    return QStringLiteral("RD_ACCEPTANCE/") + token + QLatin1Char('/');
}
} // namespace
QString DemoStory::makeToken() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
}
QString DemoStory::dbcText() {
    return QStringLiteral("VERSION \"RadarDesk generic acceptance fixture; not real device data\"\n"
                          "NS_ :\nBS_:\nBU_: DemoHost DemoNode\n\n"
                          "BO_ 801 Demo_Status: 12 DemoHost\n"
                          " SG_ DemoLevel : 0|8@1+ (0.5,0) [0|100] \"%\" DemoNode\n"
                          " SG_ Mode : 8|8@1+ (1,0) [0|2] \"\" DemoNode\n"
                          " SG_ DemoValue : 23|16@0+ (1,0) [0|65535] \"\" DemoNode\n"
                          "VAL_ 801 Mode 0 \"IDLE\" 1 \"ACTIVE\" 2 \"TEST\" ;\n");
}
QVector<DemoStoryStep> DemoStory::create(const QString &token) {
    if (!validToken(token))
        return {};
    QVector<DemoStoryStep> steps;
    auto append = [&](const QString &role, int offset, const QString &channel, bool serial, quint32 id,
                      const QByteArray &data, bool brs = false) {
        RawEvent e;
        e.channel = channel;
        e.serial = serial;
        e.tx = false;
        e.data = data;
        if (!serial) {
            e.can.id = id;
            e.can.fd = true;
            e.can.extended = false;
            e.can.brs = brs;
            e.can.data = data;
        }
        // Distinct per-run source avoids reusing another producer's sequence.
        e.sourceKey =
            QStringLiteral("mock/story/") + token + QLatin1Char('/') + channel + QStringLiteral("/rx");
        e.note = prefix(token) + role;
        e.deviceTimestampNs = -1;
        e.captureMonoNs = -1;
        steps.append({role, offset, e});
    };
    append("console_1", 0, "CAN0", false, 0x580, "ACCEPT ");
    append("sensor_can0_before", 10, "CAN0", false, 0x321, QByteArray::fromHex("140001F40000000000000000"),
           true);
    append("console_2", 20, "CAN0", false, 0x580, "READY\r");
    append("sensor_can1_before", 30, "CAN1", false, 0x321, QByteArray::fromHex("46010BB80000000000000000"),
           true);
    append("console_final", 40, "CAN0", false, 0x580, "\n");
    append("log_1", 60, "CAN0", false, 0x100, "[INFO] ");
    append("log_2", 80, "CAN0", false, 0x100, "bench OK");
    append("log_3", 100, "CAN0", false, 0x100, "\r");
    append("log_final", 120, "CAN0", false, 0x100, "\n");
    append("warn_1", 140, "COM7", true, 0, "[WA");
    append("warn_2", 150, "COM7", true, 0, "RN] sensor\r");
    append("warn_final", 160, "COM7", true, 0, "\n");
    // Same 11-bit ID, FD 12B/DLC9; distinct synthetic physical field values.
    append("sensor_can0", 310, "CAN0", false, 0x321, QByteArray::fromHex("320103E80000000000000000"), true);
    append("sensor_can1", 345, "CAN1", false, 0x321, QByteArray::fromHex("640212340000000000000000"), true);
    append("sensor_can0_after", 600, "CAN0", false, 0x321, QByteArray::fromHex("5A0106400000000000000000"),
           true);
    append("sensor_can1_after", 635, "CAN1", false, 0x321, QByteArray::fromHex("8C0217700000000000000000"),
           true);
    append("sensor_can0_later", 900, "CAN0", false, 0x321, QByteArray::fromHex("3C0104B00000000000000000"),
           true);
    append("sensor_can1_later", 935, "CAN1", false, 0x321, QByteArray::fromHex("6E0112C00000000000000000"),
           true);
    return steps;
}
DemoStoryResult DemoStory::verify(const QVector<RawEvent> &events, const QString &token) {
    DemoStoryResult result;
    auto fail = [&](const QString &error) {
        result.valid = false;
        result.error = error;
        return result;
    };
    const auto expected = create(token);
    if (expected.isEmpty())
        return fail(QStringLiteral("Invalid acceptance run token"));
    const auto marker = prefix(token);
    QHash<QString, RawEvent> found;
    QHash<QString, RawEvent> wanted;
    for (const auto &step : expected)
        wanted.insert(step.role, step.event);
    for (const auto &e : events) {
        if (!e.note.startsWith(marker))
            continue;
        const QString role = e.note.mid(marker.size());
        if (!wanted.contains(role))
            return fail(QStringLiteral("Unknown acceptance role: ") + role);
        if (found.contains(role))
            return fail(QStringLiteral("Duplicate acceptance role: ") + role);
        const auto w = wanted.value(role);
        if (!e.seq || e.monoNs < 0 || e.captureMonoNs != e.monoNs || e.deviceTimestampNs != -1 ||
            !e.sourceSeq || e.tx || e.channel != w.channel || e.serial != w.serial ||
            e.sourceKey != w.sourceKey || e.data != w.data)
            return fail(QStringLiteral("Acceptance raw identity/timestamp/payload mismatch: ") + role);
        if (!e.serial && (e.can.id != w.can.id || e.can.fd != w.can.fd || e.can.extended != w.can.extended ||
                          e.can.brs != w.can.brs || e.can.data != w.can.data ||
                          dlcForLen(e.can.data.size()) != dlcForLen(w.can.data.size())))
            return fail(QStringLiteral("Acceptance CAN frame mismatch: ") + role);
        found.insert(role, e);
        result.roleSeq.insert(role, e.seq);
        ++result.matched;
    }
    if (found.size() != expected.size())
        return fail(QStringLiteral("Acceptance steps missing: %1/%2").arg(found.size()).arg(expected.size()));
    quint64 previousSeq = 0;
    qint64 previousTime = -1;
    QHash<QString, quint64> previousSourceSeq;
    for (const auto &step : expected) {
        const auto e = found.value(step.role);
        if (e.seq <= previousSeq || e.monoNs < previousTime)
            return fail(QStringLiteral("Acceptance order mismatch: ") + step.role);
        if (previousSourceSeq.contains(e.sourceKey) &&
            e.sourceSeq != previousSourceSeq.value(e.sourceKey) + 1)
            return fail(QStringLiteral("Acceptance source sequence discontinuity: ") + step.role);
        previousSourceSeq[e.sourceKey] = e.sourceSeq;
        previousSeq = e.seq;
        previousTime = e.monoNs;
    }
    const auto first = found.value(expected.first().role).seq, last = found.value(expected.last().role).seq;
    for (const auto &e : events)
        if (e.seq >= first && e.seq <= last && e.tx)
            ++result.observedTxInStoryWindow;
    if (result.observedTxInStoryWindow)
        return fail(QStringLiteral("TX observed during passive acceptance interval"));
    result.can0Seq = found.value("sensor_can0").seq;
    result.can1Seq = found.value("sensor_can1").seq;
    result.warnFinalSeq = found.value("warn_final").seq;
    result.logFinalSeq = found.value("log_final").seq;
    result.consoleFinalSeq = found.value("console_final").seq;
    result.warnToCan0Ns = found.value("sensor_can0").monoNs - found.value("warn_final").monoNs;
    result.near100to200ms = result.warnToCan0Ns >= 100000000LL && result.warnToCan0Ns <= 200000000LL;
    result.valid = true;
    return result;
}
} // namespace rd
