// SPDX-License-Identifier: MIT
#include "session_catalog.h"
#include "core/asc_import.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStorageInfo>
#include <algorithm>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rd {
namespace {
constexpr qint64 HeaderLimit = 128 * 1024;
constexpr qint64 TailLimit = 128 * 1024;
constexpr qint64 ConfigLimit = 64 * 1024;
bool fail(QString *error, const QString &message) {
    if (error)
        *error = message;
    return false;
}
QString pathKey(QString p) {
    p = QDir::cleanPath(QDir::fromNativeSeparators(p));
#ifdef Q_OS_WIN
    return p.toCaseFolded();
#else
    return p;
#endif
}
bool safeLexical(const QString &input, QString *normalized, QString *error) {
    if (input.isEmpty() || input.size() > 4096 || input != input.trimmed())
        return fail(error, QStringLiteral("路径为空、过长或含首尾空白。"));
    for (const auto c : input)
        if (c.category() == QChar::Other_Control)
            return fail(error, QStringLiteral("路径含控制字符。"));
    const QString native = QDir::fromNativeSeparators(input);
    if (!QDir::isAbsolutePath(native) || native.startsWith("//") || native.startsWith(":/") ||
        native.contains("://"))
        return fail(error, QStringLiteral("仅允许明确选择的本地绝对文件路径，不支持网络/设备路径。"));
    const auto parts = native.split('/', Qt::SkipEmptyParts);
    if (parts.contains("..") || parts.contains("."))
        return fail(error, QStringLiteral("路径不允许相对跳转组件。"));
#ifdef Q_OS_WIN
    static const QRegularExpression drive("^[A-Za-z]:/");
    static const QRegularExpression reserved("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",
                                             QRegularExpression::CaseInsensitiveOption);
    if (!drive.match(native).hasMatch() || native.mid(2).contains(':'))
        return fail(error, QStringLiteral("拒绝设备、UNC 或 NTFS 数据流路径。"));
    for (int i = 1; i < parts.size(); ++i)
        if (reserved.match(parts[i]).hasMatch() || parts[i].endsWith('.') || parts[i].endsWith(' '))
            return fail(error, QStringLiteral("拒绝保留设备名或歧义路径。"));
    const auto root = QDir::toNativeSeparators(native.left(3));
    const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK)
        return fail(error, QStringLiteral("不支持网络或未知驱动器。"));
#else
    if (native.contains(':') || native.startsWith("/dev/") || native == "/dev" ||
        native.startsWith("/proc/") || native == "/proc" || native.startsWith("/sys/") || native == "/sys" ||
        native.startsWith("/run/") || native == "/run")
        return fail(error, QStringLiteral("拒绝设备、虚拟文件系统或 URI 路径。"));
#endif
    *normalized = QDir::cleanPath(native);
    return true;
}
bool noSymlinkAncestors(const QString &path, QString *error) {
    QString cursor = path;
    for (int i = 0; i < 256; ++i) {
        const QFileInfo fi(cursor);
        if (fi.isSymLink()
#if QT_VERSION >= QT_VERSION_CHECK(6, 2, 0) && defined(Q_OS_WIN)
            || fi.isJunction()
#endif
        )
            return fail(error, QStringLiteral("拒绝符号链接或目录联接：%1").arg(cursor));
        const auto parent = QDir::cleanPath(fi.absolutePath());
        if (parent == cursor)
            return true;
        cursor = parent;
    }
    return fail(error, QStringLiteral("目录层级超出安全限制。"));
}
bool localStorage(const QString &path, QString *error) {
    const QStorageInfo info(path);
    if (!info.isValid() || !info.isReady())
        return fail(error, QStringLiteral("本地卷不可访问。"));
    const auto fs = info.fileSystemType().toLower();
    if (fs == "nfs" || fs.startsWith("nfs") || fs == "cifs" || fs == "smbfs" || fs == "smb3" || fs == "9p" ||
        fs == "afs" || fs == "ceph" || fs == "davfs" || fs == "sshfs" || fs.startsWith("fuse"))
        return fail(error, QStringLiteral("不扫描网络或远程挂载卷。"));
    return true;
}
bool safeExisting(const QString &input, bool folder, QString *normalized, QString *error) {
    QString p;
    if (!safeLexical(input, &p, error) || !noSymlinkAncestors(p, error))
        return false;
    const QFileInfo fi(p);
    if (!fi.exists() || (folder ? !fi.isDir() : !fi.isFile()))
        return fail(error, folder ? QStringLiteral("目录不存在或不是普通目录。")
                                  : QStringLiteral("文件不存在或不是普通文件。"));
    if (!localStorage(folder ? p : fi.absolutePath(), error))
        return false;
    *normalized = p;
    return true;
}
bool parseUint(const QJsonValue &v, std::optional<quint64> *out, bool required) {
    if (v.isUndefined() && !required) {
        out->reset();
        return true;
    }
    if (!v.isString())
        return false;
    const auto s = v.toString();
    if (s.isEmpty() || s.size() > 20)
        return false;
    for (auto c : s)
        if (c < '0' || c > '9')
            return false;
    bool ok = false;
    auto n = s.toULongLong(&ok);
    if (ok)
        *out = n;
    return ok;
}
QString smallMetadata(const QJsonValue &v) {
    if (!v.isString())
        return {};
    QString value = v.toString();
    for (auto &c : value)
        if (QChar(c).category() == QChar::Other_Control)
            c = ' ';
    return value.trimmed().left(180);
}
QString firstMetadata(const QJsonObject &c, const QStringList &keys) {
    for (const auto &k : keys) {
        const auto s = smallMetadata(c.value(k));
        if (!s.isEmpty())
            return s;
    }
    return {};
}
} // namespace
QString sessionStatusText(const SessionInfo &s) {
    if (s.canAttemptReplay() && !s.replayFailure.isEmpty()) {
        if (s.recoveredPrefix)
            return QStringLiteral("恢复前缀 · 上次失败，可重试");
        if (s.status == SessionStatus::Legacy)
            return QStringLiteral("旧格式 · 上次失败，可重试");
        return QStringLiteral("上次回放失败 · 可重试");
    }
    switch (s.status) {
    case SessionStatus::FooterPresent:
        if (s.recoveredPrefix)
            return s.replayOpened ? QStringLiteral("恢复前缀 · 曾打开") : QStringLiteral("恢复前缀 · 未校验");
        return s.replayOpened ? QStringLiteral("曾成功回放 · 摘要一致") : QStringLiteral("有完整尾部 · 未校验");
    case SessionStatus::ExternalAsc:
        return s.replayOpened ? QStringLiteral("ASC · 曾只读打开") : QStringLiteral("ASC · 内容待校验");
    case SessionStatus::Legacy:
        return s.replayOpened ? QStringLiteral("旧格式 · 曾打开") : QStringLiteral("旧格式 · 无 SHA 尾部");
    case SessionStatus::Incomplete:
        return QStringLiteral("未完成 / 缺尾");
    case SessionStatus::Invalid:
        return QStringLiteral("格式异常");
    case SessionStatus::LimitExceeded:
        return QStringLiteral("超出限制");
    case SessionStatus::Unavailable:
        return QStringLiteral("不可访问");
    }
    return QStringLiteral("未知");
}
QString sessionBytesText(qint64 n) {
    if (n < 1024)
        return QStringLiteral("%1 B").arg(n);
    if (n < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(double(n) / 1024, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(double(n) / (1024 * 1024), 0, 'f', 2);
}
bool sessionMatches(const SessionInfo &s, const QString &query) {
    const auto terms = query.simplified().split(' ', Qt::SkipEmptyParts);
    const QString hay = QStringList{s.path,
                                    s.project,
                                    s.workspace,
                                    s.source,
                                    s.canMode,
                                    s.metadataKind,
                                    QString::number(s.schema),
                                    sessionStatusText(s),
                                    s.createdUtc.toString(Qt::ISODate),
                                    s.reason,
                                    s.replayFailure}
                            .join(' ');
    for (const auto &term : terms)
        if (!hay.contains(term, Qt::CaseInsensitive))
            return false;
    return true;
}
bool SessionCatalog::validateNewTracePath(const QString &input, QString *normalized, QString *error) {
    if (error)
        error->clear();
    QString p;
    if (!safeLexical(input, &p, error) || !noSymlinkAncestors(p, error))
        return false;
    QFileInfo fi(p);
    if (fi.exists() || fi.isSymLink())
        return fail(error, QStringLiteral("目标文件已存在，不覆盖。"));
    if (fi.suffix().compare("jsonl", Qt::CaseInsensitive) != 0)
        return fail(error, QStringLiteral("请选择 .jsonl 会话文件。"));
    QString parent;
    if (!safeExisting(fi.absolutePath(), true, &parent, error))
        return false;
    if (!QFileInfo(parent).isWritable())
        return fail(error, QStringLiteral("目标目录不可写。"));
    if (normalized)
        *normalized = p;
    return true;
}
SessionInfo SessionCatalog::inspect(const QString &input) {
    SessionInfo s;
    s.path = input;
    QString p, error;
    if (!safeExisting(input, false, &p, &error)) {
        s.reason = error;
        return s;
    }
    s.path = p;
    const QFileInfo fi(p);
    s.bytes = fi.size();
    s.modifiedUtc = fi.lastModified().toUTC();
    const auto status = [&](SessionStatus type, const QString &reason) {
        s.status = type;
        s.reason = reason;
        return s;
    };
    if (fi.suffix().compare("asc", Qt::CaseInsensitive) == 0) {
        s.source = QStringLiteral("外部 ASC");
        s.canMode = QStringLiteral("只读导入");
        s.metadataKind = "ASC";
        if (!s.bytes || s.bytes > asc::MaxBytes)
            return status(SessionStatus::LimitExceeded,
                          QStringLiteral("外部 ASC 需为非空文件，且不超过 16 MiB。"));
        return status(SessionStatus::ExternalAsc,
                      asc::scopeText() +
                          QStringLiteral(" 格式识别仅按扩展名，打开才验证每一行；采集丢失未知。"));
    }
    if (s.bytes > MaxTraceBytes)
        return status(SessionStatus::LimitExceeded, QStringLiteral("超过当前回放 2 GiB 限额。"));
    QFile file(p);
    if (!file.open(QIODevice::ReadOnly))
        return status(SessionStatus::Unavailable, file.errorString());
    if (file.size() != s.bytes || !noSymlinkAncestors(p, &error))
        return status(SessionStatus::Unavailable, QStringLiteral("读取前文件已变化，请刷新。"));
    auto head = file.readLine(HeaderLimit + 1);
    if (!head.endsWith('\n')) {
        return status(head.size() >= HeaderLimit ? SessionStatus::LimitExceeded : SessionStatus::Incomplete,
                      QStringLiteral("首行缺失、截断或超过 128 KiB。"));
    }
    if (head.size() > HeaderLimit)
        return status(SessionStatus::LimitExceeded, QStringLiteral("首行超过 128 KiB。"));
    QJsonParseError pe;
    const auto doc = QJsonDocument::fromJson(head, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return status(SessionStatus::Invalid, QStringLiteral("会话头不是有效 JSON 对象。"));
    const auto h = doc.object();
    s.schema = h["schema"].toInt(-1);
    s.source = smallMetadata(h["source"]);
    s.canMode = smallMetadata(h["canMode"]);
    s.metadataKind = smallMetadata(h["metadataKind"]);
    const auto source = h["source"].toString(), canMode = h["canMode"].toString();
    if (h["type"].toString() != "radardesk" || (s.schema != 1 && s.schema != 2) ||
        !((source == "mock" && (canMode.isEmpty() || canMode == "mock")) ||
          (s.schema == 2 && source == "mixed" && (canMode == "mock" || canMode == "physical-rx" || canMode == "physical-active"))))
        return status(SessionStatus::Invalid, QStringLiteral("不是当前支持的 RadarDesk 会话格式。"));
    if (h.contains("config") &&
        (!h["config"].isObject() ||
         QJsonDocument(h["config"].toObject()).toJson(QJsonDocument::Compact).size() > ConfigLimit))
        return status(SessionStatus::Invalid, QStringLiteral("会话元数据类型异常或超过 64 KiB。"));
    const auto config = h["config"].toObject();
    s.faultWindow = s.schema == 2 && h.value("metadataKind").toString() == QLatin1String("fault-window");
    s.project = firstMetadata(config, {"project", "projectName", "projectTitle"});
    s.workspace = firstMetadata(config, {"workspace", "workspaceName"});
    if (s.metadataKind.isEmpty())
        s.metadataKind = smallMetadata(config["kind"]);
    s.recoveredPrefix = config.value("recovery").isObject() ||
                        s.metadataKind.contains("recover", Qt::CaseInsensitive) ||
                        smallMetadata(config["kind"]).contains("recover", Qt::CaseInsensitive);
    const auto created = h["createdUtc"].toString();
    s.createdUtc = QDateTime::fromString(created, Qt::ISODateWithMs);
    if (!s.createdUtc.isValid())
        s.createdUtc = QDateTime::fromString(created, Qt::ISODate);
    if (s.createdUtc.isValid())
        s.createdUtc = s.createdUtc.toUTC();
    const qint64 tailOffset = qMax(qint64(0), s.bytes - TailLimit);
    if (!file.seek(tailOffset))
        return status(SessionStatus::Unavailable, QStringLiteral("无法定位文件尾。"));
    const QByteArray tail = file.read(TailLimit);
    if (file.error() != QFileDevice::NoError || file.size() != s.bytes)
        return status(SessionStatus::Unavailable, QStringLiteral("读取期间文件变化或读取失败，请刷新。"));
    if (!tail.endsWith('\n'))
        return status(SessionStatus::Incomplete,
                      QStringLiteral("最后一条记录未完整结束，可能仍在录制或已截断。"));
    if (s.schema == 1)
        return status(SessionStatus::Legacy,
                      QStringLiteral("Schema 1 无完整性尾部；需实际回放解析，不能验证 SHA。"));
    const auto delim = tail.lastIndexOf('\n', tail.size() - 2);
    if (delim < 0 && tailOffset > 0)
        return status(SessionStatus::Incomplete, QStringLiteral("末条记录超出尾部读取范围或缺少尾部。"));
    const QByteArray last = tail.mid(delim + 1);
    const auto footerDoc = QJsonDocument::fromJson(last, &pe);
    if (pe.error != QJsonParseError::NoError || !footerDoc.isObject())
        return status(SessionStatus::Incomplete, QStringLiteral("最后一条 JSON 记录异常或缺少完整尾部。"));
    const auto foot = footerDoc.object();
    if (foot["type"].toString() != "footer")
        return status(SessionStatus::Incomplete,
                      QStringLiteral("Schema 2 缺少终止 footer；不能认定录制完整。"));
    static const QRegularExpression hash("^[0-9a-f]{64}$");
    s.checksum = foot["sha256"].toString();
    if (!hash.match(s.checksum).hasMatch() || !parseUint(foot["count"], &s.eventCount, true) ||
        !parseUint(foot["dropped"], &s.recordDropped, true) ||
        !parseUint(foot["ingressDropped"], &s.ingressDropped, false) ||
        !parseUint(foot["displayDropped"], &s.displayDropped, false) ||
        !parseUint(foot["externalCanDropped"], &s.externalCanDropped, false) ||
        (s.externalCanDropped && ((s.canMode != "physical-rx" && s.canMode != "physical-active") || !s.ingressDropped ||
                                  *s.externalCanDropped > *s.ingressDropped)))
        return status(SessionStatus::Invalid, QStringLiteral("footer 的计数或 SHA-256 字段格式不合法。"));
    if (s.eventCount && *s.eventCount > EventHub::ReplayMaxEvents)
        return status(SessionStatus::LimitExceeded,
                      QStringLiteral("footer 声明超过当前 5,000,000 条回放限额。"));
    if (s.faultWindow)
        s.faultSourceLoss = readFaultWindowLoss(config, s.canMode == "physical-rx" || s.canMode == "physical-active");
    return status(SessionStatus::FooterPresent,
                  s.recoveredPrefix
                      ? QStringLiteral("这是修复派生的原始数据前缀；原始会话损失与缺失范围未知。footer "
                                       "仅描述此派生文件，完整性须实际回放校验。")
                      : QStringLiteral("仅检查首行和尾部结构；声明计数及 SHA 内容尚未核对全部原始事件。"));
}
bool SessionCatalog::setDirectory(const QString &input, QString *error) {
    if (error)
        error->clear();
    if (input.isEmpty()) {
        m_directory.clear();
        refresh();
        return true;
    }
    QString dir;
    if (!safeExisting(input, true, &dir, error))
        return false;
    m_directory = dir;
    refresh();
    return true;
}
bool SessionCatalog::addSessionPath(const QString &input, QString *error) {
    if (!registerPath(input, error))
        return false;
    refresh();
    return true;
}
bool SessionCatalog::registerPath(const QString &input, QString *error) {
    if (error)
        error->clear();
    QString p;
    if (!safeExisting(input, false, &p, error))
        return false;
    if (QFileInfo(p).suffix().compare("jsonl", Qt::CaseInsensitive) != 0 &&
        QFileInfo(p).suffix().compare("asc", Qt::CaseInsensitive) != 0)
        return fail(error, QStringLiteral("请选择 .jsonl 或 .asc 会话文件。"));
    const QString key = pathKey(p);
    for (const auto &old : m_registered)
        if (pathKey(old) == key)
            return true;
    if (m_registered.size() >= MaxRegisteredSessions)
        return fail(error, QStringLiteral("当前显式登记会话已达 128 条。"));
    m_registered.insert(p);
    return true;
}
bool SessionCatalog::markValidated(const QString &input, const SessionInfo *before, Registration registration) {
    return recordAttempt(input, QString(), before, registration);
}
bool SessionCatalog::markReplayFailed(const QString &input, const QString &reason, const SessionInfo *before,
                                      Registration registration) {
    QString problem = reason;
    for (auto &c : problem)
        if (QChar(c).category() == QChar::Other_Control)
            c = ' ';
    problem = problem.simplified().left(400);
    if (problem.isEmpty())
        problem = QStringLiteral("回放打开未完成（具体原因未知）");
    return recordAttempt(input, problem, before, registration);
}
bool SessionCatalog::recordAttempt(const QString &input, const QString &failure, const SessionInfo *before,
                                   Registration registration) {
    // Registration only changes the explicit path set. The single refresh below
    // still re-inspects every visible file, including the selected one. A full
    // registration list need not prevent a result on an already visible row.
    if (registration == Registration::IncludePath)
        registerPath(input, nullptr);
    const auto s = inspect(input);
    const auto key = pathKey(s.path);
    // Never attach a completed attempt to a visibly different file summary.
    // Invalidate earlier evidence even if the replacement is unavailable.
    m_attempts.remove(key);
    if (before && (pathKey(before->path) != key || !before->canAttemptReplay() ||
                   before->bytes != s.bytes || before->modifiedUtc != s.modifiedUtc ||
                   before->schema != s.schema || before->checksum != s.checksum)) {
        refresh();
        return false;
    }
    if (!s.canAttemptReplay()) {
        refresh();
        return false;
    }
    m_attempts.insert(key, AttemptEvidence{s.bytes, s.modifiedUtc, s.checksum, s.schema, failure});
    refresh();
    return m_attempts.contains(key);
}
void SessionCatalog::refresh() {
    m_rows.clear();
    m_truncated = false;
    m_scanNotice.clear();
    QHash<QString, QString> paths;
    for (const auto &p : m_registered)
        paths.insert(pathKey(p), p);
    if (!m_directory.isEmpty()) {
        QString dir, error;
        if (!safeExisting(m_directory, true, &dir, &error))
            m_scanNotice = error;
        else {
            QDirIterator it(dir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                            QDirIterator::NoIteratorFlags);
            int visited = 0, added = 0;
            while (visited < MaxDirectoryEntries && added < MaxDirectorySessions && it.hasNext()) {
                it.next();
                ++visited;
                const auto fi = it.fileInfo();
                if (fi.isSymLink() || !fi.isFile() ||
                    (fi.suffix().compare("jsonl", Qt::CaseInsensitive) != 0 &&
                     fi.suffix().compare("asc", Qt::CaseInsensitive) != 0))
                    continue;
                const auto p = fi.absoluteFilePath();
                paths.insert(pathKey(p), p);
                ++added;
            }
            if (it.hasNext()) {
                m_truncated = true;
                m_scanNotice = QStringLiteral(
                    "目录达到扫描边界（2048 个条目 / 256 个会话）；结果不是全量，可显式添加文件。");
            }
        }
    }
    for (const auto &p : paths) {
        auto s = inspect(p);
        const auto key = pathKey(p);
        const auto at = m_attempts.constFind(key);
        if (at != m_attempts.cend()) {
            if (s.canAttemptReplay() && s.bytes == at->bytes && s.modifiedUtc == at->modified &&
                s.schema == at->schema && s.checksum == at->checksum) {
                s.replayOpened = at->failure.isEmpty();
                s.replayFailure = at->failure;
            } else
                m_attempts.remove(key);
        }
        m_rows.push_back(s);
    }
    std::sort(m_rows.begin(), m_rows.end(), [](const SessionInfo &a, const SessionInfo &b) {
        const auto da = a.createdUtc.isValid() ? a.createdUtc : a.modifiedUtc;
        const auto db = b.createdUtc.isValid() ? b.createdUtc : b.modifiedUtc;
        if (da != db)
            return da > db;
        return a.path < b.path;
    });
    // Keep attempt evidence bounded to visible/explicitly registered paths only.
    for (auto i = m_attempts.begin(); i != m_attempts.end();)
        if (!paths.contains(i.key()))
            i = m_attempts.erase(i);
        else
            ++i;
}
QVector<SessionInfo> SessionCatalog::search(const QString &q) const {
    QVector<SessionInfo> out;
    for (const auto &s : m_rows)
        if (sessionMatches(s, q))
            out.push_back(s);
    return out;
}
} // namespace rd
