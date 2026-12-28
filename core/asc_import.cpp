// SPDX-License-Identifier: MIT
#include "core/asc_import.h"
#include <array>
namespace rd::asc {
namespace {
// Strict lexical checks precede numeric conversions. File times never pass through floating point.
bool number(const QByteArray &v, int base, int maxChars, quint64 maxValue, quint64 *out) {
    if (v.isEmpty() || v.size() > maxChars)
        return false;
    quint64 n = 0;
    for (char c : v) {
        const int d = c >= '0' && c <= '9'   ? c - '0'
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                             : -1;
        if (d < 0 || d >= base || quint64(d) > maxValue || n > (maxValue - quint64(d)) / quint64(base))
            return false;
        n = n * base + d;
    }
    *out = n;
    return true;
}
bool timeNs(const QByteArray &v, qint64 *out) {
    const auto pos = v.indexOf('.');
    if (pos < 1 || v.indexOf('.', pos + 1) >= 0)
        return false;
    quint64 sec = 0, sub = 0;
    const auto frac = v.mid(pos + 1);
    constexpr quint64 maxSec = 10ULL * 366 * 24 * 60 * 60;
    if (!number(v.left(pos), 10, 12, maxSec, &sec) || !number(frac, 10, 9, 999999999, &sub))
        return false;
    for (int i = frac.size(); i < 9; ++i)
        sub *= 10;
    if (sec == maxSec && sub)
        return false;
    *out = qint64(sec * 1000000000ULL + sub);
    return true;
}
bool id(QByteArray text, CanPacket &can) {
    can.extended = text.endsWith('x') || text.endsWith('X');
    if (can.extended)
        text.chop(1);
    quint64 n = 0;
    if (!number(text, 16, 8, can.extended ? 0x1fffffffu : 0x7ffu, &n))
        return false;
    can.id = quint32(n);
    return true;
}
bool isAscii(const QByteArray &s) {
    for (char c : s)
        if (c != '\t' && (uchar(c) < 0x20 || uchar(c) > 0x7e))
            return false;
    return true;
}
} // namespace
QString scopeText() {
    return QStringLiteral(
        "只读 ASC：通道 1 → CAN0，2 → "
        "CAN1；保留原方向，绝不向总线发送。时间为从原始记录起点计的秒数，不是墙钟或本机采集时间。支持单段 "
        "hex/absolute 经典/FD 数据帧；16 MiB / 50,000 帧上限；遇到未知行、RTR、错误帧或时间倒退时整档拒绝。");
}
bool read(const QByteArray &bytes, ReadResult &out, QString *error, EventHub::ReplayCancel cancel,
          EventHub::ReplayProgress progress) {
    if (error)
        error->clear();
    ReadResult tmp;
    qsizetype pos = 0, recordBytes = 0;
    int lineNum = 0;
    bool base = false, begin = false, end = false, date = false, internal = false, start = false;
    std::array<quint64, 4> counts{};
    qint64 previous = -1;
    const auto reject = [&](const QString &why) {
        if (error)
            *error = QStringLiteral("ASC 第 %1 行：%2；未导入任何部分。").arg(lineNum ? lineNum : 1).arg(why);
        return false;
    };
    if (bytes.isEmpty() || bytes.size() > MaxBytes)
        return reject(QStringLiteral("文件为空或超过 16 MiB"));
    while (pos < bytes.size()) {
        ++lineNum;
        if (cancel && cancel())
            return reject(QStringLiteral("已取消"));
        if (progress && (lineNum % 128 == 1))
            progress(pos, bytes.size());
        const auto from = pos;
        const auto nl = bytes.indexOf('\n', pos);
        pos = nl < 0 ? bytes.size() : nl + 1;
        if (pos - recordBytes > 128 * 1024 + MaxLine)
            return reject(QStringLiteral("备注、标头和空白区超过 128 KiB"));
        if (pos - from > MaxLine)
            return reject(QStringLiteral("单行超过 4096 字节"));
        QByteArray line = bytes.mid(from, (nl < 0 ? pos : nl) - from);
        if (line.endsWith('\r'))
            line.chop(1);
        if (lineNum == 1 && line.startsWith("\xEF\xBB\xBF"))
            line.remove(0, 3);
        if (!isAscii(line))
            return reject(QStringLiteral("不支持非 ASCII 行（允许 UTF-8 BOM）"));
        line = line.simplified();
        if (line.isEmpty())
            continue;
        if (line.startsWith("//")) {
            ++tmp.comments;
            continue;
        }
        const auto low = line.toLower();
        if (low.startsWith("date ")) {
            if (base || date || end || line.size() > 128)
                return reject(QStringLiteral("date 标头重复、位置错误或超过 128 字节"));
            date = true;
            tmp.dateText = QString::fromLatin1(line.mid(5));
            continue;
        }
        if (low.startsWith("base ")) {
            if (base || end || low != "base hex timestamps absolute")
                return reject(
                    QStringLiteral("仅支持一次明确的 base hex timestamps absolute；不猜测进制或相对时间"));
            base = true;
            continue;
        }
        if (!base)
            return reject(QStringLiteral("缺少 base hex timestamps absolute 标头"));
        if (low == "internal events logged" || low == "no internal events logged") {
            if (internal || begin || !tmp.rows.isEmpty() || end)
                return reject(QStringLiteral("内部事件标头位置无效"));
            internal = true;
            continue;
        }
        if (low.startsWith("begin triggerblock ")) {
            if (begin || !tmp.rows.isEmpty() || end || line.size() > 160)
                return reject(QStringLiteral("不支持多个时间段或重复起点"));
            tmp.triggerText = QString::fromLatin1(line.mid(19));
            begin = true;
            continue;
        }
        if (low == "end triggerblock") {
            if (!begin || end || tmp.rows.isEmpty())
                return reject(QStringLiteral("时间段结束位置无效"));
            end = true;
            continue;
        }
        if (end)
            return reject(QStringLiteral("时间段结束后仍有数据"));
        const auto f = line.split(' ');
        qint64 ns = 0;
        if (!timeNs(f[0], &ns))
            return reject(QStringLiteral("未知事件或非法时间；仅支持非负秒数和 1–9 位小数"));
        if (f.size() == 4 && f[1] == "Start" && f[2] == "of" && f[3] == "measurement") {
            if (start || !begin || !tmp.rows.isEmpty() || ns != 0)
                return reject(QStringLiteral("不支持的测量起点"));
            start = true;
            continue;
        }
        if (tmp.rows.size() >= MaxRows)
            return reject(QStringLiteral("超过 50,000 帧上限"));
        if (ns < previous)
            return reject(QStringLiteral("帧时间倒退"));
        auto err = [&](const char *why) { return reject(QString::fromUtf8(why)); };
        const bool fd = f.value(1).toUpper() == "CANFD";
        RawEvent e;
        e.can.fd = fd;
        const auto channel = f.value(fd ? 2 : 1), direction = f.value(3);
        const auto ident = f.value(fd ? 4 : 2);
        if (channel != "1" && channel != "2")
            return err("仅支持原始通道 1、2 的 CAN 数据帧，不支持该通道或事件类型");
        if (direction != "Rx" && direction != "Tx")
            return err("方向必须明确为 Rx 或 Tx；不支持错误/其他事件");
        if (!id(ident, e.can))
            return err("CAN ID 超出范围或缺少/错误的扩展 x 标记");
        int dataPos = 0;
        quint64 len = 0, dlc = 0;
        if (!fd) {
            if (f.value(4) != "d")
                return err("仅支持经典数据帧 d；不支持 RTR/其他类型");
            if (!number(f.value(5), 16, 1, 8, &dlc))
                return err("经典 CAN DLC 必须是 0–8");
            len = dlc;
            dataPos = 6;
            if (f.size() != dataPos + int(len))
                return err("经典 CAN 字节数量与 DLC 不一致，或含未支持附加字段");
        } else {
            // Fixed exposed FD fields, no symbolic name. The eight trailing Vector-style telemetry
            // columns are accepted only in the exact no-telemetry form we can represent losslessly.
            if ((f.value(5) != "0" && f.value(5) != "1") || (f.value(6) != "0" && f.value(6) != "1"))
                return err("FD 仅支持无符号名的明确 BRS/ESI 0 或 1");
            e.can.brs = f[5] == "1";
            e.can.esi = f[6] == "1";
            e.archivedEsiDeclared = true; // this supported ASC FD syntax requires explicit ESI 0/1
            if (!number(f.value(7), 16, 1, 15, &dlc) || !number(f.value(8), 10, 2, 64, &len) ||
                dlcForLen(int(len)) != int(dlc))
                return err("FD DLC（hex）与数据长度（十进制）不一致，不填充或截断");
            dataPos = 9;
            const int tail = dataPos + int(len);
            if (f.size() != tail + 8)
                return err("FD 必须有准确的字节数和八个无遥测尾字段，不猜测另一种方言");
            quint64 flags = 0;
            const quint64 expected = 0x1000 | (e.can.brs ? 0x2000 : 0) | (e.can.esi ? 0x4000 : 0);
            for (int k = 0; k < 8; ++k) {
                if (!number(f[tail + k], 16, 8, 0xffffffffu, &flags) ||
                    (k == 2 ? flags != expected : flags != 0))
                    return err("FD 尾部标志与 BRS/ESI 不一致，或含不支持的非零辅助遥测");
            }
        }
        for (int i = 0; i < int(len); ++i) {
            quint64 n = 0;
            const auto tok = f[dataPos + i];
            if (tok.size() != 2 || !number(tok, 16, 2, 255, &n))
                return err("每个数据字节必须是两个十六进制数字");
            e.can.data.append(char(n));
        }
        if (!validateCan(e.can))
            return err("报文不符合明确的经典/FD 帧格式");
        e.seq = tmp.rows.size() + 1;
        e.monoNs = ns;
        e.captureMonoNs = -1;
        e.data = e.can.data;
        e.tx = direction == "Tx";
        e.channel = channel == "1" ? "CAN0" : "CAN1";
        e.sourceKey =
            QStringLiteral("asc/ch%1/%2")
                .arg(QString::fromLatin1(channel), e.tx ? QStringLiteral("tx") : QStringLiteral("rx"));
        e.sourceSeq = ++counts[(channel == "1" ? 0 : 2) + (e.tx ? 1 : 0)];
        e.note = QStringLiteral("外部 ASC 行 %1 · 原通道 %2 · 文件时标（非本机/硬件时间）")
                     .arg(lineNum)
                     .arg(QString::fromLatin1(channel));
        recordBytes += pos - from;
        tmp.rows.append({std::move(e), from, pos});
        if (fd)
            ++tmp.fd;
        else
            ++tmp.can;
        previous = ns;
    }
    if (bytes.size() - recordBytes > 128 * 1024)
        return reject(QStringLiteral("备注、标头和空白区合计超过 128 KiB"));
    if (!base || tmp.rows.isEmpty() || (begin && !end))
        return reject(QStringLiteral("没有可用数据帧，或时间段缺少 End Triggerblock"));
    if (cancel && cancel())
        return reject(QStringLiteral("已取消"));
    out = std::move(tmp);
    return true;
}
} // namespace rd::asc
