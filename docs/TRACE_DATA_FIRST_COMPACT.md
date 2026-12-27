# Trace 数据优先自适应布局

两个完整工具行在宽高充裕的工作区仍保留。自由画布或停靠区域实际可见空间不足时，Trace 改为单行高频 ID 输入、显式「筛选/显示…」入口及精简状态；有足够宽度时直接显示跟随/冻结。低频方向、HEX、仅变化、汇总、查找、列、预设、复制及原始 CSV 都在同一个原生工具对话框中使用**原来的 Qt 控件**。完整状态在工具对话框中可查看，当前表格不会因缩短状态区减少任何数据。真实外层已绑定的 SourcePane 已经有来源选择器时不再重复显示内层禁用的 selector；没有外层已绑定来源的旧工作流仍可通过完整行或工具对话框使用原 selector。

判断依据是 Qt 实际祖先 scroll viewport 与控件/font/table/header/row 尺寸，不是固定分辨率或缩小字体。保留真实表格和嵌套滚动，切换不会重新绑定、换模型、清筛选、清选择、改动共享事件游标或改变记录/TX。焦点与 ID 文字选区保留，正在编辑的低频字段、原生菜单或对话框关闭前不移动控件。冻结/跟随、筛选、汇总、排序均使用原来的语义；回放不发送。

验证目标：实际 `FreeWorkspaceCanvas` + `SourcePane` 与完全合成且严格校验的 5 帧回放；宽窗/1366×768，960×640 中的 272×184 小窗及 native 252×164 最小窗，深色/125%/11pt 与浅色正常缩放。`QTableView::visualRect` 与 viewport 及所有祖先实际可见区域求交，至少完整首个数据单元，不以 model rowCount 冒充。原始多列可继续横向滚动，不能承诺多个最小子窗同时显示全部列。真实工具入口、独立筛选状态及复制/导出菜单、返回宽窗和完整文件哈希/TX 锁定均有独立 CTest。运行 `trace_compact_view_tests [screenshot-dir]`（常规或环境 `QT_SCALE_FACTOR=1.25 RADARDESK_EXPECT_HIDPI=1`）。截图为真实 native Qt 抓取。

## 云端恢复后的真实验证（公开 c412e65 基线）

Linux Qt6.8.2/GCC14.2 Release，SerialPort ON、ZLG OFF。只构建独立 `radardesk_ui` 与相关测试，`app/device_workspace.cpp` 以同 SDK/Release 编译参数 syntax-only 验证通过；完整应用链接、Windows UI、真实设备及长压测由后续整合独立验证，不能用本报告替代。

两个实际 `trace_compact_view_tests` 运行（正常浅色和暗色125%/11pt，实际截图各两张）各 **40/40 PASS、exit 0**。同树定向串行 CTest **6/6 PASS，18.48s**：原 `ui_panel_tests`、`trace_pro_tests`、`trace_link_tests`、`workspace_binding_tests` 与新两项 compact。两次早期失败均保留：初始暗最小窗仅17/24像素且低频编辑焦点失败，第二轮焦点双绿但暗最小20/24；最终以实际 Qt header+font-sized row+scrollbar 最小高度及极短装饰间距收紧、状态滞回恢复真实数据区域。没有减少字体、模型容量或原断言。Offscreen native modal关闭后确实出现 `activeWindow/focusWidget=null`，测试先重新激活实际工作区作为真实编辑前置并断言回焦/HEX选区、编辑完成后延迟重新布局；未将 lack-of-focus 当作通过。记录完整字节哈希及5条纯合成原始 RX 全程不变，TX 锁定。

| 同一合成3个可见原始CAN0帧及实际子窗逻辑尺寸 | 实际 SourcePane body viewport | 首数据单元 visibleRect（全祖先交集） |
|---|---:|---:|
| 旧 `c412e65` 272×184 / 暗125%/11pt | 253×111 | 111×1（完整111×24；模型有3行但无完整一行） |
| 本版 272×184 / 暗125%/11pt | 264×122 | **111×24 完整** |
| 本版 252×164 / 暗125%/11pt | 233×102 | **111×24 完整** |
| 本版 620×164 / 暗125%/11pt | 601×102 | **111×24 完整**，直接跟随/冻结仍在行内 |
| 本版 272×184 / 浅色正常 | 264×126 | **111×22 完整** |
| 本版 252×164 / 浅色正常 | 244×106 | **111×22 完整** |

旧基线由 `c412e65` 发布源码、前一恢复分支中与它字节一致的Trace/SourcePane/canvas/theme/core实际编译库进行单独合成视觉 probe。相同 fixture、逻辑窗口大小、Qt dark/DPR/11pt、筛选和冻结/共享游标，不是编辑过的图片。旧与新原生图均340×230物理像素：[旧两行/缺数据](images/trace-compact-before-125.png)、[新数据优先/完整首行](images/trace-compact-after-125.png)、[实际原生筛选显示工具](images/trace-compact-tools-125.png)、[浅色同尺寸](images/trace-compact-after-light.png)。最小暗色窗口仍可能产生合理外层滚动条；保留水平滚动/焦点/最大化，**不声称所有列都同时可见**。
