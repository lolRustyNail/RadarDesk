# CanDesk 0.11.1-preview — 曲线交互、DBC 编码与工作区修复

- 曲线滚轮缩放、左键拖动平移、Shift 双点测量、固定纵轴范围和采样点提示。[曲线操作](ui/SIGNAL_SCOPE.md)
- DBC 导入支持 GBK、GB18030 和带 BOM 的 UTF-16，统一解析指纹，原文件保持不变。
- 串口显式连接不再弹出第二次打开确认，工作区仍逐次确认发送。打开本身不发送，但可能改变 RTS/DTR；只在获准隔离台架打开。
- CAN 连接过渡/资源仍占用时区别于已确认接收；重新打开关联记录时保留原工作区窗口布局。优化主题及工具提示。
- 保留 0.11.0 已修复的安装器运行中拦截及版本隔离。RadarDesk 旧版用户仍建议关闭旧软件后手动下载安装 CanDesk。

# CanDesk 0.11.0-preview — 汽车总线调试工作台

- RadarDesk 更名为 CanDesk。应用窗口、启动脚本和 Windows 安装包使用新名称与图标。工程、会话和发送草稿文件格式保持兼容。 旧版 RadarDesk 用户请从本仓库 Releases 手动下载并安装 CanDesk 0.11.0，无需先卸载旧版；旧版应用内更新器不支持此次改名。
- 串口连接后可手动发送。停止发送会取消排队数据，在线端口仍可继续使用。CAN 正常模式不再显示隔离台架提示，默认只听模式保持不变。正常模式仅限授权隔离台架；明确点击连接后可能参与总线 ACK，即使应用尚未提交发送请求。
- 优化 Trace 分组、终端分片解析和历史显示裁剪。保留原始事件引用与触发通知。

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

# RadarDesk 0.10.17-preview — Independent window controls, receive declaration semantics and efficient session catalog refresh

- Keep application and maximized MDI pane title actions independent; preserve native window move/resize, main and pane maximize/restore, minimize, close and reachable Stop TX. The active sorted DBC header fits actual styled label/arrow at larger type without globally widening every column or fighting deliberate manual resizing. Added real 200% DPR compact/expanded visual-interaction audits.
- Display exact archived health declarations separately from current replay observation diagnostics, including explicit zero, absent or unknown fields, recovered prefix and invalid source states. Present historical FD ESI presence distinctly, Classic FD-only flags as not applicable, and legacy DLC as a compatible derived code. No change to archived bytes, CSV fields, numerical validation, physical playback, device gating or TX authorization.
- Consolidate session catalog refresh per completed open/start/stop action without caching away strict body validation or creating false success/failure on cancellation. Combined offline regressions preserve independent archive identities, source data, byte-identical full CSV and the cancel-cleanup-before-update handoff gate.

# RadarDesk 0.10.16-preview — Offline draft exchange, cancellable complete CSV and replay observation provenance

- Versioned local .rdtx.json exchange of already saved CAN TX drafts: bounded strict parsing, read-only preview/default Cancel, transactional append, duplicate rejection and no overwrite. RAW/DBC source isolation remains; exact DBC fingerprint and bytes must match the selected channel definition. No filesystem paths, device permissions, runtime owner or send actions are imported.
- Full validated supported offline JSONL/ASC CSV export runs in the background; native and ASC clocks, direction, flags and all CSV fields remain unchanged. The private staging file commits only to a new destination after the exact archive/scene/cancellation gate succeeds; cancel, scene change, close or competing destination do not expose a partial result or overwrite existing files. Live export remains bounded history. The updater cannot hand off an installer until CSV cleanup has fully unwound.
- Explicit replay clock and provenance labels in Trace, Inspector, Log, scope and statistics distinguish original record time, imported ASC file time, known capture/device clocks and compatibility-derived legacy fields. No invented measured times, parser/math changes or physical playback. Source project/DBC/record/template preservation and no real TX are covered by combination regressions.

# RadarDesk 0.10.15-preview — Persisted bookmark provenance and clearer update / settings controls

- Persist original file SHA-256 alongside bookmark path, sequence and nanosecond time. Reject same-path replacements; explicitly review matching-content moved files and unresolved older projects before associating. Native and supported ASC records remain read-only. Source protection prevents project Save from overwriting even inactive bookmark-only record paths.
- Readable update transfer status/progress, cancellable current request, and explicit Save project / Discard / Cancel before normal exit-to-install. Failed or cancelled save leaves the verified temporary package and running workbench untouched. No automatic install; validated asset metadata and idle-state checks remain fail-closed.
- Scrollable small high-DPI settings retains complete safety notice and actions; theme/font preference edits never authorize physical TX or connect hardware.

# RadarDesk 0.10.14-preview — Exact endpoint and read-only file analysis

- Exact endpoint navigation and archive-qualified bookmark selections; explicit DBC channel selection and native RX row-to-signal/scope inspection retain source identity and existing independent windows.
- Local **read-only ASC** replay with a strict documented classic CAN/CAN FD subset, bounded complete validation, preserved original file time/channel/direction/bytes and explicit CSV time labels. Unsupported syntax fails closed. No original modification, guessed frames, physical playback or fake native fault archive export.
- Exact unique DBC forward-value encoding and per-request/session SDK receipt accounting independent of display drops; ambiguous values and stale results cannot become another draft's send. The default listen-only, replay TX prohibition, independent session grant and STOP TX do not change.
- Expanded glyph inventory plus genuine combined ASC/bookmark/endpoint, numeric/DBC editor and historic TX/receipt tests. Hardware operation remains uncertified.

