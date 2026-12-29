# RadarDesk 0.10.25-preview — 报文可读性、书签原窗与终端分段

- 报文时间、CAN ID、HEX 等等宽单元格跟随界面字号；来源名里的百分号按原文显示。用键盘打开行菜单时，“复制完整 HEX”取当前选中帧，而不是鼠标停留行。[来源说明](docs/TRACE_SOURCE_IDENTITY.md)
- 双击或按回车打开书签时，同一来源窗口若在自由画布可视区外，会滚动到可用的窗口标题；已可见时不移动，不改保存的布局或报文身份。
- 串口终端按 64 KiB 边界拆分长行时，片段来源与末帧指向实际贡献字节的原始事件，不把下一事件错误算进上一段。
- 若 CAN 适配器清理失败且仍占用资源，设备页明确提示重启。普通连接失败或已断开不会误报；不自动重连或授权发送。

# RadarDesk 0.10.24-preview — 回放片段后台保存、报文来源和书签定位

- 离线原生回放中，点「会话 → 故障片段」可边保存边操作，也可在完成前取消。换源、源文件变化或目标同名都会阻止提交；不会把未写完的片段放到目标路径。实时、ASC 与 CSV 导出路径不变。[范围与保护](docs/FAULT_WINDOW_PROVENANCE.md)
- 报文接收页的聚合行可通过悬停或屏幕阅读器确认代表帧的来源与原始序号，不用拆开同 CAN ID 的多来源组。[来源说明](docs/TRACE_SOURCE_IDENTITY.md)
- 密集同时标档案中，底栏区分「已核验的单帧」和「当前时标的完整前缀」；点播放或暂停后，不再执行较早排队的曲线定位。[书签说明](docs/BOOKMARK_PROVENANCE.md)

# RadarDesk 0.10.23-preview — 精确回放定位、时间显示与设备诊断归属

- 书签、曲线按校验过的原始序号和纳秒时标定位，即使同时标密集报文已经超出有界历史，也不会选择替代帧。取消、过期读取和档案完整性问题保持原有保护；普通时标跳转仍包含完整时间边界，从精确位置续播时不重复、不跳过剩余同时标原始序号。[书签证据](docs/BOOKMARK_PROVENANCE.md)
- 小于 1 ms 的非静态回放固定采用 ns/µs 显示，完整精确时间保留在提示及无障碍文本；不虚构时长或修改原始时间戳。[回放控件](docs/REPLAY_TRANSPORT.md)
- CANFD 诊断按设备 UUID 与索引归属，同设备断开仍可看上次状态，更换配置后不显示已释放旧设备的故障或统计。关闭未释放资源时仍禁止连接、载入工程、回放及更新交接。模式选择仍只是本机离线草稿。

# RadarDesk 0.10.22-preview — 安全导出、回放一致性与报文刷新

- 故障片段 JSONL 与实时有界 CSV 先写私有暂存文件，再以不覆盖的方式发布。取消、写入失败或同名冲突不发布部分结果、不改写原记录。[故障片段](docs/FAULT_WINDOW_PROVENANCE.md) · [记录证据](docs/SESSION_EVIDENCE.md)
- 会话中心区分原会话声明的损失与新片段写入计数，未知保持未知。回放控件及 CSV 入口统一跟随有效来源；同一时标的静态档案仍可浏览与导出，失效档案提示重新完整校验，原诊断保留。[回放控制](docs/REPLAY_TRANSPORT.md)
- Trace 减少分组过程中的临时分配，不改变保留的原始报文、来源身份、顺序、计数、数据或标志显示。[合成数据测量](docs/TRACE_WINDOW_PERFORMANCE.md)

# RadarDesk 0.10.21-preview — 安装偏好、更新状态与设备表单

- Windows 安装向导优先建议最近一个符合条件的旧预览版本地安装目录，并在有已记录偏好时恢复桌面快捷方式选项；未知偏好仍默认勾选。每项都可修改，显式命令行选项与静默安装行为不变，不覆盖旧版、快捷方式或工程。[安装说明](WINDOWS-INSTALL.md)
- 安装包已下载并校验后重新检查更新，默认保留，只有明确丢弃才删除暂存包再查；查询失败或仅公开记录提示不会恢复已丢弃的包。帮助菜单同步显示发现新版本、暂无新版、待核验或未能核验，较早的启动查询不会覆盖新的手动检查。[更新说明](docs/UPDATE_WORKFLOW.md)
- 添加设备时切换类型保留手输名称，默认名称随类型变化；不再把隐藏的其他类型字段写入设备配置。新建设备仍为离线状态，不自动连接或授权发送。

# RadarDesk 0.10.20-preview — 书签定位、记录恢复与报文详情

- 上一条/下一条书签以当前选中的事件为起点；取消跨缓存定位会保留原位置和选中报文。详见[书签说明](docs/BOOKMARK_PROVENANCE.md)。
- 恢复中断记录会另存已核对的连续前缀，不覆盖原件或已有目标。恢复前缀依据文件的明确声明识别；故障片段区分原记录的丢弃声明与本次写入计数，未知不当作零。[恢复说明](docs/SESSION_EVIDENCE.md) · [故障片段](docs/FAULT_WINDOW_PROVENANCE.md)
- 报文接收页关闭已展开的 DBC 详情时不再因窗口释放顺序而崩溃。窄窗口和大字体下，内联详情可完整显示前六行；更多信号可滚动查看。切换 DBC 通道或筛掉报文后，悬浮提示不再显示上一条信号。

# RadarDesk 0.10.19-preview — CANFD-200U 连接模式记忆

- 同一已保存的 ZLG 200U 设备配置按本机记忆用户最后明确选中的只听模式或正常模式。首次选择、新设备配置、不同索引及未知偏好仍为只听；模式偏好不写入工程文件，导入工程不会替操作者选择正常模式。
- 重开工程、重新启动和手动断开后恢复本机选择，但不会自动连接、重连或提交报文。回放保持只读，退出后仅恢复离线配置。正常模式仍限经许可的隔离台架，需明确点击连接；SDK 接受不等于总线 ACK。
- 精简 200U 配置页：未启用通道的参数收起，统计、驱动链接和原始错误置于「诊断信息」。连接故障仍直接显示。正常模式的电气参与提示与终端电阻变更提示按需显示。

# RadarDesk 0.10.18-preview — 报文接收与发送工作台

- 报文接收窗口支持按时间、通道、ID、名称、帧类型、方向、长度和数据筛选。加载 DBC 后，单击报文名即可在原行下查看当前映射的信号值，双击仍可打开详情。
- 报文发送窗口按列表、HEX 字节和 DBC 信号分区。列表可调整顺序，行内发送使用已保存的报文，编辑区的「发送一次」使用当前草稿。
- **CAN 发送操作有变化。** 默认连接仍为只听。仅限经许可的隔离台架使用主动模式。连接并绑定有效通道后，点击发送或在 CAN Console 回车即可发出请求，无需单独解锁。连接和打开工程不会自动发送。停止 TX 取消尚未提交的请求，仍在线的主动通道可以再次手动发送。回放禁止发送，串口授权规则不变。

