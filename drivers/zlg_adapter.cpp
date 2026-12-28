// SPDX-License-Identifier: MIT
#include "drivers/can_rx_backend.h"
#include "drivers/zlg_rx_policy.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif
#include <QDir>
#include <QDirIterator>
#include <QSet>
#include <QStringDecoder>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

namespace rd::drivers {
namespace {
bool fail(QString *error, const QString &text) {
    if (error)
        *error = text;
    return false;
}
bool samePath(const QString &a, const QString &b) {
#ifdef Q_OS_WIN
    return QString::compare(QDir::cleanPath(a), QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
#else
    return QDir::cleanPath(a) == QDir::cleanPath(b);
#endif
}
bool explicitLocalPath(const QString &path) {
    const QString normalized = QDir::fromNativeSeparators(path);
    return QDir::isAbsolutePath(normalized) && !normalized.startsWith(QStringLiteral("//")) &&
           !normalized.startsWith(QStringLiteral(":"));
}
bool regularPath(const QFileInfo &i) {
    return i.isFile() && !i.isSymLink() && !i.canonicalFilePath().isEmpty() &&
           samePath(i.absoluteFilePath(), i.canonicalFilePath());
}
// The pinned zlgcan.dll references devices_property/candtu.ini. This is
// optional runtime data, distinct from the immutable dll_cfg.ini selector.
bool isRuntimeIni(const QFileInfo &info) {
    if (!regularPath(info)) return false;
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    // Accept an empty file or bounded text (including Windows UTF-16 INI
    // files). Never follow a path from this file, rewrite it or load it.
    constexpr qint64 maxBytes = 64 * 1024;
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxBytes) return false;
    const QByteArray bytes = file.read(maxBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() > maxBytes || bytes.startsWith("MZ")) return false;
    if (bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff")) {
        if (bytes.size() % 2 != 0) return false;
        QStringDecoder decode(QStringConverter::Utf16, QStringConverter::Flag::Stateless);
        const QString text = decode(bytes);
        if (decode.hasError()) return false;
        for (QChar ch : text) {
            const auto c = ch.unicode();
            if ((c < 0x20 && c != '\t' && c != '\r' && c != '\n') || c == 0x7f) return false;
        }
        return true;
    }
    // The vendor uses the Windows A/ANSI profile APIs as well. Preserve
    // high bytes in local code pages (e.g. GBK), without pretending that
    // every NUL-free control-byte stream is an ordinary INI text file.
    for (unsigned char c : bytes)
        if ((c < 0x20 && c != '\t' && c != '\r' && c != '\n') || c == 0x7f) return false;
    return true;
}
bool pe64(QFile &file, QString *error) {
    if (file.size() < 256 || file.size() > 128LL * 1024 * 1024)
        return fail(error, QStringLiteral("Invalid DLL file size"));
    const auto dos = file.read(64);
    if (dos.size() != 64 || dos.left(2) != "MZ")
        return fail(error, QStringLiteral("Missing DOS/PE header"));
    const quint32 offset = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(dos.constData() + 60));
    if (offset > quint64(file.size() - 26) || !file.seek(offset))
        return fail(error, QStringLiteral("Invalid PE header offset"));
    const auto pe = file.read(26);
    if (pe.size() != 26 || pe.left(4) != QByteArray("PE\0\0", 4))
        return fail(error, QStringLiteral("Missing PE signature"));
    const auto u = reinterpret_cast<const uchar *>(pe.constData());
    if (qFromLittleEndian<quint16>(u + 4) != 0x8664 || qFromLittleEndian<quint16>(u + 24) != 0x20B ||
        !(qFromLittleEndian<quint16>(u + 22) & 0x2000))
        return fail(error, QStringLiteral("DLL must be x64 PE32+"));
    return true;
}
bool fingerprint(const QString &path, const QByteArray &expected, bool dll, QString *error) {
    QFileInfo info(path);
    if (!regularPath(info))
        return fail(error, QStringLiteral("Missing or non-ordinary SDK file: ") + path);
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    if (dll && !pe64(file, error))
        return false;
    if (file.size() > 128LL * 1024 * 1024 || !file.seek(0))
        return fail(error, QStringLiteral("SDK file exceeds probe bounds"));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || hash.result().toHex() != expected)
        return fail(error, QStringLiteral("SDK fingerprint mismatch: ") + info.fileName());
    return true;
}
} // namespace
bool validateCanRxConfig(const CanRxConfig &config, QString *error) {
    if (error)
        error->clear();
    if (config.mode != CanBusMode::ListenOnly && config.mode != CanBusMode::ActiveBench)
        return fail(error, QStringLiteral("Invalid device operating mode"));
    const QFileInfo library(config.sdkLibraryPath);
    if (config.sdkLibraryPath.isEmpty() || !explicitLocalPath(config.sdkLibraryPath) ||
        library.fileName().compare(QStringLiteral("zlgcan.dll"), Qt::CaseInsensitive) != 0)
        return fail(error, QStringLiteral("Select an explicit absolute zlgcan.dll path"));
    if (config.deviceIndex > 31)
        return fail(error, QStringLiteral("Device index outside supported 0–31 range"));
    if (config.channels.isEmpty() || config.channels.size() > 2)
        return fail(error, QStringLiteral("Select one or two unique physical channels"));
    const QVector<quint32> arbitration{1000000, 800000, 500000, 250000, 125000, 100000, 50000};
    const QVector<quint32> data{5000000, 4000000, 2000000, 1000000, 800000, 500000, 250000, 125000, 100000};
    bool used[2] = {};
    for (const auto &ch : config.channels) {
        if (ch.index < 0 || ch.index > 1 || used[ch.index])
            return fail(error, QStringLiteral("Invalid or repeated physical channel"));
        used[ch.index] = true;
        if (!arbitration.contains(ch.arbitrationBps) || !data.contains(ch.dataBps))
            return fail(error, QStringLiteral("Baud rate not in verified USBCANFD-200U standard list"));
        if (ch.termination != RxTermination::Preserve && ch.termination != RxTermination::Enable &&
            ch.termination != RxTermination::Disable)
            return fail(error, QStringLiteral("Invalid termination selection"));
    }
    return true;
}
bool inspectZlgSdk(const QString &path, QString *detail, QString *error) {
    if (error)
        error->clear();
    if (detail)
        detail->clear();
    QFileInfo library(path);
    if (!explicitLocalPath(path) ||
        library.fileName().compare(QStringLiteral("zlgcan.dll"), Qt::CaseInsensitive) != 0)
        return fail(error, QStringLiteral("Select an absolute zlgcan.dll path"));
    const QDir root(library.absolutePath());
    // Exact privately inspected official x64 SDK, dated 2025-08-06.
    // Verify the relevant model plugin and selector/property files too; never execute on probe.
    if (!fingerprint(path, "ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c", true, error) ||
        !fingerprint(root.filePath("kerneldlls/USBCANFD.dll"),
                     "219c820ee17523431cc62157340d1002da760ece0ede8835458930526ba5bcc4", true, error) ||
        !fingerprint(root.filePath("kerneldlls/dll_cfg.ini"),
                     "2459fa27fbb5c3fab6b3134c798d2d2c8e8c6dc9ec5d1fd9d803799836205cfd", false, error) ||
        !fingerprint(root.filePath("kerneldlls/devices_property/usbcanfd-200u.xml"),
                     "e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94", false, error) ||
        !fingerprint(root.filePath("kerneldlls/devices_property/default/usbcanfd-200u.xml"),
                     "e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94", false, error) ||
        !fingerprint(root.filePath("kerneldlls/devices_property/device_locale_strings.xml"),
                     "63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b", false, error) ||
        !fingerprint(root.filePath("kerneldlls/devices_property/default/device_locale_strings.xml"),
                     "63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b", false, error))
        return false;
    if (detail)
        *detail = QStringLiteral("Verified official zlgcan_x64 (2025-08-06), x64 PE and 200U files; "
                                 "inspection only, no DLL executed");
    return true;
}
bool inspectZlgDeployment(const QString &path, QString *details, QString *error) {
    if (!inspectZlgSdk(path, details, error)) return false;
    // Keep the immutable 200U file list separate from optional local state.
    const QDir base(QFileInfo(path).absolutePath());
    const QSet<QString> allowed{
        QStringLiteral("kerneldlls/USBCANFD.dll"), QStringLiteral("kerneldlls/dll_cfg.ini"),
        QStringLiteral("kerneldlls/devices_property"), QStringLiteral("kerneldlls/devices_property/default"),
        QStringLiteral("kerneldlls/devices_property/usbcanfd-200u.xml"),
        QStringLiteral("kerneldlls/devices_property/default/usbcanfd-200u.xml"),
        QStringLiteral("kerneldlls/devices_property/device_locale_strings.xml"),
        QStringLiteral("kerneldlls/devices_property/default/device_locale_strings.xml")
    };
    const QFileInfo kernelRoot(base.filePath(QStringLiteral("kerneldlls")));
    if (kernelRoot.isSymLink() || !samePath(kernelRoot.absoluteFilePath(), kernelRoot.canonicalFilePath()))
        return fail(error, QStringLiteral("Unexpected 200U plugin directory link"));
    QDirIterator entries(kernelRoot.absoluteFilePath(), QDir::AllEntries | QDir::Hidden | QDir::System |
                         QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        const QString entry=entries.next();
        const QFileInfo &info=entries.fileInfo();
        const QString relative = base.relativeFilePath(entry);
        if (relative == QStringLiteral("kerneldlls/devices_property/candtu.ini")) {
            if (!isRuntimeIni(info))
                return fail(error, QStringLiteral("Invalid 200U runtime file: ") + relative);
            continue;
        }
        if (info.isSymLink() || !samePath(info.absoluteFilePath(), info.canonicalFilePath()) ||
            !allowed.contains(relative))
            return fail(error, QStringLiteral("Unexpected file or directory in 200U deployment: ") + relative);
    }
    return true;
}
QString bundledZlgLibraryPath() {
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("zlgcan.dll"));
}
bool prepareZlgWorkingDirectory() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString canonical = QDir(appDir).canonicalPath();
    return explicitLocalPath(appDir) && !canonical.isEmpty() && samePath(appDir, canonical) &&
           QDir::setCurrent(canonical) && inspectZlgWorkingDirectory();
}
bool inspectZlgWorkingDirectory(QString *error) {
    if (error) error->clear();
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString canonical = QDir(appDir).canonicalPath();
    if (!explicitLocalPath(appDir) || canonical.isEmpty() || !samePath(appDir,canonical) ||
        !samePath(QDir::current().canonicalPath(),canonical))
        return fail(error,QStringLiteral("工作目录不等于已核验的程序目录。请从完整安装或便携目录重新启动 RadarDesk；不会搜索其他目录。"));
    return true;
}

