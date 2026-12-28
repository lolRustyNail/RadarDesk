# ZLG USBCANFD-200U · audited Windows x64 subset

Copyright (C) 2012–2025 Guangzhou ZHIYUAN Electronics Co., Ltd. The included upstream files remain under the **original bilingual [zlgcan License.txt](zlgcan%20License.txt)**, not RadarDesk's MIT license. The English and Chinese conditions, attribution, disclaimer and no-endorsement clause travel with each distribution. “ZLG” identifies interoperability only. RadarDesk is not endorsed by the vendor.

**Origin:** [official 200U downloads](https://www.zlg.cn/can/down/down/id/223.html), [official CAN_lib.zip](https://www.zlg.cn/data/upload/software/Can/CAN_lib.zip). Archive: 18,903,880 bytes, SHA-256 `5cf5900cdb5cc0c4d304d9dcad5f593268859112f9aa77d008fc88ec093fdab6`; x64 sample 2025-08-06. Archive-root notice is preserved byte-for-byte (2,792 bytes; SHA-256 `97015eff9462b088e19acf0d411f389dfe246e42e236d42e97ef4fae1acc2873`). These fingerprints identify the reviewed release, not a publisher signature.

All other upstream files in this repository directory use their original paths relative to `zlgcan_x64/` in that exact archive. In the Windows portable ZIP and setup, the runtime files use the same relative paths next to RadarDesk.exe. The four headers are build-only. The original notice and this document are installed under `licenses/zlg/`. Do not mix versions or copy the complete selector/plugin tree. Other model IDs in the original selector file are not supported.

| Upstream path | SHA-256 | Scope |
| --- | --- | --- |
| `zlgcan.h` | `f6c5a4cbc392c081660a1156f0e7d56025a3affbc3400e284bf2d053f0aca609` | compile only |
| `canframe.h` | `69d2eabaa0f5a9f01f59e5f3d5e104d3bcb629113b1162ffbc3dfcd8cdbee8b2` | compile only |
| `config.h` | `c54a2de183d47ee2511691f3c412ece7be4637d37ca3a717c52ff86995bb0b8e` | compile only |
| `typedef.h` | `c9e63b6ed634815eb1dae365d3b9c0a1d1d154ff4f2447a519ade7eab44472ac` | compile only |
| `zlgcan.dll` | `ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c` | runtime |
| `kerneldlls/USBCANFD.dll` | `219c820ee17523431cc62157340d1002da760ece0ede8835458930526ba5bcc4` | runtime |
| `kerneldlls/dll_cfg.ini` | `2459fa27fbb5c3fab6b3134c798d2d2c8e8c6dc9ec5d1fd9d803799836205cfd` | runtime |
| `kerneldlls/devices_property/can.xml` | `a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f` | runtime |
| `kerneldlls/devices_property/default/can.xml` | `a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f` | runtime |
| `kerneldlls/devices_property/usbcanfd-200u.xml` | `e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94` | runtime |
| `kerneldlls/devices_property/default/usbcanfd-200u.xml` | `e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94` | runtime |
| `kerneldlls/devices_property/device_locale_strings.xml` | `63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b` | runtime |
| `kerneldlls/devices_property/default/device_locale_strings.xml` | `63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b` | runtime |

The SDK uses `can.xml` to locate the model 41 property table. The hashes above apply to a clean distribution. After use, the SDK can save timing, ISO selection, termination and LF line endings in the working `usbcanfd-200u.xml`. The runtime check compares it with the pinned `default/` template and accepts only those specific edits. The original SDK and release checks still require exact bytes.

**Not included:** Microsoft VC++ 2013 x64, Windows or ZLG USB drivers, firmware, ZCANPRO, ZXDoc, other device plugins, x86 artifacts, import libraries, SDK manuals or unrelated examples. The original 200U DLLs import VC120 (`MSVCR120.dll`, `MSVCP120.dll`); the Windows hardware backend requires these in System32 and does not search PATH for them. If missing, use the [Microsoft VC++ 2013 x64 redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/) and the [ZLG device driver](https://www.zlg.cn/can/down/down/id/223.html) as applicable. No driver/redistributable is silently installed. The VC143 runtime included for the Qt application is separate.

**运行方式：** 安装或解压后无需手动选择 DLL。在设备页添加/选择 200U 后，默认程序目录自动执行只读文件检查；缺失或被替换会报错，不自动扫描、连接或重连。若需排错，可展开高级路径做文件检查；实际接入只接受执行程序目录中精确匹配的 200U 文件树。默认监听、发送锁定；文件检查不是硬件认证。仅在获准的隔离台架上，由用户手动确认连接。