# RadarDesk 0.10.13-preview — Receive monitor, TX editor clarity and data integrity

- Dedicated CAN RX entry upgrades the existing Trace view. Payload-first layout, stable ID summary, visible-column search/copy, local clear/restore and DBC name persistence preserve original captures and independent readers.
- CAN TX saved-row and active edit states are clearer; preserve exact DBC values/source, require mapping review before send, and keep non-roundtrippable snapshots read-only (no implicit RAW fallback); separately preserve unsaved RAW/DBC editor identity and contents on switching source, and improve narrow high-DPI payload headings; return an unconfirmed SDK handoff to its originating workbench only after the hub has stopped pending TX and revoked authorization. Never imply physical confirmation, auto-arm or auto-retry.
- Actual interface-font sizes and installed CJK fallback, theme/bookmark rendering and native audit coverage, including readable DBC name headings in narrow docked panes. DBC virtual containers, Save As source protection, replay cancellation and fault-export scene integrity are corrected. Hardware certification is not claimed.

# RadarDesk 0.10.12-preview — CAN TX workbench and compact docked terminals

- Native CAN TX toolbar launcher, saved-frame row actions, live byte grid and precise DLC / HEX validation, including explicit length edits only. Manual single send in the current separately authorized session does not open a repeated confirmation dialog.
- Connection and authorization are separate; default Listen-only, replay, invalid/stale bindings and Stop TX remain fail-closed. The separate physical authorization dialog defaults to No, never sends by itself, and does not persist. SDK acceptance is not wire delivery. Real-world hardware verification is not claimed.
- Full-width lower terminal dock region at narrow workbench sizes, real color theme switching and fresh dark replay capture audit. Two byte-identical licensed ZLG `can.xml` files added to the pinned package allowlist.

# RadarDesk 0.10.11-preview — Integrated title and workspace navigation

- Supported platform menu/title integration with native system move/resize, explicit accessible window controls, right-click window command menu and keyboard fallback; application close follows existing device/TX shutdown path.
- Grouped primary toolbar places the emergency Stop TX/authorization group before possible overflow. Device, DBC, analysis and record/replay commands share the existing actions and safety state.
- Bookmark deletion from Explorer context menu, scoped Delete and the real toolbar dropdown preserves exact archive/scene identity and raw data, including identical sequence/timestamp events in separate recordings. Origin window navigation and persistence remain.
- Preserve 0.10.10 state-file compatibility and 200U strict prerequisites, installer ownership and verified-update policy. Physical multi-monitor, native Windows 11 hover Snap Layouts and field device/updater behavior are not claimed by software regression. [Testing](TESTING.md).

# RadarDesk 0.10.10-preview — ZLG 200U runtime-state reconnect fix

- Permit only the optional regular local `kerneldlls/devices_property/candtu.ini` as bounded INI text; accept ordinary local-code-page bytes, empty data and BOM UTF-16, without modifying the file during inspection. Reject binary/control data, PE disguise, oversized files, directory/reparse points and alternate paths.
- Maintain all pinned SDK/selector hashes, plugin allowlist, app-local working-directory and System32 runtime checks, explicit connection consent, default listen-only and separate TX permission. The device status displays current preflight failure details rather than stale previous-session details.
- The package and installer-owned file sets are unchanged and exclude local runtime data. Candidate tests use the actual portable and installed executable with synthetic runtime file fixtures across separate process launches. Physical connect/receive/reconnect/restart and live updater installation are not claimed. [200U guide](docs/ZLG_200U_INTEGRATION.md) · [Testing](TESTING.md).

# RadarDesk 0.10.9-preview — Workbench interaction, 200U connection and update advisories

- Fix terminal selection when multiple display lines share one raw UART read, including delayed filter editor focus notifications. Standard hover is no longer mistaken for selection; explicit rules and multiple selection remain. Integrated bookmark restoration preserves originating terminal identity and raw-event semantics.
- Free-layout move and resize snap to nearby peer or viewport edges; Alt temporarily bypasses snapping and the current workbench toggle disables it.
- The 200U panel uses only the fixed app-local runtime. Explicit Connect runs fresh file-only deployment/working-directory/System32 prerequisite checks before the default-No confirmation; detailed diagnostics and official links remain, including actionable driver hints on open failure. No new DLL search, auto-connect, auto-retry or TX authority is introduced.
- A 403/429 Releases API response can trigger one bounded, fixed-repository Atom query for version advisories only. A raw feed never supplies downloadable assets; normal API, manifest and SHA-256 requirements remain unchanged. The public browser link is an explicit separate action.
- Existing 0.10.8 fixes and Windows version-isolated packaging are retained. The software-only native tests do not verify physical 200U hardware, a real-network cross-version installation or publisher signature. [Testing](TESTING.md).

# RadarDesk 0.10.8-preview — Bookmark restoration, channel DBC management and Explorer frame

