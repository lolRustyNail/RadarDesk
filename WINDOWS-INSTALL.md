# Windows x64 installer · 安装版说明（预览）

## 中文

优先从 [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) 下载已通过双平台和实际安装验证的同版本 setup 与 update.json。若只有 CI 预览产物，当成功的 main CI 运行提供 RadarDesk-windows-x64-installer 时，从 [GitHub Actions](https://github.com/lolRustyNail/RadarDesk/actions) 下载该产物并解压。安装包文件名为 RadarDesk-<产品版本>-windows-x64-setup.exe，旁边的同版本 update.json 记录精确的文件大小、SHA-256 和更新目标，不是数字签名。正式预览 Release 的发布应另外确认对应 Linux/Windows 测试与资产一致；不要使用失败或未经审核的分支产物。

双击 setup.exe 后按提示安装，无须管理员权限；同样不需要安装 Qt SDK 或配置环境变量。安装位于当前用户的 LocalAppData\Programs\RadarDesk\<产品版本>，有独立的 Windows 开始菜单入口及应用列表卸载项。安装前需主动关闭正在运行的 RadarDesk，安装器不会强制结束任何程序。旧版本、工程、日志及应用设置不会被新版本覆盖；可以在 Windows 设置里手动卸载不用的旧版本。请将工程和日志保存在独立工作目录。卸载只删除该版本安装的已知文件，不递归删除目录内其它文件。

安装版与免安装 portable ZIP 提供同样的 Qt 和 VC++ 运行时、对应 Qt 原始源码及许可证。安装版另带 NSIS 的许可文本。安装界面默认正常交互，不会在后台静默安装，也不会默认启动软件。CI 测试才显式使用静默模式，验证真实安装/退出/卸载。安装文件没有发布者代码签名时，Windows 可能显示安全提示；请使用可信仓库、核对版本与 SHA-256，不跳过公司安全策略。

## English

Prefer the verified versioned setup and adjacent manifest in [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases); if only CI previews are available, extract the successful main CI RadarDesk-windows-x64-installer artifact and run RadarDesk-<productVersion>-windows-x64-setup.exe. The adjacent versioned update manifest identifies the exact setup by name, size and SHA-256, not a signature. The normal installer is interactive, per-user and version-isolated under LocalAppData\Programs\RadarDesk\<productVersion>; it does not require elevation, a Qt SDK or a PATH change. It requires existing RadarDesk processes to be closed voluntarily, does not terminate them, and never overwrites a prior version. The Start menu and Windows uninstall entries are version-specific. Uninstall removes only the owned payload and its registration, preserving unrelated files, previous versions and settings. Keep project data in a separate working directory.

The setup uses the verified portable payload, including complete corresponding Qt source and notices, and also includes the NSIS compiler license text. Microsoft and Qt components have separate licenses. No vendor SDK is bundled. A portable ZIP remains a separate option. The native hosted test does not certify a physical Windows PC or hardware.

## Publication gate (authorized new main versions)

The owner authorized automatic publication of new versions from the trusted main push only, after both platform jobs and the Windows native portable/install/uninstall gates pass. Other branches, PRs and manual runs cannot publish. Verify the manifest's schema, version, tag, architecture, asset name, byte count and SHA-256 against that exact run's tested setup. Preserve the exact portable ZIP and its complete corresponding source/notice payload. Never overwrite an existing tag or release. The isolated release job prepares a draft for that exact commit, attaches all three versioned assets (setup.exe, update.json, the already tested portable ZIP), checks the release metadata and GitHub asset digests against the same-run downloaded files, and publishes the preview only when complete. A failed or incomplete draft must not be discoverable by the application updater. Only that narrowly scoped publication job has contents-write permission. The release process never installs an update on the user’s computer.