# RadarDesk 0.10.17-preview — 主子窗口独立控制、接收健康/帧字段溯源与会话目录刷新

- 工作台子窗口最大化后不会遮住主窗口控制按钮；主窗与子窗分别最大化、还原、最小化和关闭。DBC 大字表头按当前排序字段和箭头留足宽度，保留后续手动调整；新增真实 200% Qt 缩放下最小/大屏和资源树选中边线回归。
- 接收健康明确区分原档声明丢失与当前回放观察统计，原档明确的零不同于未声明、ASC 或旧格式的未知值；源失效也不能证明零丢失。CAN FD 的 ESI 区分原档明确值与历史缺字段，Classic 的 FD 专属状态标为不适用，DLC 的兼容派生值明确提示。CSV、原始字节、解码及授权逻辑不变。详见[健康溯源](docs/REPLAY_HEALTH_PROVENANCE.md)、[帧字段溯源](docs/RX_FRAME_FIELD_PROVENANCE.md)。
- 一次回放打开、录制开始或结束仅刷新一次会话目录，保留真实失败/成功、重试及摘要核验边界；取消不制造文件失败，历史成功也不代表当前全文已重新验证。原始文件、CSV、离线发送草稿及更新收尾保护保持。详见[测试](TESTING.md)。

# RadarDesk 0.10.16-preview — 离线发送草稿交换、后台 CSV 导出与回放时基溯源

- CAN TX 页面可将已保存的所选/全部草稿导出为独立 RadarDesk .rdtx.json；仅离线时可导入，预览原始字节、IDE、DLC、触发、通道及 RAW/DBC 来源，明确确认后整批追加，不覆盖原草稿或已有文件。DBC 须有匹配指纹且精确重建，不会自动改成 RAW。不会连接设备、授权或发送，不是 CANoe/ZXDoc 兼容格式。详见[草稿交换](docs/TX_DRAFT_EXCHANGE.md)。
- 已校验的完整原生 JSONL/支持范围 ASC 会话可后台导出 CSV，导出时仍可查看工作台；取消、切换会话或关闭不会生成半份文件，已有文件不覆盖。CSV 字段与原来一致；实时导出仍是有界内存历史。正在取消且未完成清理的导出也会阻止更新安装交接。
- 报文、属性、CAN Log、曲线和统计明确显示观察时基及来源：ASC 外部文件时钟不是设备/采集时钟，旧格式兼容派生值有明确提示。详见[回放时基与来源](docs/REPLAY_OBSERVATION_SEMANTICS.md)、[测试](TESTING.md)。原独立 TX 授权、停止 TX、只听及回放锁保持；本次验证未连接真实设备或执行真实安装。

# RadarDesk 0.10.15-preview — 持久书签溯源、更新流程与小屏设置

- 工程书签可保存原始记录完整 SHA-256、相对路径、事件序号和纳秒时标；同路径被替换时不误关联，文件改名/副本及没有内容身份的旧条目须明确核对来源后再关联。支持范围内 ASC 和原生 JSONL 不改写；关联只改内存书签，明确保存工程才持久化。
- 更新对话框显示清晰进度、可取消本次请求；关闭安装前可先保存工程、不保存退出或取消（默认）。保存失败/取消保留当前工作台及已校验暂存安装包供重试。再次核对空闲状态、资产摘要路径、单次交接和正常退出仍是必需条件，不自动安装或授权发送。
- 小屏、高DPI 的工作台设置正文可滚动，完整安全提示及确认/取消按钮可达；界面调整不改变硬件/TX授权。详见[书签来源](docs/BOOKMARK_PROVENANCE.md)、[更新流程](docs/UPDATE_WORKFLOW.md)、[验收](TESTING.md)。软件回归不代替真机或现场更新验收。

# RadarDesk 0.10.14-preview — 精确端点导航、只读 ASC 与独立发送回执

- 工程资源管理器物理 CAN0/CAN1 右键直达准确接收窗；明确选中可见物理端点再点 DBC 切换对应逻辑通道，原窗及映射不擅自改动。取消选择、树重建、跨档或重开时不误继承操作目标，书签与原档案身份绑定。
- 将接收行准确关联 DBC 活动信号和原始值，明确选择后加入 RX 曲线；回放注明定义来源，历史 TX 不冒充 RX 样点。外部 ASC 只接受文档明确的单段经典 CAN/CAN FD 子集，经完整校验后只读打开，保留原始文件时标、通道、方向和字节；CSV 标注未知采集/硬件时钟，不伪装成本机 JSONL。
- DBC 数值编码按唯一正向工程值校验，歧义/非网格值不静默取整。发送回执与可能丢批的显示事件分离，并关联对应请求/保存行和会话；SDK 接受不等于物理 ACK。独立会话授权、只听、回放和停止 TX 仍闭锁，不自动连接、发报文或重试。
- 扩展字形自动扫描及跨模块真实 Qt 回归。详见[接收工作台](docs/CAN_RECEIVE_WORKBENCH.md)、[ASC 支持边界](docs/ASC_READ_ONLY.md)、[DBC](dbc/README.md)、[测试](TESTING.md)。不把软件验收宣称为真机认证。

# RadarDesk 0.10.13-preview — CAN 接收工作台、发送编辑与统一字号

- CAN RX 原地升级 Trace：CAN ID/DBC 名称旁直显数据，固定 ID 汇总稳定排序，查找和复制尊重可见列；清空/恢复只作用于当前显示，不改原始记录和其他控件，老工程沿用绑定与列配置。
- CAN TX 编辑、保存行与当前草稿状态更明确；保存 DBC 草稿时保留其准确值与来源，映射变化须复核，无法完整还原的字节只读，不自动变成可发送的 RAW 草稿；未保存 RAW、DBC 草稿独立记忆，切换来源不会混合 ID、帧格式和载荷，紧凑高 DPI 发送列表表头可读；适配器未确认受理时停止队列、撤销许可并反馈对应工作台。主动连接仍不授权，默认只听、回放禁发和 STOP TX 独立闭锁保持不变。
- 9/10/11 pt 真实字号、系统已装简体中文字体回退、书签指示及深浅色主题通过真实 Qt 渲染审计；不主动下载安装字体/驱动。DBC 独立信号容器不当作物理帧；工程另存保护原始记录，失败回放不清空观察，故障片段按原会话收集或取消。[接收工作台](docs/CAN_RECEIVE_WORKBENCH.md) · [字号](docs/workbench-typography.md) · [测试](TESTING.md)。

# RadarDesk 0.10.12-preview — CAN 报文发送窗口与紧凑停靠布局