- Bookmarks now retain the exact originating analysis-window instance and native tree activation reopens hidden windows without duplicating them. Exact event identity, view filters and physical/replay bindings are respected; missing events and deleted source windows are not replaced by other data. Backward-compatible project metadata keeps existing bookmarks usable.
- Each CAN0/CAN1 endpoint provides a channel-specific DBC import/replace/repair context action and shows mapping status. DBC dictionary import operates on the selected logical channel, and Device → DBC database management works offline. File-menu import is removed. Failed replacement/cancellation preserves the prior valid mapping; project recovery and recording-start definition provenance remain independent.
- Stable Explorer frame spacing in selected, hovered, focused and unfocused states, including narrow and high-DPI layouts.
- No changes to real-device/TX permissions, bundled SDK, update trust policy or version-isolated installer behavior. [Upgrade and installation](WINDOWS-INSTALL.md) · [Testing](TESTING.md).

# RadarDesk 0.10.7-preview — Bundled ZLG 200U and configurable installation

- Integrated Codex workspace cleanup: distinct instrument icons, streamlined offline controls and empty/replay presentation, concise Trace/terminal zero-state counters, explicit nonzero error visibility. Combined CAN device panel retains automatic bundled SDK discovery, advanced-path reset and explicit listen-only/active-bench safety state.
- The standard Windows x64 build enables the reviewed USBCANFD-200U adapter; exact official 200U runtime files are now bundled in portable/setup with the original binary redistribution notice. The device panel locates the app-local runtime automatically. Required ZLG system driver and official VC++ 2013 x64 runtime remain separate prerequisites, diagnosed without silent installation.
- Windows setup: choose a local base folder with the exact version path preview; desktop shortcut defaults to selected with opt-out. Installation and uninstall retain other versions, project files, preferences and unrelated or edited shortcuts; no forced process termination or automatic elevation.
- All device and TX authorization gates remain independent; no automatic real device open, transmission, or hardware certification. Preview CI exercises software-only workflows and actual disposable Windows distribution tests; Eric will separately validate physical 200U hardware. [Installer](WINDOWS-INSTALL.md) · [200U integration](docs/ZLG_200U_INTEGRATION.md) · [Testing](TESTING.md).

# RadarDesk 0.10.6-preview — Windows installation and verified application updates

- Windows x64: standalone portable ZIP with adjacent runtime and complete Qt corresponding source; version-isolated per-user setup adds a Start menu entry and uninstall registration without elevation, overwriting older versions, or removing unrelated user data. No vendor hardware SDK bundled.
- Help → Check for updates uses the fixed RadarDesk GitHub Releases repository, strict higher-version selection and native Schannel TLS capability, bounded downloads, exact asset URLs, size and SHA-256 checks. Installed copies may check availability at low frequency; downloading and normal idle-workbench exit to start the exact installer require user confirmation. No background automatic installation, TX or device operations. Checksums are not digital signatures.
- Owner-authorized publication is limited to a new trusted main version after both platform and actual Windows distribution tests pass. An incomplete or mismatched draft is not published; existing release assets are never overwritten.
- Fresh integrated Linux Release software verification: all 90 CTest passed in 383.06 seconds, including three focused updater tests with 60 actual assertions (strict release metadata, native dialog and mocked asynchronous transport). Exact official Qt Base and Qt Serial Port source archives and 118/6 license/attribution files were independently verified. Published main run 52200753611 passed Linux 90/90 and Windows 89/89, native Schannel/portable/startup/install/uninstall preservation. All three public assets were independently downloaded and matched the exact tested files. Real-network cross-version installation and physical hardware remain unverified; standard CI builds do not compile the optional ZLG SDK adapter. [Update workflow](docs/UPDATE_WORKFLOW.md) · [Installer](WINDOWS-INSTALL.md) · [Portable](WINDOWS-PORTABLE.md) · [Testing](TESTING.md).

# RadarDesk 0.10.5-preview — Exact native terminal wrap caching

- Cache only the original conservative bold wrapping height for unchanged complete displayed text, with the actual font/device DPI, width, direction/alignment, style and font context. Always retain Qt's fresh base size hint; no fixed row height, skipped source events, disabled following, or changes to stored data, filters, selections, assembly and TX gates.
- The independent native software experiment preserved strict capture/display/record/replay counts across four runs and improved GUI timer scheduling. Two additional native exact-geometry/three-Terminal rolling tests cover normal and 125% fractional DPI. [Details and limitations](docs/TERMINAL_WRAP_CACHE.md). The fresh uninstrumented integrated Linux Release build passed 87/87 (406.07 s); both actual native highlight audits passed 22/22 with screenshots, and a strict 120-second-requested normal-follow mixed synthetic workload preserved all 287,309 accepted/displayed/recorded/strict replay events (0/0/0 ingress/display/record loss). Hosted Windows/Linux verification remains required before promotion. [Exact release evidence](TESTING.md).

# RadarDesk 0.10.4-preview — Recoverable DBC configuration and atomic device preflight

