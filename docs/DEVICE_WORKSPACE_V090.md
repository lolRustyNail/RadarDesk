# RadarDesk v0.9 — 设备工作区设计与验收流程

## 设计原则

成熟车载工具把硬件通道配置与分析/发送窗口分开。参考 ZLG 官方 [USBCANFD-200U 产品页](https://www.zlg.cn/can/can/product/id/223.html)、[100U/200U 用户手册](https://www.zlg.cn/data/upload/software/Can/USBCANFD-100U_200U_um_V.pdf)，和 Vector 官方 [CANoe 帧/信号测量分析](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-evaluate-signal-and-frame-based-logging-data/)；吸收设备设置、独立逻辑视图和对齐测量的工作流，不复制任何产品视觉素材或专有软件。RadarDesk 仍是面向嵌入式通用调试、低摩擦联合观察的工具，不冒充完整 CANoe。

```
工程（v5，仅配置）
├─ 物理设备
│  ├─ ZLG 200U #索引（默认未连接）
│  │  ├─ CAN0  [设备UUID/can0]
│  │  └─ CAN1  [设备UUID/can1]
│  ├─ UART COMx [设备UUID/uart]
│  └─ Ethernet [规划占位，无可绑定端点]
└─ 独立控件
   ├─ Trace       ─── CAN0
   ├─ CLI         ─── CAN0（独立可配 RX/TX ID）
   ├─ Log         ─── CAN0（独立可配 RX ID；永不发送）
   ├─ CAN TX      ─── CAN1（集中发送计划）
   ├─ UART        ─── COMx
   └─ Scope / DBC / Watch / 会话 / 统计 / 时间轴等（工程级）
```

设备配置不是面板，添加配置不执行操作。一个物理 CAN 适配器只由原设备控制器打开一次，中央事件中心发布同一原始事件；各控件匹配固定逻辑端点与实际会话 epoch，而非互相消费数据。相同 ID 的两个 CAN 通道不合并。重连生成新会话；移除/替换设备后旧绑定清除，不自动连接同名代替设备。逻辑 CAN0/1 是目前单个适配器的通道别名，未宣称多 ZLG 设备并行。

## 第一次正常使用

1. 启动：未命名工程、0 设备、0 控件；左侧物理设备/独立控件树，中央欢迎页。无 Mock 流量。
2. Ctrl+Shift+D 或欢迎页添加设备：选择 ZLG 200U（设备索引）、UART（实际 COM/tty）或 Ethernet 规划。此时仅保存配置。真实 CAN SDK 仍须符合官方 Win64 指纹，驱动由用户另行准备。
3. 在设备树选择已添加设备：出现独立设备配置；选择实际 CAN 通道位速率、ISO 等，或 UART 波特率、数据位、校验、停止位。用户明确连接。默认 CAN 只听、UART 只收；配置载入不自动连接。
4. Ctrl+Shift+W 添加控件：每个 Trace/CLI/Log/UART/TX 先未绑定，不需要提前有设备。来源下拉选择已添加端点。未绑定没有数据、不能发送，已绑定离线显示空数据和真实状态。
5. 在不同控件分别选择 CAN0，相同数据由中央事件中心独立提供。CLI RX/TX ID 和 Log RX ID 独立，不会把 Log 变成交互发送器。UART 来源固定，真实发送需该端口显式 TX 会话授权、逐次确认。
6. Ctrl+Shift+M 聚焦主标签控件，再按恢复其他停靠窗口；拖动停靠边界改变大小；主标签在工程树右键可移到停靠窗口。隐藏不解除注册；删除控件或移除设备解除相应内容与可能的发送授权。
7. Ctrl+S 保存项目。再次载入 v5 恢复设备配置、稳定绑定和布局；ZLG SDK 路径、连接、主动台架模式、硬件终端电阻写入、TX 授权不恢复。旧 v1–4 项目只迁移控件、草稿、映射和记录引用；不推断真实设备。需要重新明确添加与绑定。
8. 明确选择记录/离线回放。回放不需要实际设备，来源选择可以使用记录通道；按别名显示的历史与真实连接状态明确区别，回放不能发送。时间接近不证明因果或硬件同步。

## 独立演示

欢迎页「独立验收演示」创建新的独立合成窗口和记录目录；帮助菜单另有「独立 Mock 示例」。不会开启正常工程的 Mock，也不会使用物理驱动。旧 `--smoke` / `--acceptance-smoke` 明确运行合成验证路线。正常工程的 EventHub 禁止 Mock 入口和未显式会话的 UART 注入。

## 边界

- v0.9 原生 Linux Qt 验证和虚拟 PTY / API 假件测试不等于 Windows 厂家硬件验收。不能把 Ethernet 规划占位当作已实现网口采集。物理 CAN 周期、批次/序列仍禁用；只有已明确授权隔离台架的单次真实发送，驱动受理不代表线上送达。
- 上一版本已建立 CAN FD DLC、Console 分帧与 CRLF/UTF-8、DBC、长记录、严格回放等核心能力；v0.9 改的是设备工作区组织和安全边界，不是换成 Web UI。
- 物理 CAN 当前一个 ZLG 200U 配置，UART 最多八路，视图最多 32。CAN TX 为一个集中计划；项目级分析控件单实例；Trace/CLI/Log/UART 可多实例。控件停靠/浮动属于界面，设备连接生命周期属于设备。
- 离线草稿与 DBC 不代表合法真实报文；必须验证实际设备、授权实验环境及数据。
