# RadarDesk v0.8 · USBCANFD-200U 监听与隔离主动台架接入指南

> **当前工作台（0.10.12 起）：** 本文保留 v0.8 的原始 SDK/验收历史；连接和发送操作以[新版发送工作台](LOCAL_TX_WORKBENCH.md)为准。设备页默认只听，操作者在隔离、授权台架上主动连接才可能进入 ActiveBench；连接绝不授权 TX（主动连接本身仍可能参与 ACK 等电气活动）。独立物理发送授权弹窗默认 No，一次授权仅限当前会话；授权本身不发送。之后每次必须由操作者手动点击已预览的有效单次操作，不重复弹出逐帧确认。停止、断开、换绑或回放会锁定相关发送路径，尚未交付的请求取消；已交给驱动的请求不能撤回。SDK 接受不代表上线、ACK 或远端执行。下面 `v0.8` 版本的确认弹窗、交叉编译与测试计数等为历史记录，不能视为现版本实物验收结果。

## 1. 交付边界

目标是将致远 **USBCANFD-200U** 双通道 CAN/CAN FD 与 UART 接入统一原始事件流。v0.8 在默认 Listen-only 基础上增加独立 **ActiveBench（隔离主动台架）** 与有明确授权的单次发送候选路径。它不是自动车载控制功能，也不是经过真机认证的驱动。Mock 和真实设备互斥，不允许仿真发送授权转移到物理设备；不自动扫描、连接、重连、恢复授权或重试。

**关键区别：ActiveBench 使用正常控制器模式，即使应用 TX 仍锁定，也可能参与总线 ACK、错误处理等电气活动；并非监听模式。仅限已确认授权且物理隔离的台架，不能直接用于正在运行的车辆总线。** 默认终端 Preserve（不写入硬件）；仅用户确认后改变，停止或失败不保证恢复此前的电气终端。实际总线行为与设备时钟仍需参考仪器验证。

当前证据分层：

- **官方 SDK 静态核对**：包、头文件、设备属性表、Windows PE 架构和导入/导出符号、许可证已读；未执行任何厂商二进制。
- **Linux 软件测试**：最终全部原生 CTest 28/28（77.58s）；独立洁净 Mock-only 27/27（79.48s）。使用自有 Fake 后端及合成数据与 Linux PTY 验证，不把软件通过冒充 Windows 或 USBCANFD-200U 实物通过。
- **Windows x64 交叉编译**：v0.8 最终完整原生应用使用 Qt 6.8.2 Windows MinGW、GCC 14 及固定版本官方头文件完成交叉编译并链接为 PE32+ x64 GUI EXE（3,541,104 B，SHA-256 `f3fc29ead772937bb1aa545186f2330f0150df4a2a28c3e4fb9cbcc98d2eafca`）。未执行 Windows EXE 或真机，也未验证 Windows 原生 MSVC 构建/运行。
- **Windows 实物测试**：尚未连接具体 USBCANFD-200U，驱动/ABI/固件兼容性、接收质量、监听/主动模式电气行为、真实发送及断连处置等待现场确认，不声称通过。

## 2. SDK 来源及固定版本

