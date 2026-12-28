# Third-party components

RadarDesk's original project source is licensed under MIT. The application links to Qt modules; Qt is not relicensed by this project.

- Qt Core, Gui and Widgets; optionally Qt SerialPort; Windows x64 also uses Qt Network and the Qt Base Schannel TLS backend for the verified update check. Use these components under the license that accompanies the Qt version/distribution you install (open-source or commercial terms as applicable). [Qt licensing](https://www.qt.io/licensing/) · [Qt legal information](https://doc.qt.io/qt-6/licensing-in-qt.html).
- CMake, the C++ compiler, test tools and operating-system libraries are build/runtime dependencies under their own licenses, not bundled source.
- The DBC codec in dbc/ is original project code; the example database is synthetic.
- ZLG device names identify optional interoperability only. No proprietary ZLG binaries, headers, firmware, documentation copies or trademarks as branding are distributed. RadarDesk is not affiliated with ZLG or Vector.
- Do not add a vendor SDK or externally licensed database unless its redistribution terms have been checked and the required notices are retained.

The EXE-only CI artifact excludes Qt and Microsoft runtime DLLs, vendor SDKs, and installers. The optional local launcher uses a separately acquired matching Qt kit; a user-requested local windeployqt deployment is not itself a redistributable release. A source-only repository avoids bundling Qt or vendor runtime libraries. A separate binary release requires the publisher to comply with applicable Qt/OS dependency distribution terms and supply any required notices/source information based on its build.


## Optional official ZLG SDK (not redistributed)

The optional Windows x64 RX adapter uses user-supplied official ZLG CAN(FD) SDK declarations (2025-08-06 x64 package). Factory DLLs, import libraries, headers, configuration files and installers are not included in this project or release package. Obtain them from the manufacturer: https://www.zlg.cn/can/down/down/id/223.html. The separately obtained package includes its own copyright/redistribution/disclaimer conditions; follow that license and Microsoft's runtime license. No manufacturer endorsement is implied.

## Separate portable Windows package

If a successful Windows CI run provides the separate portable artifact, its payload includes the allowlisted Qt 6.8.3 shared DLLs, qwindows and Qt Base Schannel TLS plugins (unmodified), the release Microsoft runtime redistributables selected from the actual MSVC 2022 build instance, exact corresponding Qt Base and Serial Port source archives, full module license texts and accompanying notices. See [PORTABLE-THIRD-PARTY-NOTICES.md](PORTABLE-THIRD-PARTY-NOTICES.md). These obligations apply separately from the MIT project source; vendor files remain excluded. The EXE-only artifact stays unchanged.
