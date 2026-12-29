// SPDX-License-Identifier: MIT
#pragma once
#include "ui/replay_observation.h"

namespace rd::replay_health {
inline QString number(const std::optional<quint64> &value) {
    return value ? QString::number(*value) : QStringLiteral("未知");
}
inline QString origin(const EventHub *hub, const EventHub::ReplayDeclaredLosses &loss) {
    if (!loss.archiveAvailable)
        return QStringLiteral("回放源已失效 · 原档声明不可核验");
    if (loss.faultWindow)
        return QStringLiteral("故障片段 · 来源会话丢弃（非片段内计数）");
    if (loss.recoveredPrefix)
        return QStringLiteral("恢复前缀 · 以下为派生文件声明，原始丢失未知");
    if (observation::asc(hub))
        return QStringLiteral("外部 ASC 未提供源端丢弃计数");
    if (observation::legacy(hub))
        return QStringLiteral("旧 JSONL schema1 没有原始尾部声明");
    return QStringLiteral("原档声明丢弃（仅尾部实际提供的字段）");
}
inline QString compact(const EventHub::ReplayDeclaredLosses &loss) {
    if (!loss.ingress && !loss.display && !loss.record)
        return QStringLiteral("未知");
    const auto compactCount = [](const std::optional<quint64> &n) {
        return n ? QString::number(*n) : QStringLiteral("—");
    };
    return QStringLiteral("%1 / %2 / %3")
        .arg(compactCount(loss.ingress), compactCount(loss.display), compactCount(loss.record));
}
inline QString detail(const EventHub *hub, const EventHub::ReplayDeclaredLosses &loss) {
    return origin(hub, loss) +
           QStringLiteral("：入口丢弃 %1 · 显示丢弃 %2 · 记录丢弃 %3")
               .arg(number(loss.ingress), number(loss.display), number(loss.record)) +
           (hub && hub->replayCanMode().startsWith("physical-")
                ? QStringLiteral(" · ZLG 软件丢弃（入口子集）%1").arg(number(loss.externalCan))
                : QString()) +
           QStringLiteral("。未知不是零（简表 — 表示未提供）；非当前回放丢弃或物理总线丢帧。");
}
inline bool missing(const EventHub::ReplayDeclaredLosses &loss) {
    return !loss.ingress || !loss.display || !loss.record || loss.recoveredPrefix;
}
inline bool nonzero(const EventHub::ReplayDeclaredLosses &loss) {
    const auto positive = [](const std::optional<quint64> &n) { return n && *n > 0; };
    return positive(loss.ingress) || positive(loss.display) || positive(loss.record) ||
           positive(loss.externalCan);
}
} // namespace rd::replay_health