- Preserve unresolved, explicitly local project DBC identities without exposing an effective mapping or DBC-derived sends/watches. Per-channel Explorer and dictionary warnings, actual load-error detail and explicit recovery route. Existing valid channel and original bytes remain independent. Save As retains paths and refuses occupying a configured DBC identity, including through an existing local directory alias.
- Validate device-first v5 inner CAN/UART format fields before scene reset/configuration replacement, through the same pure parser used by the offline forms. Safe omitted/empty configuration and valid dormant UART retention remain supported. Runtime grants, connection, mode and termination writes are never restored.
- Two new native DBC normal/high-DPI tests; strengthen existing registry and native project smoke. [DBC recovery](docs/PROJECT_DBC_RECOVERY.md) · [Device settings](docs/PROJECT_DEVICE_SETTINGS.md) · [Verification](TESTING.md). Actual integrated local serial CTest 85/85 (372.61 s), native DBC recovery 49/49 both densities with screenshots, and separate no-SerialPort targeted CTest 3/3. Hosted CI still gates release; no physical device certification.

# RadarDesk 0.10.3-preview — Whole-archive CAN match preview

- The single Session-menu search is enabled only for an open, valid, paused archive with observed CAN traffic. Exact recorded channel, numeric ID and standard/extended identifier format, optional bounded HEX byte pattern, previous/next in file order without wrapping. An immutable single-frame preview identifies exact ordinal, original sequence, relative PC time, full CAN format/direction and payload. No implicit seek, filter, selection, binding, DBC load or TX change.
- The search streams existing SHA-verified bounded blocks, supports cooperative cancellation and rejects stale query/archive tokens; read errors invalidate only the affected current replay. Session evidence remains the last full open attempt and Stats observation coverage remains distinct from the archive prefix index. Original recording bytes are unchanged.
- Integrated Linux Qt 6.8.2 software verification: 83/83 full serial tests (335.15 s), all prior 80 test commands/environments/timeouts preserved. Focused 3/3 (13.68 s), actual normal/high-DPI dialog audits 43/43 each with unmodified screenshots reproduced byte-for-byte; 33,017 synthetic events including 30,000 equal-time records. See [archive CAN search](docs/ARCHIVE_CAN_FIND.md) and [verification](TESTING.md). Hosted Windows/Linux CI remains the promotion gate; no physical hardware certification.

# RadarDesk 0.10.2-preview — Session and statistics observation evidence

- Last actual replay-open result is distinguishable from bounded catalog metadata. A strict failure supersedes a prior success while remaining explicitly retryable. No cancellation, stale request or recording/device gate is treated as evidence of a damaged file. Historical success is not a fresh full-file proof.
- Statistics show the validated prefix versus the bounded observed sample coverage, disclose incomplete catch-up, and identify hotspot shares as observed. No change to archive validation, replay authorization or physical TX paths.
- Added native exact-checksum session-result and 30k / byte-limited coverage regressions, with standard and fractional device scales. See [testing](TESTING.md); no physical device certification.

# RadarDesk 0.10.1-preview — Data-first diagnostic workspace

- Trace, CAN CLI/Log and UART put actual data first in native windows. All existing filters, follow/freeze, highlighting, binding, independent selection, raw navigation, export and authorization-gated send editors remain reachable. No raw stream or authorization changes.
- Explicit four-reader Tile adapts wide versus narrow geometry, avoids horizontal canvas overflow and retains native Focus/restore. Stable responsive Trace constraints allow Qt to restore the same dock splitters instead of widening the center. Other view sets use the ordinary grid; saved layouts are not silently retiled.
- Responsive replay transport retains read-only playback/seek/marker/export paths and keyboard access. Signal Scope distinguishes latest displayed RX evidence and selected historical observation, preserving extrema and exact source context.
- Opt-in synthetic burn-in can fail on any ingress/display/record loss and records phase telemetry; default behavior and existing test gates remain unchanged.
- Integrated local Qt6.8.2 serial verification **76/76 (317.65 s)**, actual four-reader 31/31 wide and 35/35 minimum, native replay transport 27/27 wide and 32/32 minimum. All previous 64 test registrations/timeouts retained; new genuine oversized offline body scroll regression preserves the original scroll protection after native Trace adapts to fit. Local evidence is entirely synthetic. Hosted Windows/Linux candidate CI remains the promotion gate.
- Two independent 120-second strict synthetic workloads at normal follow passed: mixed 289,254 and continuously visible Trace 289,582 accepted/displayed/recorded/strictly replayed, each 0/0/0 drops. The measured GUI timer delay under continuous Trace remains visible in verification (p95 180 ms/max 449 ms); zero loss does not mean zero latency or verified hardware timing.
- [Data-first workflow](docs/DATA_FIRST_WORKSPACE_V0101.md) · [Replay controls](docs/REPLAY_TRANSPORT.md) · [Verification](TESTING.md).

# RadarDesk 0.10.0-preview — Verified whole-file replay sources and start-time DBC provenance

- Index actual observed CAN/UART aliases during strict full-record validation, with separate media and bounded source hints. The Explorer and selectors describe the actual source; old/sparse recordings, unobserved configurations, archive replacement, invalidation and alias overrides remain explicit. Never manufacture sources or persist a replay alias as a physical binding.
- Record optional per-channel DBC definition fingerprints **at recording start**. The native dictionary, raw-event Inspector and replay tooltip compare this information with the actual current mapping, distinguish match/mismatch/unmapped/unknown, and never infer full-session sameness or automatically load a file.
- The EXE-only Windows GitHub CI artifact includes a checked local Qt launcher, instructions and build identification. No runtime DLLs, vendor SDK, updater, credentials, or hardware behavior added.
- [Replay](docs/REPLAY_V080.md) · [DBC provenance](docs/DBC_START_PROVENANCE.md) · [Windows launch](WINDOWS-LAUNCH.md) · [Verification](TESTING.md).

