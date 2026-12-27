# RadarDesk 0.9.4 / 经典工程工作台

本版依据 CANoe 公开工作流观察重新组织 RadarDesk **原生 C++/Qt** 交互与视觉；没有引入 Vector 的原始图像、商标或代码，也不承诺 CANoe 功能兼容。原有设备、绑定、授权与采集状态机不变。

## 从公开参考到实际界面

| 参考特征（公开资料） | RadarDesk 0.9.4 的独立实现 |
|---|---|
| 功能区按任务分类，常用测量操作易达 | 顶部主页 / 设备 / 分析 / 窗口 / 会话分类页；同一真实 QAction 复用于菜单和功能区。不受分类切换影响的全局配置/采集、记录/回放、TX 锁定与停止、自由/停靠布局操作。 |
| Analysis 经典工程桌面与密集 Trace/Graphics 窗口 | 自由 MDI 原生子窗继续支持独立拖拽、边缘缩放、最大化、关闭/隐藏及分割停靠；银灰蓝工作台、纤细分隔线、原生桌面标签、白底密集表格，另有中性深色模式。 |
| 桌面标签快速切换 | 底部“当前工作区”及项目内已保存的命名布局。明确点击命名桌面才恢复其保存的控件几何/可见性；当前标签只切回实时工作区身份不重置，重复点击当前标签不自动复原，避免覆盖正在编辑的布局。加号打开既有保存布局对话框，不创建伪工程或伪数据。 |
| 工程资源与显示分析分层 | 左侧紧凑工程树保留物理设备、子通道与独立控件的真实关系；默认不显示 IDE 风格快捷栏，需要时在窗口功能区打开。全新工程用小型原生配置框引导添加物理设备、添加独立控件、打开工程或独立演示。 |
| Trace 密集行列、过滤与时间关联 | 既有 Trace、CAN CLI、只收 Log、UART、DBC、信号趋势、统计和会话都保留；主题统一为矩形控件、清晰表头与对比、可访问焦点。原生 MDI 标题绘制逻辑不改动。 |

公开参考（不分发截图或复制品牌）：
- [Vector CANoe 入门手册，Analysis 桌面，p.16](https://www.vector.com/dam/jcr%3A2596cf7b-e2bb-4902-bdbc-47f55b7593d0/CANoe_ForBeginners_A4.2026-09-09-06-10-20.pdf#page=16)。
- [Vector CANoe 官方 Quick Tip：信号和帧记录分析](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-evaluate-signal-and-frame-based-logging-data/)。
- [Vector Trace 窗口公开对比，p.9](https://support.vector.com/sys_attachment.do?sys_id=3aada43b1b6a58548e9a535c2e4bcbed#page=9)。

## 操作与安全边界
- 分类切换不配置或启动任何设备，也不授权发送。分析区按钮明确添加/显示相应已有类型的真实控件。
- 当前设备仍须先添加真实 ZLG 或串口配置；控件显式选通道才能展示对应数据。网口只保留规划类型，并非已实现以太网接收。
- 正常工程默认无模拟流量；独立演示仍是独立窗口。未验证 Windows 实机/物理 ZLG，不宣称具备 CANoe 的仿真、CAPL 或测试自动化能力。
- 狭窄或大字体界面自动使用紧凑的图标/短文字，保留完整 tooltip/辅助名称，底部标签可滚动和省略长名，不影响绑定。键盘支持原有快捷键、类别/桌面导航。
- Qt 原生子窗的标题/渲染生命周期保持 v0.9.3 的安全实现；没有自绘代理样式，没有第三方素材。

实际运行与验证见 TESTING.md。

## 实际运行截图（软件合成验证，无物理发送）

![全新离线工程](images/workspace-v094-clean-workspace.png)

![1366×768 原生经典工作台；显式读取软件生成的合成记录](images/workspace-v094-classic-replay.png)

![1090×610 逻辑像素、125% 深色；完整显示 CAN0/COM3 和回放禁发](images/workspace-v094-small-dark.png)