下载入口：[致远电子官方 CAN 二次开发库](https://www.zlg.cn/can/down/down/id/223.html)，[官方 CAN_lib.zip](https://www.zlg.cn/data/upload/software/Can/CAN_lib.zip)，[产品页](https://zlg.cn/can/can/product/id/223.html)。本次静态检查的官方包 HTTP 返回 200，长度 18,903,880 字节，Last-Modified 为 2025-08-15 03:23:48 GMT；x64 样本日期 2025-08-06，内含中英文许可证与《ZLGCAN 接口函数使用手册 V1.21》（2025-05-12）、x64/x86 两份 SDK。获取日期 2026-12-26。哈希用于辨识本次检查的精确样本，不是厂商签名、不是安装成功或运行安全保证；官网升级包须单独复核。

| 文件 | SHA-256 |
|---|---|
| CAN_lib.zip | `5cf5900cdb5cc0c4d304d9dcad5f593268859112f9aa77d008fc88ec093fdab6` |
| zlgcan_x64/zlgcan.h | `f6c5a4cbc392c081660a1156f0e7d56025a3affbc3400e284bf2d053f0aca609` |
| zlgcan_x64/canframe.h | `69d2eabaa0f5a9f01f59e5f3d5e104d3bcb629113b1162ffbc3dfcd8cdbee8b2` |
| zlgcan_x64/zlgcan.dll | `ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c` |
| zlgcan_x64/zlgcan.lib | `98c6d16ed63fe6c53c67b798edfca6741b5d2adcc954cd405b6849e0786b091a` |
| zlgcan_x86/zlgcan.dll | `6ae01dd6b0d98248bbba43b766fe90ef933ec17fc6ca6a2355751b6d476e1afe` |

静态 PE 核对：x64 DLL 是 PE32+（AMD64），x86 DLL 是 PE32（i386）；x64 主 DLL 与 `kerneldlls/USBCANFD.dll` 依赖 `MSVCR120.dll` 和 `MSVCP120.dll`。因此本次样本对应 Visual C++ 2013 运行库，不能仅依据手册介绍部分较旧的 VS2008 说明。USBCANFD.dll 另导入 WinUSB、SetupAPI、User32、WinMM、Kernel32。主 DLL 具有 Open/Init/Start、Receive、ReceiveFD、GetReceiveNum、Reset/Close、设备信息/在线状态/属性接口等必要导出；发送导出仅 ActiveBench 初始化才解析，默认监听的新实例不解析发送导出。PE 静态检查不是实际 Windows ABI 联调。其他动态加载依赖与完整驱动部署仍以厂商文档及实机为准。

**许可与范围**：已对上面相同 SHA 的官方 ZIP 原件重新核验。包根随附的中英文 `zlgcan License.txt` 明确涵盖 zlgcan 文件，许可再发布并要求保留版权、条件、免责声明且不得以厂商名称背书。当前 Windows x64 安装包与便携包仅包含经审核的 200U 运行子集，不是 ZCANPRO/ZXDoc、硬件驱动、VC120 或整套 SDK 的再分发许可。四个头文件仅用于编译；原始许可证及精确哈希见 [200U 来源和清单](../third_party/zlg/200u-x64/README.md)。

## 3. Windows x64 安装与构建

从本项目 Releases 取得完整 **setup.exe** 或 **portable ZIP**，便携版需完整解压。添加或恢复 200U 后，直接配置设备索引、通道、速率、FD 协议和终端电阻。Windows x64 适配器在应用启动时将工作目录设为程序目录，避免快捷方式的起始目录影响连接。每次点击连接都会先检查程序目录中的固定文件和系统依赖，再显示手动确认。检查失败时可复制状态区中的具体原因，使用「连接帮助」中的官方驱动/VC++ 2013 x64 链接修复后重试。若工作目录不符合要求，请从完整安装或便携目录重启；不会搜索其他 SDK 位置。程序不会自动连接、重连或授权发送。现场验证仅限授权隔离台架，先选择**默认监听**。

- 安装 [ZLG 官方硬件驱动](https://www.zlg.cn/can/down/down/id/223.html)；在 Windows 设备管理器确认设备能被系统识别。安装过其他工具并不能代替检查。
- ZLG 两个 DLL 导入 `MSVCR120.dll`/`MSVCP120.dll`，需要 [微软 VC++ 2013 x64 运行库](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/)。它与 RadarDesk/Qt 自身使用的 VC143 不同。程序只读检查系统目录中的 x64 文件；不会下载或安装驱动/VC120，不要从第三方 DLL 站点取得单文件。
- 在 Windows 安装目录运行 `RadarDesk.exe --zlg-package-check` 可离线检查程序文件和 VC120 依赖，不加载厂商 DLL、不打开设备。`RX only` 表示只接收模式。只有进入“只读接收中”才表示此会话已成功开始监听，实际收帧仍需独立验证。
- 如果旧版本报 `Unexpected file or directory in 200U deployment: kerneldlls/devices_property/candtu.ini`，请退出 RadarDesk，将该文件单独移到安装目录外备份，再做离线检查。不要改动 `dll_cfg.ini`、DLL 或 XML。旧版再次遇到此文件时仍可能报错。
- 0.10.10 起允许 `kerneldlls/devices_property/candtu.ini` 作为本地可选运行数据。它可以不存在，也可以是空文件或不超过 64 KiB 的普通文本文件（本地 ANSI/GBK 字节或带 BOM 的 UTF-16；拒绝 NUL、其他非文本控制字符和 PE 伪装，不限制 INI 键名）。检查过程不修改该文件。相同名称的目录、符号链接/重解析点、其他位置的同名文件及未知插件仍会被拒绝。`dll_cfg.ini` 和全部固定组件仍强制校验精确哈希。安装包和绿色 ZIP 的固定文件清单不变，不包含这份本地数据；现场收发和重新连接仍需实机验收。
- 若报告固定文件缺失或指纹不匹配，请使用完整安装包修复，或将同版本便携包解压到新目录。若校验通过后仍无法打开设备，请核对 USB 连接、设备索引、官方驱动以及是否被其他程序占用。

开发者：Windows x64 使用 VS 2022 MSVC、CMake 3.21+ 及匹配的 Qt。仓库自带审核过的头文件及运行所需文件，无须手动拷贝厂商目录；Linux 继续为无真实硬件的构建。构建示例：

```powershell
.\build-windows.ps1 -QtPrefix "D:\Qt\6.8.3\msvc2022_64" -Deploy
# 显式构建不含硬件后端的调试版（在独立目录中输出）：
.\build-windows.ps1 -QtPrefix "D:\Qt\6.8.3\msvc2022_64" -DisableZlgRx
```

## 4. 200U SDK 契约与不确定性

依据官方包的 V1.21 手册（3.1、3.2、3.3.1、附录 2）、`zlgcan.h`、`canframe.h` 及 200U 设备属性表静态交叉核对。

| 项目 | 官方资料中的契约与本版边界 |
|---|---|
| 设备类型 | `ZCAN_USBCANFD_200U = 41`；Open 使用指定设备索引，通道 0/1。索引不是永久唯一硬件身份；尽可能记录实际设备信息/序列号。 |
| 初始化 | CAN FD 产品使用 `TYPE_CANFD=1`；同一设备一次打开，同一通道一次初始化；以官方头文件 ABI 的 `cfg.canfd.mode=1` 指定只听，显式 ActiveBench 才设 mode=0；不能误写 union 的 `can.mode` 成员，模式字段偏移不同。 |
| 初始化前 | `n/canfd_standard`：0 ISO、1 Non-ISO；`n/canfd_abit_baud_rate` 与 `n/canfd_dbit_baud_rate` 为 bps 字符串。按选定台架配置逐项判断失败，不猜默认参数或降级为正常模式。 |
| Init 后、Start 前 | `n/initenal_resistance`（厂家原样拼写）设置内置终端电阻 0/1；Preserve 时不写该属性。仅显式改变时才应用，失败或退出不保证恢复原电气终端。200U 验收码/掩码字段不可当作真实硬件滤波保证，应用筛选不应改动设备。 |
| 合并接收 | 200U 在手册附录 2 中列为支持设备。普通路径使用设备级 merge 关闭并读取验证策略（`n/set_device_recv_merge=0`，首个通道启动之前）；启动后禁止随意切换；合并打开需改用 ReceiveData 且 GetReceiveNum 类型2，不得混用两个接收路径。普通模式按通道/经典/FD 各队列接收，无跨队列绝对排序保证。 |
| 接收 | `ZCAN_GetReceiveNum` 类型 0/1 对应 CAN/CAN FD，返回待取事件数；`Receive/ReceiveFD` 返回实际取出条数。应用应有限批量、非无限等待、严格检查数量、错误与停止。 |
| 时间戳 | 官方两个 Receive 结构的 timestamp 为 64 位微秒。经典 USB CAN 手册描述设备启动基准，FD 条目仅明确单位；不能擅自将 FD、不同通道、不同设备或 UART 认定为同一精密时钟。纳秒内部换算需检查数值范围；保留设备时间与主机单调到达时间独立字段，重连 epoch 分开，批次先后不冒充物理总线先后。 |
| 载荷与标志 | 标准/扩展帧取各自 ID 掩码；RTR、Error、BRS、ESI、TX echo 用官方掩码识别。经典 can_dlc 与 FD len 是实际字节数，不把 FD len 误当 4-bit DLC；FD 合法长度为 0–8、12、16、20、24、32、48、64，禁止虚构填充或截断。尚未建模的帧类型或旗标应明确诊断/计数，不能改名为普通 RX。 |
| 在线/错误 | `ZCAN_IsDeviceOnLine` 文档限定 USB 系列，返回 ONLINE=2/OFFLINE=3，不是普通 STATUS_OK=1。GetDeviceInf、ReadChannelErrInfo 的状态单独解释。手册指 ReadChannelStatus 暂无设备支持；导出符号不代表可用。断开后显式停止、关闭已打开句柄，禁止假装继续采集。 |
| 总线负载 | 200U 官方属性 XML 确有上报开关、周期及读取项，但本版没有实物验证或实际启用，不能显示“设备已测总线利用率”。应用层 Rx/s 或主机数据字节率不是物理总线利用率。 |
| 只听与 TX | mode=1 只听，不允许发送。mode=0 正常控制器模式可参与总线，即使 TX 锁定也不等于电气静默。主动发送须会话授权和每次人工确认，只有单次帧/Console；周期与序列仍 Mock-only。SDK 返回 1 是请求被 SDK 接受，不等于上总线完成、ACK、远端响应或设备执行。 |

## 5. 主动发送边界

- 打开 ActiveBench 与本次物理 TX 授权是两个不同决定。打开确认与授权确认默认 No；每次真实 CAN 单次发送仍需明确确认（默认 No）。设备、通道、ID、格式、实际字节/长度和 TX 来源应明确可见。解除应用 TX 锁不改变控制器电气模式。
- 只支持人工单次帧及人工 CAN Console 请求，Periodic/Sequence 仅 Mock；不自动重试、重连、批量发送、运行硬件周期任务、恢复以前授权。回放不得投递任何真实或 Mock TX。
- 官方手册 3.1 的单次发送类型用于减少控制器重试；本版不据此保证固件或真实总线行为。SDK 返回接受数为 1 与主机稳态时间仅表明 SDK 受理，**不代表物理 ACK 或远端执行**。非预期数量/错误触发停止、撤销授权、复位/关闭尝试，不自动重试。停止不能撤回已进入 SDK/硬件队列的请求。
- RX 来源与已受理 TX 事件独立标识（如 `physical/CAN0/rx`、`physical/CAN0/tx`）；`physical-active` 原始文件保留各自时间和方向。失败请求不伪装为已受理；回放只显示历史，不复发。软件看不到完整物理误码、驱动丢失与硬件利用率时明确为未知。
- UART 默认 RX-only，打开时可单独允许本连接 TX 能力，再单独解锁所选端口，之后人工发送一次。Qt SerialPort 的 `bytesWritten` 只确认主机/驱动接收字节，不证明线端设备接收或执行。串口打开也可能由 OS 改变 DTR/RTS 并复位目标；只在授权隔离台架中使用。不自动重试或重连。

## 6. 首次隔离台架验收清单（全部待实物）

不要连接正在运行的车辆总线；先在电气隔离、安全且已授权的实验台，使用正常通信的独立节点与已验证参考仪器。先只听，再评估是否有批准的主动台架测试需要；若不确定连接条件或目标用途，保持只听或关闭设备。

| 步骤 | 通过标准 / 证据 |
|---|---|
| 1. 驱动与安装 | Windows x64 构建/依赖正常；没有设备、DLL 缺失、错误索引时明确不可用。记录实际 OS、Qt/编译器、驱动、SDK SHA、固件及设备型号。 |
| 2. 只听与电气核对 | 参考仪器验证真实 RX、STD/EXT、CAN/FD、实际长度、BRS/ESI 与字节。实际观察 ACK/electrical 行为；不能以软件 TX 锁代替物理测量。 |
| 3. 双通道与时间 | 两个通道的已知合成测试流量保持独立；同 ID 不合并。保存设备时间和主机单调时间；不宣称跨通道/设备与 UART 的精确时钟同步。 |
| 4. 正常控制器模式边界 | 仅经现场确认才进入 ActiveBench，验证其锁定和授权状态与独立参考观测；模式正常不等于无电气影响。 |
| 5. 受控单次发送 | 仅在明确授权的独立台架验证既定无害测试报文、确认/取消路径及 SDK 受理与参考仪器观测区别；不运行周期或序列、不发送未知设备控制命令。 |
| 6. 停止、断连及错误 | 拔插/断连后停止当前源、不自动重连；关闭重开产生独立 epoch。停止后拒绝新请求，已受理请求不能保证撤回。 |
| 7. 记录及回放 | 真实 RX、SDK 受理 TX、UART 驱动确认 TX 使用独立来源，严格验证文件；回放只读、不得发送。 |
| 8. 负载 | 软件入口/显示/录制丢失与 SDK、硬件端可能丢失分别核对；物理负载、丢帧、ACK 和延迟只以实际参考仪器为证据。 |

完成上述实物验收之前，v0.8 只能称 Windows ZLG 接入候选与已测试的 Fake/软件路径，不能称量产级真实设备支持。测试日志本地受控保存，不把公司、车辆或设备敏感数据上传公开仓库。