- Reconstructed and fully rebuilt from the published v0.9.9 base; Linux local serial verification **64/64 (446.01 s)**, native source/DBC audits at normal and high DPI, no real hardware. Minimum multi-window density limitations are documented with genuine screenshots; Windows hosted CI still gates the new candidate.

# RadarDesk 0.9.9-preview — Independent analysis cursor and effective-source navigation

- Shared exact-event marker remains separate from each Trace's local selection; aggregate, chronology, follow, freeze, and filters remain independent.
- Explicit original-frame navigation changes only an eligible target; statistics hotspots route by the actual active replay/device binding and clearly refuse when none matches.
- Cold-start acquisition, recording and CAN arm actions start disabled for the empty project; written CAN lock and enabled global stop are present before any event-loop tick.
- CAN TX Inspector reports the actual session mode, selected source/generation and existing channel gate separately. Replay and uncertain device occupation are conservative; unmapped DBCs are not synthetic examples. No driver or send-path changes.
- Retains the single-row workbench, global stop/TX visibility, raw capture format and read-only replay; no hardware/transport additions. [TX Inspector](docs/TX_INSPECTOR_STATE.md)
- [Interaction and scope](docs/TRACE_SELECTION_SYNC.md) · [Verification](TESTING.md).

# RadarDesk 0.9.8-preview — Single-row engineering workbench

- Resource creation via the project tree, measurement via one top row, layouts below the canvas; retain menu/keyboard routes and labeled TX stop on narrow displays. [Workbench guide](docs/WORKBENCH_V098.md) · [Verification](TESTING.md).

# RadarDesk 0.9.7-preview — Compact window edge refinement

- Exact Windows v0.9.6 source baseline. Visual-only compact frame refinement: 1 logical px outward stroke, same 4 logical px hit target, matching inner fill and source/header chrome, all corners continuous, active accent without wider outline, 12px grip with flat 24×1 mark. Native dock standard splitter unchanged; compact dock grip uses the same flat marker.
- Explicit source header/scroll callbacks and ancestry cleanup before QWidget teardown or reparenting. No title painter, custom style proxy, new deferred callback, geometry/snap change, data protocol or permission change.
- Windows Qt6.8.3/MSVC x64: full 55/55 CTest 53.44 s; actual deployed qwindows light and dark 125% copies 45/45 each, exit 0. Twelve sampled edge points at each theme, corners continuous, 1 physical px at100%, 1–2 at125%. 52 exact synthetic fragments, 8 lines per terminal, unchanged geometry; existing keyword and all lifecycle tests retained.
- Focused canvas tests 215/215 normal, 216/216 at125%; dock tests 27/27 both. No physical hardware/real sends or Linux v0.9.7 recompile; no vendor library redistribution.
- [Actual screenshot comparison and implementation](docs/COMPACT_EDGE_REFINEMENT_V097.md); [verification](TESTING.md).

# RadarDesk 0.9.6-preview — Compact workspace controls

- Exact v0.9.5 Windows source baseline. Existing severity/keyword highlighting and native Winfix retained.
- Independent per-control compact title preference; actual free MDI titleless grip with drag, eight edge/corner regions, double-click maximize/restore, standard keyboard-accessible restore button. 12px grip/4px edges: measured content start 24→16 pixels.
- Standard Qt dock compact title, 11px grip; floating temporarily restores native title and redocking remembers preference. Tree menu, Ctrl+Alt+T and Window ribbon action; regular title mode unchanged.
- Saved per-view presentation, named layouts, free/dock transitions; invalid field rejected atomically, older absent field normal. No modifications to raw transport, bindings, capture, keyword configuration, TX authorization or replay.
- Windows native Qt6.8.3 MSVC x64 Release: 55/55 final CTest (47.96 s), actual deployed qwindows with screenshots 42/42 normal and 42/42 dark/125%, exit 0. Complete original synthetic record 52 fragments with 8 lines per terminal, unchanged raw bytes/geometry, replay locked. Canvas focused 206/206 normal and 207/207 125%; dock focused 24/24 each. See [feature and genuine native screenshots](docs/COMPACT_WORKSPACE_V096.md) and [verification](TESTING.md).
- No actual hardware connection or transmission; Linux v0.9.6 not rebuilt during this Windows-focused release.

# RadarDesk 0.9.5-preview — Terminal highlights

- Based on the exact Windows 0.9.4 Winfix source (all existing platform fixes retained).
- Independent terminal keyword rule engine, bounded regex, partial/whole-line rendering, light/dark colors, bold, ordering, real editor and preview. Default six severity words.
- Per-control project persistence and atomic validation, compatible with older workspace files. Raw capture, line assembly, independent routing, receive filters, read-only replay and TX guards unchanged.
- Native Qt 6.8.3 Windows x64 Release/MSVC 19.44. Exact executable: 50/50 CTest, 46.18 s; real deployed qwindows normal light and 125% dark integrated audits 22/22 each, exit 0. 50 exact original synthetic fragments, 8 lines per terminal; 2505-line stress retained 2505 accepted and recorded, zero ingress/record drops, 2000 visible lines as intended.
- No actual physical CAN/UART device attached or transmission; ANSI/VT100 compatibility remains planned. Prior Linux evidence below belongs to prior releases. Native 0.9.5 Linux execution not rerun for this Windows-focused change.
- [New feature guide](docs/TERMINAL_HIGHLIGHT_V095.md), [verification](TESTING.md).

