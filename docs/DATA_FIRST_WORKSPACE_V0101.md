# 数据优先四控件布局（0.10.1-preview）

## 实际操作

1. 先在工程资源树添加并绑定 Trace、CAN CLI、CAN Log、UART 四种独立控件。沿用设备优先工作流；离线回放选择记录中的实际观察来源，并始终禁发。
2. 自由布局下，按 Ctrl+Shift+G 或使用底部布局菜单的网格平铺。恰好四种常用独立控件同时显示时，宽工作区用 Trace 通栏加三个终端的下排；窄工作区为 Trace / CLI 上排、Log / UART 下排。更小画布可纵向滚动或采用单列，而非把 UART 挤出横向可视区域。其他控件组合继续使用普通网格。不会因为改变窗口大小而自动改写用户已经保存的控件位置。
3. 在工程树选择任意控件，使用底部聚焦按钮（Ctrl+Shift+M）放大/恢复。低频筛选、列或终端设置移至原生工具入口，不创建第二份配置。历史选中行、原始记录、独立筛选、来源和安全门禁不变。
4. 停靠布局仍采用 Qt 原生分割器。非常窄时可主动收一点资源树或调整下面三个终端宽/高，或聚焦单个主控件。不能保证任意项目的长行、所有字段和全部数据都同时完整展示；长原始行可使用既有导航/复制/导出，Trace 可滚动内部数据列。

## 回归与边界

`RadarDesk --data-first-workspace-audit --window-size 1366x768 --theme light --screenshot-dir <dir>` 在普通设备优先主窗中创建离线合成工程、严格回放 12 CAN + 3 UART RX、操作原生布局菜单和工程树/Focus。第二档用 `QT_SCALE_FACTOR=1.25`、`RADARDESK_EXPECT_MINIMUM_DATA_FIRST=1` 和 `--window-size 900x520 --theme dark --font-size 11`。真实 viewport、每层祖先剪裁、native item style padding 和源序号用来检验数据；不以仅存在于 model 的行冒充可见，也不以截图模拟数据。真实总线、串口、厂商驱动和 Windows 实体桌面不属于这次云端本地测试范围。

## 真实离线主窗对照

Linux Qt 6.8.2 / GCC Release 的实际原生窗口截图，非设计稿。原记录 15 个 RX：12 CAN（CAN0）、3 UART（COM7），独立物理 COM3 仍只是离线配置；同一记录在整个交互过程中无 TX，采集/显示/录制丢弃均为 0。真实四窗审计 1366×768 light **31/31**、900×520 dark 125%/11pt **35/35**，回滚恢复后同一源码树再次全部通过。900×520 自由平铺首屏中的 Trace CAN ID 单元格实测完整 92×24 逻辑 px；三个终端含 native padding 的文字分别需、且真实可见 157×18、157×18、164×18 px。底部窗完整后续内容可纵向滚动或聚焦；没有声称最小屏全部 12 帧/全部列同时可见。1366×768 四窗首行和完整首帧 CAN payload 同时直接可见。

![实拍 1366×768 普通窗口，宽版 Trace + 三终端](images/data-first-v0101-wide.png)

![实拍 900×520 dark 125%/11pt，自由平铺第一屏四个真实首行](images/data-first-v0101-minimum.png)

最小停靠布局采用真实原生分割器（资源树 216px、下面三端按实际宽高分配）；前后三个 dock 的位置和大小完全一致（各 225×110 px），资源树 216×412 px 不变。首行文字未被省略。修复是响应式 Trace 向父布局报告实际紧凑下限，使 native Qt restoreState 能自然缩回窄布局，而不是修改存档或强制恢复其他布局。

![实拍 900×520 停靠布局，Focus 恢复后仍可见真实首行](images/data-first-v0101-dock-minimum.png)

0.10.0 实际 [窄屏自由布局](images/workbench-v0100-four-window-minimum.png) 和 [停靠布局](images/replay-source-v0100-minimum.png) 中有相应密度限制；两版合成 fixture 并不完全相同，故截图是实际工作流对照而非严控同一数据的像素 A/B。单一 Trace 同实际尺寸的严格旧/新可见行像素对照见 [Trace 紧凑专项](TRACE_DATA_FIRST_COMPACT.md)。
