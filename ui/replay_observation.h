// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"

// Presentation only. No timing conversion, source remapping or alteration of CSV fields.
namespace rd::observation {
inline bool asc(const EventHub *hub) {
    return hub && hub->replayMode() && hub->replayCanMode() == "imported-asc";
}
inline bool legacy(const EventHub *hub) {
    return hub && hub->replayMode() && hub->replayArchiveSchema() == 1;
}
inline bool historical(const EventHub *hub) {
    return hub && hub->replayMode();
}
inline QString timeLabel(const EventHub *hub) {
    if (asc(hub))
        return QStringLiteral("ASC 文件时间");
    if (historical(hub))
        return QStringLiteral("原档主机单调时标");
    return QStringLiteral("本机单调时标");
}
inline QString timeDetail(const EventHub *hub) {
    if (asc(hub))
        return QStringLiteral("原文件起点偏移；不是本机采集、墙钟或设备时标。源端采集与设备时间未知。");
    if (historical(hub))
        return QStringLiteral("原档记录的主机单调时标；不是当前 PC 的到达时间、墙钟或设备时标。");
    return QStringLiteral("本机单调到达时标；不是墙钟或设备同步时标。");
}
inline QString sourceDetail(const EventHub *hub) {
    if (asc(hub))
        return QStringLiteral("来源/源序号由原通道与原方向生成；epoch=0 为导入占位，不证明原硬件连续性。");
    if (legacy(hub))
        return QStringLiteral(
            "旧 JSONL schema1 无独立采集时标、来源序号或 "
            "epoch；兼容值由通道、事件序号、记录时标派生，epoch=0 为占位，不是实际采集线程或设备元数据。");
    return {};
}
inline QString direction(const EventHub *hub, bool tx) {
    const auto code = tx ? QStringLiteral("TX") : QStringLiteral("RX");
    return historical(hub) ? QStringLiteral("历史 ") + code : code;
}
inline QString directionDetail(const EventHub *hub) {
    return historical(hub) ? QStringLiteral("仅原档 RX/TX 方向；不是当前发送或 SDK 回执，不证明线上 ACK。")
                           : QStringLiteral("观测事件方向；SDK 接受不等于线上 ACK。");
}
} // namespace rd::observation
