# Notices for the RadarDesk Windows portable distribution

RadarDesk's original code is distributed under the MIT license in LICENSE. The other components below are **not** relicensed under MIT.

## Qt 6.8.3 (LGPLv3 distribution)

This application dynamically links to Qt Core, Gui, Widgets, Network and Serial Port. The native Windows platform plugin and Schannel TLS backend are part of Qt Base; no OpenSSL runtime is bundled. The corresponding Qt 6.8.3 official binaries are copied without modifying their bytes. See BUILD-INFO.txt and SHA256SUMS.txt. Qt Copyright (C) The Qt Company Ltd. and contributors; Qt and its third-party components retain their own copyrights and licenses. Qt is not affiliated with or endorsing RadarDesk.

**This distribution includes Qt under the GNU Lesser General Public License, version 3 (LGPLv3).** Full accompanying LGPLv3, GPLv3 and the other module-license texts are in licenses/qt-notices/qtbase/LICENSES/ and licenses/qt-notices/qtserialport/LICENSES/. In particular, read LGPL-3.0-only.txt and GPL-3.0-only.txt. The two exact, complete, unmodified corresponding source archives distributed with this package are:

- licenses/qt-source/qtbase-everywhere-src-6.8.3.tar.xz
- licenses/qt-source/qtserialport-everywhere-src-6.8.3.tar.xz

Each archive includes its module's source, building/configuration files, third-party source, copyright, license and attribution files. The licenses/qt-notices/ directory also surfaces module licenses, attribution metadata and legal text from those archives; the full original directories and files referenced by their attribution records are in the archives themselves. Preserve these materials if redistributing. Module origin is the [Qt 6.8.3 official source archive](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/). The full matching source **is in the ZIP**, not dependent on that link remaining accessible.

You have the rights granted by the LGPL, including modifying Qt and reverse engineering the application for debugging those modifications. The distribution uses shared DLLs, not a static Qt link, integrity restriction or mandatory relink tool. To replace Qt, close RadarDesk, copy the package into a separate test directory, build or obtain an ABI-compatible Qt Base and Qt Serial Port set (Windows x64, MSVC 2022) from the supplied sources, and replace the adjacent Qt DLLs, platforms/qwindows.dll and tls/qschannelbackend.dll with the matching modified set. qt.conf points to this directory and RadarDesk does not enforce Qt DLL hashes at runtime. Keep the original package for rollback. The GPL/LGPL license texts explain your rights and obligations. The exact application source commit is identified in BUILD-INFO.txt and its source URL; the MIT license also permits modifying and rebuilding the application against compatible replacement Qt libraries. Ordinary ABI compatibility requirements still apply.

## Microsoft Visual C++ Redistributable

The included Microsoft-signed release runtime DLLs are selected only from the actual build instance's VC/Redist/MSVC/<version>/x64/Microsoft.VC143.CRT directory, from the files listed as redistributable for Visual Studio 2022. They are unmodified, not open-source code from this project, and not covered by the project's MIT or Qt's LGPL licenses. Copyright (C) Microsoft Corporation. All rights reserved. Exact file versions and copyright metadata appear in BUILD-INFO.txt.

Microsoft's [Visual Studio 2022 redistributable list](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution) and [Visual C++ redistribution information](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files?view=msvc-170) govern the runtime distribution under the applicable Microsoft Visual Studio license terms. No independent redistribution rights to Microsoft's files or other Microsoft components are granted here. Microsoft and Visual Studio are trademarks of Microsoft; no endorsement is implied. The package does not contain Windows system DLLs, a compiler, development SDK, or a redistributable installer.

For other project dependency information, see THIRD_PARTY_NOTICES.md.

## ZLG USBCANFD-200U

The adjacent zlgcan.dll, the single 200U device plugin, its original selector and its 200U property/locale files are unmodified from the audited 2025-08-06 Win64 SDK release. See [original bilingual license](licenses/zlg/zlgcan%20License.txt) and [source, file hashes and prerequisites](licenses/zlg/README.md). These are not MIT, Qt or Microsoft components. No vendor endorsement is implied. The package does not include the ZLG USB driver, ZCANPRO, ZXDoc, firmware, or Microsoft VC++ 2013 x64 system redistributable.
