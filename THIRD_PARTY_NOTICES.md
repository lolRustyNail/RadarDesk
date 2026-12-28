# Third-party components

RadarDesk's original project source is licensed under MIT. The application links to Qt modules; Qt is not relicensed by this project.

- Qt Core, Gui and Widgets; optionally Qt SerialPort; Windows x64 also uses Qt Network and the Qt Base Schannel TLS backend for the verified update check. Use these components under the license that accompanies the Qt version/distribution you install (open-source or commercial terms as applicable). [Qt licensing](https://www.qt.io/licensing/) · [Qt legal information](https://doc.qt.io/qt-6/licensing-in-qt.html).
- CMake, the C++ compiler, test tools and operating-system libraries are build/runtime dependencies under their own licenses, not bundled source.
- The DBC codec in dbc/ is original project code; the example database is synthetic.
- ZLG names identify interoperability only. An unmodified, allowlisted 200U subset is distributed under its own notice below. No firmware, driver or SDK manual is included. RadarDesk is not affiliated with ZLG or Vector.
- Do not add a vendor SDK or externally licensed database unless its redistribution terms have been checked and the required notices are retained.

The EXE-only CI artifact excludes Qt and Microsoft runtime DLLs, vendor SDKs, and installers. The optional local launcher uses a separately acquired matching Qt kit; a user-requested local windeployqt deployment is not itself a redistributable release. A separate binary release requires the publisher to comply with applicable Qt/OS dependency distribution terms and supply any required notices/source information based on its build.


## Official ZLG USBCANFD-200U subset

The four original Win64 compile-time headers and seven original runtime files come from the reviewed upstream CAN_lib.zip (x64 sample 2025-08-06). Their copyright, conditions and disclaimer apply independently of MIT. See the [source and SHA-256 inventory](third_party/zlg/200u-x64/README.md) and [original bilingual license](third_party/zlg/200u-x64/zlgcan%20License.txt). Binary setup/portable distributions retain that notice under licenses/zlg/; EXE-only artifacts include zlgcan License.txt and no vendor runtime files. No other ZLG model support or endorsement is implied. No Microsoft VC++ 2013 runtime, device driver, IDE or firmware is included; obtain required system prerequisites directly from their publishers.

## Separate portable Windows package

If a successful Windows CI run provides the separate portable artifact, its payload includes the allowlisted Qt 6.8.3 shared DLLs, qwindows and Qt Base Schannel TLS plugins (unmodified), the release Microsoft runtime redistributables selected from the actual MSVC 2022 build instance, exact corresponding Qt Base and Serial Port source archives, full module license texts and accompanying notices. See [PORTABLE-THIRD-PARTY-NOTICES.md](PORTABLE-THIRD-PARTY-NOTICES.md). These obligations apply separately from the MIT project source; only the stated 200U subset is included. The EXE-only artifact stays unchanged.
