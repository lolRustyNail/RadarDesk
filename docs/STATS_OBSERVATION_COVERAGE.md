# 测量统计：观测窗口与完整历史档案不是同一件事

RadarDesk 的统计按来源及2/5/10秒滚动窗显示已分发给本分析窗的观测事件。它不是硬件总线负载仪，也不是将现场整个会话全量重扫的记录分析器。在离线回放中，打开/定位只加载有界尾部（最多25000条且24 MiB）；即使完整档案严格校验且原始记录无丢失，某个统计窗口也可能未获全部原始事件。此前 UI 不足以明确说明这一区别。

## 范围和计算

- 保持现有100ms分桶、固定2/5/10秒分母、累计源序号缺口、原始观测事件/字节、精确排序与热点样本；不改变原始事件、录制、TX授权、历史/队列容量、回放速度或任何硬件行为。统计入口仍为 `eventBatch`；无新增全档扫描或额外读取块。
- 新增**观测条数**（去重复的有效分发记录计数，纳入来源上限之前）和最早观测时标；`已分发档案前缀` 是引擎 `totalCount()` 的档案记录条数，而非 seq 数值、整档总数或累计淘汰量。本轮统计未观察的前缀为前缀条数减去观测条数（只有一致有效时）；来源上限未纳入条数独立。
- 打开或定位验证后的档案前缀索引有明确边界。播放每批最大256条，若仅因批次上限退出则当前游标前缀可能仍在追赶；只有已经看到下一条在游标之后或到达EOF，才确认该位置的前缀索引。此只读状态不改变播放行为。若当前档案失效，统计覆盖未知，依然锁定TX。
- 有前缀未观测时，累计始终仅本面板观测。只有最早已观测时间**严格早于**当前分桶窗左界，才能排除更早未分发的严格有序档案前缀与窗口交叠；相等时刻可能还有被裁剪的同时间事件，保守显示窗覆盖未知。另考虑来源上限及游标前缀未确认，绝不假设未知数据不存在。计数和速率保持真实观测值，不按缩短区间重算或估计缺失值。
- 热点占比的分母仍为本面板所观测的当前所选 CAN 窗口事件，不是整份档案的占比或总线时间。ID样本限额下的≥只相对于这个已观测分母。完整档案来源清单独立于统计行；缺少一行不代表档案中没有这个通道。
- 实时系统的显示丢弃可能使统计观测不完整，仍不等于录制丢失；只能报告系统累计，不归因当前窗。回放中显示丢弃读自原档声明，并非本次播放新的统计丢弃。恢复前缀的原始丢失仍未知。手动清空只重置统计，原始文件与引擎当前计数不变。

## 合成验证方案

`stats_coverage_tests`（正常及125%新增独立 CTest）写入严格 schema2/事件行 SHA-256：30,000 条合成RX、每250µs（<10秒）、前5,000为CAN0、后25,000为CAN1、global seq有意不连续。EOF观测25,000 / 档案前缀30,000；10秒窗只能得到25,000/2500.0事件/s，提示覆盖未知且累计非全档；同位置2秒窗8,000/4000.0事件/s，前缀在此窗之外、累计仍非全档。完整档案来源保持CAN0与CAN1。手动清空、前缀<及>25k的重新定位、相等时标的保守边界、来源上限独立性、高速播放批次追赶/暂停、验证定位重新确认、离开/失效回放、非回放显示丢弃，以及390×64KiB UART合成档案触及24MiB字节上限（远未达到25k条）均应有断言，两个捕获原始文件SHA-256不变；不用实际硬件或任何发送接口。窄原生组件覆盖标签以真实字宽、换行和完整可见矩形验证，不增加最小宽度。

此迭代的工作流启发来源：[ZLG ZXDoc 官方统计视图/变量第六期](https://zlg.cn/index/video/detail/id/383.html) 演示单/多通道现场健康统计；[Vector CANoe 官方 Quick Tip：提前筛选分析事件](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-boost-performance-through-early-filtering-of-events/) 将在线分析与完整记录分开；[Vector 官方离线评估](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-evaluate-signal-and-frame-based-logging-data/) 介绍共同时间基的离线分析工作流。以上是产品工作流参考，不声称 RadarDesk 已获得真实 bus load/error frame 或 CANoe 同一算法/格式。

## Native component verification

Qt 6.8.2 Release, Linux offscreen. Independent standard and 125% runs each passed all 28 native/component checks, including the strict 30,000-event archive, byte-budget truncation, earlier and later seeks, pending cursor confirmation, source limits, clear, live dropped-display wording, and both original file hashes unchanged. All 18 previous channel statistics checks also passed. No actual CAN/UART hardware or TX was used. Further integrated application and Windows CI validation is required.

![Actual dark 125% partial-coverage statistics panel, synthetic archive](images/stats-coverage-partial.png)
