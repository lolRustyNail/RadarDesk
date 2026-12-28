# Windows 10/11 x64 · 免安装便携 ZIP / Portable ZIP

## 中文

1. 优先从 [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) 下载通过双平台与分发测试的新版本 RadarDesk-<版本>-windows-x64-portable.zip；如果只有 CI 预览产物，则登录 GitHub，打开 [Actions → Native build and tests](https://github.com/lolRustyNail/RadarDesk/actions)，选择 **main** 上 Windows 和 Linux 均成功且包含 **RadarDesk-windows-x64-portable** 的运行；下载该 ZIP（CI 产物保留 7 天）。
2. 将**完整 ZIP** 解压到新目录（例如 D:\RadarDesk\portable），直接双击 RadarDesk.exe。不需要安装 Qt SDK、编译器或单独配置环境变量。保留同目录的 DLL、qt.conf、platforms 及许可证、对应源码；不要在压缩包内启动 EXE，也不要把旧版 DLL 混入新目录。
3. BUILD-INFO.txt 标明源代码提交和构建编号；SHA256SUMS.txt 记录完整文件的 SHA-256（不是发布者数字签名）。请从可信的 GitHub 项目下载；若 Windows 或单位安全策略拦截，核实来源、校验值后按当地策略处理，不降低系统全局安全设置。
4. 预览包为 Windows x64、Qt 6.8.3 MSVC 2022 + Qt Serial Port、Qt Network 与 Schannel TLS。包含本地使用的 Visual C++ 运行库，不安装、不提升权限、不修改系统 PATH；仅附带 ZLG USBCANFD-200U 已核验运行库，在设备页自动检查，无须选择 DLL。外部前提是 [厂商硬件驱动](https://www.zlg.cn/can/down/down/id/223.html) 及 [微软 VC++ 2013 x64](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/)，不会代装；实体测试请使用授权隔离台架。默认启动不连接实体设备。

此包只针对 Windows 10/11 x64，不包含 Windows 系统组件或安装器，也不承诺旧系统及所有物理设备兼容。随包的 Microsoft 运行库不会由 Windows 自动替换，更新时请下载新的便携包；不要随意从第三方网站下载单个 DLL。若需要使用已安装的本地 Qt SDK，请单独使用 RadarDesk-windows-x64-exe-only，见源仓库的 WINDOWS-LAUNCH.md，不要混装两个包。

Qt 组件使用 LGPLv3，Microsoft 运行库仍遵循 Microsoft 专有许可。原始项目为 MIT；完整 Qt 对应源码、许可证及第三方归属信息随包提供，详见 PORTABLE-THIRD-PARTY-NOTICES.md。可按许可自行修改并替换兼容的 Qt 库，无须 RadarDesk 签名或专用工具。

## English

Prefer the versioned portable ZIP from [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases), when available. Alternatively download a successful **main** Windows/Linux [Actions run](https://github.com/lolRustyNail/RadarDesk/actions) containing the **RadarDesk-windows-x64-portable** artifact (7-day CI retention). Extract the **entire ZIP** into a new local directory, double-click RadarDesk.exe, and keep adjacent DLLs, qt.conf, the platforms directory, and the notices/corresponding sources. Do not launch inside the ZIP or mix files from other builds.

The Windows 10/11 x64 preview uses Qt 6.8.3 MSVC 2022, Qt Serial Port, Qt Network and Schannel TLS, with app-local Microsoft VC++ runtime files; no Qt SDK, compiler, system PATH configuration, or installer is needed. The pinned ZLG 200U runtime is included; its Windows USB driver and Microsoft VC++ 2013 x64 are separate system prerequisites. No elevation or automatic device connection is needed. This does not certify physical-hardware compatibility or older operating systems. App-local Microsoft runtime files require updates through newer package builds. See BUILD-INFO.txt and SHA256SUMS.txt for source/run identification and checksums, not a publisher signature. Retain security policies and obtain any hardware-specific drivers/permission separately.

See PORTABLE-THIRD-PARTY-NOTICES.md for Qt LGPLv3 corresponding source and replacement rights, third-party and Microsoft notices. The separate EXE-only download remains available for users with a matching local SDK; do not combine packages.