# v0.9.4-preview — Classic engineering workspace

- Original restrained silver/steel-blue, flat rectangular engineering theme and neutral dark alternative; dense grid/header and accessible semantic states.
- Functional categorized native ribbon (Home, Devices, Analysis, Windows, Sessions); all commands reuse original menus/actions. Common acquisition, TX lock/stop and layout commands remain always visible.
- Bottom named desktop tabs use the existing exact geometry/visibility restore and never apply on silent model refresh. Live Current is not a reset. Save invokes the existing native dialog; long names are elided with stable full keys.
- Default compact resource tree without IDE-like shortcut rail (optional restore). Conventional native setup panel; no auto-connect, simulated traffic, or fake devices. Fixed compact unbound explanation clipping.
- Preserves free native MDI/docking, independent sources/filters, safety, old project and testing. New Windows runtime and physical device behavior remain unverified.
- Reference workflows are independently implemented; no Vector assets copied or proprietary compatibility implied.

# v0.9.3-preview — Checked native UI and compact independent panes

- Native high-contrast MDI palette without QProxyStyle/painter/style ownership; keep native resize and title buttons, body theme independent. Some Qt live-theme repaint sequences may use native default title chrome until reopening.
- Responsive actual toolbar keeps device/control, TX stop, layout mode, tile and layout restore commands visible; keyboard shortcuts and direct named-layout entries, full accessible labels and tooltips.
- SourcePane pinned binding and explicit safety state over independently scrollable body in free mode; complete CAN/COM channel suffix prioritized, no rebinding or permission change.
- Managed terminal removes duplicate disabled source status strip; direct follow/HEX/filter and concise all-count summary, full tooltip/accessible semantics, unchanged native protocol/routing. Trace status elides instead of forcing width.
- Preserve prior free/dock/record/DBC workflows; new normal/compact-high-DPI actual app UI regression. New Windows/physical adapter not validated.

# v0.9.2-preview — Independent native free-canvas control geometry

- Default device-first workspaces gain actual internal QMdiSubWindow widgets: individually move and resize with mouse, overlap and focus, maximize/restore, hide and show; inner overflow scrollbars retain usable control minima. Tile/cascade are explicit batch commands. Existing native dock/tab/floating layout remains an alternative.
- Presentation schema 2 stores free geometry, stacking, active/hidden/max state, compatibility dock arrangement, and validates references before project replacement; legacy v5 schema-1 dock layouts still open.
- No data subscription, hardware connection, source binding, recording or TX authority is owned by layout. Live controls are reparented rather than recreated on mode switch.
- See docs/FREE_WORKSPACE_V092.md for workflows, test coverage and limitations; Windows and physical devices are not validated in this release.

# v0.9.1-preview — Device/control lifecycle and workspace fidelity

- Stable rename and atomic explicit identity replacement, safe defaults and invalidation of dependent source bindings, driver config and stale session grants. Input validation and offline-only physical edit; no implicit disconnect of active UART on project/replay.
- Complete project and named presentation snapshot under schema v5, including actual central-tab order, visibility, bidirectional main-tab/native-dock placement, floating geometry and explorer state. Removed views pruned from named snapshots; Qt state is not blindly reused across changed topology.
- Strict v5 JSON/QMainWindow state preflight; malformed structural fields reject before hub reset or device stop. Safe record/DBC save-path guard and inactive historical reference when exiting replay.
- Clear deleted fixed control configuration, drafts, and TX jobs while preserving project DBC maps. Strengthen fake capture/session epoch guard and stale TX acknowledgement/revoke ordering.
- Native source-selector popup stability, distinct empty/missing binding states, focus/accessibility and compact long-status handling. New native overlap, picker, high-DPI and app lifecycle regressions.
- Linux x86_64 Qt6.8.2 release verification; no v0.9.1 Windows execution or physical hardware validation. No Ethernet implementation or vendor SDK bundled.

# v0.9.0-preview — Device-first project and independent controls

- Empty, offline default desktop; no implicit mock ingestion, DBC or sample TX tasks. Explicit isolated acceptance and synthetic examples preserve prior workflows.
- Stable project device/endpoint/view IDs, explicit per-view source selector, independent Trace, CAN CLI, RX-only Log and UART controls. One supported ZLG 200U profile / two CAN channels, up to eight serial profiles; Ethernet placeholder with no implemented endpoint. Additional analysis widgets are project-level. QDockWidget windows, primary tabs, docking, focus/restore and named layouts.
- Strict v5 metadata registry, safe device-specific CAN and UART format/bitrate settings, source-specific configuration, project migration from v1–4 without inventing configured devices. No auto-connect, mode, authorization, hardware termination write or replay TX.
- Exact source/epoch gates for live RX and confirmed TX. Rebind/removal invalidates stale drafts/authorization; disconnected source history is read-only. Separate recorded-channel selection, never physical send.
- Qt application-level smoke plus new registry, binding, configuration and TX guard regression. See TESTING.md and docs/DEVICE_WORKSPACE_V090.md.
- Linux native validation only for this new UI; previous Windows toolchain installed and validated on earlier baseline. Real manufacturer hardware and v0.9 Windows build remain pending. Existing physical periodic/batch sending remains intentionally unavailable.

