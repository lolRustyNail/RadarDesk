# Trace 联动与显示筛选修订

以设备工作区中的独立 Trace/CLI/Log 为对象。只改显示侧选择和统计导航；没有新增设备连接、数据发送或协议解析行为，也没有修改原始记录格式。

## 日常使用

- 在按 ID 汇总的 Trace 中点一行，属性和时间轴仍以该行当前实际原始事件序号为准。其他 Trace 的本地选择、排序、跟随、时序/汇总、显示筛选、冻结保持独立。
- 每个 Trace 的状态栏显示共享事件号。能准确显示同一事件时，PC 时间列出现青色细标；受筛选、冻结、来源或历史裁剪限制，或汇总行已代表较新的事件时，只报告“当前视图无准确同帧”。本地选择不是同帧证据；再次点击本地原有行可把共享光标切回该事件。
- 明确右键定位原始帧，或从 CAN CLI/Log、书签等明确定位原始分片时，仍可单独切目标 Trace 为时序并暂停跟随。优先选择原本就能显示准确帧的 Trace，再使用明确允许的显示筛选调整，不会改动其他 Trace 的选区或绑定。历史不存在和视图不具备定位条件是不同问题。
- 双击统计热点 CAN ID，按当前实际来源（包括离线回放中的覆盖别名）筛选匹配通道的一个 Trace；不依据被暂时覆盖的原物理绑定，不自动绑定其他通道。没有匹配的 Trace 时清楚提示。该命令只设置 ID、帧格式类别、方向及显示筛选，不解冻窗口或重设布局；它不是已找到某条具体原始帧的保证。

## 实际原生界面

![v0.9.9-preview Linux 原生 Qt 1366×768 双 Trace](images/trace-sync-v099.png)

同一份独立合成记录，左窗保留时序本地选中的 #1，右窗汇总选中 #6；两窗时间列青线均精确指向 #6，跟随仍各自开启。截图使用窗口自身可保存的精简列布局，原始 HEX 与事件序号可见；上方单行测量工作台和全局停止 TX 保持可用。不是竞品截图或界面模拟图。

## 测量与测试边界

共享光标是当前场景内短生命周期的原始事件号，不跨记录/设备会话复用，不是硬件时间同步或因果判断。普通选择不影响设备、发送权限、采集或录制。软件测试使用独立合成 RX 记录和只读回放，不使用真实 CAN/串口设备。

参考：Vector [Trace 比较资料](https://support.vector.com/sys_attachment.do?sys_id=3aada43b1b6a58548e9a535c2e4bcbed#page=9) 区分测量过滤和显示过滤；[离线帧/信号分析](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-evaluate-signal-and-frame-based-logging-data/) 说明共享时间基准的工作流理念。ZXDoc [官方第四期视频](https://www.zlg.cn/index/video/detail/id/381.html) 的主题包含窗口同步。此修订为 RadarDesk 自己的实现，不复制竞品素材或推断其同步算法。

### 早期独立修订验证（Linux 原生 Qt 6.8.2，ZLG SDK 禁用）

在独立构建目录串行执行 `ctest -R '^(trace_link_tests|trace_pro_tests|workspace_binding_tests|channel_stats_tests|workspace_lifecycle)$' --output-on-failure -j1`：**5/5 通过，48.98 s**。原生工作区 61 项检查、128 次控件生命周期、16 次窗口循环均通过。Trace Link 另覆盖同 ID 汇总代表帧被新事件替换、筛选隐藏、时序恢复、明确定位与新场景清除旧共享事件号。真实 Qt 指针事件验证多 Trace、Log 明确定位及统计热点回放别名覆盖；全程 TX 锁定、原始会话文件哈希未变。未进行真实设备或 Windows 验证。后续与 v0.9.8 单行工作台合并后的完整测试及实际验收记录见 [TESTING.md](../TESTING.md)。