- 主工具栏新增 CAN TX 直达入口。发送列表和编辑区实时核对 ID、格式、字节数/DLC、HEX 和字节表。独立会话授权后，点击发送一次或发送保存行不再重复弹窗；连接设备、绑定控件或加载工程均不会自动授权或发送。
- 默认只听禁发；主动台架连接与发送授权独立。停止 TX 撤销许可并取消未交付队列；断线、回放、过期通道绑定、非法报文均禁止发送。物理 CAN 仅支持手动操作，UART 独立授权不变。
- 小屏停靠布局给底部终端完整宽度，保留时间戳；主题截图使用实际菜单，并增加深色启动后直接回放的合成验收。补齐官方 ZLG SDK 的两份固定哈希 `can.xml`。未宣称实物 200U 已验收。[发送工作台](docs/LOCAL_TX_WORKBENCH.md) · [测试](TESTING.md)。

# RadarDesk 0.10.11-preview — 融合标题栏、分组工具栏与书签管理

- Windows/X11/Wayland 支持的工作台将菜单融入标题区域，空白位置拖动、外边缘缩放均交给 Qt 原生窗口操作；最小化/最大化/还原/关闭按钮支持键盘与无障碍名称，空白区右键或 Alt+Space 可打开窗口命令菜单。
- 分组工具栏直达设备、DBC、报文、串口、曲线、统计、记录与回放；发送控制组在潜在溢出之前，保留文字「停止 TX」和快捷键。
- 当前会话的书签可通过资源树右键、资源树 Delete 键或书签按钮下拉删除，不删除原始记录，也不会误删其他同序号、同时间戳的档案书签；保存工程后仍保留正确剩余状态。
- 保留 0.10.10 的 ZLG 200U 本地 candtu.ini 兼容、固定 SDK 校验、原生分发/更新与数据保护。真实多屏混合 DPI、Win11 悬停 Snap Layouts 系统菜单、实机与在线跨版本安装不冒充验证。[测试](TESTING.md) · [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases)。

# RadarDesk 0.10.10-preview — 保留 ZLG 200U 本地运行状态文件

- 允许精确路径 `kerneldlls/devices_property/candtu.ini` 作为可选本地状态。正常有界文本（含本地 ANSI/GBK 或带 BOM 的 UTF-16）能通过重复只读检查，不需要删除或改写。固定 SDK、选择器、插件白名单和硬件/TX 授权门禁保持不变。
- 仍拒绝同名目录、链接/重解析点、二进制控制字节、超大文件、其他路径和未核验插件。完整安装包和绿色包不打入此运行数据。
- 原生 Windows 实际包回归覆盖已有状态文件与重启后字节保持；真实 200U 连接、CAN0/CAN1 只听收帧、断开重连及重启后的实物行为，仍需授权隔离台架验收。[ZLG 接入](docs/ZLG_200U_INTEGRATION.md) · [测试](TESTING.md) · [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases)。

# RadarDesk 0.10.9-preview — 终端选行、窗口吸附、200U 连接与更新提示

- 串口等终端精确选中点击的显示行；同一批原始数据拆成多行时不再跳到最后一行。取消干扰选中的普通悬停底色，保留规则高亮和 Ctrl / Shift 多选。书签仍定位原始事件及来源窗口，不伪造原始行标识。
- 自由布局下拖动或缩放距相邻窗口/画布边缘 8 个逻辑像素内自动吸附，按 Alt 暂时跳过，也可在「视图」或底部布局菜单关闭当前工作台的吸附。
- 200U 设备页直接配置接口。每次点击连接重新检查固定内置组件、规范程序目录和系统 VC++ 2013 x64；恢复工程后同样可重试。保留可复制的具体失败原因及官方驱动/运行库链接，仍需主动确认连接，不自动授权 TX。
- GitHub 发布 API 若返回 403/429，尝试一次同仓库公开 Atom 发布记录，仅提供提示与发布页入口；应用内下载及安装须恢复可信 API 资产信息，并核验清单、长度、SHA-256。
- 保留 0.10.8 的书签窗口恢复、DBC 通道管理、资源树边框及独立版本安装和数据保护。[GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) · [设备接入](docs/ZLG_200U_INTEGRATION.md) · [更新](docs/UPDATE_WORKFLOW.md) · [测试](TESTING.md)。

# RadarDesk 0.10.8-preview — 书签定位、DBC 管理与资源树细节

- 双击书签会重新显示并置前原来的分析窗口实例，定位对应原始事件；保留现有筛选、绑定，缺失事件或已删除窗口不以其他内容冒充。与记录关联的书签保存来源窗口，旧工程仍支持事件定位。
- 设备树右键 CAN0/CAN1 就能导入、更换或重新关联该逻辑通道的 DBC；映射状态直接可见。无设备时，从「设备 → DBC 数据库管理」打开字典，同样按当前通道导入。取消或无效文件不覆盖此前有效定义。
- 修复资源树选中、悬停和焦点变化时的边框间距不一致，保持两侧一致的视口边界。
- 延续 ZLG 200U 本地 SDK 自动定位、可选安装目录和版本独立快捷方式；系统驱动和 VC++ 2013 x64 仍是单独先决条件。应用内更新需用户确认。[GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) · [安装说明](WINDOWS-INSTALL.md) · [测试](TESTING.md)。

# RadarDesk 0.10.7-preview — ZLG 设备库内置与安装体验改进

- 合入 Codex 工作台 UI 精简：区分控件图标、减少离线状态的重复提示、优化空白与回放工作区、精简 Trace/终端零值统计；非零错误仍明确可见，保留 ZLG 自动定位和实机发送门禁。
- Windows x64 默认编译启用经过固定哈希核验的致远 USBCANFD-200U 适配器。完整绿色包与安装包内置所需的官方 DLL、配置子集和原始许可；设备页自动定位程序目录下的 SDK，普通使用不再需要手动选择库。
- 安装向导可选基础目录，显示实际的版本独立安装路径；默认勾选创建桌面快捷方式，可取消。开始菜单、旧版本、工程、日志及设置仍保留。
- 适配器还需要系统中适用的致远设备驱动与微软 VC++ 2013 **x64** 运行库，缺失时明确提示，不自动安装、不自动打开设备或发送数据。标准 CI 仅验证软件和包装，真实 200U 现场测试仍待完成。
- [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) · [ZLG 接入说明](docs/ZLG_200U_INTEGRATION.md) · [安装说明](WINDOWS-INSTALL.md) · [测试](TESTING.md)。

# RadarDesk 0.10.6-preview — Windows 安装与可验证的应用内更新