# v0.8.0 — Indexed long capture and explicitly authorized hardware TX preview

- Recorder/replay now share 2GiB/5M-event cap; recorder reserves footer, counts discarded events and automatically finalizes at the first limit. Strict streaming validation and per-block SHA index, bounded history, cancellable native open/seek worker and exact source identity. Legacy JSONL, streaming exports, safe prefix recovery, file mutation detection. See docs/REPLAY_V080.md.
- Optional QtSerialPort per-port explicit RX/TX opt-in; RX-only default, separate authorization, text/HEX framing, bounded queue and exact host-driver bytesWritten events, no automatic retry or restore. Linux virtual PTY tests only.
- Optional pinned Win64 ZLG explicit ActiveBench mode plus separate authorization, dynamic official single-shot TX, centralized one-at-a-time request queue and stop; SDK acceptance not wire. Raw/DBC single and Console only, physical periodic/sequence disabled. Default listen-only; active mode electrically participates even disarmed. No actual CAN hardware tested.
- Current software and cross-build evidence in TESTING.md, actual native screenshots in docs/images. Native Windows startup and physical bench remain unverified; no vendor DLLs distributed or opened in cloud evidence.

# v0.7.0 — Verified official ZLG Win64 receive-only integration preview

- Official 2025-08-06 USBCANFD-200U x64 header/API, PE exports, runtime and model property fingerprints verified against public CAN_lib.zip; optional Windows x64 adapter dynamically resolves only documented receive/management functions. No SDK copied or redistributed, no physical transmission.
- Real RX-only device configuration panel; explicit SDK probe, device index, channel/rates/ISO/termination, fixed listen-only. Worker-owned handles, bounded receive per call and mailbox, explicit async stop and fail-closed quarantine on uncertain release. Mock/replay/recording gate independent from physical RX; no hidden fallback.
- Exact normal CAN/FD physical source identity, BRS/ESI, device/host time domains, software drop counter and strict physical-rx JSONL replay/recovery; unsupported special records explicitly counted. UART RX retained. TX remains mock-only.
- Actual Win64 cross-target build/physical board verification distinguish compile/link from runtime; see TESTING.md and docs/ZLG_200U_INTEGRATION.md. Hardware ACK/clock/filters/physical losses remain unknown until isolated bench. 64 MiB replay boundary remains; use short captures pending recorder segmentation.

# v0.6.0 — Modern native workbench preview

- Original native Qt Slate dark / Studio light themes with semantic contrast-tested colors, dynamic vector icons, live switching and per-app font preference. Independent six-view activity rail, collapsible Explorer and Inspector, compact grouped measurement command bar, thin status indicators, real settings dialog and keyboard shortcuts. Project layout and acquisition stay independent of presentation preferences.
- Reorganized Trace/filter tools, independent terminal headers and direct HEX switch; native high-density data model and source identity retained. Exact Inspector moves summary, byte data, and DBC physical fields before detailed source clocks, with explicit temporal-neighbor qualifications.
- Redesigned TX plan, flat row actions, draft form, pinned exact DLC/HEX safety preview; no change to simulated authorization or read-only replay. Updated Scope engineering lanes, DBC search/detail, session/stats/fault screens, and concise acceptance step list.
- Explicit aged-out bookmark state clears prior selection rather than approximating an event; matching strict raw replay can recover exact early event beyond 25k history. Unknown physical bus utilization is not presented as a measured hardware value.
- See TESTING.md and docs/UI_V060.md for real native tests, actual captures and limits. No Windows/real ZLG CAN validation; all CAN traffic including TX is simulated.

# v0.5.0 — Reproducible cross-transport bench workflow preview

- Real isolated five-minute synthetic project, not a hardware demo. 18 verified RX events, distinct per-channel identities, split CRLF, independent view filters during ongoing raw recording, strict recording readback, dual-channel fixture DBC watches and file-bound bookmarks. Each guided action operates the real native panel.
- Exact event/fragment references and signed host-arrival-time neighbor search for terminal events; no inferred causality or hardware clock synchronization. Exact Trace reveal never substitutes another event, and explicitly adjusts only display filters when needed. Uncertain and incomplete lines cannot be presented as exact reconstructed evidence.
- CAN1 golden physical draft 25% / ACTIVE / 1000 → 32 01 03 E8 00 00 00 00 00 00 00 00 (actual 12 bytes, DLC code 9, FD/BRS), contrasting a distinct observed CAN1 value; actual editor and DBC validation, no automatic save, enqueue or send.
- Portable project relative references; restore saved docks and watches against the current viewport instead of moving/shrinking the desktop across monitors. No authorization restored.
- Replace repeated full-prefix replay seek work with binary search plus exact bounded retained tail; preserve sequence/order, equal timestamps, eviction counters, raw export completeness and TX gates. Regression covers long/high-byte-size recordings.
- Original compact UI semantics, accessible status color contrast and tested scaled vector icons. Actual native 1366×768 and scaled offscreen captures.
- See TESTING.md, docs/ACCEPTANCE_STORY.md for measured results and boundaries. CAN remains synthetic; Windows and real manufacturer hardware are not validated.

# v0.4.0 — Professional workbench refinement preview

