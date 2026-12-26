# RadarDesk v0.8 · USBCANFD-200U 监听与隔离主动台架接入指南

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

**许可**：包随附 2012–2025 厂商版权的 BSD 三条款式许可证，允许在保留版权、条件与免责声明等要求下使用及再分发，未经书面许可不得用厂商或贡献者名称为衍生品背书。RadarDesk 不随附、不上传公开仓库、不混入任何厂商头文件、DLL、LIB、属性 XML 或 SDK PDF；用户自行从官网取得并保留原始许可。后续独立分发如要包含 SDK，需先审查完整许可和所有传递依赖、保留法定通知。本项目不获致远官方认可或授权背书。

## 3. Windows x64 自行构建

前提：Windows x64、Visual Studio 2022 的 MSVC x64 C++ 工具链、CMake ≥3.21、Qt 6.4+ 对应 MSVC x64 构建（可选 Qt SerialPort）、致远官方当前 Windows 驱动、适配 SDK 的微软官方 x64 VC++ 2013 运行库，以及 Qt/MSVC 构建所要求的自身运行库。从官网取得完整包，解压后保留 `zlgcan_x64` 目录原样。切勿混合 x86/x64，也不要从第三方 DLL 网站下载缺失依赖。

PowerShell（在源码根目录中；路径替换为本机实际路径）：

```powershell
$Sdk = "D:\VendorSDK\CAN_lib\zlgcan_x64"
$Qt = "D:\Qt\6.8.3\msvc2022_64"
Get-FileHash -Algorithm SHA256 "$Sdk\zlgcan.h"
Get-FileHash -Algorithm SHA256 "$Sdk\canframe.h"
Get-FileHash -Algorithm SHA256 "$Sdk\zlgcan.dll"
cmake -S . -B build-win-zlg -G "Visual Studio 17 2022" -A x64 `
  "-DCMAKE_PREFIX_PATH=$Qt" `
  -DRADARDESK_ENABLE_ZLG_RX=ON `
  "-DRADARDESK_ZLG_SDK_ROOT=$Sdk" `
  -DBUILD_TESTING=ON
cmake --build build-win-zlg --config Release --parallel
ctest --test-dir build-win-zlg -C Release --output-on-failure
```

交叉构建证据不是上述 MSVC 现场构建、安装或真机通过的证明。CMake 保留 `RADARDESK_ENABLE_ZLG_RX` 选项名，v0.8 编译包含受隔离台架与授权门控的主动发送候选路径。

在本机将 Qt 依赖部署到可执行文件目录（Qt 官方 `windeployqt.exe`），然后**由使用者手动**把对应 `zlgcan.dll` 及整个 `kerneldlls` 目录复制到同一位置（只复制到自己的软件运行目录，不要加入公开源码或插件仓库）。不把 SDK 放入系统目录、不使用来自不明路径的 DLL。

```powershell
$Bin = Resolve-Path "build-win-zlg\bin\Release"
& "$Qt\bin\windeployqt.exe" --release "$Bin\RadarDesk.exe"
Copy-Item -LiteralPath "$Sdk\zlgcan.dll" -Destination $Bin
Copy-Item -LiteralPath "$Sdk\kerneldlls" -Destination $Bin -Recurse
Get-FileHash -Algorithm SHA256 "$Bin\zlgcan.dll"
& "$Bin\RadarDesk.exe"
```

以上是 Windows 构建/部署步骤，并非已执行成功的证明。如果使用 Ninja 单配置生成器，可执行文件一般在 `build-win-zlg/bin`。默认不启用 ZLG RX 的构建不需要厂商 SDK。完成 Windows 实机测试前保留纯 Mock 运行方式；未安装 DLL、位数或依赖不符时应显示不可用，不得回落到仿真并标成真实设备。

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
