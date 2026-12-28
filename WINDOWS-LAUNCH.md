# Windows 10/11 x64 · 下载与启动 / Download and run

**另一种下载 / Separate portable option:** 当成功 main CI 提供 RadarDesk-windows-x64-portable 时，可下载完整便携 ZIP，解压后直接运行 RadarDesk.exe，无须单独安装 Qt SDK。见 [Windows portable instructions](WINDOWS-PORTABLE.md)。0.10.7 起全量版内置 200U SDK；下文专用于原 EXE-only 包（含原始厂商许可说明但不附厂商 DLL，真实 200U 请使用完整绿色包或安装版）。

## 中文快速使用

1. 登录 GitHub，打开 [Actions → Native build and tests](https://github.com/lolRustyNail/RadarDesk/actions)。选择 **main** 上 Windows、Linux 都成功的最新运行；在该运行的 **Artifacts** 下载 `RadarDesk-windows-x64-exe-only` ZIP（保留 7 天）。它是测试后的 CI 预览产物，不是带安装器的长期发布版。
2. 解压完整 ZIP 到新的普通本地目录，例如 `D:\RadarDesk\preview-new`。不要只复制 EXE，也不要覆盖之前的版本。打开 `BUILD-INFO.txt` 可查看提交号、运行编号和 EXE 校验值。比对校验值的方法：`Get-FileHash .\RadarDesk.exe -Algorithm SHA256`。该值不是数字签名。
3. 电脑已经安装 Qt **6.8.3 / MSVC 2022 64-bit / Qt Serial Port（Qt Base 含 Network、Schannel TLS）** 与 [微软官方 x64 Visual C++ v14 Redistributable](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist) 时，双击 `Run-RadarDesk.cmd`。若默认 Qt 安装位置不存在，按提示输入已安装的可信 kit 目录（包含 bin、lib、plugins），不要输入整个 Qt 根目录。没有相应组件时，使用 [Qt 官方在线安装器](https://www.qt.io/development/download-qt-installer-oss) 选择所需版本及 Serial Port 模块，必要时显示旧版本。脚本不会联网或替你安装。
4. 也可以在解压目录的 64 位 PowerShell 内明确指定 Qt 路径（仅示例，按实际路径替换）：

       .\Run-RadarDesk.ps1 -QtPrefix 'D:\Qt\6.8.3\msvc2022_64'

   只检查不启动：

       .\Run-RadarDesk.ps1 -QtPrefix 'D:\Qt\6.8.3\msvc2022_64' -CheckOnly

   运行隔离的原生工作区软件回归，不打开真实硬件：

       .\Run-RadarDesk.ps1 -QtPrefix 'D:\Qt\6.8.3\msvc2022_64' -OfflineSmoke

   不传路径时，脚本先使用当前环境的 `RADARDESK_QT_PREFIX`（如已设置），然后尝试系统盘上的 `Qt\6.8.3\msvc2022_64`。不扫描所有磁盘，不会执行其他 PATH 中发现的工具。

### 遇到启动失败

- **找不到 Qt / qwindows.dll / Qt6SerialPort.dll**：核对完整 kit、准确版本、MSVC2022 x64 和 Serial Port；MinGW、x86、ARM64、其它 Qt 版本不是该 CI EXE 对应的运行环境。
- **缺 Microsoft runtime 或 0xC0000135、0xC000007B**：检查启动器诊断，使用微软官方 x64 VC++ v14 Redistributable；不要从随机网站下载单个 DLL。
- **意外发现 DLL 或 plugins 目录**：重新解压到干净的新目录，不混合 Qt 版本或以前的部署结果。
- **PowerShell 拦截下载的脚本**：先核实文件来自预期的 GitHub 仓库、检查源码及校验值。若是下载区域标记，可在明确确认可信之后根据 Windows 的文件属性解除该文件阻止；不要降低全局执行策略。若单位系统策略禁止运行脚本，请由管理员处理，脚本不会跳过策略。
- 启动器检查已知必要 PE 架构、Qt kit 文件/版本、插件和 VC++ 运行库，不能保证所有间接依赖或真实性。子进程单独使用匹配 kit PATH/插件路径；不修改系统 PATH、注册表、执行策略或其它程序。错误信息包含具体缺少的文件或退出码。

### 可选：只为本机生成独立 Qt 部署目录

如果已安装匹配的 Qt SDK，且希望本机直接启动新的 EXE，可以显式指定一个**尚不存在的普通本地目录**：

    .\Run-RadarDesk.ps1 -QtPrefix 'D:\Qt\6.8.3\msvc2022_64' -DeployTo 'D:\RadarDesk\local-new'

只使用该可信 kit 自带的 `windeployqt --release --no-compiler-runtime --no-translations --include-plugins qschannelbackend`。原 ZIP/EXE 不变，不覆盖/删除原目录，不拷贝 SDK、安装器或 VC++ 编译器运行时；系统仍须安装 Microsoft x64 运行库。目标不能放在现有 artifact、Qt kit 或系统目录内，失败时新目录保留供排查，成功后在新目录直接双击 EXE。该部署仅为本机使用，不能认为它自动构成可合法再分发的安装包；若另行发布 Qt DLL 和其它依赖，请先按各自许可证履行源代码、声明等义务。

## English quick start

Download the newest successful **main** Windows/Linux [Actions run](https://github.com/lolRustyNail/RadarDesk/actions), then extract the entire `RadarDesk-windows-x64-exe-only` artifact into a fresh local directory. This preview artifact contains the tested EXE, local launch scripts, documentation, notices, a synthetic example DBC, and `BUILD-INFO.txt` with source/run/hash information; it does **not** contain Qt DLLs, an installer, Microsoft runtime redistributables or a vendor SDK. The SHA-256 identifies the EXE, not a publisher signature.

Install/select a trusted local Qt **6.8.3 MSVC 2022 x64 + Qt Serial Port (Qt Base includes Network and Schannel TLS)** kit and the official [Microsoft x64 VC++ v14 runtime](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist) separately. Double-click `Run-RadarDesk.cmd` or run:

    .\Run-RadarDesk.ps1 -QtPrefix 'D:\Qt\6.8.3\msvc2022_64'

Use `-CheckOnly` for known dependency checks, `-OfflineSmoke` for the existing software-only native workspace test, or `-DeployTo 'D:\RadarDesk\local-new'` for an explicit local deployment with the selected kit's windeployqt. The destination must not exist, and the existing executable/other installations are never overwritten or deleted. Personal deployment does not grant redistribution rights. The launcher uses only child-process environment variables and does not install software, elevate privileges, bypass policy, connect devices, scan other drives, or download files.

If Windows reports a missing runtime/platform plugin or an unexpected runtime file, use the matching official kit and a fresh EXE-only folder. Check the file architecture and the precise error rather than combining DLLs obtained from unrelated sources. The launcher checks known dependencies and does not guarantee all transitive dependencies or authenticate files. Respect organization execution policy.

The public hosted Windows workflow builds/tests the native application, stages the exact flat allowlist, then checks the actual staged artifact's startup, rejection of a mismatched kit/existing deployment, local deployment, and Windows PowerShell 5.1 compatibility. This is software verification; the EXE-only artifact includes the original ZLG notice but deliberately excludes vendor DLLs. Use the complete portable ZIP or setup for the compiled 200U adapter; physical hardware remains unverified. Source builders may still use the existing `build-windows.ps1` workflow.