- Original coherent native Qt theme, semantic vector icon toolbar, searchable project/source tree, six analysis pages, terminal tab/split controls, compact laptop presentation, safe named/resettable workspace layout. Project schema4 retains compatibility with v1–3.
- Professional Trace chronological and aggregate statistics: DBC message names per channel/standard or extended identity, exact change highlights and filter, host-arrival period/retained-window min/max/mean/p-p jitter and count, historical raw event drill-down, copy/mark and CSV.
- Real native source-level rolling measurement statistics, hotspot event-share bars and Trace drill-down; this is application-observed rate/share, not physical bus load.
- Improved CAN TX tasks/editing with a movable splitter, named drafts, selected-task actions and always-visible exact validation and HEX/DLC, actual mock accepted/published counts. Authorizations still explicit, replay never transmits.
- Engineering-unit scope tracks, discrete enum steps, normalized comparison option, qualified shared time cursor and exact event selection.
- Actual source-only comparison of mature ZXDoc and Vector CANoe workflows: docs/UX_COMPARISON.md. No proprietary binaries or visual assets used.
- Full native 14/14 and clean Mock-only 13/13 suites passed; actual 1720×1000 and 1366×768 screenshots; continuous 54.673 s native Trace/Scope/Stats/Trace workload accepted/displayed/recorded/replayed 131,213 events with 0/0/0 ingress/display/record losses in this measured run.
- Windows/ZLG hardware integration, real bus utilization/errors, cross-device clock synchronization, arbitrary reference-frame comparison, ASC/BLF/MF4 interoperability and other advanced protocols remain unverified or future work.

# v0.3.0 — Signal diagnostics and session workflow preview

- Native DBC dictionary + Signal Scope: channel-specific message/signal discovery, validity, exact RX sample history, cursor-to-raw-event navigation, bounded retention, CSV export, signal diagnostic layout; no interpolation/synchronized-device-clock claim.
- Trace filter presets and configurable columns; exact numerical ID/range filters, byte wildcards, STD/EXT / Classic/FD, filtered raw CSV. Prior saved substring filters migrate explicitly.
- Session Center: local metadata catalog with strict distinction between footer presence, validation and recovered prefix. Explicit verified-prefix recovery into a new file; original bytes preserved and source integrity/loss explicitly unknown.
- Passive text rules to bookmark complete certain RX lines; deduplicate overlapping subscriptions, bounded hit history and cooldown, no replay/automatic TX/file writes.
- Up to eight independent explicitly opened RX-only serial sources (virtual Linux PTY verification), separate epochs and counters; no automatic opening or transmission.
- Workspace schema3: primary focus tab, safe settings and file-associated event bookmarks, no permission restore. Replay seek originated at the complete file start even after history retention rolls.
- Expanded CTest suites (full 11/11, independent Mock-only 10/10), native GUI tests and sustained 55.532 s synthetic test: 133,262 events accepted/delivered/recorded/replayed, 0 ingress/display/record drops in the final measured run after adaptive catch-up and coalesced UI rendering. Commercial-quality direction, not production hardware certification; Windows and real ZLG CAN remain unverified.

# v0.2.1 — Workbench correctness and usability patch

- Explicit receive filter format (standard/extended/any, Classic/FD/any) in the CAN Console and passive Log settings, independent of TX configuration and persisted per panel.
- Shared timeline shows all raw CAN once on the Trace lane, plus overlapping configured passive Log subscriptions on the Log lane by the same original event sequence.
- True follow behavior: checked time follow scrolls to newest; historical focus, non-time sorting and manual scrolling pause follow, re-enable returns to latest.
- Bounded per-source continuity observed before ID/frame filtering. Source sequence gaps or a retained history start mid-source are visibly qualified; partial fragments are not silently joined across a gap.
- Windows build helper temporarily places matching Qt runtime DLLs/plugins in process environment. Windows itself remains unverified. Source-only public CI prepares a hosted MSVC x64 software test and EXE-only artifact on successful runs, no vendor or Qt DLL redistribution.
- Added unit/native UI tests covering these behavior changes. All physical CAN remains simulated.

# v0.2.0 — Product preview

- Native C++17 / Qt6 desktop application; expanded from the first runnable v0.1 Mock prototype.
- Background synthetic acquisition, bounded mailbox, asynchronous recording, per-layer health/loss counters.
- Schema2 JSONL raw recording and integrity footer, legacy read compatibility, playback controls, bounded raw fault-window export and CSV export.
- Separate Console, passive Log and UART, terminal truncation/timeout/filter/search/copy/save, source metadata and trace grouping.
- Independent DBC channel mappings, simple multiplexed signal encoding/decoding, exact raw enum labels, read-only inspection of defined CRC/Counter fields, signal watch panel.
- Explicit mock TX single, periodic and sequence tasks, individual stop/copy/edit/delete, central ownership cancellation, DBC-revision-bound drafts; no authorization saved.
- Optional explicit physical serial receive-only adapter; actual Linux pseudo-terminal test.
- Project docking/layout and panel persistence, portable build scripts and source-only license notices.

**Validation scope:** Software/Mock and Linux PTY. Windows x64 MSVC and real ZLG/serial device testing are pending. The application is not certified, not a hard-real-time scheduler, and not a finished commercial automotive tool. The next release focuses on real adapter integration and isolated-bench validation, along with larger indexed recordings and automatic event-triggered fault capture.
