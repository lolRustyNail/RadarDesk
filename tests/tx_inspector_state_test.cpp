// SPDX-License-Identifier: MIT
#include "ui/can_tx_inspector_state.h"
#include <QCoreApplication>
#include <QDebug>

using namespace rd;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    int n = 0, failures = 0;
    const auto check = [&](bool ok, const QString &label) {
        ++n;
        if (!ok) { ++failures; qWarning().noquote() << "FAIL" << label; }
    };
    using Mode = TxInspectorMode;
    const auto expect = [&](TxInspectorFacts f, Mode mode, const QString &session, const QString &channel, const QString &operation) {
        const auto d = describeTxInspector(f);
        check(d.mode == mode && d.session.contains(session) && d.channel.contains(channel) &&
              d.operation.contains(operation) && !d.physical.contains(QStringLiteral("物理 TX 未实现")), session);
    };
    TxInspectorFacts f;
    expect(f, Mode::Offline, "设备离线", "未绑定", "不能发送");
    f.binding.channel = "CAN1";
    expect(f, Mode::Offline, "设备离线", "CAN1 · 当前来源不可用", "不能发送");
    // A replay or driver transition overrules even inconsistent stale flags.
    f = {true,true,true,true,true,true,true,{true,"CAN0",true,true}};
    expect(f, Mode::Replay, "离线回放", "回放禁发", "所有 CAN 发送路径禁止");
    f.replay = false; f.physicalReceiving = false;
    expect(f, Mode::PhysicalTransition, "占用", "来源不可用", "当前禁止发送");
    f.physicalReceiving = true; f.activeBench = false;
    expect(f, Mode::ListenOnly, "只听", "当前来源可用", "仅接收");
    f.activeBench = true; f.authorized = false;
    expect(f, Mode::ActiveLocked, "TX 锁定", "当前来源可用", "没有 CAN TX 许可");
    f.authorized = true; f.binding.sourceAvailable = false;
    expect(f, Mode::ActiveAuthorized, "TX 已授权", "当前来源不可用", "仍不允许发送");
    f.binding.sourceAvailable = true; f.binding.channelAuthorized = false;
    expect(f, Mode::ActiveAuthorized, "TX 已授权", "当前来源可用", "仍不允许发送");
    f.binding.channelAuthorized = true;
    expect(f, Mode::ActiveAuthorized, "TX 已授权", "当前来源可用", "每次校验草稿；点击发送一次");
    f.binding.channel.clear();
    expect(f, Mode::ActiveAuthorized, "TX 已授权", "未绑定", "仍不允许发送");
    f = {}; f.mockAllowed = true; f.binding = {false,"CAN1",false,false};
    expect(f, Mode::Offline, "Mock 已停止", "所选通道：CAN1 · 当前来源不可用", "不能发送");
    f.mockRunning = true; f.binding.sourceAvailable = true;
    expect(f, Mode::MockLocked, "Mock · TX 锁定", "当前来源可用", "尚未许可");
    f.authorized = true; f.binding.channelAuthorized = true;
    expect(f, Mode::MockAuthorized, "仿真已许可", "当前来源可用", "仅产生虚拟事件");
    f.binding.managed = true;
    expect(f, Mode::MockAuthorized, "仿真已许可", "当前来源不可用", "仍不允许仿真发送");
    f.mockAllowed = false;
    expect(f, Mode::Offline, "设备离线", "当前来源不可用", "不能发送");

    // Exhaust all mixed session flags, including impossible/stale combinations,
    // to keep the safety-message priority and per-channel gate conservative.
    int combinations=0;
    for(int flags=0;flags<128;++flags)for(bool managed:{false,true})
    for(const auto &channel:{QString(),QStringLiteral("CAN0"),QStringLiteral("CAN1"),QStringLiteral("COM3")})
    for(bool source:{false,true})for(bool gate:{false,true}) {
        TxInspectorFacts m;
        m.replay=flags&1;m.physicalOccupied=flags&2;m.physicalReceiving=flags&4;
        m.activeBench=flags&8;m.authorized=flags&16;m.mockAllowed=flags&32;m.mockRunning=flags&64;
        m.binding={managed,channel,source,gate};
        const auto d=describeTxInspector(m);
        const bool valid=channel=="CAN0"||channel=="CAN1";
        const bool realPermit=d.operation.contains(QStringLiteral("当前通道授权门允许"));
        const bool mockPermit=d.operation.contains(QStringLiteral("当前所选通道允许"));
        const bool expectReal=!m.replay&&m.physicalOccupied&&m.physicalReceiving&&m.activeBench&&m.authorized&&valid&&source&&gate;
        const bool expectMock=!m.replay&&!m.physicalOccupied&&m.mockAllowed&&m.mockRunning&&m.authorized&&valid&&source&&gate&&!managed;
        check(realPermit==expectReal&&mockPermit==expectMock&&
              (!m.replay||d.mode==Mode::Replay)&&
              (m.replay||!m.physicalOccupied||m.physicalReceiving||d.mode==Mode::PhysicalTransition),
              QStringLiteral("truth combination %1").arg(combinations++));
    }
    qInfo()<<"TX Inspector truth matrix"<<combinations<<"combinations;"<<n<<"checks,"<<failures<<"failures";
    return failures?1:0;
}
