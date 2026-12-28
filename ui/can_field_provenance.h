// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"

// Read-only presentation. The established CanPacket flags and compatible
// CSV/JSONL fields remain numerically unchanged.
namespace rd::frame_evidence {
inline QString dlcDescription() {
    return QStringLiteral(
        "DLC 代码按保留的字节长度规范换算（0–15），不是字节数，也不代表独立实测的硬件原始 DLC 字段。");
}
inline QString brs(const CanPacket &packet) {
    return !packet.fd ? QStringLiteral("—") : packet.brs ? QStringLiteral("ON") : QStringLiteral("OFF");
}
inline QString esi(const EventHub *hub, const CanPacket &packet, bool declared, bool compact = false) {
    if (!packet.fd)
        return QStringLiteral("—");
    if (hub && hub->replayMode() && !declared)
        return compact ? QStringLiteral("未声明") : QStringLiteral("未声明（兼容0）");
    return packet.esi ? QStringLiteral("1") : QStringLiteral("0");
}
inline QString flagsDetail(const EventHub *hub, const CanPacket &packet, bool declared) {
    if (!packet.fd)
        return QStringLiteral("Classic CAN · BRS/ESI 不适用。");
    if (hub && hub->replayMode() && !declared)
        return QStringLiteral("CAN FD · 原始 JSONL 未提供 ESI 字段；兼容值和 CSV 为 0，不代表测得的 ESI=0。");
    return hub && hub->replayMode() ? QStringLiteral("BRS/ESI 为原始文件明确声明的标志，不证明物理总线状态。")
                                    : QStringLiteral("BRS/ESI 为当前观察的 FD 标志；不代替物理设备验证。");
}
inline QString summary(const EventHub *hub, const CanPacket &p, bool declared) {
    return QStringLiteral("%1 B · DLC 代码 %2（由长度换算） · BRS %3 · ESI %4\n%5")
        .arg(p.data.size())
        .arg(dlcForLen(p.data.size()))
        .arg(brs(p), esi(hub, p, declared), flagsDetail(hub, p, declared));
}
} // namespace rd::frame_evidence
