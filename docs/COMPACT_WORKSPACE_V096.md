# RadarDesk 0.9.6：逐控件紧凑标题栏

## 操作

- 在工作区保留已有控件，或添加新的 Trace / CAN CLI / CAN Log / UART 等。默认仍是正常标题，空工程不自动连接设备。
- 在工程资源管理器「独立控件」中右键某一个控件，勾选 **隐藏标题栏（紧凑显示）**。对同一项目其他控件不生效。
- 当前控件也可使用 **Ctrl+Alt+T**，或功能区「窗口」→「紧凑显示」。自由画布紧凑控件顶部有可见的无名称微小握条和恢复图标；拖握条移动、双击最大化或恢复，拖四边/四角缩放。点击恢复图标或再次使用菜单/快捷键恢复普通标题。
- 普通终端正文点击、文本选取和编辑、来源选择、RX/TX ID、筛选、高亮 Aa、连接与发送权限状态均保留。
- 停靠模式同样独立设置，每个紧凑停靠面板显示 11px 拖动握条，双击可浮动；浮动时保留系统原生标题以便窗口管理，重新停靠回到紧凑样式。主标签页和固定时间轴本身没有独立外层标题，偏好会保留到自由画布/独立停靠窗口。
- 通过控件树「隐藏（保留配置）」关闭显示，重新显示时保留紧凑偏好；删除控件清除该控件偏好。工程和命名布局各自保存，旧工程缺少字段默认正常标题。

## 实际 Windows 前后对照

以下是同一份合成离线记录，三类终端各 8 行，52 个原始片段完全相同；三窗口几何不变，所有发送锁定。不是设计效果图。

**普通标题**

![Actual native Windows normal titles](images/compact-v096-before.png)

**紧凑标题**

![Actual native Windows compact mode](images/compact-v096-after.png)

**独立切换、停靠模式**

![Actual native Windows mixed presentation](images/compact-v096-mixed.png)

![Actual native Windows compact dock](images/compact-v096-dock.png)

**125% 深色**

![Actual native Windows dark 125 percent](images/compact-v096-dark125.png)

## 实现与验证边界

自由模式保留同一个原生 QMdiSubWindow、QScrollArea 和实时控件，切换 Qt frameless 标志并显示标准 Qt 微小握条（12 逻辑 px）与边角操作区（4 逻辑 px），不重画系统标题、不引入自定义 QStyle。实测内容起始位置由 24 变为 16 逻辑 px，回收 8px。常规控件仍使用原生标题、原生移动和缩放。停靠模式使用 Qt 的 QDockWidget::setTitleBarWidget 标准接口，输入事件传播至 Qt 完成移动/浮动，不自行模拟停靠引擎。所有控制偏好只属于呈现层，不改变设备绑定、订阅、记录、数据、高亮规则或发送权限。

项目 schema 仍兼容版本 5，呈现字段 `workspacePresentation.views[id].compact` 可选布尔值；自由画布矩形缓存也有可选 `compact`，保存时同步；损坏字段及两处显式矛盾拒绝原子加载。命名布局保存自身覆盖的控件偏好，其余控件不受影响。不存在自动连接、自动发送或恢复发送授权行为。Qt focusChanged 回调在 MainWindow 派生析构开始时显式解除，防止基类销毁原生控件时访问已经释放的状态。

最终 Windows x64 MSVC19.44 / Qt6.8.3：55/55 CTest，实际 qwindows 正常、125%深色均42/42，完整测试详见 [TESTING](../TESTING.md)。真实 ZLG/CAN 与 UART 硬件未接入；本次 Linux 未重新构建。所有界面日志示例均为合成离线数据。既有终端关键词高亮见 [v0.9.5 指南](TERMINAL_HIGHLIGHT_V095.md)。