bool inspectZlgSystemRuntime(QString *error) {
    if (error) error->clear();
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    // File evidence only: never execute vendor code or load a CRT during discovery.
    // GetSystemDirectoryW is not a user-controlled process environment variable.
    wchar_t path[MAX_PATH + 1] = {};
    const UINT length = GetSystemDirectoryW(path, MAX_PATH + 1);
    if (!length || length > MAX_PATH)
        return fail(error, QStringLiteral("无法检查 Windows 系统运行库目录。"));
    const QDir system(QString::fromWCharArray(path, int(length)));
    for (const QString &name : {QStringLiteral("msvcr120.dll"), QStringLiteral("msvcp120.dll")}) {
        QFile file(system.filePath(name));
        QString ignored;
        if (!file.open(QIODevice::ReadOnly) || !pe64(file, &ignored))
            return fail(error, QStringLiteral("缺少或不匹配微软 Visual C++ 2013 x64 运行库（%1）。请从微软官网安装 x64 版，然后重新检查。").arg(name));
    }
    return true;
#else
    return fail(error, QStringLiteral("真实 ZLG 200U 接入需要 Windows x64。"));
#endif
}
bool zlgBackendBuilt() {
#if defined(RADARDESK_HAVE_ZLG_RX) && defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return true;
#else
    return false;
#endif
}
QString zlgBackendBuildStatus() {
    return zlgBackendBuilt()
               ? QStringLiteral(
                     "Win64 ZLG listen-only / ActiveBench SDK boundary built; physical device not verified")
               : QStringLiteral(
                     "ZLG RX backend unavailable in this build; file-only probe available; Mock is separate");
}
std::unique_ptr<ICanRxBackend> createZlgRxBackend() {
#if defined(RADARDESK_HAVE_ZLG_RX) && defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return zlg::makeRxPolicy(zlg::makeWindowsCalls());
#else
    return nullptr;
#endif
}
} // namespace rd::drivers