**Windows x64 下载：** [0.10.6-preview 已验证发布](https://github.com/lolRustyNail/RadarDesk/releases/tag/v0.10.6-preview)，附约 59.3 MiB 的 Setup.exe、65.7 MiB 的完整绿色 ZIP 及精确更新清单。[安装与卸载说明](WINDOWS-INSTALL.md)。

**Windows 免配置便携包：** 当 main 的成功 Actions 运行包含 RadarDesk-windows-x64-portable 时，下载完整 ZIP，解压后直接双击 RadarDesk.exe；不需要安装 Qt SDK 或配置环境变量。详见 [便携包说明](WINDOWS-PORTABLE.md)。原 EXE-only 下载方式仍保留。

- Windows x64 可选完整免配置便携 ZIP 或当前用户版本独立安装包，旧版本及工程、配置保留。
- 在帮助菜单检查固定公开 GitHub 仓库的正式预览发布。安装版低频查询新版提示；下载、正常退出空闲工作台及启动安装器仍需用户明确确认，不自动安装、不提权、不操作实体设备或 TX。
- 严格检查版本、下载地址、文件大小与 SHA-256，校验值不是发布者签名。仅可信 main 新版本同时通过 Linux/Windows、实际便携包与安装/卸载验证后才自动发布至 GitHub Releases。
- 0.10.6 整合 Linux Release 全量实际 90/90（383.06 秒），更新端定向 3/3（60 断言）；正式发布对应 main 的 Linux 90/90、Windows 89/89、Schannel、绿色包启动、真实安装/启动/卸载保留数据均通过，三项公开发布资产均已重新下载并独立核验 SHA-256。真实联网跨版本升级及实体硬件仍待验收；标准构建未启用可选 ZLG SDK 专用适配器。[更新机制](docs/UPDATE_WORKFLOW.md) · [验证](TESTING.md)。

# RadarDesk 0.10.5-preview — 更流畅的原生终端跟随

- CAN CLI、CAN Log 与 UART 在保留原生自动换行、原始分片定位、筛选、选区、暂停跟随及每窗有界数据的同时，避免对不变显示内容反复计算保守加粗换行高度；缓存严格有界，字体、DPI、宽度及规则变化不复用旧结果。
- [终端换行缓存、实际合成性能及边界](docs/TERMINAL_WRAP_CACHE.md) · [验证](TESTING.md)。独立合成原生对照试验出现可重复的 GUI 调度改善；最终无私有探针产品 Linux 全量 87/87，实际普通及 125% 大字体终端高亮各 22/22，两分钟正常跟随的合成混合工况完整采集、显示、记录、严格回放 287,309 条，三类丢失均为 0。Windows/Linux 托管 CI 仍是发布门槛，不代表物理总线或实时延迟保证。

# RadarDesk 0.10.4-preview — 可恢复的工程 DBC 引用与设备参数预检

- 打开工程时区分缺失或损坏的 DBC 配置引用与已实际加载的字典。受影响通道保留明确的待修复状态、路径及原因，另存为不丢引用、不自动另找同名文件；与其他通道、原始记录及真实 TX 授权独立。
- 设备优先 v5 工程在替换现工作区之前检查 CAN/UART 内部配置结构；错误参数不会悄悄回退成默认波特率。缺省/空设置保持安全离线默认，无 QtSerialPort 的构建仍能保存有效休眠串口格式。
- [DBC 恢复与路径保护](docs/PROJECT_DBC_RECOVERY.md) · [设备参数格式](docs/PROJECT_DEVICE_SETTINGS.md) · [测试](TESTING.md)。融合本地原生验证 85/85，无 QtSerialPort 的独立定向验证 3/3；Windows/Linux CI 仍为发布门槛，不代表物理硬件已验证。

# RadarDesk 0.10.3-preview — 整档 CAN 查找与原始帧只读预览

已打开有效 CAN 记录并暂停后，使用 **会话 → 整档查找 CAN 帧…**，可以查找早已离开当前 Trace 滚动缓存的上一/下一真实原始帧。选择实际记录通道、精确数值 ID 及标准/扩展格式，可选连续 HEX 字节模式（`??` 为单字节通配）；结果显示档案序号、原事件号、精确 PC 相对时间、CAN 格式/记录方向及完整 HEX。查找不循环、不跳转、不更改 Trace 筛选/选区/绑定或回放位置，不连接设备、不发送。真正读/校验失败只作废对应当前回放，仍保持 TX 锁定。

[使用方法、技术边界及实际原生实证](docs/ARCHIVE_CAN_FIND.md) · [测试](TESTING.md)。Linux 融合版软件全量测试 83/83 通过，融合版实际重新截取的合成预览与下图逐字节相同。正式发布仍须通过 Windows/Linux 托管 CI。

![实际原生高DPI整档查找预览：独立软件合成实证](docs/images/archive-find-preview-dark125.png)

# RadarDesk 0.10.2-preview — 会话打开证据与统计观测覆盖

- 会话目录记录最近一次完成的**严格回放打开结果**。此前成功与当前快速摘要一致，不代表当前全文刚刚重新验证；实际打开失败撤销旧成功、保留原因且仍可重试。取消、过期工作区请求及硬件/录制门禁不记作文件失败。
- 统计窗口区分已校验的回放前缀与实际进入分析窗口的观测；有界历史后缀及追赶未确认有明确边界，热点占比只代表观测样本，不冒称整档。
- [会话证据](docs/SESSION_EVIDENCE.md) · [统计观测覆盖](docs/STATS_OBSERVATION_COVERAGE.md)。继承已有数据优先四窗、完整记录来源及 DBC 依据。

# RadarDesk 0.10.1-preview — 数据优先调试控件与离线回放

四种常用独立控件（Trace、CAN CLI、CAN Log、UART）优先显示真实数据。使用底部布局菜单的网格平铺，或 **Ctrl+Shift+G**：宽工作区上方由 Trace 通栏、下方并列三个终端；窄工作区改为两行，必要时可纵向滚动，不把 UART 挤进不可见第三列。低频设置移入原生工具入口，原有筛选、绑定、独立选区、聚焦、安全门禁不变。不自动改动已保存工程布局。回放栏按自身空间自适应，趋势观察区明确区分最新 RX 和历史选中帧。

[四窗工作流与真实界面](docs/DATA_FIRST_WORKSPACE_V0101.md) · [Trace 工具](docs/TRACE_DATA_FIRST_COMPACT.md) · [终端设置](docs/TERMINAL_DATA_DENSITY.md) · [回放栏](docs/REPLAY_TRANSPORT.md) · [趋势观察](ui/SIGNAL_SCOPE.md) · [测试](TESTING.md)

![实际900×520 dark 125%，四种控件完整真实首行](docs/images/data-first-v0101-minimum.png)

# RadarDesk 0.10.0-preview — 真实回放来源、DBC 定义依据与 Windows 启动

离线回放先严格校验全文件并生成实际观察到的 CAN / UART 来源列表，不再局限于当前显示缓存；仅配置未观察到数据的名称不冒充实测来源，记录临时别名不保存成物理绑定。新记录标注录制开始时的解析 DBC 指纹，与当前显式映射比较，不复制、不自动查找或加载 DBC。Windows EXE-only 测试产物增加本地 Qt 环境检查与启动工具，不打包 Qt / VC++ 运行库，不联网安装、不自动连接设备。

[回放来源说明](docs/REPLAY_V080.md) · [DBC 定义对比](docs/DBC_START_PROVENANCE.md) · [Windows 下载启动](WINDOWS-LAUNCH.md) · [测试](TESTING.md)

![实际原生离线回放：工程 COM5 物理绑定与记录 COM7 来源明确区分](docs/images/replay-source-v0100.png)

# RadarDesk 0.9.9-preview — 独立 Trace 联动

同时打开按 ID 汇总和按时序的 Trace，普通单击只同步准确原始事件光标，不抢占另一个窗口的本地选区，也不改变其显示筛选、跟随、冻结或视图模式。明确定位才调整目标窗口；统计热点依据当前实际来源，历史别名覆盖物理绑定时不会跳错通道。原始记录/TX 权限不变。空工程在首个 UI 定时器之前即锁定采集、记录和 CAN 授权，全局停止始终启用；CAN TX 检查器根据实际会话、当前控件来源与既有门禁，分别说明离线、回放、只听、过渡、主动台架和 Mock，未映射 DBC 不冒充内置示例。[发送安全状态](docs/TX_INSPECTOR_STATE.md) · [用法与技术边界](docs/TRACE_SELECTION_SYNC.md) · [测试](TESTING.md)。

![实际原生 Qt 工作台：同一原始事件联动与独立选区](docs/images/trace-sync-v099.png)

# RadarDesk 0.9.8-preview — 单行测量工作台

工程树负责添加设备和控件，顶部一行负责测量、记录、回放和全局 TX 停止，底部负责桌面布局。树关闭时仍有菜单与键盘入口。[原生界面对照和快捷键](docs/WORKBENCH_V098.md)。

# RadarDesk 0.9.7 — 紧凑窗口边缘精修

原先4px缩放热区被全部绘制成粗边，本版改为**连续1逻辑像素细框**，活动窗用同宽细蓝线；内侧与实际面板背景衔接，握条和来源栏同色且去除重复分隔，统一单线抓握标记。4px边角热区、窗口几何、间距、自由/停靠、Aa关键词、数据和工程兼容均保持不变。

[真实 Windows 局部前后对比与完整截图](docs/COMPACT_EDGE_REFINEMENT_V097.md)

![实际Windows边缘实测对比](docs/images/seam-v097-comparison.png)

# RadarDesk 0.9.6 — 逐控件紧凑标题栏

独立控件可以在工程树右键隐藏标题栏，也可 Ctrl+Alt+T 切换当前控件。自由画布保留 12px 微小拖动握条、四边四角缩放与恢复按钮；停靠控件保留 11px 原生停靠握条，浮动时使用系统标题，回停靠保持紧凑偏好。来源、筛选、Aa、通信状态和只读/发送权限不变。独立设置随工程和命名布局保存，兼容旧工程。

[使用方法与实际 Windows 普通/紧凑对照图](docs/COMPACT_WORKSPACE_V096.md)

![真实 Windows 紧凑回放界面](docs/images/compact-v096-after.png)

# RadarDesk 0.9.5 — 可配置终端关键词高亮

CAN Console、只收 CAN Log、UART 各自拥有独立的 **Aa 关键词高亮** 设置，支持字面词、受限正则、前景/背景、加粗、整行或关键词片段、优先级、两套主题颜色、实时预览与工程保存。默认 FATAL/ERROR/WARN/INFO/DEBUG/TRACE。兼容旧工程，回放着色不改采集数据或发送权限。最新 Windows 原生程序已通过完整回归；ANSI SGR 尚未实现，真实硬件未接入。

[使用方法与真实 Windows 截图](docs/TERMINAL_HIGHLIGHT_V095.md)

![实际 Windows Qt 三类终端](docs/images/terminal-highlight-v095-light.png)

# RadarDesk 0.9.4 经典工程工作台

按 CANoe 公开工作流重新设计的原生工程界面：经典银灰钢蓝配色，五类功能区、固定采集与安全操作行、项目资源树、自由子窗和底部命名布局桌面。沿用真实设备配置、独立控件绑定、只读回放和发送授权机制，不包含第三方原始图标、商标或截图。

[经典工作台说明](docs/CLASSIC_WORKBENCH_V094.md) · [实际验证](TESTING.md)

# RadarDesk 0.9.3 原生 UI 审计与精修

**本版：**不重做布局系统，针对真实窗口审计提高标题栏对比、小屏关键命令、固定来源/TX安全状态、窄窗完整通道后缀、终端计数及有效显示区、命名布局一键恢复。所有控件仍可独立移动/缩放，设备与控件解耦，默认不连接。 [审计、快捷键与边界](docs/UI_AUDIT_V093.md)。

![实际原生工作台](docs/images/workspace-v093-light.png)

# RadarDesk 0.9.2 原生自由画布预览

**本版：**空白工程默认自由画布。每个控件拥有真实内部窗口，拖动标题栏移动，拖动边缘/角落独立调宽高，支持层叠、平铺、最大化、隐藏与布局持久化。也可一键切回原生停靠/页签/浮窗模式。控制源、原始记录和发送授权与布局独立；不自动连接。 [操作指南](docs/FREE_WORKSPACE_V092.md)

![实际原生自由布局](docs/images/workspace-v092-free.png)

# RadarDesk 0.9.1 原生设备工作台精修预览

**C++17 + Qt Widgets。** 在同一个可停靠工作区查看 CAN/CAN FD、串口、交互式 CAN Console、独立 CAN Log，再配合 DBC、独立 TX、统一时间轴、记录与离线回放。

> v0.9 **正常启动为空白工程**：没有默认设备、Mock 流量或示例 TX；用户添加真实设备后再绑定独立控件。真实ZLG默认只听。历史 v0.8 的独立演示仍可在帮助菜单打开。v0.8新增有界长录制/索引回放、逐串口显式授权TX、ZLG 200U隔离主动台架单发及Console发送。物理CAN周期/序列仍禁用，仅Mock支持；真实Windows启动、电气/ACK、设备时间戳及实际硬件仍待隔离台架验收。示例均为通用合成协议，不代表实车或单位协议。

## v0.9.1：设备生命周期与工作区布局精修

- 设备、控件支持右键编辑/重命名；项目树内 F2 重命名，Ctrl+Shift+E 编辑设备，Delete 确认移除。名称和等价端口别名编辑保留身份与绑定；真正更换 CAN 索引或串口地址则建立新 UUID、清除旧绑定与参数，并撤销发送授权。在线设备必须先明确断开才能改实际标识或移除。
- 设备和控件生命周期彻底分离：删除固定 Trace/CLI/Log/UART 控件再添加不会继承旧 ID、过滤、编码或草稿；删除 TX 控件清空其待发任务但保留项目 DBC 字典。隐藏与聚焦不会删除订阅。
- 主控件标签可以双向移到原生停靠窗口、浮动、再移回标签；手动拖动次序、隐藏状态、停靠/浮动位置和项目树折叠都可保存在工程与命名布局。已删除的身份不因旧布局而重新出现。
- v5 工程在改动当前工作台前预检原生布局和控件/设备元数据；畸形配置原子拒绝。真实 CAN 或 UART 连接需明确断开才能打开项目/回放。退出回放保留未打开的记录引用，工程文件不能覆盖已关联原始数据或 DBC。
- 来源下拉列表展开时不被常规状态刷新打断；设备变化不会误选已移除来源，未绑定/无兼容端点提示更明确，解绑移走隐藏编辑器焦点。暗、浅色与高 DPI 使用同一套无障碍状态。

[完整精修操作与安全边界](docs/WORKSPACE_LIFECYCLE_V091.md) · [原生测试证据](TESTING.md)

![v0.9.1 独立设备与控件](docs/images/workspace-v091-controls.png)

![v0.9.1 真实设备编辑界面](docs/images/workspace-v091-device-edit.png)

下面 v0.9.0 及更早条目保留为历史功能说明；正常工作台仍不会自动启动 Mock 或连接设备。

## v0.9.0：从设备到控件，不再默认塞满工作台

- **物理设备**是工程配置，不是窗口：添加 ZLG 200U（一个适配器，CAN0/CAN1 两个端点），最多 8 路独立 UART；Ethernet 目前仅规划占位，不提供采集/发送端点。添加、保存、载入均不连接。
- **独立控件**可以先添加再绑定，多个 Trace/CLI/只收 Log 可共享一个实际 CAN 通道而不重复打开硬件；TX 计划集中唯一、绑定明确通道。工程级 Scope、DBC、Watch、统计、会话、时间轴和检查器单独按需打开。
- 主工作台保留页签、独立停靠、拖动分栏、浮动和命名布局。Ctrl+Shift+M 聚焦当前主控件、再按恢复；Ctrl+B 项目导航；Ctrl+Shift+D 添加物理设备；Ctrl+Shift+W 添加控件。屏幕上的“离线”是真实状态，不是假数据。
- v5 工程保存设备 ID、CAN/UART 安全参数、控件 ID、来源绑定、过滤、布局与独立记录引用，不保存连接、授权、主动模式和硬件终端电阻写入动作。旧 v1–4 迁移为未绑定控件，不会把旧 Mock 通道认作真实设备。
- 需要示例时选择欢迎页「独立验收演示」或帮助「独立 Mock 示例」。新窗口与正常工程隔离，不使用真实硬件。

[完整工作流与限制](docs/DEVICE_WORKSPACE_V090.md) · [实际验收记录](TESTING.md)

![v0.9 原生空白工作区](docs/images/device-workspace-empty.png)

![v0.9 仅配置并绑定、无假流量](docs/images/device-workspace-bound.png)

`RadarDesk --workspace-smoke --window-size 1366x768 --theme light` 为无硬件入口回归。命令行旧 smoke/验收明确使用合成测试，并非默认产品模式。下方历史版本说明、截图描述旧示例布局，不代表 v0.9 正常启动。

## v0.8.0：长记录、真实串口和可选 CAN 发送边界

- **长录制/回放：** 统一2GiB或500万事件上限，写入时为终止footer预留空间，到限明确停止并完结校验，不继续生成不可回放文件。后台逐行校验、按约512条/1MiB建立带SHA索引块，回放只读取25,000条/24MiB估算历史窗，按源/序号/时间精确定位；支持取消、块变更检测、流式CSV和前缀恢复，兼容旧JSONL。详见[长记录设计](docs/REPLAY_V080.md)。
- **串口：** 最多8路独立会话，默认只收、默认关闭。选定端口才可主动选择RX/TX打开，另需授权和逐次发送确认。HEX/文本、CRLF等、有限队列、取消未交付内容；Qt bytesWritten为本机驱动确认，不是物理线端成功。已用真实QtSerialPort Linux虚拟PTY核验，不是实际设备。
- **ZLG USBCANFD-200U：** [官方 SDK](https://www.zlg.cn/can/down/down/id/223.html)固定2025-08-06 x64包及PE/SHA核验；不分发SDK、不自动重连，默认Listen-only。显式ActiveBench模式只适用于授权隔离台架，**即使TX锁定也会电气参与总线**；连接、发送授权、每次单发三个独立动作。中央队列每次最多1个已交付请求，真实CAN FD单发和Console分片走官方SDK，SDK受理≠线上ACK/送达，不自动重试。物理周期/批量保持Mock-only；停止取消尚未交付的任务，已被驱动接受的不可撤回。真实TX证据与RX来源独立。设备时钟/硬件丢失/真实利用率仍未知。

![真实原生ZLG界面，官方文件静态检查](docs/images/zlg-device.png)

[主动台架草稿（未连接）](docs/images/zlg-active-draft.png) · [双通道配置](docs/images/zlg-channels.png) · [真实Qt串口虚拟PTY验证图](docs/images/serial-tx.png) · [长记录回放界面](docs/images/long-replay.png)

[官方 SDK 获取、Windows构建及隔离台架验收指南](docs/ZLG_200U_INTEGRATION.md)

    .\build-windows.ps1 -QtPrefix D:/Qt/6.8.2/msvc2022_64 -EnableZlgRx -ZlgSdkRoot D:/ZLG/zlgcan_x64

历史构建选项名保留；真实模式只在明确选择、设备与授权确认时生效。禁止回放及工程恢复自动发送。本次 v0.9 尚未在 Windows 本机和实际设备验收；勿接真实车辆，先参考文档做授权隔离台架测试。

## 保留 v0.6.0：现代原生工作台

深色 Slate 与浅色 Studio 真实原生双主题，可在运行中切换。左侧窄活动栏统一六个视图入口，Alt+1…6 切换；Ctrl+B 折叠项目树，Ctrl+Shift+I 折叠检查器，Ctrl+, 打开真实设置，支持 9/10/11pt。顶部测量/记录/回放/TX 操作简化，Trace 双行过滤、三个紧凑独立终端、DBC 发送任务与草稿、Scope 工程量及精确证据检查器重新组织。笔记本默认收起项目树，保留全部数据与订阅。老书签淘汰时明确“未定位”，严格回放后才恢复原始事件。更多见 [界面与快捷键](docs/UI_V060.md)。

    ./build/bin/RadarDesk --theme dark
    ./build/bin/RadarDesk --theme light
    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --settings-smoke --window-size 1366x768
    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --bookmark-smoke --window-size 1366x768

主题/字体是本机界面偏好，不会改变工程数据及设备/TX 授权。

## 保留 v0.5.0：五分钟联合验收路线

正常 v0.9 欢迎页或帮助菜单「独立验收演示」→ 选择现有本地父目录。程序打开独立合成窗口并创建不覆盖任何旧文件的子目录，生成 18 条实际原始 RX 的校验记录、通用 DBC、工程和 2 条精确书签。按路线查看 UART WARN 完整行、PC 到达时间相邻 CAN（明确非因果/设备同步）、两个通道相同 ID 的准确原始事件、独立 Log/Console、工程单位 Scope、CAN1 物理量草稿 12B/DLC9 的黄金 HEX（不发帧）。重开记录验证一致性、布局与书签；停止不留待发送任务，中途取消不冒充完整通过。验收窗口不打开任何物理设备，也不改变原工程。

[五分钟详细操作及验收依据](docs/ACCEPTANCE_STORY.md) · [真实界面总览](docs/images/story-overview.png) · [UART 原始证据](docs/images/story-uart.png) · [DBC 校验](docs/images/story-dbc.png) · [工程重开](docs/images/story-replay.png)

    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --acceptance-smoke --window-size 1366x768

## v0.6 实际原生界面

![RadarDesk 原生工作台，合成数据](docs/images/workbench.png)

[1366×768 紧凑](docs/images/workbench-1366.png) · [DBC 发送草稿](docs/images/story-dbc.png) · [信号趋势](docs/images/signal-scope.png) · [DBC 字典](docs/images/dbc-dictionary.png) · [实际设置](docs/images/settings.png) · [浅色 Studio](docs/images/story-overview-light.png)（实际 Qt 截图，不是渲染稿；均为合成数据）。

## 保留 v0.4.0 专业工作流与原生界面

参考 [ZXDoc 官方功能](https://www.zlg.cn/carbustools/carbustools/product/id/382.html) 与 [Vector CANoe 官方分析联动说明](https://www.vector.com/en/business-unit/testing-validation-diagnostics/resources/canoe-quick-tip-evaluate-signal-and-frame-based-logging-data/)，吸收工程化操作流程，不复制竞品视觉资产。详细证据与功能差距见 [功能形态对标](docs/UX_COMPARISON.md)。

| 功能 | 本版实际完成 |
|---|---|
| 工作台 | 图标分组测量控制、六类分析页、可检索设备/面板树、端口模式标识、三个终端分栏/页签切换；项目内最多八个命名停靠布局和恢复默认。1366×768 紧凑布局保留核心数据与操作。 |
| 报文分析 | 按通道映射 DBC 报文名，区分标准/扩展及 Classic/FD；字节/长度变化高亮、已知变化筛选，PC 到达周期及保留窗口 min/max/均值/峰峰抖动。断点或来源未知不冒充连续。右键复制 ID/HEX、准确原始事件书签。 |
| 测量统计 | 2/5/10 秒窗口、各来源累计及窗内 RX/TX、事件/s、载荷 B/s、1s峰值、格式分布、序号异常、热点 ID 实际事件占比。占比不等于物理总线利用率；从热点跳转对应 Trace 筛选。 |
| TX 计划 | 任务与编辑区可拖动调整，命名草稿，按行或选中任务启动/停止/编辑、序列和周期状态；实际 Mock 接受/发布计数不称为总线 ACK；精确 HEX/DLC/校验固定在编辑滚动区外。 |
| 信号诊断 | DBC 真实工程值独立分轨、枚举阶梯和显式归一化比较；共享时间游标严格区分同帧样本和邻近样本及 Δt，点击可定位准确原始事件。 |
| 安全与持久化 | 工程 schema4 保存命名布局和工作台选择，旧 schema1–3 兼容。布局恢复不自动开启任何设备、TX 或被动规则。显示筛选不裁剪原始记录。 |

## v0.3.0 已有基础（本版保留）

| 工作区 | 实际能力 |
|---|---|
| 信号诊断 | DBC 字典按通道、报文、信号检索；添加 Watch 即进入 Scope。最多 16 条独立归一化曲线，2/5/10/30/60s 时间窗，冻结游标精确定位原始事件、工程值/raw/枚举；CSV 导出，曲线跨间断不连接。横轴为 PC 到达时间，不等同于设备同步时标。 |
| Trace | 精确十进制/0x ID、多个 ID 与范围、HEX 字节通配、STD/EXT、Classic/FD 与方向筛选；保存预设和列宽/顺序/显示设置，导出当前筛选原始行。 |
| 会话中心 | 显式选择本地目录或文件，摘要快速浏览；实际完整校验后才显示成功回放。中断记录可另存严格验证的连续前缀，原件不修改、不宣称原件完整。 |
| 故障排查 | 手动开启最多 8 条被动文本规则，仅完整可信 RX 行触发，同一原始片段重叠订阅去重，直接添事件书签，不发送、不自动写文件，回放、载入工程自动撤销规则。 |
| 多串口 | 最多 8 个显式打开的独立本地串口，默认 RX-only，逐端口显式允许发送；拒绝重复端口，真实 Linux 虚拟 PTY 验证，Windows/物理设备待测。 |

工程 schema4 保存布局、筛选预设、示波器时间窗、规则草稿、和具体记录文件关联书签，不恢复设备或 TX / 规则授权。选择“信号诊断”模板获得专注布局，返回 Trace 恢复原有终端 Dock。示波器历史独立有界（每条 3000 点、合计 16000 点、估算 8 MiB），显示刷新/采集独立。原始记录与当前曲线/Trace 的滚动历史是不同层级；实际显示丢队列计数必须关注。回放仅读。

## 开始使用

1. 运行默认 Mock 工作区，CAN0/CAN1、COM7 合成流后台采集，TX 总锁关闭。
2. Trace 切换逐帧/ID 汇总，按通道、方向、ID、HEX 筛选；搜索、复制选中、冻结/跟随显示；手动滚动或历史定位自动取消跟随，重新勾选即回到最新。小屏幕默认折叠统一时间轴，可点击工具栏“时间轴”随时恢复。每行保留 PC 到达时间、源序号/epoch、设备原始时标（如有）、帧格式、DLC 和实际字节数。滚动视图裁剪不等于原始记录丢失。
3. CAN Console 默认主机 RX 0x580、TX 0x581；自定义 ID、通道、编码；视图菜单内 RX 标准/扩展、Classic/FD 过滤与 TX 帧格式独立配置。命令按最多 8B 分片，末片精确长度，跨片 CRLF 后解码。必须显式许可并确认；默认Mock，真实隔离主动台架另需独立授权。
4. CAN Log 默认 0x100，独立只接收，无发帧入口。支持选通道/ID/独立 RX 帧格式、搜索、过滤、显示保存、UTF-8/HEX、超时部分行；发现源序号间断时终止旧分片并标记下一行完整性未知，不把不同 ID 的正常间隔误判成丢帧。从视图新增独立 Console/Log，右键项目树修改名称或删除附加窗口。UART 另有独立字节流，可在真实串口模块手动开启后选择独立来源。
5. CAN TX 单独的专注页面。原始 HEX 或 DBC 工程值编辑，可配置通道、ID/标准扩展、Classic/FD、BRS、单次/周期/序列偏移；始终显示实际长度、DLC 与 HEX 预览。保存草稿、复制、修改不会发送。单行/批次显式启动，单行停止可撤销未处理的归属队列，全局停止取消全部并撤销许可。DBC 草稿记录数据库版本校验；映射变化或保存数据不符时显示待复核并禁止启动，须重新编辑保存。无自动 TX 或真实 CAN 发送。
   离线可通过「草稿文件」交换独立发送列表（导出所选/全部、预览后添加）。只支持 [RadarDesk 自有草稿 JSON](docs/TX_DRAFT_EXCHANGE.md)，保留原始字节、通道、触发和 DBC 指纹，不载入设备配置，不自动连接、授权或发送，不覆盖现有草稿和文件。
6. 在设备树右键 CAN0/CAN1 导入或更换该逻辑通道的 DBC；无硬件时，从「设备 → DBC 数据库管理」选择通道导入。匹配的 Trace 事件在属性栏解码；固定信号加入 Signal Watch。按 DBC 校验映射、物理范围、步长、字节序、活动分支；CRC/E2E/Counter 结构合法时允许只读检查定义的原始位/工程值，仍禁止其 DBC TX 且不验证算法。示例 0x321 / 12B / DLC9：25%、ACTIVE、1000 → 32 01 03 E8 00 00 00 00 00 00 00 00。原始示例与简单多路复用测试均为合成。
7. 健康状态显示后台 Mock 目标/接受速率、入口与显示队列、内存历史、录制队列与丢失、TX 拒绝/积压、诊断消息。Mock 速率可调，压力结果不能作为真实总线指标。
8. 记录与回放：记录新 JSONL 文件 → 停止录制完成结尾校验 → 离线打开。不覆盖旧文件，schema2 校验事件 SHA-256/条数/结尾，兼容旧 schema1。回放可播放、暂停、调速、拖动位置、事件书签、CSV 导出；禁止 TX 与真实串口。时间轴 Trace 轨含所有 CAN 原始帧，Log 轨按照当前独立接收订阅重叠标记同一事件（不重复记录）；F8 标记当前事件，另有显式导出前5s/后3s可用原始故障片段，记录实际可用时间范围和可能截断，不承诺超出保留容量的完整快照。记录原始流早于显示过滤；CSV 导出是只读派生文件。完整离线 JSONL 或已支持的 ASC 会话可在后台导出 CSV，ASC 保留文件时标列 asc_time_ns。进度窗允许取消，也可以继续查看工作台。请选择一个新文件名：校验与写入全部完成后才出现目标文件；取消、切换会话或关闭工作台不会留下半份 CSV，也不会覆盖旧文件。实时模式只导出当前有界内存历史。
9. 工程管理保存布局、独立终端配置、Trace 筛选、DBC 映射、TX 草稿和 Signal Watch、书签关联。打开工程不恢复 TX 授权、任务运行或真实设备连接。项目文件与记录文件相互独立。

## 软件构建

### Windows x64（公开 CI 软件验证，真实硬件待实测）

准备 Visual Studio 2022 C++ Build Tools、CMake 3.21+、Qt 6 MSVC2022 64-bit kit（Base / Widgets；如需真实串口 RX/TX，再装 Qt SerialPort）。项目可位于任意有权限的工作盘，不要求 C 盘：

    cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=D:/Qt/6.8.2/msvc2022_64"
    cmake --build build-msvc --config Release --parallel
    ctest --test-dir build-msvc -C Release --output-on-failure
    ./build-msvc/bin/Release/RadarDesk.exe

或者使用 build-windows.ps1 -QtPrefix "D:/Qt/6.8.2/msvc2022_64"。脚本会暂时配置匹配 Qt DLL PATH 与插件目录，结束后恢复。此前预览版本已通过公开仓库 hosted Windows/MSVC 软件 CI；真实设备与硬件发送仍须独立验收。私有仓库不启动此 CI。Qt SerialPort 找不到时自动构建 Mock-only；也可显式指定 -DRADARDESK_ENABLE_SERIALPORT=OFF。

**不想编译，直接用 GitHub 上的 Windows 测试产物？** 查看 [Windows 下载/本地启动指南](WINDOWS-LAUNCH.md)。EXE-only 包仅包含测试后的 EXE、启动器、构建校验值、说明和许可等，不包含 Qt DLL、VC++ 运行库或任何厂商 SDK。另行安装匹配的 Qt 6.8.3 MSVC2022 x64 + Serial Port 以及微软官方 x64 VC++ 运行库即可按指南启动。

### Linux（已实际验证 Qt 6.8.2）

    sudo apt install build-essential cmake qt6-base-dev qt6-serialport-dev
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel 4
    ctest --test-dir build --output-on-failure
    ./build/bin/RadarDesk
    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --smoke

兼容的 Linux Qt6 运行库需要装好。Qt SerialPort 可选，完整构建需相应运行库（例如 Debian 的 libqt6serialport6）；无串口模块版本仍可运行全部 Mock CAN/UART。二进制不等于 Windows exe。

## 真实设备验收

- 先运行 Mock 测试与保存/打开项目，确认软件启动；用合成数据检查组包、记录回放、DBC HEX、TX 停止和布局。
- 可选真实串口：只在隔离台架、确认端口和波特率/格式/流控以及复位控制风险后手动打开（默认RX-only，主动选择RX/TX、独立授权、逐次确认才发送）。打开串口本身可能影响 RTS/DTR；禁用自动打开，关闭后才能回放。
- ZLG USBCANFD-200U 可选 Win64 官方 SDK 适配器默认固定只听；可明确选择隔离主动台架模式，单发/Console需独立授权和每次确认；物理周期/序列禁用。Windows本机启动（包括MSVC工具链）、电气监听/ACK、波特率、BRS、时间戳和设备丢帧仍待独立台架验收。无自动连接、无失败Mock回退。详见 [SDK 接入手册](docs/ZLG_200U_INTEGRATION.md)。
- 不提供真实车辆控制或厂家 SDK；模拟通过不代表台架或整车验收。详见 [架构与边界](docs/ARCHITECTURE.md)、[DBC 支持](dbc/README.md)、[SDK 接入准备](drivers/README_SDK.md)。

原始工程源码使用 MIT；Qt/第三方依赖另行遵守各自许可。请勿提交公司 DBC、日志、私密工程或授权文件。
