# Vendor SDK integration — v0.8

The initial generic adapter plan below is historical. v0.8 includes an optional Windows x64 ZLG 200U adapter with pinned official SDK headers, default listen-only and separately confirmed active-bench single/Console TX. Active mode electrically participates even disarmed; SDK acceptance is not wire delivery. Physical periodic/sequence remain Mock only; actual Windows launch and hardware are unverified. No vendor SDK is bundled. See [official SDK integration and safe Windows acceptance](../docs/ZLG_200U_INTEGRATION.md), [RX API decisions](ZLG_API_NOTES.md), and [actual test evidence](../TESTING.md).

# 设备接入边界（V0.2）
- 默认只启动 Mock CAN。可选 Qt SerialPort 组件提供**显式手动打开、可收发**真实串口。不会扫描、自动连接、自动重连或自动发送；回放禁用并关闭真实串口。串口打开本身可能让 OS/驱动改变 DTR/RTS、复位目标；请确认隔离台架安全。无流控，波特率/位数/校验/停止位由操作者明确指定。Linux PTY 合成回路验证，不代表 Windows COM 或真实设备已验证。Qt/OS 缓冲满可能导致硬件字节丢失，当前无法取得所有物理驱动溢出计数。
- Windows 真实 ZLG CAN FD 待实物和官方合法 SDK 验证：致远官方产品页 https://zlg.cn/can/can/product/id/223.html ，二次开发介绍 https://www.zlg.cn/index/video/detail/id/260.html 。确认准确设备型号、驱动版本、SDK DLL/头文件 ABI 和 x64 位数、许可证、设备时间戳单位以及静默/ACK 语义，再实现隔离的 worker/adapter。当前不猜测函数签名、不打包 DLL、不访问真实 CAN、不提供实际控制。
- CMake: 若 Qt6::SerialPort 存在，编译 serial_receiver.h/.cpp、serial_panel.h/.cpp，链接 Qt6::SerialPort，定义 RADARDESK_HAVE_SERIALPORT=1。Linux PTY 测试 serial_test.cpp + receiver，链接 Qt6::Core/SerialPort 和 libutil；仅 Linux/Unix PTY 支持机型启用。

## SDK inventory helper

Windows may run the included read-only PowerShell helper against a legally obtained local SDK folder, for example:

    ./drivers/check-zlg-sdk.ps1 -SdkRoot "D:/VendorSDK"

It lists common candidate file names and reads DLL PE architecture only. It does not load a library, install a driver, obtain SDK files, guess signatures, enumerate hardware or transmit. File-name/bitness matches do not establish a compatible ABI or valid license. The script still needs real Windows validation.
