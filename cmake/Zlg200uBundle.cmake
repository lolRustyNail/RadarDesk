# SPDX-License-Identifier: MIT
# Project allowlist for the audited 2025-08-06 zlgcan_x64 SDK, not a trust
# manifest supplied by arbitrary DLLs. See third_party/zlg/200u-x64/README.md.
set(RD_ZLG_HEADERS
    "zlgcan.h|f6c5a4cbc392c081660a1156f0e7d56025a3affbc3400e284bf2d053f0aca609"
    "canframe.h|69d2eabaa0f5a9f01f59e5f3d5e104d3bcb629113b1162ffbc3dfcd8cdbee8b2"
    "config.h|c54a2de183d47ee2511691f3c412ece7be4637d37ca3a717c52ff86995bb0b8e"
    "typedef.h|c9e63b6ed634815eb1dae365d3b9c0a1d1d154ff4f2447a519ade7eab44472ac")
set(RD_ZLG_RUNTIME
    "zlgcan.dll|ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c"
    "kerneldlls/USBCANFD.dll|219c820ee17523431cc62157340d1002da760ece0ede8835458930526ba5bcc4"
    "kerneldlls/dll_cfg.ini|2459fa27fbb5c3fab6b3134c798d2d2c8e8c6dc9ec5d1fd9d803799836205cfd"
    "kerneldlls/devices_property/can.xml|a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f"
    "kerneldlls/devices_property/default/can.xml|a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f"
    "kerneldlls/devices_property/usbcanfd-200u.xml|e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94"
    "kerneldlls/devices_property/default/usbcanfd-200u.xml|e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94"
    "kerneldlls/devices_property/device_locale_strings.xml|63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b"
    "kerneldlls/devices_property/default/device_locale_strings.xml|63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b")
