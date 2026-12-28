// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace rd {

// Read-only presentation facts. These never grant authorization, schedule a
// frame, switch modes, or open hardware. The TX panel owns its actual gate.
struct TxInspectorBinding {
    bool managed = true;
    QString channel;
    bool sourceAvailable = false;
    bool channelAuthorized = false;
};

struct TxInspectorFacts {
    bool replay = false;
    bool physicalOccupied = false;
    bool physicalReceiving = false;
    bool activeBench = false;
    bool authorized = false;
    bool mockAllowed = false;
    bool mockRunning = false;
    TxInspectorBinding binding;
};

enum class TxInspectorMode { Offline, Replay, PhysicalTransition, ListenOnly,
                             ActiveLocked, ActiveAuthorized, MockLocked, MockAuthorized };

struct TxInspectorDescription {
    TxInspectorMode mode = TxInspectorMode::Offline;
    QString session;
    QString physical;
    QString channel;
    QString operation;
};

// One priority-ordered description for the Inspector. Deliberately independent
// of widgets/drivers so contradictory transitional facts can be tested safely.
inline TxInspectorDescription describeTxInspector(const TxInspectorFacts &f) {
    TxInspectorDescription out;
    using Mode = TxInspectorMode;
    if (f.replay) {
        out = {Mode::Replay, QStringLiteral("离线回放 · 禁发"),
               QStringLiteral("回放不会连接物理 CAN；历史来源不代表实时连接"), {},
               QStringLiteral("只读回放；所有 CAN 发送路径禁止。")};
    } else if (f.physicalOccupied) {
        if (!f.physicalReceiving) {
            out = {Mode::PhysicalTransition, QStringLiteral("真实 CAN 占用 / 过渡或故障 · 禁发"),
                   QStringLiteral("尚无已确认的接收会话；等待设备状态明确"), {},
                   QStringLiteral("当前禁止发送；占用或过渡不等于连接成功。")};
        } else if (!f.activeBench) {
            out = {Mode::ListenOnly, QStringLiteral("ZLG 只听接收 · 禁发"),
                   QStringLiteral("物理 CAN 只听；主动发送禁止"), {},
                   QStringLiteral("当前仅接收，不存在物理 CAN TX 路径。")};
        } else if (!f.authorized) {
            out = {Mode::ActiveLocked, QStringLiteral("ZLG 主动台架 · CAN TX 锁定"),
                   QStringLiteral("真实主动台架已接收；当前未授权 CAN TX"), {},
                   QStringLiteral("当前没有 CAN TX 许可；草稿不代表发送。")};
        } else {
            out = {Mode::ActiveAuthorized, QStringLiteral("ZLG 主动台架 · CAN TX 已授权"),
                   QStringLiteral("真实主动台架有 CAN TX 许可；仅支持操作者手动单发"), {},
                   QStringLiteral("当前通道门禁仍不允许发送。")};
        }
    } else if (f.mockAllowed && f.mockRunning) {
        out = {f.authorized ? Mode::MockAuthorized : Mode::MockLocked,
               f.authorized ? QStringLiteral("独立 Mock · 仿真已许可") : QStringLiteral("独立 Mock · TX 锁定"),
               QStringLiteral("无物理 CAN；合成总线不会向真实设备发送"), {},
               f.authorized ? QStringLiteral("当前通道门禁仍不允许仿真发送。") : QStringLiteral("当前仿真 TX 尚未许可。")};
    } else {
        out = {Mode::Offline, f.mockAllowed ? QStringLiteral("独立 Mock 已停止 · TX 锁定")
                                            : QStringLiteral("设备离线 · CAN TX 锁定"),
               QStringLiteral("未连接物理 CAN；当前无发送路径"), {},
               QStringLiteral("只能编辑草稿，不能发送。")};
    }

    // Current draft/binding is distinct from global CAN authorization.
    const bool validChannel = f.binding.channel == QStringLiteral("CAN0") || f.binding.channel == QStringLiteral("CAN1");
    if (!validChannel) {
        out.channel = f.binding.managed ? QStringLiteral("未绑定 CAN 通道") : QStringLiteral("未选择有效 CAN 通道");
    } else {
        out.channel = (f.binding.managed ? QStringLiteral("绑定通道：") : QStringLiteral("当前所选通道：")) +
                      f.binding.channel;
        if (out.mode == Mode::Replay)
            out.channel += QStringLiteral(" · 回放禁发");
        else if (f.binding.sourceAvailable &&
                 (out.mode == Mode::ListenOnly || out.mode == Mode::ActiveLocked || out.mode == Mode::ActiveAuthorized ||
                  (!f.binding.managed && (out.mode == Mode::MockLocked || out.mode == Mode::MockAuthorized))))
            out.channel += QStringLiteral(" · 当前来源可用");
        else
            out.channel += QStringLiteral(" · 当前来源不可用");
    }
    const bool ownGate = validChannel && f.binding.sourceAvailable && f.binding.channelAuthorized;
    if (ownGate && out.mode == Mode::ActiveAuthorized) {
        out.operation = QStringLiteral("当前通道授权门允许；每次校验草稿；点击发送一次。SDK 接受不等于线上成功。");
    } else if (ownGate && !f.binding.managed && out.mode == Mode::MockAuthorized) {
        out.operation = QStringLiteral("当前所选通道允许按现有仿真流程操作；仅产生虚拟事件。");
    }
    return out;
}
} // namespace rd
