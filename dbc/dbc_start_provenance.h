// SPDX-License-Identifier: MIT
#pragma once
#include "dbc/dbc.h"
#include <QJsonObject>
#include <array>

namespace rd {
// This is the existing parser's input fingerprint, not a raw-file hash,
// signature, semantic equivalence proof, or version history of the recording.
inline QString dbcStartFingerprintAlgorithm() {
    return QStringLiteral("rd-dbc-parser-input-utf8-sha256-v1");
}
enum class DbcStartState { Unknown, Unmapped, Mapped };
struct DbcStartFingerprint {
    DbcStartState state = DbcStartState::Unknown;
    QByteArray sha256; // exact 32 binary bytes, only with Mapped
    bool operator==(const DbcStartFingerprint &o) const {
        return state == o.state && sha256 == o.sha256;
    }
};
using DbcStartMappings = std::array<DbcStartFingerprint, 2>;
inline int dbcStartChannel(const QString &channel) {
    return channel == QStringLiteral("CAN0") ? 0 : channel == QStringLiteral("CAN1") ? 1 : -1;
}
inline QString dbcStartChannelName(int i) {
    return i == 0 ? QStringLiteral("CAN0") : QStringLiteral("CAN1");
}
inline DbcStartFingerprint dbcStartFingerprint(const DbcDatabase *db) {
    if (!db) return {DbcStartState::Unmapped, {}};
    const auto hash = db->fingerprint();
    return hash.size() == 32 ? DbcStartFingerprint{DbcStartState::Mapped, hash} : DbcStartFingerprint{};
}
inline QJsonObject writeDbcStartMappings(const DbcStartMappings &maps) {
    QJsonObject channels;
    for (int i = 0; i < 2; ++i) {
        const auto &m = maps[i];
        QJsonObject item;
        if (m.state == DbcStartState::Mapped && m.sha256.size() == 32) {
            item["state"] = QStringLiteral("mapped");
            item["sha256"] = QString::fromLatin1(m.sha256.toHex());
        } else if (m.state == DbcStartState::Unmapped && m.sha256.isEmpty()) {
            item["state"] = QStringLiteral("unmapped");
        } else {
            item["state"] = QStringLiteral("unknown");
        }
        channels[dbcStartChannelName(i)] = item;
    }
    return {{"algorithm", dbcStartFingerprintAlgorithm()}, {"channels", channels}};
}
inline DbcStartFingerprint readDbcStartFingerprint(const QJsonValue &value) {
    if (!value.isObject()) return {};
    const auto obj = value.toObject();
    const auto state = obj.value("state");
    if (!state.isString()) return {};
    if (state.toString() == QStringLiteral("unmapped") && obj.size() == 1)
        return {DbcStartState::Unmapped, {}};
    if (state.toString() != QStringLiteral("mapped") || obj.size() != 2 || !obj.value("sha256").isString())
        return {}; // missing, unknown, unsupported, or ambiguous metadata
    const auto hex = obj.value("sha256").toString();
    if (hex.size() != 64) return {};
    for (const auto c : hex) {
        const auto n = c.unicode();
        if (!((n >= '0' && n <= '9') || (n >= 'a' && n <= 'f') || (n >= 'A' && n <= 'F')))
            return {};
    }
    const auto hash = QByteArray::fromHex(hex.toLatin1());
    return hash.size() == 32 ? DbcStartFingerprint{DbcStartState::Mapped, hash} : DbcStartFingerprint{};
}
inline DbcStartMappings readDbcStartMappings(const QJsonObject &metadata) {
    const auto root = metadata.value("dbcProvenanceAtStart");
    if (!root.isObject()) return {}; // old records intentionally remain unknown
    const auto obj = root.toObject();
    if (obj.size() != 2 || obj.value("algorithm").toString() != dbcStartFingerprintAlgorithm() ||
        !obj.value("channels").isObject()) return {};
    const auto channels = obj.value("channels").toObject();
    return {{readDbcStartFingerprint(channels.value("CAN0")), readDbcStartFingerprint(channels.value("CAN1"))}};
}
enum class DbcStartComparison { Unknown, SameDefinition, BothUnmapped, Different };
inline DbcStartComparison compareDbcStart(const DbcStartFingerprint &start, const DbcStartFingerprint &current) {
    if (start.state == DbcStartState::Unknown || current.state == DbcStartState::Unknown ||
        (start.state == DbcStartState::Mapped && start.sha256.size() != 32) ||
        (current.state == DbcStartState::Mapped && current.sha256.size() != 32) ||
        (start.state == DbcStartState::Unmapped && !start.sha256.isEmpty()) ||
        (current.state == DbcStartState::Unmapped && !current.sha256.isEmpty()))
        return DbcStartComparison::Unknown;
    if (start.state != current.state) return DbcStartComparison::Different;
    if (start.state == DbcStartState::Unmapped) return DbcStartComparison::BothUnmapped;
    return start.sha256 == current.sha256 ? DbcStartComparison::SameDefinition : DbcStartComparison::Different;
}
inline QString dbcStartStateText(const DbcStartFingerprint &value) {
    if (value.state == DbcStartState::Mapped && value.sha256.size() == 32)
        return QStringLiteral("已映射");
    if (value.state == DbcStartState::Unmapped && value.sha256.isEmpty())
        return QStringLiteral("未映射");
    return QStringLiteral("未知");
}
inline QString dbcStartSummary(const DbcStartFingerprint &start, const DbcStartFingerprint &current) {
    const auto comparison = compareDbcStart(start, current);
    QString result;
    switch (comparison) {
    case DbcStartComparison::SameDefinition: result = QStringLiteral("匹配"); break;
    case DbcStartComparison::BothUnmapped: result = QStringLiteral("均未映射"); break;
    case DbcStartComparison::Different: result = QStringLiteral("不匹配"); break;
    case DbcStartComparison::Unknown: result = QStringLiteral("无法比较"); break;
    }
    return QStringLiteral("录制开始 DBC：%1；当前：%2（%3）")
        .arg(dbcStartStateText(start), dbcStartStateText(current), result);
}
inline QString dbcStartBoundaryText() {
    return QStringLiteral("仅录制开始时的定义指纹，非全程版本证明；回放解码使用当前映射。"
                          "指纹为 UTF-8 解析器输入的 SHA-256（文件导入去除 BOM），不是原文件哈希、电子签名或解码正确性证明。"
                          "旧记录或无有效元数据时为未知；不自动加载记录内的任何路径或定义。");
}
inline QString dbcStartDetail(const DbcStartFingerprint &start, const DbcStartFingerprint &current) {
    auto out = dbcStartSummary(start, current);
    if (start.state == DbcStartState::Mapped && start.sha256.size() == 32)
        out += QStringLiteral("\n录制开始 SHA-256：") + QString::fromLatin1(start.sha256.toHex());
    if (current.state == DbcStartState::Mapped && current.sha256.size() == 32)
        out += QStringLiteral("\n当前 SHA-256：") + QString::fromLatin1(current.sha256.toHex());
    return out;
}
} // namespace rd
