// SPDX-License-Identifier: MIT
#include "dbc/dbc.h"
#include <QStringDecoder>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <string>
#else
#include <iconv.h>
#endif
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QHash>
#include <QCryptographicHash>
#include <cmath>
#include <algorithm>

namespace rd {
namespace {
bool fail(QString *e, const QString &msg) {
    if (e)
        *e = msg;
    return false;
}
// DBC files have no mandatory charset field. Only try legacy Chinese text
// when there is no explicit BOM and strict UTF-8 decoding failed.
bool decodeGb18030(QByteArray &data, QString &text) {
#ifdef Q_OS_WIN
    constexpr UINT gb18030 = 54936;
    const int size = int(data.size()); // bounded by the 16 MiB file limit
    const int count = MultiByteToWideChar(gb18030, MB_ERR_INVALID_CHARS, data.constData(), size, nullptr, 0);
    if (count <= 0)
        return false;
    std::wstring decoded(count, L'\0');
    if (MultiByteToWideChar(gb18030, MB_ERR_INVALID_CHARS, data.constData(), size, decoded.data(), count) != count)
        return false;
    text = QString::fromStdWString(decoded);
    return true;
#else
    // GB18030 needs at most two UTF-8 output bytes per input byte.
    QByteArray utf8(data.size() * 2, Qt::Uninitialized);
    char *src = data.data(), *dst = utf8.data();
    size_t remaining = data.size(), available = utf8.size();
    iconv_t codec = iconv_open("UTF-8", "GB18030");
    if (codec == (iconv_t)-1)
        return false;
    const auto result = iconv(codec, &src, &remaining, &dst, &available);
    iconv_close(codec);
    if (result != 0 || remaining != 0)
        return false;
    text = QString::fromUtf8(utf8.constData(), dst - utf8.constData());
    return true;
#endif
}
bool legalLen(int len) {
    return (len >= 0 && len <= 8) || len == 12 || len == 16 || len == 20 || len == 24 || len == 32 ||
           len == 48 || len == 64;
}
void block(DbcMessage &m, const QString &issue, bool blockDecode = true) {
    m.sendable = false;
    if (blockDecode)
        m.decodable = false;
    if (m.issue.size() < 4096 && !m.issue.contains(issue))
        m.issue += (m.issue.isEmpty() ? QString() : QStringLiteral("; ")) + issue;
}
bool unpackId(quint64 raw, quint32 &id, bool &ext) {
    ext = (raw & 0x80000000ULL) != 0;
    if (raw > 0xffffffffULL || (ext && (raw & 0x60000000ULL)))
        return false;
    id = quint32(raw & 0x1fffffffULL);
    return ext ? true : raw <= 0x7ff;
}
// Positions ordered from least significant to most significant for both layouts.
// DBC Motorola start bit is the MSB; cross-byte transition from bit 0 to bit 15.
QVector<int> positions(const DbcSignal &f, int len) {
    QVector<int> bits;
    if (!legalLen(len) || f.bitLength < 1 || f.bitLength > 53 || f.startBit < 0 || f.startBit >= len * 8)
        return bits;
    int p = f.startBit;
    for (int i = 0; i < f.bitLength; ++i) {
        if (p < 0 || p >= len * 8)
            return {};
        bits.push_back(p);
        if (f.intel)
            ++p;
        else
            p = (p % 8 == 0 ? p + 15 : p - 1);
    }
    if (!f.intel)
        std::reverse(bits.begin(), bits.end());
    return bits;
}
bool parseBranch(const QString &mux, qint64 &branch) {
    if (mux.size() < 2 || mux[0] != 'm')
        return false;
    for (int i = 1; i < mux.size(); ++i)
        if (mux[i] < '0' || mux[i] > '9')
            return false;
    bool ok = false;
    branch = mux.mid(1).toLongLong(&ok);
    return ok && branch >= 0;
}
// Use the same forward conversion for RX, mux/enum validation and the
// exact fallback below. IEEE doubles cannot distinguish all scaled codes.
double physicalValue(const DbcSignal &f, qint64 raw) {
    return double(raw) * f.factor + f.offset;
}
bool physicalToRaw(const DbcSignal &f, double physical, qint64 &raw, QString *e) {
    if (f.bitLength < 1 || f.bitLength > 53 || !std::isfinite(f.factor) || f.factor == 0 ||
        !std::isfinite(f.offset))
        return fail(e, "invalid signal definition: " + f.name);
    if (!std::isfinite(physical) || physical < f.minimum || physical > f.maximum)
        return fail(e, "physical range: " + f.name);
    const auto lo = f.isSigned ? -(qint64(1) << (f.bitLength - 1)) : qint64(0);
    const auto hi = (qint64(1) << (f.isSigned ? f.bitLength - 1 : f.bitLength)) - 1;
    const auto accept = [&](qint64 candidate) {
        const auto y = physicalValue(f, candidate);
        // Forward conversion is monotone for one finite nonzero factor.
        // Hence equal neighbours are necessary and sufficient for ambiguity.
        if ((candidate > lo && physicalValue(f, candidate - 1) == y) ||
            (candidate < hi && physicalValue(f, candidate + 1) == y))
            return fail(e, "ambiguous engineering value: " + f.name);
        if (!f.choices.isEmpty() && !f.choices.contains(candidate))
            return fail(e, "unknown enum: " + f.name);
        raw = candidate;
        return true;
    };
    const double q = (physical - f.offset) / f.factor, r = std::round(q);
    const bool inRange = std::isfinite(r) && r >= double(lo) && r <= double(hi);
    if (inRange && physicalValue(f, qint64(r)) == physical)
        return accept(qint64(r));

    // The inverse estimate may lose low bits, especially for 32–53 bit
    // fields or large offsets. Never enlarge the raw tolerance or simply
    // clamp/round: find an exact forward value in a bounded (<=53 steps)
    // integer lower-bound search. Negative factors reverse the ordering.
    qint64 left = lo, right = hi;
    while (left < right) {
        const qint64 mid = left + (right - left) / 2;
        const double value = physicalValue(f, mid);
        if (f.factor > 0 ? value < physical : value > physical)
            left = mid + 1;
        else
            right = mid;
    }
    if (physicalValue(f, left) == physical)
        return accept(left);
    // Keep the documented narrow legacy decimal tolerance (e.g. literal
    // 0.3 vs 3 * 0.1). Also test the forward difference: a rounded inverse
    // that lost its low bits is not evidence of proximity to a grid point.
    if (inRange && std::abs(q - r) <= 1e-7 &&
        std::abs(physicalValue(f, qint64(r)) - physical) <= std::abs(f.factor) * 1e-7)
        return accept(qint64(r));
    return fail(e, inRange ? "not representable without explicit quantization: " + f.name
                           : "raw bit range: " + f.name);
}
const DbcSignal *selector(const DbcMessage &m) {
    for (const auto &f : m.fields)
        if (f.mux == "M")
            return &f;
    return nullptr;
}
bool activeNames(const DbcMessage &m, qint64 selection, QStringList &names, QString *e) {
    bool matched = false, hasBranches = false;
    for (const auto &f : m.fields) {
        if (f.mux.isEmpty() || f.mux == "M")
            names.push_back(f.name);
        else {
            qint64 branch = 0;
            if (!parseBranch(f.mux, branch))
                return fail(e, "unsupported multiplex definition: " + f.name);
            hasBranches = true;
            if (selection == branch) {
                matched = true;
                names.push_back(f.name);
            }
        }
    }
    if (hasBranches && !matched)
        return fail(e, QString("undefined multiplexer raw branch %1").arg(selection));
    return true;
}
qint64 readRaw(const DbcMessage &m, const DbcSignal &f, const QByteArray &data) {
    const auto bits = positions(f, m.length);
    quint64 u = 0;
    for (int i = 0; i < bits.size(); ++i) {
        int p = bits[i];
        if ((quint8(data[p / 8]) >> (p % 8)) & 1)
            u |= quint64(1) << i;
    }
    qint64 v = qint64(u);
    if (f.isSigned && (u & (quint64(1) << (f.bitLength - 1))))
        v -= qint64(1) << f.bitLength;
    return v;
}
void validate(DbcMessage &m) {
    if (m.id > (m.extended ? 0x1fffffffU : 0x7ffU))
        block(m, "CAN ID exceeds selected format");
    if (!legalLen(m.length))
        block(m, "unsupported CAN/FD payload length");
    if (m.fields.empty() && m.length > 0)
        block(m, "no explicit DBC field definitions");
    if (m.fields.size() > 512) {
        block(m, "too many signal definitions");
        return;
    }
    int selectorCount = 0;
    const DbcSignal *sel = nullptr;
    for (const auto &f : m.fields)
        if (f.mux == "M") {
            ++selectorCount;
            sel = &f;
        }
    if (selectorCount > 1)
        block(m, "multiple multiplex selectors unsupported");
    if (sel && sel->isSigned)
        block(m, "signed multiplex selector unsupported");
    QSet<int> commonBits;
    QHash<qint64, QSet<int>> branchBits;
    QSet<QString> names;
    for (const auto &f : m.fields) {
        if (names.contains(f.name))
            block(m, "duplicate signal " + f.name);
        names.insert(f.name);
        const bool common = f.mux.isEmpty() || f.mux == "M";
        qint64 branch = 0;
        bool validBranch = common || parseBranch(f.mux, branch);
        if (!validBranch)
            block(m, "extended or malformed multiplex syntax: " + f.name);
        if (!common) {
            if (!sel)
                block(m, "branch without selector: " + f.name);
            else if (sel->bitLength < 1 || sel->bitLength > 53 || branch >= (qint64(1) << sel->bitLength))
                block(m, "branch outside selector bit range: " + f.name);
            else {
                qint64 verify = 0;
                const double physical = physicalValue(*sel, branch);
                if (!physicalToRaw(*sel, physical, verify, nullptr) || verify != branch)
                    block(m, "branch not representable by selector: " + f.name);
            }
        }
        if (!std::isfinite(f.factor) || f.factor == 0 || !std::isfinite(f.offset) ||
            !std::isfinite(f.minimum) || !std::isfinite(f.maximum) || f.minimum > f.maximum)
            block(m, "invalid physical range/factor: " + f.name);
        auto bits = positions(f, m.length);
        if (bits.isEmpty())
            block(m, "unsupported signal width/position: " + f.name);
        if (common) {
            for (int p : bits) {
                if (commonBits.contains(p))
                    block(m, "overlap at " + f.name);
                commonBits.insert(p);
            }
        } else if (validBranch) {
            auto &occupied = branchBits[branch];
            for (int p : bits) {
                if (occupied.contains(p))
                    block(m, "overlap in same branch at " + f.name);
                occupied.insert(p);
            }
        }
        QString n = f.name.toLower();
        n.remove('_');
        if (n.contains("crc") || n.contains("checksum") || n.contains("e2e") || n.contains("counter") ||
            n.contains("alivecnt") || n.contains("alivecount") || n.contains("rollingcnt") ||
            n.contains("rollingcount") || n == "alive")
            block(m, "protocol-owned field needs a verified TX project plugin: " + f.name, false);
        const qint64 mn =
            f.bitLength > 0 && f.bitLength <= 53 && f.isSigned ? -(qint64(1) << (f.bitLength - 1)) : 0;
        const qint64 mx = f.bitLength > 0 && f.bitLength <= 53
                              ? ((qint64(1) << (f.isSigned ? f.bitLength - 1 : f.bitLength)) - 1)
                              : 0;
        for (auto i = f.choices.cbegin(); i != f.choices.cend(); ++i) {
            if (i.key() < mn || i.key() > mx) {
                block(m, "enum outside raw field: " + f.name);
                continue;
            }
            qint64 verify = 0;
            const double physical = physicalValue(f, i.key());
            if (!physicalToRaw(f, physical, verify, nullptr) || verify != i.key())
                block(m, "enum not uniquely representable as a physical value: " + f.name, false);
        }
    }
    for (auto it = branchBits.cbegin(); it != branchBits.cend(); ++it)
        for (int p : it.value())
            if (commonBits.contains(p))
                block(m, QString("branch %1 overlaps common signal or selector").arg(it.key()));
}
} // namespace
bool DbcDatabase::loadFile(const QString &path, QString *e) {
    // Saved project data is untrusted. Do not open explicit UNC/device/URL paths
    // or pipes as a side effect of loading a DBC mapping.
    QString normalized = path;
    normalized.replace('\\', '/');
    if (normalized.isEmpty() || normalized.startsWith("//") || normalized.startsWith(":/") ||
        normalized.contains("://") || normalized.contains(QChar(0)))
        return fail(e, "DBC must be an ordinary local file; copy network resources locally first");
    if (!QFileInfo(path).isFile())
        return fail(e, "DBC path is not a regular file");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return fail(e, f.errorString());
    if (f.size() > 16 * 1024 * 1024)
        return fail(e, "DBC larger than 16 MiB limit");
    QByteArray data = f.read(16 * 1024 * 1024 + 1);
    if (data.size() > 16 * 1024 * 1024)
        return fail(e, "DBC larger than 16 MiB limit");
    const bool utf16 = data.startsWith(QByteArray::fromHex("FFFE")) ||
                       data.startsWith(QByteArray::fromHex("FEFF"));
    const bool utf8Bom = data.startsWith(QByteArray::fromHex("EFBBBF"));
    QStringDecoder decoder(utf16 ? QStringDecoder::Utf16 : QStringDecoder::Utf8,
                           QStringDecoder::Flag::Stateless);
    QString text = decoder(data);
    const bool legacy = decoder.hasError();
    if ((legacy && (utf16 || utf8Bom || !decodeGb18030(data, text))) || text.contains(QChar::Null))
        return fail(e, QStringLiteral("无法识别 DBC 编码或文件已损坏。请检查原文件，或另存为 UTF-8 后重试。"));
    if (!loadText(text, e))
        return false;
    if (legacy)
        warnings_.prepend(QStringLiteral("已按 GB18030（兼容 GBK）读取，请核对中文单位和枚举。"));
    return true;
}
bool DbcDatabase::loadText(const QString &text, QString *e) {
    if (e)
        e->clear();
    if (text.size() > 16 * 1024 * 1024)
        return fail(e, "DBC exceeds text size limit");
    QVector<DbcMessage> ms;
    QStringList warn;
    QHash<quint64, int> byId;
    // Number pattern accepts signs, decimals, scientific notation.
    const QString num = QStringLiteral("([-+]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE][-+]?[0-9]+)?)");
    const QRegularExpression bo(QStringLiteral(R"(^BO_\s+(\d+)\s+(\w+)\s*:\s*(\d+)\s+\S+\s*$)"));
    const QRegularExpression sg(
        QStringLiteral(R"(^SG_\s+(\w+)\s*(\w*)\s*:\s*(\d+)\|(\d+)@([01])([+-])\s*\(\s*)") + num +
        QStringLiteral(R"(\s*,\s*)") + num + QStringLiteral(R"(\s*\)\s*\[\s*)") + num +
        QStringLiteral(R"(\s*\|\s*)") + num + QStringLiteral(R"re(\s*\]\s*"([^"]*)"\s*.*$)re"));
    const QRegularExpression val(QStringLiteral(R"(^VAL_\s+(\d+)\s+(\w+)\s+(.*?)\s*;\s*$)"));
    const QRegularExpression valitem(QStringLiteral(R"re(\s*(-?\d+)\s+"((?:[^"\\]|\\.)*)"\s*)re"));
    const QRegularExpression extension(QStringLiteral(R"(^(SG_MUL_VAL_|SIG_VALTYPE_|SIG_GROUP_)\s+(\d+)\b)"));
    struct EnumLine {
        quint64 id;
        QString signal, entries;
    };
    QVector<EnumLine> enums;
    QVector<QPair<quint64, QString>> extensions;
    constexpr quint64 independentId = 0xc0000000ULL;
    bool hasIndependent = false, inIndependent = false;
    int cur = -1, lineNum = 0;
    for (int start = 0; start < text.size();) {
        int end = text.indexOf('\n', start);
        if (end < 0)
            end = text.size();
        if (++lineNum > 250000)
            return fail(e, "DBC line count limit exceeded");
        if (end - start > 128 * 1024)
            return fail(e, QString("line %1 exceeds 128 KiB limit").arg(lineNum));
        QString line = text.mid(start, end - start).trimmed();
        start = end + 1;
        if (lineNum == 1 && line.startsWith(QChar(0xfeff)))
            line.remove(0, 1);
        // Multiline quoted statements are outside this subset. Reject rather than
        // allowing embedded pseudo BO_/SG_ definitions to alter the database.
        bool quoted = false, escaped = false;
        for (QChar ch : line) {
            if (escaped) {
                escaped = false;
                continue;
            }
            if (ch == '\\' && quoted) {
                escaped = true;
                continue;
            }
            if (ch == '"')
                quoted = !quoted;
        }
        if (quoted || escaped)
            return fail(e, QString("unclosed or multiline quoted statement at line %1").arg(lineNum));
        if (line.startsWith("BO_ ") || line.startsWith("BO_\t")) {
            auto a = bo.match(line);
            if (!a.hasMatch())
                return fail(e, QString("unsupported BO_ line %1").arg(lineNum));
            bool ok = false;
            const quint64 raw = a.captured(1).toULongLong(&ok);
            if (!ok)
                return fail(e, "invalid message ID");
            DbcMessage m;
            m.name = a.captured(2);
            m.length = a.captured(3).toInt(&ok);
            // CANdb++ stores unassigned signals in a non-wire BO_. Never
            // mask this ID into a valid extended frame or carry its SG_ lines
            // into the preceding/following real message.
            inIndependent = false;
            if (raw == independentId && ok && m.length == 0 &&
                m.name == QStringLiteral("VECTOR__INDEPENDENT_SIG_MSG")) {
                if (hasIndependent)
                    return fail(e, "duplicate independent-signal container");
                hasIndependent = inIndependent = true;
                cur = -1;
                warn.push_back(QStringLiteral("未绑定到报文的独立信号已跳过，不参与收发。"));
                continue;
            }
            if (!ok || !unpackId(raw, m.id, m.extended))
                return fail(e, QString("invalid BO_ ID/length line %1").arg(lineNum));
            if (byId.contains(raw))
                return fail(e, QString("duplicate message ID line %1").arg(lineNum));
            if (ms.size() >= 8192)
                return fail(e, "DBC message limit exceeded");
            byId.insert(raw, ms.size());
            ms.push_back(m);
            cur = ms.size() - 1;
        } else if (line.startsWith("SG_ ") || line.startsWith("SG_\t")) {
            if (inIndependent)
                continue;
            if (cur < 0)
                return fail(e, QString("SG_ without BO_ line %1").arg(lineNum));
            auto a = sg.match(line);
            auto &m = ms[cur];
            if (!a.hasMatch()) {
                block(m, QString("unsupported SG_ syntax line %1").arg(lineNum));
                continue;
            }
            DbcSignal f;
            f.name = a.captured(1);
            f.mux = a.captured(2);
            bool startOk = false, lenOk = false;
            f.startBit = a.captured(3).toInt(&startOk);
            f.bitLength = a.captured(4).toInt(&lenOk);
            if (!startOk || !lenOk)
                block(m, "invalid signal position or length: " + f.name);
            f.intel = a.captured(5) == "1";
            f.isSigned = a.captured(6) == "-";
            bool fOk = false, oOk = false, loOk = false, hiOk = false;
            f.factor = a.captured(7).toDouble(&fOk);
            f.offset = a.captured(8).toDouble(&oOk);
            f.minimum = a.captured(9).toDouble(&loOk);
            f.maximum = a.captured(10).toDouble(&hiOk);
            f.unit = a.captured(11);
            if (!fOk || !oOk || !loOk || !hiOk)
                block(m, QString("invalid number at line %1").arg(lineNum));
            if (m.fields.size() >= 512)
                return fail(e, "signals per message limit exceeded");
            m.fields.push_back(f);
        } else if (line.startsWith("VAL_ ") || line.startsWith("VAL_\t")) {
            auto a = val.match(line);
            if (!a.hasMatch())
                return fail(e, QString("invalid VAL_ line %1").arg(lineNum));
            bool ok = false;
            auto id = a.captured(1).toULongLong(&ok);
            if (!ok)
                return fail(e, "invalid enum ID");
            if (enums.size() >= 65536)
                return fail(e, "VAL_ definition limit exceeded");
            enums.push_back({id, a.captured(2), a.captured(3)});
        } else {
            auto a = extension.match(line);
            if (a.hasMatch()) {
                bool ok = false;
                auto raw = a.captured(2).toULongLong(&ok);
                if (!ok)
                    return fail(e, "invalid extension message ID");
                if (extensions.size() >= 65536)
                    return fail(e, "DBC extension limit exceeded");
                extensions.push_back({raw, a.captured(1)});
            } else if (line.startsWith("SG_MUL_VAL_ ") || line.startsWith("SG_MUL_VAL_\t") ||
                       line.startsWith("SIG_VALTYPE_ ") || line.startsWith("SIG_VALTYPE_\t") ||
                       line.startsWith("SIG_GROUP_ ") || line.startsWith("SIG_GROUP_\t"))
                return fail(e, QString("malformed or unsupported extension at line %1").arg(lineNum));
        }
    }
    auto lookup = [&](quint64 raw) -> DbcMessage * {
        const auto it = byId.constFind(raw);
        return it == byId.cend() ? nullptr : &ms[it.value()];
    };
    for (const auto &v : enums) {
        if (hasIndependent && v.id == independentId)
            continue;
        auto *m = lookup(v.id);
        if (!m)
            return fail(e, "VAL_ references unknown message");
        auto f = std::find_if(m->fields.begin(), m->fields.end(),
                              [&](const DbcSignal &f) { return f.name == v.signal; });
        if (f == m->fields.end()) {
            block(*m, "VAL_ unknown field: " + v.signal);
            continue;
        }
        int pos = 0;
        while (pos < v.entries.size()) {
            auto a = valitem.match(v.entries, pos);
            if (!a.hasMatch() || a.capturedStart() != pos || a.capturedLength() == 0) {
                block(*m, "unsupported VAL_ syntax: " + v.signal);
                break;
            }
            bool ok = false;
            auto raw = a.captured(1).toLongLong(&ok);
            if (!ok || f->choices.contains(raw)) {
                block(*m, "invalid or duplicate enum");
                break;
            }
            if (f->choices.size() >= 4096)
                return fail(e, "enum choice limit exceeded");
            f->choices[raw] = a.captured(2);
            pos = a.capturedEnd();
        }
    }
    for (const auto &v : extensions) {
        if (hasIndependent && v.first == independentId)
            continue;
        auto *m = lookup(v.first);
        if (!m)
            return fail(e, "unsupported extension references unknown message");
        block(*m, "unsupported extension: " + v.second);
    }
    if (ms.isEmpty())
        return fail(e, "DBC contains no BO_ messages");
    for (auto &m : ms) {
        validate(m);
        if (!m.sendable)
            warn.push_back(m.name + (m.decodable ? " (RX decode only): " : " (blocked): ") + m.issue);
    }
    QHash<quint64, int> validatedIndex;
    for (int i = 0; i < ms.size(); ++i)
        validatedIndex.insert(quint64(ms[i].id) | (ms[i].extended ? 0x80000000ULL : 0), i);
    messages_ = std::move(ms);
    byId_ = std::move(validatedIndex);
    fingerprint_ = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
    warnings_ = std::move(warn);
    return true;
}
const DbcMessage *DbcDatabase::find(quint32 id, bool ext) const {
    const auto it = byId_.constFind(quint64(id) | (ext ? 0x80000000ULL : 0));
    return it == byId_.cend() ? nullptr : &messages_.at(*it);
}
bool DbcDatabase::activeFields(const DbcMessage &input, const QMap<QString, double> &values, QStringList *out,
                               QString *e) const {
    if (!out)
        return fail(e, "null active field output");
    DbcMessage checked;
    const DbcMessage *definition = &input;
    if (find(input.id, input.extended) != &input) {
        checked = input;
        validate(checked);
        definition = &checked;
    }
    const auto &m = *definition;
    if (!m.sendable)
        return fail(e, m.issue);
    qint64 raw = 0;
    if (const auto *sel = selector(m)) {
        auto v = values.constFind(sel->name);
        if (v == values.cend())
            return fail(e, "missing multiplexer " + sel->name);
        if (!physicalToRaw(*sel, *v, raw, e))
            return false;
    }
    QStringList names;
    if (!activeNames(m, raw, names, e))
        return false;
    *out = names;
    if (e)
        e->clear();
    return true;
}
bool DbcDatabase::encode(const DbcMessage &input, const QMap<QString, double> &values, QByteArray *out,
                         QString *e) const {
    if (!out)
        return fail(e, "null output");
    QStringList names;
    if (!activeFields(input, values, &names, e))
        return false;
    const auto &m = input;
    QByteArray data(m.length, '\0');
    if (values.size() != names.size())
        return fail(e, "all and only active message signals must be explicitly supplied");
    for (const auto &f : m.fields) {
        if (!names.contains(f.name))
            continue;
        auto v = values.constFind(f.name);
        if (v == values.cend())
            return fail(e, "missing signal " + f.name);
        qint64 s = 0;
        if (!physicalToRaw(f, *v, s, e))
            return false;
        const quint64 u = quint64(s) & ((quint64(1) << f.bitLength) - 1);
        const auto bits = positions(f, m.length);
        for (int i = 0; i < bits.size(); ++i)
            if ((u >> i) & 1) {
                int p = bits[i];
                data[p / 8] = char(quint8(data[p / 8]) | (1u << (p % 8)));
            }
    }
    *out = data;
    if (e)
        e->clear();
    return true;
}
bool DbcDatabase::decode(const DbcMessage &input, const QByteArray &data, QMap<QString, double> *out,
                         QString *e, QMap<QString, qint64> *rawOut) const {
    if (!out)
        return fail(e, "null output");
    DbcMessage checked;
    const DbcMessage *definition = &input;
    if (find(input.id, input.extended) != &input) {
        checked = input;
        validate(checked);
        definition = &checked;
    }
    const auto &m = *definition;
    if (!m.decodable)
        return fail(e, m.issue);
    if (data.size() != m.length)
        return fail(e, "payload length differs from DBC");
    qint64 raw = 0;
    if (const auto *sel = selector(m))
        raw = readRaw(m, *sel, data);
    QStringList names;
    if (!activeNames(m, raw, names, e))
        return false;
    QMap<QString, double> result;
    QMap<QString, qint64> rawValues;
    for (const auto &f : m.fields) {
        if (!names.contains(f.name))
            continue;
        const qint64 v = readRaw(m, f, data);
        const double physical = physicalValue(f, v);
        if (!std::isfinite(physical))
            return fail(e, "non-finite decoded value: " + f.name);
        result.insert(f.name, physical);
        if (rawOut)
            rawValues.insert(f.name, v);
    }
    *out = result;
    if (rawOut)
        *rawOut = rawValues;
    if (e)
        e->clear();
    return true;
}
} // namespace rd
