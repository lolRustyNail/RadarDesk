// SPDX-License-Identifier: MIT
#include "engine.h"
#include "core/recovery_origin.h"
#include "core/fault_window_loss.h"
#include "core/asc_import.h"
#include <QDateTime>
#include <QFileInfo>
#include <QTemporaryFile>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#elif defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif
#ifdef Q_OS_UNIX
#include <unistd.h>
#include <cerrno>
#include <cstring>
#endif
#ifdef Q_OS_LINUX
#include <sys/syscall.h>
#include <fcntl.h>
#endif

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>
#include <QtGlobal>
#include <limits>
#include <QCryptographicHash>
#include <QTextStream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <cmath>
#include <algorithm>

namespace rd {
namespace {
constexpr int PendingLimit = 4096;
constexpr int TxLimit = 1024;
constexpr int HistoryLimit = 25000;
constexpr int IngressLimit = 8192;
constexpr int RecordLimit = 16384;
constexpr qint64 IngressByteLimit = 8 * 1024 * 1024;
constexpr qint64 PendingByteLimit = 4 * 1024 * 1024;
constexpr qint64 HistoryByteLimit = 24 * 1024 * 1024;
constexpr qint64 RecordByteLimit = 16 * 1024 * 1024;
qint64 eventBytes(const RawEvent &e) {
    return 256 + e.data.size() + (e.can.data == e.data ? 0 : e.can.data.size()) +
           2LL * (e.sourceKey.size() + e.channel.size() + e.note.size());
}
qint64 elapsedNs(const std::chrono::steady_clock::time_point &origin) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - origin)
        .count();
}
constexpr int BatchLimit = 256;
constexpr int MaxTraceLine = 1024 * 1024;
constexpr int MaxConfigBytes = 64 * 1024;
constexpr int MaxSerialChunk = 64 * 1024;
// Session-relative host monotonic times are bounded to ten years so imported
// timestamps cannot overflow timeline padding, replay increments, or UI conversions.
constexpr qint64 MaxHostTimeNs = 10LL * 366 * 24 * 60 * 60 * 1000000000;
bool fail(QString *e, const QString &s) {
    if (e)
        *e = s;
    return false;
}
bool localTracePath(const QString &path) {
    QString normalized = path;
    normalized.replace('\\', '/');
    return !normalized.isEmpty() && !normalized.startsWith("//") && !normalized.startsWith(":/") &&
           !normalized.contains("://") && !normalized.contains(QChar(0));
}
bool validCanChannel(const QString &s) {
    return s == QStringLiteral("CAN0") || s == QStringLiteral("CAN1");
}
QString physicalCanKey(const QString &channel, bool tx = false) {
    return QStringLiteral("physical/") + channel + (tx ? QStringLiteral("/tx") : QStringLiteral("/rx"));
}
bool activeTraceHeader(const QJsonObject &h) {
    return h["schema"].toInt(-1) == 2 && h["source"].toString() == "mixed" &&
           h["canMode"].toString() == "physical-active";
}
bool physicalTraceHeader(const QJsonObject &h) {
    return h["schema"].toInt(-1) == 2 && h["source"].toString() == "mixed" &&
           (h["canMode"].toString() == "physical-rx" || activeTraceHeader(h));
}
bool validTraceHeaderMode(const QJsonObject &h, int schema) {
    const auto source = h["source"].toString(), mode = h["canMode"].toString();
    return (source == "mock" && (mode.isEmpty() || mode == "mock")) ||
           (schema == 2 && source == "mixed" && (mode == "mock" || mode == "physical-rx" || mode == "physical-active"));
}
bool validEventMode(const RawEvent &e, bool physical, bool active = false) {
    if (e.sourceKey.startsWith("serialtx/"))
        return e.serial && e.tx && !e.txOwner && e.epoch && e.sourceKey == "serialtx/" + e.channel;
    if (!physical)
        return !e.sourceKey.startsWith("physical/");
    if (!e.epoch)
        return false;
    if (e.serial)
        return !e.tx && !e.txOwner && e.sourceKey == "serial/" + e.channel;
    if (e.tx)
        return active && !e.can.esi && e.deviceTimestampNs == -1 && e.sourceKey == physicalCanKey(e.channel, true);
    return !e.txOwner && e.sourceKey == physicalCanKey(e.channel);
}
// Imported physical sessions cannot disguise mock traffic or regress source
// sequence/epoch within one observed channel. First retained event may start at
// any seq; gaps are legitimate and independently reported.
bool validPhysicalOrder(const RawEvent &e, QHash<QString, QPair<quint64, quint64>> &seen) {
    if (!seen.contains(e.sourceKey) && seen.size() >= 516)
        return false;
    const auto old = seen.value(e.sourceKey);
    if (e.epoch < old.first || (e.epoch == old.first && e.sourceSeq <= old.second))
        return false;
    if (!e.serial && old.first && e.epoch != old.first)
        return false;
    seen[e.sourceKey] = qMakePair(e.epoch, e.sourceSeq);
    return true;
}
bool validExternalChannel(const QString &s) {
    if (s.isEmpty() || s.size() > 128 || s != s.trimmed())
        return false;
    for (const QChar c : s)
        if (c.category() == QChar::Other_Control)
            return false;
    return true;
}
bool parseUnsignedString(const QJsonValue &v, quint64 *result) {
    if (!v.isString())
        return false;
    const QString s = v.toString();
    if (s.isEmpty() || s.size() > 20)
        return false;
    for (QChar c : s)
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return false;
    bool ok = false;
    *result = s.toULongLong(&ok);
    return ok;
}
quint64 deltaCounter(quint64 value, quint64 baseline) {
    return value >= baseline ? value - baseline : 0;
}
QByteArray jsonLine(const QJsonObject &obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}
QJsonObject eventJson(const RawEvent &e) {
    QJsonObject o;
    o["type"] = "event";
    o["seq"] = QString::number(e.seq);
    o["monoNs"] = QString::number(e.monoNs);
    o["channel"] = e.channel;
    o["serial"] = e.serial;
    o["tx"] = e.tx;
    o["data64"] = QString::fromLatin1(e.data.toBase64());
    o["note"] = e.note;
    o["sourceKey"] = e.sourceKey;
    o["sourceSeq"] = QString::number(e.sourceSeq);
    o["deviceTimestampNs"] = QString::number(e.deviceTimestampNs);
    o["captureMonoNs"] = QString::number(e.captureMonoNs);
    o["epoch"] = QString::number(e.epoch);
    o["txOwner"] = QString::number(e.txOwner);
    if (!e.serial) {
        o["id"] = static_cast<int>(e.can.id);
        o["fd"] = e.can.fd;
        o["extended"] = e.can.extended;
        o["brs"] = e.can.brs;
        if (e.can.esi || e.archivedEsiDeclared)
            o["esi"] = e.can.esi;
    }
    return o;
}
bool parseEvent(const QJsonObject &o, RawEvent *event, int schema) {
    const auto stringField = [&](const char *k) { return o.value(QLatin1String(k)).isString(); };
    const auto boolField = [&](const char *k) { return o.value(QLatin1String(k)).isBool(); };
    if (o["type"].toString() != "event" || !stringField("seq") || !stringField("monoNs") ||
        !stringField("channel") || !stringField("data64") || !stringField("note") || !boolField("serial") ||
        !boolField("tx"))
        return false;
    RawEvent e;
    bool seqOk = false, timeOk = false;
    e.seq = o["seq"].toString().toULongLong(&seqOk);
    e.monoNs = o["monoNs"].toString().toLongLong(&timeOk);
    if (!seqOk || e.seq == 0 || !timeOk || e.monoNs < 0 || e.monoNs > MaxHostTimeNs)
        return false;
    e.channel = o["channel"].toString();
    e.serial = o["serial"].toBool();
    e.tx = o["tx"].toBool();
    const QByteArray encoded = o["data64"].toString().toLatin1();
    e.data = QByteArray::fromBase64(encoded);
    if (e.data.toBase64() != encoded || e.data.size() > MaxSerialChunk)
        return false;
    e.note = o["note"].toString();
    if (schema == 2) {
        bool a = false, b = false, c = false, d = false, f = false;
        if (!stringField("sourceKey") || !stringField("sourceSeq") || !stringField("deviceTimestampNs") ||
            !stringField("captureMonoNs") || !stringField("epoch") || !stringField("txOwner"))
            return false;
        e.sourceKey = o["sourceKey"].toString();
        e.sourceSeq = o["sourceSeq"].toString().toULongLong(&a);
        e.deviceTimestampNs = o["deviceTimestampNs"].toString().toLongLong(&b);
        e.captureMonoNs = o["captureMonoNs"].toString().toLongLong(&c);
        e.epoch = o["epoch"].toString().toULongLong(&d);
        e.txOwner = o["txOwner"].toString().toULongLong(&f);
        if (!a || !b || !c || !d || !f || e.sourceKey.isEmpty() || e.sourceKey.size() > 256 || !e.sourceSeq ||
            e.captureMonoNs < 0 || e.captureMonoNs > e.monoNs || e.deviceTimestampNs < -1)
            return false;
    } else {
        e.sourceKey = e.channel;
        e.sourceSeq = e.seq;
        e.captureMonoNs = e.monoNs;
    }
    if (e.serial) {
        if (e.channel.isEmpty() || e.channel.size() > 128)
            return false;
    } else {
        if (!validCanChannel(e.channel) || !o["id"].isDouble() || !boolField("fd") ||
            !boolField("extended") || !boolField("brs"))
            return false;
        const double id = o["id"].toDouble(-1);
        if (id < 0 || id > 0x1fffffff || id != static_cast<quint32>(id))
            return false;
        e.can.id = static_cast<quint32>(id);
        e.can.fd = o["fd"].toBool();
        e.can.extended = o["extended"].toBool();
        e.can.brs = o["brs"].toBool();
        e.can.data = e.data;
        if (o.contains("esi") && !boolField("esi"))
            return false;
        e.can.esi = o["esi"].toBool(false);
        e.archivedEsiDeclared = e.can.fd && o.contains("esi");
        if (!validateCan(e.can))
            return false;
    }
    *event = std::move(e);
    return true;
}
} // namespace
QString hexBytes(const QByteArray &b) {
    return QString::fromLatin1(b.toHex(' ').toUpper());
}
QString formatId(quint32 id) {
    return QStringLiteral("0x") +
           QStringLiteral("%1").arg(id, id <= 0x7ff ? 3 : 8, 16, QLatin1Char('0')).toUpper();
}
int dlcForLen(int n) {
    if (n >= 0 && n <= 8)
        return n;
    switch (n) {
    case 12:
        return 9;
    case 16:
        return 10;
    case 20:
        return 11;
    case 24:
        return 12;
    case 32:
        return 13;
    case 48:
        return 14;
    case 64:
        return 15;
    default:
        return -1;
    }
}
bool validateCan(const CanPacket &p, QString *error) {
    if (error)
        error->clear();
    if (p.id > (p.extended ? 0x1fffffffu : 0x7ffu))
        return fail(error, QStringLiteral("ID out of range for selected frame format"));
    if ((p.brs || p.esi) && !p.fd)
        return fail(error, QStringLiteral("BRS/ESI requires CAN FD"));
    if (dlcForLen(p.data.size()) < 0 || (!p.fd && p.data.size() > 8))
        return fail(error, QStringLiteral("Invalid CAN payload length; no implicit padding"));
    return true;
}
QVector<QByteArray> fragmentConsole(const QByteArray &command) {
    QVector<QByteArray> result;
    QByteArray bytes = command;
    if (!bytes.endsWith("\r\n"))
        bytes.append("\r\n");
    for (int i = 0; i < bytes.size(); i += 8)
        result.push_back(bytes.mid(i, 8));
    return result;
}
LineAssembler::LineAssembler(bool crlf, int maxBytes)
    : m_crlf(crlf), m_limit(qBound(2, maxBytes, 1024 * 1024)) {}
QStringList LineAssembler::feed(const QByteArray &data) {
    QStringList result;
    for (const char b : data) {
        m_partial.append(b);
        const bool end = m_crlf ? m_partial.endsWith("\r\n") : b == '\n';
        if (end) {
            m_partial.chop(m_crlf ? 2 : 1);
            if (!m_crlf && m_partial.endsWith('\r'))
                m_partial.chop(1);
            result.push_back(QString::fromUtf8(m_partial));
            m_partial.clear();
        } else if (m_partial.size() > m_limit) {
            // Retain any terminal CR so CRLF detection can continue at the next byte.
            const bool keepCr = m_crlf && m_partial.endsWith('\r');
            QByteArray exposed = m_partial;
            if (keepCr)
                exposed.chop(1);
            result.push_back(QStringLiteral("[partial / overflow] ") + QString::fromUtf8(exposed));
            m_partial = keepCr ? QByteArray("\r") : QByteArray();
        }
    }
    return result;
}
QStringList LineAssembler::flushPartial() {
    if (m_partial.isEmpty())
        return {};
    QStringList result{QStringLiteral("[partial] ") + QString::fromUtf8(m_partial)};
    m_partial.clear();
    return result;
}
void LineAssembler::clear() {
    m_partial.clear();
}

struct EventHub::Producer {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    QQueue<RawEvent> mailbox;
    qint64 bytes = 0;
    quint64 dropped = 0;
    bool running = false;
    int rate = 40;
    quint64 epoch = 0, counter = 0;
    QHash<QString, quint64> sourceSeq;
    std::chrono::steady_clock::time_point origin;
    void generate() {
        std::unique_lock<std::mutex> lock(mutex);
        auto last = std::chrono::steady_clock::now();
        double budget = 0;
        while (running) {
            wake.wait_for(lock, std::chrono::milliseconds(10), [&] { return !running; });
            if (!running)
                break;
            const auto t = std::chrono::steady_clock::now();
            budget += std::chrono::duration<double>(t - last).count() * rate;
            last = t;
            int count = std::min(2000, int(budget));
            budget -= count;
            while (count-- > 0) {
                RawEvent e;
                ++counter;
                e.epoch = epoch;
                e.captureMonoNs = elapsedNs(origin);
                e.note = QStringLiteral("SIM RX");
                const bool textSlot =
                    counter % 60 == 2 || counter % 60 == 3 || counter % 60 == 10 || counter % 60 == 11;
                // Synthetic fragments must not be silently replaced by UART samples.
                if (counter % 29 == 0 && !textSlot) {
                    e.serial = true;
                    e.channel = "COM7";
                    e.data = QByteArray("[WARN] synthetic sample ") + QByteArray::number(counter) + "\r\n";
                    e.note = "SIM UART";
                } else {
                    e.channel = counter % 4 == 0 ? "CAN1" : "CAN0";
                    e.can.id = e.channel == "CAN1" ? 0x330 : 0x210;
                    e.can.data = QByteArray(8, '\0');
                    e.can.data[0] = char(counter & 255);
                    e.can.data[1] = char((counter >> 8) & 255);
                    if (counter % 60 == 2) {
                        e.channel = "CAN0";
                        e.can.id = 0x100;
                        e.can.data = counter % 180 == 2 ? QByteArray("[WARN]!\r") : QByteArray("INFO ok\r");
                    } else if (counter % 60 == 3) {
                        e.channel = "CAN0";
                        e.can.id = 0x100;
                        e.can.data = "\n";
                    } else if (counter % 60 == 10) {
                        e.channel = "CAN0";
                        e.can.id = 0x580;
                        e.can.data = "DEMO OK\r";
                    } else if (counter % 60 == 11) {
                        e.channel = "CAN0";
                        e.can.id = 0x580;
                        e.can.data = "\n";
                    } else if (counter % 17 == 0) {
                        // Continuous synthetic DBC examples for the native trend
                        // workbench; no real vehicle message or protocol.
                        e.channel = counter % 2 == 0 ? "CAN1" : "CAN0";
                        e.can.id = 0x321;
                        e.can.fd = true;
                        e.can.brs = true;
                        e.can.data = QByteArray(12, '\0');
                        const quint64 phase = (counter / 17) % 200;
                        const quint64 triangular = phase <= 100 ? phase : 200 - phase;
                        e.can.data[0] = char(20 + triangular * 160 / 100);
                        e.can.data[1] = char((counter / 85) % 3);
                        const quint16 value = quint16(900 + triangular * 16);
                        e.can.data[2] = char(value >> 8);
                        e.can.data[3] = char(value & 255);
                    }
                    e.data = e.can.data;
                }
                e.sourceKey = QStringLiteral("mock/") + e.channel + QStringLiteral("/rx");
                // Source sequence is assigned before ingress limiting: a later accepted
                // frame exposes an actual per-channel drop gap in the same epoch.
                e.sourceSeq = ++sourceSeq[e.sourceKey];
                const qint64 n = eventBytes(e);
                if (mailbox.size() >= IngressLimit || bytes + n > IngressByteLimit) {
                    ++dropped;
                    continue;
                }
                mailbox.enqueue(std::move(e));
                bytes += n;
            }
        }
    }
    void stop() {
        {
            std::lock_guard<std::mutex> g(mutex);
            running = false;
        }
        wake.notify_all();
        if (thread.joinable())
            thread.join();
    }
    ~Producer() {
        stop();
    }
};
struct EventHub::Recorder {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    QQueue<RawEvent> queue;
    QString path, error;
    QByteArray completeSha256; // written on successful footer flush; exposed after worker join only
    bool physical = false, activeMode = false, limitReached = false;
    qint64 maxFileBytes = 0;
    quint64 maxEvents = 0, lastRecordedSeq = 0;
    QJsonObject metadata;
    bool started = false, accepting = false, stopping = false;
    qint64 bytes = 0;
    quint64 recorded = 0, dropped = 0, ingressDropped = 0, displayDropped = 0, externalCanDropped = 0;
    void run() {
        QFile out(path);
        QJsonObject h;
        h["type"] = "radardesk";
        h["schema"] = 2;
        h["source"] = "mixed";
        h["canMode"] = activeMode ? "physical-active" : physical ? "physical-rx" : "mock";
        h["timebase"] = "monotonic_ns";
        h["createdUtc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        h["metadataKind"] = metadata.isEmpty() ? "unspecified" : "user-supplied";
        h["config"] = metadata;
        const QByteArray head = jsonLine(h);
        const bool ok = out.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                        out.write(head) == head.size() && out.flush();
        {
            std::lock_guard<std::mutex> lock(mutex);
            started = true;
            accepting = ok;
            if (!ok)
                error = out.errorString();
        }
        wake.notify_all();
        if (!ok)
            return;
        QCryptographicHash checksum(QCryptographicHash::Sha256), whole(QCryptographicHash::Sha256);
        whole.addData(head);
        constexpr qint64 footerReserve = 4096;
        qint64 writtenBytes = head.size();
        QHash<QString, QPair<quint64, quint64>> sourceOrder;
        quint64 writtenEvents = 0;
        for (;;) {
            QVector<RawEvent> batch;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return stopping || !queue.isEmpty(); });
                if (queue.isEmpty() && stopping)
                    break;
                while (!queue.isEmpty() && batch.size() < 512) {
                    bytes -= eventBytes(queue.head());
                    batch.push_back(queue.dequeue());
                }
            }
            QByteArray block;
            quint64 blockCount = 0, blockLastSeq = 0, skipped = 0;
            bool hitLimit = false;
            for (qsizetype i = 0; i < batch.size(); ++i) {
                const auto &e = batch.at(i);
                const QJsonObject json = eventJson(e);
                const QByteArray line = jsonLine(json);
                if (writtenEvents + blockCount >= maxEvents ||
                    line.size() > maxFileBytes - footerReserve - writtenBytes - block.size()) {
                    skipped += quint64(batch.size() - i);
                    hitLimit = true;
                    break;
                }
                RawEvent checked;
                if (line.size() >= MaxTraceLine || !parseEvent(json, &checked, 2) ||
                    !validEventMode(checked, physical, activeMode) ||
                    (physical && !validPhysicalOrder(checked, sourceOrder))) {
                    ++skipped; // Never emit an unreadable event; retain explicit loss.
                    continue;
                }
                block += line;
                ++blockCount;
                blockLastSeq = e.seq;
            }
            if (!block.isEmpty() && (out.write(block) != block.size() || !out.flush())) {
                std::lock_guard<std::mutex> lock(mutex);
                error = out.errorString();
                accepting = false;
                dropped += quint64(queue.size()) + blockCount + skipped;
                queue.clear();
                bytes = 0;
                return;
            }
            checksum.addData(block);
            whole.addData(block);
            writtenBytes += block.size();
            writtenEvents += blockCount;
            {
                std::unique_lock<std::mutex> lock(mutex);
                recorded += blockCount;
                dropped += skipped;
                if (blockCount)
                    lastRecordedSeq = blockLastSeq;
                if (hitLimit) {
                    accepting = false;
                    limitReached = true;
                    dropped += quint64(queue.size());
                    queue.clear();
                    bytes = 0;
                    // GUI observes inactive and joins via normal stopRecording;
                    // wait for its real upstream cutoffs before committing footer.
                    wake.wait(lock, [&] { return stopping; });
                    break;
                }
            }
        }
        QJsonObject footer;
        footer["type"] = "footer";
        {
            std::lock_guard<std::mutex> lock(mutex);
            footer["count"] = QString::number(recorded);
            footer["dropped"] = QString::number(dropped);
            footer["ingressDropped"] = QString::number(ingressDropped);
            footer["displayDropped"] = QString::number(displayDropped);
            if (physical)
                footer["externalCanDropped"] = QString::number(externalCanDropped);
            if (limitReached)
                footer["terminationReason"] = "file-or-event-budget";
            accepting = false;
        }
        footer["sha256"] = QString::fromLatin1(checksum.result().toHex());
        const QByteArray tail = jsonLine(footer);
        if (out.write(tail) != tail.size() || !out.flush()) {
            std::lock_guard<std::mutex> lock(mutex);
            error = out.errorString();
        } else {
            whole.addData(tail);
            completeSha256 = whole.result();
        }
        out.close();
    }
    bool start(const QString &p, const QJsonObject &config, QString *e, bool physicalCapture,
               bool activeCapture, qint64 fileBudget, quint64 eventBudget) {
        physical = physicalCapture;
        activeMode = activeCapture;
        maxFileBytes = fileBudget;
        maxEvents = eventBudget;
        path = p;
        metadata = config;
        thread = std::thread([this] { run(); });
        std::unique_lock<std::mutex> lock(mutex);
        wake.wait(lock, [&] { return started; });
        if (!accepting) {
            if (e)
                *e = error;
            return false;
        }
        return true;
    }
    void offer(const RawEvent &e) {
        std::lock_guard<std::mutex> lock(mutex);
        const qint64 n = eventBytes(e);
        if (!accepting || queue.size() >= RecordLimit || bytes + n > RecordByteLimit) {
            ++dropped;
            return;
        }
        queue.enqueue(e);
        bytes += n;
        wake.notify_one();
    }
    bool active() {
        std::lock_guard<std::mutex> lock(mutex);
        return accepting;
    }
    void stop(quint64 ingress = 0, quint64 display = 0, quint64 external = 0) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!stopping) {
                ingressDropped = ingress;
                displayDropped = display;
                externalCanDropped = external;
                stopping = true;
            }
        }
        wake.notify_all();
        if (thread.joinable())
            thread.join();
    }
    ~Recorder() {
        stop();
    }
};

EventHub::EventHub(QObject *parent) : QObject(parent), m_origin(std::chrono::steady_clock::now()) {
    qRegisterMetaType<QVector<rd::RawEvent>>();
    m_drainTimer.setInterval(30);
    connect(&m_drainTimer, &QTimer::timeout, this, &EventHub::drain);
    m_drainTimer.start();
    m_replayTimer.setInterval(15);
    connect(&m_replayTimer, &QTimer::timeout, this, &EventHub::replayTick);
}
EventHub::~EventHub() {
    m_drainTimer.stop();
    m_replayTimer.stop();
    if (m_producer)
        m_producer->stop();
    quint64 ingressCutoff = 0;
    drainIngress(IngressLimit, &ingressCutoff);
    if (m_recorder)
        m_recorder->stop(deltaCounter(ingressCutoff, m_recordIngressStart),
                         deltaCounter(m_health.displayDropped, m_recordDisplayStart),
                         deltaCounter(m_health.externalCanDropped, m_recordExternalCanStart));
}
qint64 EventHub::nowNs() const {
    return elapsedNs(m_origin);
}
bool EventHub::resetIdleWorkspace() {
    if (m_producer || m_replay || m_recorder || externalCanActive() || std::any_of(m_external.cbegin(), m_external.cend(), [](const ExternalSource &source){return source.active;}))
        return false;
    m_physicalCaptureContext = m_physicalCaptureActive = false;
    clearScene();
    emit stateChanged();
    return true;
}
void EventHub::setMockAllowed(bool allowed) {
    if (m_mockAllowed == allowed)
        return;
    m_mockAllowed = allowed;
    if (!allowed) {
        // Revoke old synthetic authorization and stop the producer before a
        // managed workspace can become live. Do not alter a separate actual
        // device session merely because the mock feature is disabled.
        if (m_producer)
            stopMock();
        else if (!externalCanActive()) {
            m_tx.clear();
            m_armed = false;
        }
    }
    emit stateChanged();
}
void EventHub::startMock() {
    if (!m_mockAllowed) {
        emit notice("Mock is disabled in this workspace; explicitly enter demo mode first");
        return;
    }
    if (m_replay) {
        emit notice("Leave replay before starting mock");
        return;
    }
    if (externalCanActive() || (m_recorder && m_physicalCaptureContext)) {
        emit notice("Stop physical CAN RX and its recording before starting Mock");
        return;
    }
    if (m_producer)
        return;
    if (m_physicalCaptureContext) {
        m_physicalCaptureContext = false;
        m_physicalCaptureActive = false;
        clearScene();
    }
    m_producer = std::make_unique<Producer>();
    m_producer->origin = m_origin;
    m_producer->rate = m_rate;
    m_producer->epoch = ++m_epoch;
    m_producer->running = true;
    for (auto it = m_sourceSeq.begin(); it != m_sourceSeq.end();) {
        if (it.key().startsWith("local/"))
            it = m_sourceSeq.erase(it);
        else
            ++it;
    }
    auto *w = m_producer.get();
    w->thread = std::thread([w] { w->generate(); });
    emit stateChanged();
}
void EventHub::stopMock() {
    // A shared global stop must not leave the real controller armed while
    // clearing only the hub's visible grant. There is no mock producer in
    // a reserved physical session.
    if (externalCanActive()) {
        stopAllTx();
        return;
    }
    const bool changed = bool(m_producer) || m_armed;
    if (m_producer) {
        m_producer->stop();
        drainIngress(IngressLimit);
        {
            std::lock_guard<std::mutex> g(m_producer->mutex);
            m_ingressDroppedBase += m_producer->dropped;
        }
        m_producer.reset();
    }
    m_tx.clear();
    m_armed = false;
    if (changed)
        emit stateChanged();
}
bool EventHub::isMockRunning() const {
    return bool(m_producer);
}
bool EventHub::replayMode() const {
    return m_replay;
}
bool EventHub::canStartCanTx() const {
    if (m_replay) return false;
    if (externalCanActive()) return externalCanTxMode() && m_armed;
    return m_mockAllowed && isMockRunning();
}
bool EventHub::prepareManualCanTx() {
    if (!canStartCanTx()) return false;
    if (externalCanActive()) return true;
    if (!m_armed) setTxArmed(true);
    // stateChanged is synchronous. A Mock action must never become physical.
    return m_armed && !externalCanActive() && isMockRunning() && !m_replay;
}
bool EventHub::txArmed() const {
    return m_armed;
}
void EventHub::setMockRate(int n) {
    m_rate = qBound(1, n, 50000);
    if (m_producer) {
        std::lock_guard<std::mutex> g(m_producer->mutex);
        m_producer->rate = m_rate;
    }
}
int EventHub::mockRate() const {
    return m_rate;
}
void EventHub::setTxArmed(bool on) {
    if (on && (!m_mockAllowed || m_replay || externalCanActive() || !isMockRunning())) {
        emit notice("TX requires running mock mode, not replay");
        return;
    }
    const bool changed = m_armed != on;
    m_armed = on;
    if (!on) {
        m_tx.clear();
        // Publish the closed gate before emitting a direct controller callback.
        if (externalCanActive())
            emit physicalTxStopRequested();
    }
    if (changed)
        emit stateChanged();
}
bool EventHub::rejectTx(QString *e, const QString &why) {
    ++m_health.txRejected;
    return fail(e, why);
}
bool EventHub::enqueueCan(const QString &c, const CanPacket &p, QString *e) {
    return enqueueCanOwned(c, p, 0, e);
}
bool EventHub::enqueueCanOwned(const QString &c, const CanPacket &p, quint64 owner, QString *e) {
    if (e)
        e->clear();
    if (m_replay || !m_armed || (!(m_mockAllowed && isMockRunning()) && !externalCanTxMode()))
        return rejectTx(e, "TX unavailable for the current source or bus mode");
    if (!validCanChannel(c) || (externalCanActive() && !m_externalCanChannels.contains(c)))
        return rejectTx(e, "CAN channel is not open");
    QString why;
    if (!validateCan(p, &why))
        return rejectTx(e, why);
    if (p.esi)
        return rejectTx(e, "ESI is RX metadata, not a user TX option");
    if (m_tx.size() >= TxLimit)
        return rejectTx(e, "TX queue full");
    RawEvent r;
    r.channel = c;
    r.tx = true;
    r.can = p;
    r.data = p.data;
    r.txOwner = owner;
    r.note = externalCanActive() ? "Physical CAN TX queued" : "SIMULATED TX";
    m_tx.enqueue(r);
    return true;
}
void EventHub::cancelTxOwner(quint64 owner) {
    if (!owner)
        return;
    QQueue<RawEvent> kept;
    while (!m_tx.isEmpty()) {
        auto e = m_tx.dequeue();
        if (e.txOwner != owner)
            kept.enqueue(e);
    }
    m_tx = std::move(kept);
}
bool EventHub::enqueueConsole(const QString &c, quint32 id, const QByteArray &command, bool fd, bool extended,
                              bool brs, QString *error) {
    if (error)
        error->clear();
    if (m_replay || !m_armed || (!(m_mockAllowed && isMockRunning()) && !externalCanTxMode()))
        return rejectTx(error, "TX unavailable for the current source or bus mode");
    if (!validCanChannel(c) || (externalCanActive() && !m_externalCanChannels.contains(c)) ||
        command.size() > TxLimit * 8 - 2)
        return rejectTx(error, "Invalid channel or console command exceeds queue capacity");
    auto fragments = fragmentConsole(command);
    if (fragments.size() > TxLimit - m_tx.size())
        return rejectTx(error, "TX queue cannot fit entire command");
    QVector<RawEvent> staged;
    for (const auto &data : fragments) {
        CanPacket p;
        p.id = id;
        p.fd = fd;
        p.extended = extended;
        p.brs = brs;
        p.data = data;
        QString why;
        if (!validateCan(p, &why))
            return rejectTx(error, why);
        RawEvent r;
        r.channel = c;
        r.tx = true;
        r.can = p;
        r.data = data;
        r.note = externalCanActive() ? "Physical CAN console TX queued" : "SIMULATED CONSOLE TX";
        staged.push_back(r);
    }
    for (const auto &r : staged)
        m_tx.enqueue(r);
    return true;
}
void EventHub::stopAllTx() {
    bool armed = m_armed;
    m_armed = false;
    const int n = m_tx.size();
    m_tx.clear();
    if (externalCanActive())
        emit physicalTxStopRequested();
    if (n)
        emit notice(QStringLiteral("Cancelled %1 queued TX fragments (already handed-off bytes cannot be recalled)").arg(n));
    if (armed)
        emit stateChanged();
}
void EventHub::appendRecord(const RawEvent &e) {
    if (m_recorder)
        m_recorder->offer(e);
}
void EventHub::appendScene(const RawEvent &e, bool pending) {
    qint64 n = eventBytes(e);
    m_history.enqueue(e);
    m_health.historyBytes += n;
    while (!m_history.isEmpty() &&
           (m_history.size() > HistoryLimit || m_health.historyBytes > HistoryByteLimit)) {
        m_health.historyBytes -= eventBytes(m_history.dequeue());
        ++m_health.historyEvicted;
    }
    if (!pending)
        return;
    while (!m_pending.isEmpty() &&
           (m_pending.size() >= PendingLimit || m_pendingBytes + n > PendingByteLimit)) {
        m_pendingBytes -= eventBytes(m_pending.dequeue());
        ++m_health.displayDropped;
    }
    if (n > PendingByteLimit) {
        ++m_health.displayDropped;
        return;
    }
    m_pending.enqueue(e);
    m_pendingBytes += n;
}
void EventHub::publish(RawEvent e) {
    e.seq = m_nextSeq++;
    e.monoNs = nowNs();
    if (e.captureMonoNs < 0)
        e.captureMonoNs = e.monoNs;
    if (!e.serial)
        e.data = e.can.data;
    if (e.sourceKey.isEmpty())
        e.sourceKey = QStringLiteral("local/") + e.channel + (e.tx ? "/tx" : "/rx");
    if (!e.sourceSeq)
        e.sourceSeq = ++m_sourceSeq[e.sourceKey];
    if (!e.epoch && !e.sourceKey.startsWith("serial/"))
        e.epoch = m_epoch;
    ++m_health.accepted;
    appendRecord(e);
    appendScene(e);
}
void EventHub::injectMock(const RawEvent &e) {
    if (!m_mockAllowed || m_replay)
        return;
    if (externalCanActive() || (m_recorder && m_physicalCaptureContext) ||
        (e.sourceKey.startsWith("physical/") || e.sourceKey.startsWith("serialtx/"))) {
        emit notice("Mock injection is blocked during physical capture or for reserved physical source keys");
        return;
    }
    if (e.tx) {
        emit notice("Injection cannot bypass simulated TX authorization");
        return;
    }
    RawEvent c = e;
    if (c.serial) {
        if (c.channel != "COM7" || c.data.size() > MaxSerialChunk) {
            ++m_health.ingressDropped;
            emit notice("Invalid mock serial event");
            return;
        }
    } else {
        if (c.can.data.isEmpty() && !c.data.isEmpty())
            c.can.data = c.data;
        if (!validCanChannel(c.channel) || !validateCan(c.can)) {
            ++m_health.ingressDropped;
            emit notice("Invalid mock CAN event");
            return;
        }
    }
    if (m_physicalCaptureContext) {
        m_physicalCaptureContext = false;
        m_physicalCaptureActive = false;
        clearScene();
    }
    publish(c);
}
bool EventHub::beginExternalCan(const QStringList &channels, QString *error) {
    return beginExternalCan(channels, false, error);
}
bool EventHub::beginExternalCan(const QStringList &channels, bool activeBench, QString *error) {
    if (error)
        error->clear();
    if (m_replay || externalCanActive() || m_producer || m_recorder || m_armed || !m_tx.isEmpty())
        return fail(error, "Physical CAN requires idle mode; stop Mock, replay and recording first");
    if (channels.isEmpty() || channels.size() > 2)
        return fail(error, "Select one or both physical CAN channels");
    QStringList checked;
    for (const QString &channel : channels) {
        if (!validCanChannel(channel) || checked.contains(channel))
            return fail(error, "Unknown or duplicate physical CAN channel");
        checked.push_back(channel);
    }
    // New physical acquisition is an explicit new scene. Keep independent
    // serial sessions open, including their per-source epoch/sequence.
    m_physicalCaptureContext = true;
    m_physicalCaptureActive = activeBench;
    m_physicalTxPending = 0;
    m_physicalTxHandedSteadyNs = -1;
    m_physicalTxFrame = {};
    m_externalCanStartSteadyNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    m_externalCanChannels = checked;
    ++m_externalCanEpoch;
    m_externalCanSeq.clear();
    clearScene();
    emit stateChanged();
    return true;
}
void EventHub::endExternalCan() {
    if (!externalCanActive())
        return;
    m_armed = false;
    m_tx.clear();
    m_physicalTxPending = 0;
    m_physicalTxHandedSteadyNs = -1;
    m_externalCanStartSteadyNs = -1;
    m_physicalTxFrame = {};
    m_externalCanChannels.clear();
    m_externalCanSeq.clear();
    emit stateChanged();
}
bool EventHub::externalCanActive() const {
    return !m_externalCanChannels.isEmpty();
}
QStringList EventHub::externalCanChannels() const {
    return m_externalCanChannels;
}
bool EventHub::externalCanTxMode() const {
    return !m_replay && externalCanActive() && m_physicalCaptureActive;
}
void EventHub::setExternalCanTxAuthorized(bool authorized) {
    if (!externalCanActive())
        return;
    authorized = authorized && externalCanTxMode();
    if (!authorized)
        m_tx.clear();
    if (m_armed != authorized) {
        m_armed = authorized;
        emit stateChanged();
    }
}
void EventHub::completeExternalCanTx(quint64 requestId, const QString &channel, const CanPacket &packet,
                                     bool accepted, qint64 captureSteadyNs, const QString &detail) {
    if (!requestId || requestId != m_physicalTxPending)
        return;
    RawEvent event = m_physicalTxFrame;
    const auto handedAt = m_physicalTxHandedSteadyNs;
    m_physicalTxPending = 0;
    m_physicalTxHandedSteadyNs = -1;
    m_physicalTxFrame = {};
    const auto origin = std::chrono::duration_cast<std::chrono::nanoseconds>(m_origin.time_since_epoch()).count();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch()).count();
    const bool exact = event.channel == channel && event.can.id == packet.id &&
        event.can.fd == packet.fd && event.can.extended == packet.extended && event.can.brs == packet.brs &&
        event.can.esi == packet.esi && event.can.data == packet.data && handedAt >= m_externalCanStartSteadyNs &&
        captureSteadyNs >= handedAt && captureSteadyNs >= origin && captureSteadyNs <= now;
    if (accepted && exact && externalCanTxMode()) {
        event.note = "Physical CAN TX accepted by SDK (not wire confirmation)";
        event.sourceKey = physicalCanKey(channel, true);
        event.sourceSeq = ++m_externalCanSeq[event.sourceKey];
        event.epoch = m_externalCanEpoch;
        event.captureMonoNs = captureSteadyNs - origin;
        event.deviceTimestampNs = -1;
        publish(event);
        emit physicalCanTxReceipt(requestId, event.txOwner, event.epoch, event.channel, event.can, true, {});
    } else {
        ++m_health.txRejected;
        const quint64 generation = externalCanGeneration();
        const QString reason = detail.isEmpty() ? QStringLiteral("Physical CAN TX not confirmed; queue stopped") : detail;
        stopAllTx();
        emit notice(reason);
        emit physicalCanTxUnconfirmed(event.txOwner, generation, event.channel, event.can, reason);
        emit physicalCanTxReceipt(requestId, event.txOwner, generation, event.channel, event.can, false, reason);
    }
}
void EventHub::accountExternalCanDrops(quint64 count) {
    if (!externalCanActive())
        return;
    // Saturate in case a driver reports an implausible amount. Do not count a
    // vendor hardware counter unless its definition is verified (worker duty).
    const auto room = std::min(std::numeric_limits<quint64>::max() - m_health.externalCanDropped,
                               std::numeric_limits<quint64>::max() - m_health.ingressDropped);
    count = std::min(count, room);
    m_health.externalCanDropped += count;
    m_health.ingressDropped += count;
}
bool EventHub::injectExternalCan(const QString &channel, const CanPacket &packet, qint64 deviceTimestampNs,
                                 qint64 captureSteadyNs, QString *error) {
    if (error)
        error->clear();
    if (m_replay || !externalCanActive())
        return fail(error, "Physical CAN RX is not open");
    if (!m_externalCanChannels.contains(channel)) {
        accountExternalCanDrops(1);
        return fail(error, "Physical CAN channel is not open");
    }
    const auto sourceSeq = ++m_externalCanSeq[channel];
    QString why;
    const auto origin = std::chrono::duration_cast<std::chrono::nanoseconds>(m_origin.time_since_epoch()).count();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!validateCan(packet, &why) || deviceTimestampNs < -1 ||
        captureSteadyNs < origin || captureSteadyNs < m_externalCanStartSteadyNs || captureSteadyNs > now) {
        accountExternalCanDrops(1);
        return fail(error, why.isEmpty() ? QStringLiteral("Invalid physical RX timestamp") : why);
    }
    RawEvent e;
    e.channel = channel;
    e.can = packet;
    e.data = packet.data;
    e.sourceKey = physicalCanKey(channel);
    e.note = "Physical CAN RX";
    e.sourceSeq = sourceSeq;
    e.epoch = m_externalCanEpoch;
    e.deviceTimestampNs = deviceTimestampNs;
    e.captureMonoNs = captureSteadyNs - origin;
    publish(e);
    return true;
}
QString EventHub::replayCanMode() const {
    return m_replayCanMode;
}
bool EventHub::beginExternalSerial(const QString &channel, bool allowTx) {
    if (m_replay || !validExternalChannel(channel) ||
        (!m_external.contains(channel) && m_external.size() >= 256)) {
        emit notice(QStringLiteral("Cannot begin external serial session"));
        return false;
    }
    auto &state = m_external[channel];
    // A duplicate open notification must not bump the epoch, replace the
    // capability, or reinterpret prior bytes as a new port lifecycle.
    if (state.active && state.explicitLifecycle) {
        emit notice(QStringLiteral("External serial session is already open"));
        return false;
    }
    ++state.epoch;
    state.seq = state.txSeq = 0;
    state.active = true;
    state.explicitLifecycle = true;
    state.allowTx = allowTx;
    return true;
}
quint64 EventHub::externalSerialEpoch(const QString &channel) const {
    const auto state = m_external.constFind(channel);
    return state != m_external.constEnd() && state->active && state->explicitLifecycle ? state->epoch : 0;
}
void EventHub::endExternalSerial(const QString &channel) {
    if (!validExternalChannel(channel))
        return;
    auto it = m_external.find(channel);
    if (it != m_external.end()) {
        it->active = false;
        it->explicitLifecycle = true;
        it->allowTx = false;
    }
}
bool EventHub::injectExternalSerial(const QString &channel, const QByteArray &bytes, QString *error) {
    if (error)
        error->clear();
    if (m_replay)
        return fail(error, "External RX disabled in replay");
    if (!validExternalChannel(channel) || (!m_external.contains(channel) && m_external.size() >= 256)) {
        ++m_health.ingressDropped;
        return fail(error, "Invalid external serial channel");
    }
    if (!m_mockAllowed && !externalSerialEpoch(channel)) {
        ++m_health.ingressDropped;
        return fail(error, "External serial RX requires an explicit open port lifecycle");
    }
    auto &state = m_external[channel];
    if (!state.active) {
        if (state.explicitLifecycle) {
            ++m_health.ingressDropped;
            return fail(error, "External serial session is closed");
        }
        // Legacy/mock direct ingress remains available without opening a device.
        ++state.epoch;
        state.seq = 0;
        state.active = true;
    }
    const quint64 sourceSeq = ++state.seq;
    if (bytes.size() > MaxSerialChunk) {
        ++m_health.ingressDropped;
        return fail(error, "Invalid external serial chunk");
    }
    RawEvent e;
    e.serial = true;
    e.channel = channel;
    e.data = bytes;
    e.sourceKey = "serial/" + channel;
    e.note = "External UART RX";
    e.epoch = state.epoch;
    e.sourceSeq = sourceSeq;
    publish(e);
    return true;
}
bool EventHub::injectExternalSerialTx(const QString &channel, const QByteArray &bytes, QString *error) {
    const auto state = m_external.find(channel);
    if (m_replay || state == m_external.end() || !state->active || !state->explicitLifecycle ||
        !state->allowTx || bytes.isEmpty() || bytes.size() > MaxSerialChunk) {
        ++m_health.txRejected;
        return fail(error, "UART TX completion rejected outside authorized open port lifecycle");
    }
    RawEvent e;
    e.serial = e.tx = true;
    e.channel = channel;
    e.data = bytes;
    e.sourceKey = "serialtx/" + channel;
    e.note = "Physical UART TX bytes accepted by Qt driver (not wire confirmation)";
    e.epoch = state->epoch;
    e.sourceSeq = ++state->txSeq;
    publish(e);
    return true;
}
void EventHub::appendDemoCan(const QString &c, quint32 id, const QByteArray &data) {
    RawEvent e;
    e.channel = c;
    e.can.id = id;
    e.can.data = data;
    e.data = data;
    e.note = "SIM RX";
    injectMock(e);
}
void EventHub::seedDemo() {
    if (!m_mockAllowed || m_replay || externalCanActive() || (m_recorder && m_physicalCaptureContext))
        return;
    appendDemoCan("CAN0", 0x210, QByteArray::fromHex("0102030405060708"));
    appendDemoCan("CAN0", 0x100, "INFO ok\r");
    appendDemoCan("CAN0", 0x100, "\n");
    appendDemoCan("CAN0", 0x580, "OK_1234\r");
    appendDemoCan("CAN0", 0x580, "\n");
    appendDemoCan("CAN1", 0x321, QByteArray::fromHex("AA55"));
    RawEvent e;
    e.channel = "COM7";
    e.serial = true;
    e.data = "[WARN] mock diagnostics\r\n";
    e.note = "SIM UART";
    injectMock(e);
    drain();
}
void EventHub::drainIngress(int limit, quint64 *ingressDroppedAtCutoff) {
    if (ingressDroppedAtCutoff)
        *ingressDroppedAtCutoff = m_health.ingressDropped + m_ingressDroppedBase;
    if (!m_producer)
        return;
    QVector<RawEvent> batch;
    {
        std::lock_guard<std::mutex> g(m_producer->mutex);
        if (ingressDroppedAtCutoff)
            *ingressDroppedAtCutoff += m_producer->dropped;
        while (!m_producer->mailbox.isEmpty() && batch.size() < limit) {
            m_producer->bytes -= eventBytes(m_producer->mailbox.head());
            batch.push_back(m_producer->mailbox.dequeue());
        }
    }
    for (auto &e : batch)
        publish(e);
}
void EventHub::drain() {
    if (!m_replay) {
        drainIngress();
        if (m_armed && m_mockAllowed && isMockRunning()) {
            for (int n = 0; n < 64 && !m_tx.isEmpty(); ++n)
                publish(m_tx.dequeue());
        } else if (m_armed && externalCanTxMode() && !m_physicalTxPending && !m_tx.isEmpty()) {
            // Existing central owner queue remains authoritative. At most one
            // request in flight, at most one handoff per 30 ms UI drain, no retry.
            m_physicalTxFrame = m_tx.dequeue();
            m_physicalTxPending = ++m_physicalTxToken;
            m_physicalTxHandedSteadyNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            const RawEvent request = m_physicalTxFrame; // stable references even on synchronous rejection
            emit physicalCanTxRequested(m_physicalTxPending, request.channel, request.can);
        }
    }
    checkRecorder();
    if (m_pending.isEmpty())
        return;
    // Under a temporary UI stall, amortize model/view notifications with
    // bounded catch-up batches. Normal live and replay animation stay at 256;
    // a high-water backlog can drain 512 or 1024 in one transaction.
    const auto depth = m_pending.size();
    const int budget = m_replay ? BatchLimit : depth > 768 ? 1024 : depth > 384 ? 512 : BatchLimit;
    QVector<RawEvent> batch;
    batch.reserve(qMin(int(depth), budget));
    while (!m_pending.isEmpty() && batch.size() < budget) {
        m_pendingBytes -= eventBytes(m_pending.head());
        batch.push_back(m_pending.dequeue());
    }
    emit eventBatch(batch);
}
QVector<RawEvent> EventHub::snapshot() const {
    QVector<RawEvent> out;
    out.reserve(m_history.size());
    for (const auto &e : m_history)
        out.push_back(e);
    return out;
}
std::optional<qint64> EventHub::retainedEventTime(quint64 seq) const {
    // Live publication and validated replay both append strictly increasing
    // scene sequences. Eviction removes a prefix, so a binary search is safe.
    const auto it = std::lower_bound(m_history.cbegin(), m_history.cend(), seq,
        [](const RawEvent &event, quint64 target) { return event.seq < target; });
    if (it == m_history.cend() || it->seq != seq) return std::nullopt;
    return it->monoNs;
}
bool EventHub::startRecording(const QString &path, QString *error) {
    return startRecording(path, QJsonObject{}, error);
}
bool EventHub::startRecording(const QString &path, const QJsonObject &config, QString *error) {
    return startRecordingBounded(path, config, ReplayMaxFileBytes, ReplayMaxEvents, error);
}
bool EventHub::startRecordingBounded(const QString &path, const QJsonObject &config, qint64 maxFileBytes,
                                      quint64 maxEvents, QString *error) {
    if (error)
        error->clear();
    const QFileInfo target(path);
    if (m_replay || m_recorder || !localTracePath(path) || target.exists() || target.isSymLink())
        return fail(error, "Recording requires a new ordinary local file and idle replay state");
    if (QJsonDocument(config).toJson(QJsonDocument::Compact).size() > MaxConfigBytes)
        return fail(error, "Recording metadata exceeds 64 KiB");
    if (maxFileBytes < 2 * MaxConfigBytes || maxFileBytes > ReplayMaxFileBytes ||
        !maxEvents || maxEvents > ReplayMaxEvents)
        return fail(error, "Recording file/event budget outside replay contract");
    // Drain pre-start events and snapshot counters at a single producer-mailbox cutoff.
    drainIngress(IngressLimit, &m_recordIngressStart);
    m_recordDisplayStart = m_health.displayDropped;
    m_recordExternalCanStart = m_health.externalCanDropped;
    auto r = std::make_unique<Recorder>();
    if (!r->start(path, config, error, m_physicalCaptureContext, m_physicalCaptureActive,
                  maxFileBytes, maxEvents))
        return false;
    m_lastRecordedSequence = 0;
    m_finishedRecordingPath.clear();
    m_finishedRecordingSha256.clear();
    m_recorder = std::move(r);
    emit stateChanged();
    return true;
}
void EventHub::recordCounters() {
    if (!m_recorder)
        return;
    std::lock_guard<std::mutex> g(m_recorder->mutex);
    m_recordedBase += m_recorder->recorded;
    m_recordDroppedBase += m_recorder->dropped;
    m_lastRecordedSequence = m_recorder->lastRecordedSeq;
}
void EventHub::stopRecording() {
    if (!m_recorder)
        return;
    quint64 ingressCutoff = 0;
    drainIngress(IngressLimit, &ingressCutoff);
    m_recorder->stop(deltaCounter(ingressCutoff, m_recordIngressStart),
                     deltaCounter(m_health.displayDropped, m_recordDisplayStart),
                         deltaCounter(m_health.externalCanDropped, m_recordExternalCanStart));
    recordCounters();
    const QString err = m_recorder->error;
    const bool limit = m_recorder->limitReached;
    if (err.isEmpty() && m_recorder->completeSha256.size() == 32) {
        m_finishedRecordingPath = QFileInfo(m_recorder->path).absoluteFilePath();
        m_finishedRecordingSha256 = m_recorder->completeSha256;
    }
    m_recorder.reset();
    if (!err.isEmpty())
        emit notice("Recording stopped: " + err);
    else if (limit)
        emit notice("Recording reached the verified file/event budget; complete footer written, later events not recorded");
    emit stateChanged();
}
QByteArray EventHub::finishedRecordingSha256(const QString &path) const {
    if (path.isEmpty() || m_finishedRecordingPath.isEmpty())
        return {};
    const auto local = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    // Do not attribute a finished capture to a case-only alias (some volumes distinguish it).
    return local == m_finishedRecordingPath ? m_finishedRecordingSha256 : QByteArray{};
}
void EventHub::checkRecorder() {
    if (m_recorder && !m_recorder->active())
        stopRecording();
}
bool EventHub::recording() const {
    return m_recorder && m_recorder->active();
}
void EventHub::clearScene(bool resetHealth) {
    m_replayCursorIndexConfirmed = false;
    m_pending.clear();
    m_history.clear();
    m_pendingBytes = 0;
    m_health.historyBytes = 0;
    m_nextSeq = 1;
    m_sourceSeq.clear();
    if (resetHealth) {
        m_health = HealthStats{};
        m_ingressDroppedBase = 0;
        m_recordedBase = 0;
        m_recordDroppedBase = 0;
        m_lastRecordedSequence = 0;
    }
    emit reset();
}

namespace {
// Observe the opened file, not just a name: replacing it with a different file
// of identical size and timestamp must not publish a derived capture.
QByteArray localFileRevision(const QFile &file) {
    const int fd = file.handle();
    if (fd < 0) return {};
    QByteArray id;
    const auto append = [&](quint64 value) { id += QByteArray::number(value); id += ':'; };
#ifdef Q_OS_WIN
    const auto h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &info) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return {};
    FILE_ID_INFO stable{};
    if (GetFileInformationByHandleEx(h, FileIdInfo, &stable, sizeof(stable))) {
        const QByteArray fileId(reinterpret_cast<const char *>(stable.FileId.Identifier), sizeof(stable.FileId.Identifier));
        if (fileId == QByteArray(fileId.size(), '\0')) return {};
        append(1); append(stable.VolumeSerialNumber); id += fileId.toHex(); id += ':';
    } else {
        // Older local filesystems may expose only the legacy file index. A
        // missing file ID is not evidence that two same-name files are equal.
        if (!info.nFileIndexHigh && !info.nFileIndexLow) return {};
        append(2); append(info.dwVolumeSerialNumber); append(info.nFileIndexHigh); append(info.nFileIndexLow);
    }
    append(quint64(basic.LastWriteTime.QuadPart)); append(quint64(basic.ChangeTime.QuadPart));
#elif defined(Q_OS_UNIX)
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || !st.st_ino) return {};
    append(st.st_dev); append(st.st_ino);
#ifdef Q_OS_MACOS
    append(st.st_mtimespec.tv_sec); append(st.st_mtimespec.tv_nsec);
    append(st.st_ctimespec.tv_sec); append(st.st_ctimespec.tv_nsec);
#else
    append(st.st_mtim.tv_sec); append(st.st_mtim.tv_nsec);
    append(st.st_ctim.tv_sec); append(st.st_ctim.tv_nsec);
#endif
#endif
    return id;
}
bool openRecoverySource(const QString &input, QFile &file, RecoverySource *observed, QString *error) {
    const QFileInfo info(input);
    if (!observed || !localTracePath(input) || !info.isFile() || info.isSymLink())
        return fail(error, QStringLiteral("恢复仅支持已选择的本地普通记录文件。"));
    file.setFileName(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    const auto identity = localFileRevision(file);
    const auto size = file.size();
    if (identity.isEmpty() || size <= 0 || size > EventHub::ReplayMaxFileBytes)
        return fail(error, QStringLiteral("无法确认原记录身份，或文件超出 2 GiB 恢复上限。"));
    *observed = {info.absoluteFilePath(), size, identity};
    return true;
}
bool sameRecoverySource(const RecoverySource &expected, const RecoverySource &actual, QString *error) {
    return (expected.path == actual.path && expected.bytes == actual.bytes &&
            !expected.identity.isEmpty() && expected.identity == actual.identity) ||
           fail(error, QStringLiteral("原记录已被更换或修改。未保存恢复文件，请重新选择原记录。"));
}
enum class OutputKind { Csv, Recovery, FaultWindow };
bool beginNewOutput(const QString &, QTemporaryFile &, OutputKind, QString *);
bool publishNewOutput(QTemporaryFile &, const QString &, QString *);
} // namespace
bool EventHub::inspectRecoverySource(const QString &input, RecoverySource *observed, QString *error) {
    if (error) error->clear();
    if (observed) *observed = {};
    QFile file;
    return openRecoverySource(input, file, observed, error);
}
bool EventHub::beginRecoveredPrefix(const QString &path, QTemporaryFile &stage, QString *error) {
    return beginNewOutput(path, stage, OutputKind::Recovery, error);
}
bool EventHub::writeRecoveredPrefix(const RecoverySource &chosen, int borrowedFd, RecoveryResult *result,
                                    QString *error, ReplayCancel cancelled, ReplayProgress progress) {
    if (error) error->clear();
    if (result) *result = {};
    const auto check = [&] { return !(cancelled && cancelled()) || fail(error, QStringLiteral("已取消恢复。")); };
    QFile source;
    RecoverySource seen;
    if (!check() || !openRecoverySource(chosen.path, source, &seen, error) ||
        !sameRecoverySource(chosen, seen, error)) return false;
    const QFileInfo info(chosen.path);
    const qint64 sourceSize = seen.bytes, total = sourceSize * 2;
    if (progress) progress(0, total);
    const QByteArray originalHeader = source.readLine(MaxTraceLine);
    QJsonParseError pe{};
    const auto originalDoc = QJsonDocument::fromJson(originalHeader, &pe);
    const auto original = originalDoc.object();
    if (originalHeader.size() >= MaxTraceLine || !originalHeader.endsWith('\n') ||
        pe.error != QJsonParseError::NoError || !originalDoc.isObject() ||
        original["type"].toString() != "radardesk" || original["schema"].toInt(-1) != 2 ||
        !validTraceHeaderMode(original, 2))
        return fail(error, "Recovery requires a valid RadarDesk schema2 header");
    if (original.contains("config") &&
        (!original["config"].isObject() ||
         QJsonDocument(original["config"].toObject()).toJson(QJsonDocument::Compact).size() > MaxConfigBytes))
        return fail(error, "Invalid/oversized original metadata");
    qint64 prefixBytes = 0;
    const qint64 startOffset = source.pos();
    // Bound both retained prefix file bytes and decoded replay memory. Leave space
    // for a replacement header/footer so the derived file can actually be reopened.
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    quint64 count = 0, prev = 0;
    QHash<QString, QPair<quint64, quint64>> sourceOrder;
    qint64 prevTime = -1;
    QString reason = QStringLiteral("Incomplete capture: missing terminal footer");
    while (!source.atEnd()) {
        if (!check()) return false;
        if (progress && count && count % 512 == 0) progress(source.pos(), total);
        const QByteArray line = source.readLine(MaxTraceLine);
        if (!line.endsWith('\n') || line.size() >= MaxTraceLine) {
            reason = QStringLiteral("Stopped before incomplete or oversized line");
            break;
        }
        const auto doc = QJsonDocument::fromJson(line, &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
            reason = QStringLiteral("Stopped before malformed JSON record");
            break;
        }
        auto o = doc.object();
        if (o["type"].toString() == "footer") {
            quint64 expected = 0, dropped = 0, ingress = 0, display = 0, ext = 0;
            const bool valid =
                parseUnsignedString(o["count"], &expected) && parseUnsignedString(o["dropped"], &dropped) &&
                (!o.contains("ingressDropped") || parseUnsignedString(o["ingressDropped"], &ingress)) &&
                (!o.contains("displayDropped") || parseUnsignedString(o["displayDropped"], &display)) &&
                (!o.contains("externalCanDropped") ||
                 (physicalTraceHeader(original) && parseUnsignedString(o["externalCanDropped"], &ext) &&
                  ext <= ingress)) &&
                expected == count && o["sha256"].toString() == QString::fromLatin1(checksum.result().toHex());
            if (valid && source.atEnd() && source.error() == QFileDevice::NoError)
                return fail(error, "The original recording already has a valid complete footer");
            reason = valid ? QStringLiteral("Stopped at valid footer followed by extra data")
                           : QStringLiteral("Original footer invalid or checksum mismatch");
            break;
        }
        RawEvent event;
        if (!parseEvent(o, &event, 2) ||
            !validEventMode(event, physicalTraceHeader(original), activeTraceHeader(original)) ||
            (physicalTraceHeader(original) && !validPhysicalOrder(event, sourceOrder)) || event.seq <= prev ||
            event.monoNs < prevTime) {
            reason = QStringLiteral("Stopped before invalid or non-monotonic event");
            break;
        }
        if (count >= ReplayMaxEvents ||
            prefixBytes + line.size() > ReplayMaxFileBytes - 2LL * MaxConfigBytes) {
            reason = QStringLiteral("Stopped at bounded replay capacity; remaining source not processed");
            break;
        }
        prev = event.seq;
        prevTime = event.monoNs;
        prefixBytes += line.size();
        checksum.addData(line);
        ++count;
    }
    if (source.error() != QFileDevice::NoError)
        reason = QStringLiteral("Stopped after a source read error");
    if (!count)
        return fail(error, "No contiguous valid event prefix to recover");
    const QString digest = QString::fromLatin1(checksum.result().toHex());
    // The new digest certifies the preserved prefix bytes only. It cannot
    // establish the integrity/authenticity, event count or loss of the original.
    QJsonObject recovery{{"reason", reason},
                         {"originalName", info.fileName().left(256)},
                         {"originalSizeAtOpen", QString::number(sourceSize)},
                         {"prefixEventCount", QString::number(count)},
                         {"prefixBytes", QString::number(prefixBytes)},
                         {"prefixSha256", digest},
                         {"originalLossUnknown", true},
                         {"originalIntegrityUnverified", true}};
    auto config = original["config"].toObject();
    config["recovery"] = recovery;
    if (QJsonDocument(config).toJson(QJsonDocument::Compact).size() > MaxConfigBytes)
        config = QJsonObject{{"recovery", recovery}, {"originalMetadataOmitted", true}};
    QJsonObject header{{"type", "radardesk"},
                       {"schema", 2},
                       {"source", original["source"]},
                       {"canMode", activeTraceHeader(original)     ? "physical-active"
                                   : physicalTraceHeader(original) ? "physical-rx"
                                                                   : "mock"},
                       {"timebase", "monotonic_ns"},
                       {"metadataKind", "recovery-prefix"},
                       {"createdUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                       {"config", config}};
    QJsonObject footer{
        {"type", "footer"}, {"count", QString::number(count)}, {"dropped", "0"}, {"sha256", digest}};
    const QByteArray headerBytes = jsonLine(header), footerBytes = jsonLine(footer);
    if (prefixBytes + headerBytes.size() + footerBytes.size() > ReplayMaxFileBytes)
        return fail(error, "Recovered data exceeds replay limit");
    QFile out; // worker-local wrapper; the owner's stage outlives the worker
    if (!check()) return false;
    if (borrowedFd < 0 || !out.open(borrowedFd, QIODevice::WriteOnly, QFileDevice::DontCloseHandle))
        return fail(error, QStringLiteral("未能写入私有恢复临时文件。"));
    if (progress) progress(sourceSize, total);
    // Second pass copies the exact validated prefix; its own digest is checked
    // before the owner decides whether publication is still wanted.
    QCryptographicHash copied(QCryptographicHash::Sha256);
    bool written = source.seek(0) && source.read(originalHeader.size()) == originalHeader &&
                   source.seek(startOffset) && out.write(headerBytes) == headerBytes.size();
    qint64 left = prefixBytes;
    while (written && left > 0) {
        if (!check()) return false;
        const QByteArray chunk = source.read(qMin(left, 1024LL * 1024));
        if (chunk.isEmpty()) {
            written = false;
            break;
        }
        copied.addData(chunk);
        written = out.write(chunk) == chunk.size();
        left -= chunk.size();
        if (progress) progress(sourceSize + prefixBytes - left, total);
    }
    written = written && left == 0 && QString::fromLatin1(copied.result().toHex()) == digest &&
              source.size() == sourceSize && out.write(footerBytes) == footerBytes.size() && out.flush();
    out.close();
    if (!written || chosen.identity != localFileRevision(source))
        return fail(error, QStringLiteral("恢复前缀复制失败，或原记录已改变。"));
    if (!check()) return false;
    if (progress) progress(total, total);
    if (!check()) return false;
    if (result)
        *result = RecoveryResult{count, prefixBytes, reason};
    return true;
}
bool EventHub::publishRecoveredPrefix(const RecoverySource &source, QTemporaryFile &stage, const QString &path,
                                      QString *error) {
    QFile file;
    RecoverySource now;
    return openRecoverySource(source.path, file, &now, error) && sameRecoverySource(source, now, error) &&
           publishNewOutput(stage, path, error);
}
bool EventHub::recoverPrefix(const QString &input, const QString &output, RecoveryResult *result, QString *error) {
    if (result) *result = {};
    RecoverySource source;
    RecoveryResult work;
    QTemporaryFile stage;
    if (!inspectRecoverySource(input, &source, error) || !beginRecoveredPrefix(output, stage, error) ||
        !writeRecoveredPrefix(source, stage.handle(), &work, error) ||
        !publishRecoveredPrefix(source, stage, output, error)) return false;
    if (result) *result = work;
    return true;
}

namespace {
// Preserve format compatibility: uncommon legacy channel labels can still be
// replayed/exported. Never place control characters or bidi overrides in selectors.
bool selectableReplayUart(const QString &s) {
    if (s.isEmpty() || s.size() > 128 || !s.isValidUtf16() || s != s.trimmed()) return false;
    return std::none_of(s.cbegin(), s.cend(), [](QChar c) {
        return c.category() == QChar::Other_Control || c.category() == QChar::Other_Format ||
               c.category() == QChar::Separator_Line || c.category() == QChar::Separator_Paragraph;
    });
}
struct ReplaySourceCollector {
    ReplaySources result;
    QSet<QString> seenUart, uartHints, canHints;
    explicit ReplaySourceCollector(const QJsonObject &config) {
        const auto profiles = config.value("profiles").toObject();
        static const QRegularExpression com(QStringLiteral("^COM[0-9]+$"));
        for (auto it = profiles.begin(); it != profiles.end(); ++it) {
            const auto profile = it.value().toObject();
            const QString alias = profile.value("channel").toString();
            // Historical profile blobs did not store a media type. Only use
            // recognizable terminal shapes; arbitrary metadata is not evidence.
            const bool canShape = it.key()=="logDock" || it.key()=="consoleDock" || profile.value("rx").isString();
            const bool uartShape = it.key()=="uartDock" && !profile.contains("rx");
            const bool isCan = canShape && !uartShape && validCanChannel(alias);
            const bool looksUart = com.match(alias).hasMatch() || (alias.startsWith("SERIAL:") && alias.size()>7);
            if (!isCan && (canShape || profile.contains("rx") || !selectableReplayUart(alias) ||
                           (!uartShape && !looksUart))) continue;
            auto &hints = isCan ? canHints : uartHints;
            if (hints.size() < ReplaySources::MaxProfileHints || hints.contains(alias)) hints.insert(alias);
            else (isCan ? result.canHintsLimited : result.uartHintsLimited) = true;
        }
    }
    void observe(const RawEvent &e) {
        if (!e.serial) {
            // Already restricted to valid CAN aliases by parseEvent: the list
            // stays tiny, holds actual input names, and needs no per-row allocation.
            if (!result.can.contains(e.channel)) {
                result.can.append(e.channel);
                canHints.remove(e.channel);
            }
        } else {
            if (e.data.isEmpty() || seenUart.contains(e.channel)) return; // no bytes / already accounted
            // Even after the selector cap, a known declaration must not be
            // called unobserved if it subsequently appeared in the file.
            uartHints.remove(e.channel);
            if (!selectableReplayUart(e.channel)) { result.uartUnselectable = true; return; }
            if (seenUart.size() == ReplaySources::MaxUartAliases) { result.uartLimited = true; return; }
            seenUart.insert(e.channel);
        }
    }
    ReplaySources finish() {
        result.can.sort();
        result.uart = seenUart.values();
        result.declaredCanOnly = canHints.values(); result.declaredUartOnly = uartHints.values();
        result.uart.sort(); result.declaredCanOnly.sort(); result.declaredUartOnly.sort();
        return result;
    }
};
} // namespace
struct EventHub::ReplayArchive {
    struct Block {
        qint64 offset = 0, bytes = 0, firstNs = 0, lastNs = 0;
        quint64 firstIndex = 0, firstSeq = 0, lastSeq = 0;
        int count = 0;
        QByteArray digest;
    };
    QString path;
    QByteArray sha256; // complete original bytes, including metadata, BOM and line endings
    // ASC is a bounded, read-only external dialect. Retain immutable parsed rows, but recheck
    // the indexed original byte ranges before later playback, seeks and whole-archive searches.
    QVector<RawEvent> ascRows;
    qint64 size = 0;
    QDateTime modified;
    int schema = 0;
    bool physical = false, active = false, faultWindow = false;
    QJsonObject config;
    ReplaySources sources;
    bool recoveredPrefix = false;
    QVector<Block> blocks;
    QByteArray header, footer;
    qint64 footerOffset = 0, firstNs = 0, lastNs = 0;
    quint64 count = 0, dropped = 0, ingress = 0, display = 0, external = 0;
    bool hasIngressDeclaration = false, hasDisplayDeclaration = false, hasExternalDeclaration = false;
    QVector<RawEvent> tail;
    qint64 tailBytes = 0;

    bool open(QFile &f, QString *error) const {
        const QFileInfo info(path);
        if (!localTracePath(path) || !info.isFile() || info.isSymLink() || info.size() != size ||
            info.lastModified() != modified)
            return fail(error, "Replay source changed; reopen and validate the original file");
        f.setFileName(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() != size)
            return fail(error, "Replay source is no longer accessible");
        if (f.read(header.size()) != header ||
            (!footer.isEmpty() && (!f.seek(footerOffset) || f.read(footer.size()) != footer)))
            return fail(error, "Replay header/footer changed; reopen and validate");
        return true;
    }
    bool checkBlock(QFile &f, int n, QByteArray &bytes, QString *error) const {
        if (n < 0 || n >= blocks.size())
            return fail(error, "Replay index is outside validated bounds");
        const auto &b = blocks[n];
        if (!f.seek(b.offset))
            return fail(error, "Replay block seek failed");
        bytes = f.read(b.bytes);
        if (bytes.size() != b.bytes ||
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != b.digest)
            return fail(error, "Replay block changed or truncated; reopen and validate");
        return true;
    }
    bool readBlock(QFile &f, int n, QVector<RawEvent> &out, QString *error) const {
        QByteArray bytes;
        if (!checkBlock(f, n, bytes, error))
            return false;
        const auto &b = blocks[n];
        if (!ascRows.isEmpty()) {
            if (b.firstIndex + quint64(b.count) > quint64(ascRows.size()))
                return fail(error, QStringLiteral("ASC 索引越界"));
            out = ascRows.mid(qsizetype(b.firstIndex), b.count);
            return true;
        }
        out.clear();
        out.reserve(b.count);
        qsizetype start = 0;
        while (start < bytes.size()) {
            const auto newline = bytes.indexOf('\n', start);
            if (newline < start || newline - start + 1 >= MaxTraceLine)
                return fail(error, "Invalid indexed replay record");
            QJsonParseError pe{};
            const auto doc = QJsonDocument::fromJson(bytes.mid(start, newline - start + 1), &pe);
            RawEvent e;
            if (pe.error != QJsonParseError::NoError || !doc.isObject() ||
                !parseEvent(doc.object(), &e, schema) || !validEventMode(e, physical, active))
                return fail(error, "Invalid indexed replay record");
            out.append(std::move(e));
            start = newline + 1;
        }
        if (out.size() != b.count || out.isEmpty() || out.first().monoNs != b.firstNs ||
            out.last().monoNs != b.lastNs)
            return fail(error, "Replay block index verification failed");
        return true;
    }
    int blockForIndex(quint64 index) const {
        if (index >= count)
            return -1;
        const auto it = std::upper_bound(blocks.cbegin(), blocks.cend(), index,
                                         [](quint64 i, const Block &b) { return i < b.firstIndex; });
        return int(it - blocks.cbegin()) - 1;
    }
    bool verifySuffix(quint64 begin, quint64 end, QString *error) const {
        QFile f;
        if (!open(f, error))
            return false;
        if (begin == end)
            return true;
        const int lo = blockForIndex(begin), hi = blockForIndex(end - 1);
        QByteArray bytes;
        for (int i = lo; i <= hi; ++i)
            if (!checkBlock(f, i, bytes, error))
                return false;
        return true;
    }
    // Locate exact global index of first time >= (or >) cutoff. Nondecreasing
    // times include equal-time records across block boundaries.
    bool timeIndex(QFile &f, qint64 cutoff, bool upper, quint64 &index, QString *error) const {
        const auto it =
            std::lower_bound(blocks.cbegin(), blocks.cend(), cutoff, [upper](const Block &b, qint64 t) {
                return upper ? b.lastNs <= t : b.lastNs < t;
            });
        if (it == blocks.cend()) {
            index = count;
            return true;
        }
        QVector<RawEvent> events;
        if (!readBlock(f, int(it - blocks.cbegin()), events, error))
            return false;
        const auto e =
            std::lower_bound(events.cbegin(), events.cend(), cutoff, [upper](const RawEvent &row, qint64 t) {
                return upper ? row.monoNs <= t : row.monoNs < t;
            });
        index = it->firstIndex + quint64(e - events.cbegin());
        return true;
    }
    // Native schema2 rows can be exported verbatim: the initial full validation and
    // this fresh block digest cover every selected byte, including CRLF and unknown
    // extensions. Never reserialize explicit "esi":false into a missing observation.
    bool visitNativeLines(QFile &f, quint64 begin, quint64 end,
                          const std::function<bool(const QByteArray &)> &fn, QString *error) const {
        if (schema != 2 || begin >= end || end > count)
            return fail(error, "Invalid native trace range");
        for (int n = blockForIndex(begin); n <= blockForIndex(end - 1); ++n) {
            QByteArray bytes;
            if (!checkBlock(f, n, bytes, error)) return false;
            const auto &block = blocks[n];
            qsizetype start = 0;
            for (int j = 0; j < block.count; ++j) {
                const qsizetype newline = bytes.indexOf('\n', start);
                if (newline < 0) return fail(error, "Invalid native trace line");
                const auto index = block.firstIndex + quint64(j);
                if (index >= begin && index < end && !fn(bytes.mid(start, newline - start + 1)))
                    return false;
                start = newline + 1;
            }
            if (start != bytes.size()) return fail(error, "Native trace block length mismatch");
        }
        return true;
    }
    bool visit(QFile &f, quint64 begin, quint64 end, const std::function<bool(const RawEvent &)> &fn,
               QString *error) const {
        if (begin > end || end > count)
            return fail(error, "Invalid indexed replay range");
        if (begin == end)
            return true;
        QVector<RawEvent> rows;
        for (int n = blockForIndex(begin); n <= blockForIndex(end - 1); ++n) {
            if (!readBlock(f, n, rows, error))
                return false;
            const auto offset = blocks[n].firstIndex;
            const auto lo = qMax(begin, offset) - offset;
            const auto hi = qMin(end, offset + quint64(rows.size())) - offset;
            for (quint64 j = lo; j < hi; ++j)
                if (!fn(rows.at(qsizetype(j))))
                    return false;
        }
        return true;
    }
};
struct EventHub::PreparedSeek {
    ReplayArchivePtr archive;
    qint64 position = 0, bytes = 0;
    quint64 index = 0;
    // For exact ordinal seeks, the confirmed prefix may stop before others
    // at the same original timestamp. Do not imply complete time coverage.
    bool timePrefixConfirmed = true;
    QVector<RawEvent> rows;
};

EventHub::ReplayArchivePtr EventHub::prepareReplay(const QString &path, QString *error, ReplayCancel cancel,
                                                   ReplayProgress progress) {
    if (error)
        error->clear();
    const QFileInfo info(path);
    if (!localTracePath(path) || !info.isFile() || info.isSymLink()) {
        fail(error, "Trace must be an ordinary local file (not a symbolic link)");
        return {};
    }
    auto a = std::make_shared<ReplayArchive>();
    a->path = info.absoluteFilePath();
    a->size = info.size();
    a->modified = info.lastModified();
    QFile f(a->path);
    if (!f.open(QIODevice::ReadOnly) || a->size <= 0 || a->size > ReplayMaxFileBytes || f.size() != a->size) {
        fail(error, "Trace unavailable or exceeds 2 GiB replay file limit");
        return {};
    }
    if (info.suffix().compare("asc", Qt::CaseInsensitive) == 0) {
        if (a->size > asc::MaxBytes) {
            fail(error, QStringLiteral("ASC 超过 16 MiB 上限；未导入任何部分。"));
            return {};
        }
        const auto bytes = f.read(asc::MaxBytes + 1);
        if (bytes.size() != a->size || f.error() != QFileDevice::NoError) {
            fail(error, QStringLiteral("ASC 读取不完整或源文件已变化"));
            return {};
        }
        asc::ReadResult result;
        if (!asc::read(bytes, result, error, cancel, progress))
            return {};
        a->config = QJsonObject{{"externalFormat", "ASC"},
                                {"ascChannels", QStringLiteral("1 → CAN0; 2 → CAN1")},
                                {"ascTime", QStringLiteral("原文件起点偏移；非本机或硬件时间")},
                                {"ascDateText", result.dateText},
                                {"ascTriggerText", result.triggerText},
                                {"classicFrames", result.can},
                                {"fdFrames", result.fd},
                                {"commentLines", result.comments}};
        ReplaySourceCollector sources(a->config);
        a->header = bytes.left(result.rows.first().begin);
        a->footerOffset = result.rows.last().end;
        a->footer = bytes.mid(a->footerOffset);
        a->ascRows.reserve(result.rows.size());
        a->count = quint64(result.rows.size());
        a->firstNs = result.rows.first().event.monoNs;
        a->lastNs = result.rows.last().event.monoNs;
        for (qsizetype first = 0; first < result.rows.size(); first += 256) {
            if (cancel && cancel()) {
                fail(error, QStringLiteral("ASC 打开已取消"));
                return {};
            }
            const auto stop = qMin(first + 256, result.rows.size());
            ReplayArchive::Block block;
            block.firstIndex = quint64(first);
            block.count = int(stop - first);
            block.offset = result.rows[first].begin;
            block.bytes =
                (stop < result.rows.size() ? result.rows[stop].begin : a->footerOffset) - block.offset;
            block.firstSeq = result.rows[first].event.seq;
            block.lastSeq = result.rows[stop - 1].event.seq;
            block.firstNs = result.rows[first].event.monoNs;
            block.lastNs = result.rows[stop - 1].event.monoNs;
            block.digest = QCryptographicHash::hash(QByteArrayView(bytes).sliced(block.offset, block.bytes),
                                                    QCryptographicHash::Sha256);
            a->blocks.push_back(std::move(block));
            for (auto i = first; i < stop; ++i) {
                auto &row = result.rows[i].event;
                sources.observe(row);
                a->ascRows.push_back(std::move(row));
            }
        }
        auto tailStart = a->ascRows.size();
        while (tailStart > 0 && a->ascRows.size() - tailStart < HistoryLimit) {
            const auto n = eventBytes(a->ascRows[tailStart - 1]);
            if (n > HistoryByteLimit - a->tailBytes)
                break;
            a->tailBytes += n;
            --tailStart;
        }
        a->tail = a->ascRows.mid(tailStart);
        a->sources = sources.finish();
        if (!a->verifySuffix(0, a->count, error))
            return {};
        if (cancel && cancel()) {
            fail(error, QStringLiteral("ASC 打开已取消"));
            return {};
        }
        a->sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        if (progress)
            progress(a->size, a->size);
        return a;
    }
    a->header = f.readLine(MaxTraceLine);
    QJsonParseError pe{};
    auto doc = QJsonDocument::fromJson(a->header, &pe);
    const auto h = doc.object();
    a->schema = h["schema"].toInt(-1);
    if (!doc.isObject() || !a->header.endsWith('\n') || a->header.size() >= MaxTraceLine ||
        pe.error != QJsonParseError::NoError || h["type"].toString() != "radardesk" ||
        (a->schema != 1 && a->schema != 2) || !validTraceHeaderMode(h, a->schema) ||
        (h.contains("config") &&
         (!h["config"].isObject() ||
          QJsonDocument(h["config"].toObject()).toJson(QJsonDocument::Compact).size() > MaxConfigBytes))) {
        fail(error, "Invalid RadarDesk trace header or oversized metadata");
        return {};
    }
    a->config = h["config"].toObject();
    a->faultWindow = h["metadataKind"].toString() == "fault-window";
    ReplaySourceCollector sources(a->config);
    a->physical = physicalTraceHeader(h);
    a->active = activeTraceHeader(h);
    a->recoveredPrefix = declaresRecoveredPrefix(h);
    QHash<QString, QPair<quint64, quint64>> sourceOrder;
    quint64 prev = 0;
    qint64 prevTime = -1;
    QCryptographicHash checksum(QCryptographicHash::Sha256), blockHash(QCryptographicHash::Sha256),
        whole(QCryptographicHash::Sha256);
    whole.addData(a->header);
    ReplayArchive::Block block;
    QQueue<RawEvent> tail;
    auto finishBlock = [&] {
        if (!block.count)
            return;
        block.digest = blockHash.result();
        a->blocks.append(block);
        block = ReplayArchive::Block{};
        blockHash.reset();
    };
    if (progress)
        progress(0, a->size);
    while (!f.atEnd()) {
        if (cancel && cancel()) {
            fail(error, "Replay preparation cancelled");
            return {};
        }
        const qint64 offset = f.pos();
        const QByteArray line = f.readLine(MaxTraceLine);
        whole.addData(line);
        if (!line.endsWith('\n') || line.size() >= MaxTraceLine || f.pos() > a->size) {
            fail(error, "Incomplete or oversized trace record");
            return {};
        }
        doc = QJsonDocument::fromJson(line, &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject() || !a->footer.isEmpty()) {
            fail(error, "Invalid trace JSON or data after footer");
            return {};
        }
        const auto o = doc.object();
        if (a->schema == 2 && o["type"].toString() == "footer") {
            quint64 expected = 0;
            if (!parseUnsignedString(o["count"], &expected) ||
                !parseUnsignedString(o["dropped"], &a->dropped) ||
                (o.contains("ingressDropped") && !parseUnsignedString(o["ingressDropped"], &a->ingress)) ||
                (o.contains("displayDropped") && !parseUnsignedString(o["displayDropped"], &a->display)) ||
                (o.contains("externalCanDropped") &&
                 (!a->physical || !parseUnsignedString(o["externalCanDropped"], &a->external) ||
                  a->external > a->ingress)) ||
                expected != a->count ||
                o["sha256"].toString() != QString::fromLatin1(checksum.result().toHex())) {
                fail(error, "Trace footer count/checksum mismatch");
                return {};
            }
            // The fields are optional in valid historical schema2. Retain
            // presence only; existing numerical counters and validation stay unchanged.
            a->hasIngressDeclaration = o.contains("ingressDropped");
            a->hasDisplayDeclaration = o.contains("displayDropped");
            a->hasExternalDeclaration = o.contains("externalCanDropped");
            a->footer = line;
            a->footerOffset = offset;
            continue;
        }
        RawEvent e;
        if (a->count >= ReplayMaxEvents || !parseEvent(o, &e, a->schema) ||
            !validEventMode(e, a->physical, a->active) ||
            (a->physical && !validPhysicalOrder(e, sourceOrder)) || e.seq <= prev || e.monoNs < prevTime) {
            fail(error, "Invalid trace event, non-monotonic order or replay event limit exceeded");
            return {};
        }
        sources.observe(e);
        if (block.count && (block.count >= 512 || block.bytes + line.size() > 1024 * 1024))
            finishBlock();
        if (!block.count) {
            block.offset = offset;
            block.firstIndex = a->count;
            block.firstNs = e.monoNs;
            block.firstSeq = e.seq;
            if (progress)
                progress(offset, a->size);
        }
        block.bytes += line.size();
        ++block.count;
        block.lastNs = e.monoNs;
        block.lastSeq = e.seq;
        blockHash.addData(line);
        if (a->schema == 2)
            checksum.addData(line);
        if (!a->count)
            a->firstNs = e.monoNs;
        a->lastNs = e.monoNs;
        ++a->count;
        prev = e.seq;
        prevTime = e.monoNs;
        a->tailBytes += eventBytes(e);
        tail.enqueue(std::move(e));
        while (tail.size() > HistoryLimit || a->tailBytes > HistoryByteLimit)
            a->tailBytes -= eventBytes(tail.dequeue());
    }
    finishBlock();
    if (f.error() != QFileDevice::NoError || f.pos() != a->size || (a->schema == 2 && a->footer.isEmpty()) ||
        (cancel && cancel())) {
        fail(error, "Trace incomplete, changed, missing integrity footer or preparation cancelled");
        return {};
    }
    // Verify identity again; same-size malicious changes to unread blocks will
    // also fail their stored SHA-256 before any future lazy delivery.
    QFile proof;
    if (!a->open(proof, error))
        return {};
    a->sources = sources.finish();
    a->tail = std::move(tail);
    a->sha256 = whole.result();
    if (progress)
        progress(a->size, a->size);
    return a;
}
ReplaySources EventHub::replaySources() const {
    return m_replayArchive ? m_replayArchive->sources : ReplaySources{};
}
EventHub::ReplayArchivePtr EventHub::replayArchive() const {
    return m_replayArchive;
}
int EventHub::replayArchiveSchema() const {
    return m_replayArchive ? m_replayArchive->schema : -1;
}
EventHub::ReplayDeclaredLosses EventHub::replayDeclaredLosses() const {
    ReplayDeclaredLosses result;
    const auto a = m_replayArchive;
    if (!a || !m_replay)
        return result;
    result.archiveAvailable = true;
    result.recoveredPrefix = a->recoveredPrefix;
    if (a->schema != 2)
        return result;          // ASC and legacy schema1 have no native footer declarations.
    result.record = a->dropped; // mandatory verified schema2 footer field
    if (a->hasIngressDeclaration)
        result.ingress = a->ingress;
    if (a->hasDisplayDeclaration)
        result.display = a->display;
    if (a->hasExternalDeclaration)
        result.externalCan = a->external;
    return result;
}
EventHub::ReplayDeclaredLosses EventHub::replaySourceSessionLosses() const {
    auto loss = replayDeclaredLosses();
    const auto a = m_replayArchive;
    if (!loss.archiveAvailable || !a->faultWindow)
        return loss;
    // A slice's mandatory footer.dropped belongs to its own writer, not
    // the original recording. Older slice exporters fabricated missing zeros;
    // keep them readable without promoting the old values to original evidence.
    loss.faultWindow = true;
    const auto source = readFaultWindowLoss(a->config, a->physical);
    loss.ingress = source.ingress;
    loss.display = source.display;
    loss.record = source.record;
    loss.externalCan = source.externalCan;
    return loss;
}
QString EventHub::replayFilePath(const ReplayArchivePtr &a) {
    return a ? a->path : QString{};
}
QByteArray EventHub::replayFileSha256(const ReplayArchivePtr &a) {
    return a ? a->sha256 : QByteArray{};
}
bool EventHub::inspectReplayEvent(const ReplayArchivePtr &a, quint64 seq, qint64 ns, RawEvent *row,
                                  QString *error) {
    if (error)
        error->clear();
    if (!a || !row || !seq || ns < 0)
        return fail(error, QStringLiteral("没有可核验的原始事件"));
    const auto it = std::lower_bound(a->blocks.cbegin(), a->blocks.cend(), seq,
                                     [](const auto &b, quint64 target) { return b.lastSeq < target; });
    if (it == a->blocks.cend() || seq < it->firstSeq || ns < it->firstNs || ns > it->lastNs)
        return fail(error, QStringLiteral("当前记录不存在这个原始序号与纳秒时标"));
    QFile f;
    QVector<RawEvent> rows;
    if (!a->open(f, error) || !a->readBlock(f, int(it - a->blocks.cbegin()), rows, error))
        return false;
    for (const auto &r : rows)
        if (r.seq == seq && r.monoNs == ns) {
            *row = r;
            return true;
        }
    return fail(error, QStringLiteral("当前记录不存在这个原始序号与纳秒时标"));
}
quint64 EventHub::replayArchiveEventCount() const {
    return m_replayArchive ? m_replayArchive->count : 0;
}
quint64 EventHub::replayCursorIndex() const {
    return m_replayArchive ? m_replayIndex : 0;
}
bool EventHub::parseReplayCanQuery(const QString &channel, const QString &idText, bool extended,
                                   const QString &hex, ReplayCanQuery *out, QString *error) {
    if (error) error->clear();
    if (!out || !validCanChannel(channel))
        return fail(error, QStringLiteral("请选择有效的 CAN 记录通道"));
    if (idText.size() > 32 || hex.size() > 512)
        return fail(error, QStringLiteral("ID 或 HEX 模式过长"));
    const auto id = idText.trimmed();
    static const QRegularExpression decimal(QStringLiteral("^[0-9]{1,10}$"));
    static const QRegularExpression hexadecimal(QStringLiteral("^0[xX][0-9A-Fa-f]{1,8}$"));
    bool ok = false;
    quint64 value = 0;
    if (decimal.match(id).hasMatch()) value = id.toULongLong(&ok, 10);
    else if (hexadecimal.match(id).hasMatch()) value = id.mid(2).toULongLong(&ok, 16);
    if (!ok || value > (extended ? 0x1fffffffU : 0x7ffU))
        return fail(error, QStringLiteral("请输入精确 ID（十进制或 0x…；须符合所选标准/扩展格式）"));
    ReplayCanQuery query;
    query.channel = channel;
    query.id = quint32(value);
    query.extended = extended;
    const auto h = hex.trimmed();
    if (!h.isEmpty()) {
        static const QRegularExpression token(QStringLiteral(R"(^(?:[0-9A-Fa-f]{2}|\?\?)$)"));
        static const QRegularExpression contiguous(QStringLiteral(R"(^(?:[0-9A-Fa-f]{2}|\?\?)+$)"));
        static const QRegularExpression separators(QStringLiteral(R"([\s,:-]+)"));
        auto parts = h.split(separators, Qt::SkipEmptyParts);
        if (parts.size() == 1 && contiguous.match(parts[0]).hasMatch()) {
            const auto compact = parts[0];
            parts.clear();
            for (qsizetype i = 0; i < compact.size(); i += 2) parts.append(compact.mid(i, 2));
        }
        if (parts.isEmpty() || parts.size() > 64)
            return fail(error, QStringLiteral("HEX 需 1–64 个双位字节；?? 为单字节通配"));
        for (const auto &part : parts) {
            if (!token.match(part).hasMatch())
                return fail(error, QStringLiteral("HEX 格式错误：例 12 ?? 34（连续双位字节）"));
            query.payload.append(part == QStringLiteral("??") ? -1 : part.toInt(nullptr, 16));
        }
    }
    *out = std::move(query);
    return true;
}
EventHub::ReplayCanSearchResultPtr EventHub::findReplayCan(const ReplayArchivePtr &a,
                                                          const ReplayCanQuery &query,
                                                          quint64 begin, quint64 end,
                                                          ReplayMatchDirection direction,
                                                          ReplayCancel cancel,
                                                          ReplayProgress progress) {
    auto result = std::make_shared<ReplayCanSearchResult>();
    result->archive = a;
    const auto finish = [&](ReplayMatchStatus status, const QString &reason = {}) -> ReplayCanSearchResultPtr {
        result->status = status;
        result->error = reason;
        return result;
    };
    const bool forward = direction == ReplayMatchDirection::Next;
    if (!a || begin > end || end > a->count ||
        (!forward && direction != ReplayMatchDirection::Previous) ||
        !validCanChannel(query.channel) || !a->sources.can.contains(query.channel) ||
        query.id > (query.extended ? 0x1fffffffU : 0x7ffU) || query.payload.size() > 64 ||
        std::any_of(query.payload.cbegin(), query.payload.cend(), [](int v) { return v < -1 || v > 255; }))
        return finish(ReplayMatchStatus::InvalidQuery, QStringLiteral("无效的记录查找范围、通道或条件"));
    const auto cancelled = [&] { return cancel && cancel(); };
    if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
    QString why;
    QFile source;
    if (!a->open(source, &why)) return finish(ReplayMatchStatus::ReadFailure, why);
    const auto total = qint64(end - begin);
    if (progress) progress(0, total);
    const auto matches = [&](const RawEvent &e) {
        if (e.serial || e.channel != query.channel || e.can.id != query.id || e.can.extended != query.extended)
            return false;
        if (query.payload.isEmpty()) return true;
        const auto &bytes = e.can.data;
        for (qsizetype off = 0; off + query.payload.size() <= bytes.size(); ++off) {
            bool hit = true;
            for (qsizetype j = 0; j < query.payload.size(); ++j)
                if (query.payload[j] >= 0 && quint8(bytes[off + j]) != query.payload[j]) { hit = false; break; }
            if (hit) return true;
        }
        return false;
    };
    // Do not touch the archive's cached tail or add a per-event/per-ID index.
    // Only a single validated block (<= 512 rows / 1 MiB) and one CAN hit
    // are held. Strict reading checks every examined block's original SHA.
    QVector<RawEvent> rows;
    if (begin != end) {
        const int lo = a->blockForIndex(begin), hi = a->blockForIndex(end - 1);
        for (int n = forward ? lo : hi; n >= lo && n <= hi; n += forward ? 1 : -1) {
            if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
            if (!a->readBlock(source, n, rows, &why)) return finish(ReplayMatchStatus::ReadFailure, why);
            const auto base = a->blocks[n].firstIndex;
            const auto first = qMax(begin, base) - base;
            const auto last = qMin(end, base + quint64(rows.size())) - base;
            for (quint64 j = first; j < last; ++j) {
                if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
                const auto rowIndex = forward ? j : last - 1 - (j - first);
                const auto &e = rows.at(qsizetype(rowIndex));
                ++result->examined;
                if (!matches(e)) continue;
                if (progress) progress(qint64(result->examined), total);
                if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
                // Catch replacement/change between worker reading the block
                // and publishing this preview. Never expose a speculative hit.
                QFile proof;
                QByteArray proofBytes;
                if (!a->open(proof, &why) || !a->checkBlock(proof, n, proofBytes, &why))
                    return finish(ReplayMatchStatus::ReadFailure, why);
                if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
                result->match = ReplayCanMatch{base + rowIndex, e.seq, e.monoNs - a->firstNs, e.channel,
                                               e.can,           e.tx,  e.archivedEsiDeclared};
                return finish(ReplayMatchStatus::Found);
            }
            if (progress) progress(qint64(result->examined), total);
        }
    }
    if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
    QFile proof;
    if (!a->open(proof, &why)) return finish(ReplayMatchStatus::ReadFailure, why);
    if (cancelled()) return finish(ReplayMatchStatus::Cancelled);
    return finish(ReplayMatchStatus::NotFound);
}
namespace {
bool prepareBoundedReplayHistory(const EventHub::ReplayArchivePtr &a,QFile &f,EventHub::PreparedSeek &out,
                                 QString *error,const EventHub::ReplayCancel &cancel,
                                 const EventHub::ReplayProgress &progress,bool *wasCancelled = nullptr) {
    if (wasCancelled) *wasCancelled = false;
    QVector<RawEvent> events;
    bool done = false;
    for (int n = out.index ? a->blockForIndex(out.index - 1) : -1; n >= 0 && !done; --n) {
        if (cancel && cancel()) {
            if (wasCancelled) *wasCancelled = true;
            fail(error, "Replay seek cancelled");
            return false;
        }
        if (!a->readBlock(f, n, events, error))
            return false;
        const auto k = a->blocks[n].firstIndex;
        for (qsizetype i = qsizetype(qMin(out.index - k, quint64(events.size()))); i > 0;) {
            auto &e = events[--i];
            const auto bytes = eventBytes(e);
            if (out.rows.size() >= HistoryLimit || bytes > HistoryByteLimit - out.bytes) {
                done = true;
                break;
            }
            out.rows.append(std::move(e));
            out.bytes += bytes;
        }
        if (progress)
            progress(out.rows.size(), qMin(out.index, quint64(HistoryLimit)));
    }
    std::reverse(out.rows.begin(), out.rows.end());
    if (cancel && cancel()) {
        if (wasCancelled) *wasCancelled = true;
        fail(error, "Replay seek cancelled");
        return false;
    }
    return true;
}
} // namespace

EventHub::PreparedSeekPtr EventHub::prepareReplaySeek(const ReplayArchivePtr &a, qint64 pos, QString *error,
                                                      ReplayCancel cancel, ReplayProgress progress) {
    if (error)
        error->clear();
    if (!a) {
        fail(error, "No validated replay archive");
        return {};
    }
    auto out = std::make_shared<PreparedSeek>();
    out->archive = a;
    out->position = qBound(qint64(0), pos, a->lastNs - a->firstNs);
    QFile f;
    if (!a->open(f, error))
        return {};
    if (cancel && cancel()) {
        fail(error, "Replay seek cancelled");
        return {};
    }
    if (!a->timeIndex(f, a->firstNs + out->position, true, out->index, error))
        return {};
    if (!prepareBoundedReplayHistory(a,f,*out,error,cancel,progress))
        return {};
    return out;
}
EventHub::PreparedSeekPtr EventHub::prepareExactReplaySeek(const ReplayArchivePtr &a,quint64 seq,qint64 ns,
                                                           ExactSeekStatus *status,QString *error,
                                                           ReplayCancel cancel,ReplayProgress progress) {
    if (error) error->clear();
    const auto outcome = [status](ExactSeekStatus s) { if(status)*status=s; };
    const auto canceled = [&] {
        if (!cancel || !cancel()) return false;
        outcome(ExactSeekStatus::Cancelled);
        fail(error, "Replay seek cancelled");
        return true;
    };
    const auto missing = [&] {
        outcome(ExactSeekStatus::Missing);
        fail(error, QStringLiteral("当前记录不存在这个原始序号与纳秒时标"));
        return PreparedSeekPtr{};
    };
    if (canceled()) return {};
    if (!a || !seq || ns<a->firstNs || ns>a->lastNs) return missing();
    const auto it=std::lower_bound(a->blocks.cbegin(),a->blocks.cend(),seq,
                                  [](const auto &b,quint64 target){return b.lastSeq<target;});
    if(it==a->blocks.cend()||seq<it->firstSeq||ns<it->firstNs||ns>it->lastNs) return missing();
    QFile f;
    QVector<RawEvent> rows;
    // Re-open the verified archive and verify the exact target block bytes.
    if(!a->open(f,error)||!a->readBlock(f,int(it-a->blocks.cbegin()),rows,error)) {
        outcome(ExactSeekStatus::ReadFailure);
        return {};
    }
    if(canceled()) return {};
    const auto target=std::lower_bound(rows.cbegin(),rows.cend(),seq,
                                      [](const RawEvent &e,quint64 s){return e.seq<s;});
    if(target==rows.cend()||target->seq!=seq||target->monoNs!=ns)return missing();
    auto out=std::make_shared<PreparedSeek>();
    out->archive=a;
    out->position=ns-a->firstNs;
    out->index=it->firstIndex+quint64(target-rows.cbegin())+1;
    rows.clear();
    // Compute the usual inclusive time boundary separately. When more
    // original frames share this time the cursor is intentionally earlier
    // than that boundary, not a verified full prefix through this time.
    quint64 inclusive=0;
    if(!a->timeIndex(f,ns,true,inclusive,error)) {
        outcome(ExactSeekStatus::ReadFailure);
        return {};
    }
    if(canceled())return {};
    if(inclusive<out->index) {
        outcome(ExactSeekStatus::ReadFailure);
        fail(error,QStringLiteral("原始事件序号与档案时间索引不一致"));
        return {};
    }
    out->timePrefixConfirmed=out->index==inclusive;
    bool historyCancelled=false;
    if(!prepareBoundedReplayHistory(a,f,*out,error,cancel,progress,&historyCancelled)){
        outcome(historyCancelled?ExactSeekStatus::Cancelled:ExactSeekStatus::ReadFailure);
        return {};
    }
    if(out->rows.isEmpty()||out->rows.last().seq!=seq||out->rows.last().monoNs!=ns){
        // Never substitute a nearby frame, even if a future per-event budget
        // could exclude the target. This is not evidence of corrupt bytes.
        outcome(ExactSeekStatus::Missing);
        fail(error,QStringLiteral("目标原始事件超出当前有界历史容量"));
        return {};
    }
    outcome(ExactSeekStatus::Prepared);
    return out;
}
void EventHub::commitPreparedSeek(const PreparedSeek &s) {
    m_position = s.position;
    if (m_playing)
        m_replayWall.restart();
    clearScene(false);
    m_replayIndex = s.index;
    m_health.accepted = s.index;
    m_health.historyBytes = s.bytes;
    m_health.historyEvicted += s.index - quint64(s.rows.size());
    for (const auto &e : s.rows)
        m_history.enqueue(e);
    for (qsizetype i = 0; i < s.rows.size(); i += BatchLimit)
        emit eventBatch(s.rows.mid(i, BatchLimit));
    // The ordinal prefix is exact; only the bounded suffix was delivered.
    // Exact-event navigation may intentionally stop within an equal-time
    // group, so the time-position prefix is not yet completely observed.
    m_replayCursorIndexConfirmed = s.timePrefixConfirmed;
    emit replayPositionChanged(m_position, m_duration);
}
bool EventHub::installPreparedReplay(const ReplayArchivePtr &a, QString *error) {
    if (error)
        error->clear();
    if (m_recorder || externalCanActive())
        return fail(error, "Stop recording and physical CAN RX before opening a trace");
    if (!a)
        return fail(error, "No validated replay archive");
    if (!a->verifySuffix(a->count - quint64(a->tail.size()), a->count, error))
        return false;
    PreparedSeek tail;
    tail.archive = a;
    tail.position = a->lastNs - a->firstNs;
    tail.index = a->count;
    tail.bytes = a->tailBytes;
    tail.rows = a->tail;
    stopMock();
    pauseReplay();
    m_replay = true;
    m_armed = false;
    m_replayArchive = a;
    m_replayConfig = a->config;
    m_replayCanMode = !a->ascRows.isEmpty() ? "imported-asc"
                      : a->active           ? "physical-active"
                      : a->physical         ? "physical-rx"
                                            : "mock";
    m_physicalCaptureContext = false;
    m_physicalCaptureActive = false;
    clearScene();
    m_health.recordDropped = a->dropped;
    m_health.ingressDropped = a->ingress;
    m_health.externalCanDropped = a->external;
    m_health.displayDropped = a->display;
    for (auto it = m_external.begin(); it != m_external.end(); ++it) {
        it->active = false;
        it->allowTx = false;
        // An actual explicitly opened UART cannot silently fall back to an
        // implicit legacy/mock lifecycle when replay ends.
    }
    m_duration = tail.position;
    commitPreparedSeek(tail);
    emit stateChanged();
    return true;
}
bool EventHub::loadReplay(const QString &path, QString *error) {
    if (m_recorder || externalCanActive())
        return fail(error, "Stop recording and physical CAN RX before opening a trace");
    const auto a = prepareReplay(path, error);
    return a && installPreparedReplay(a, error);
}
bool EventHub::applyPreparedReplaySeek(const PreparedSeekPtr &s, QString *error) {
    if (error)
        error->clear();
    if (!m_replay || !s || !m_replayArchive || s->archive != m_replayArchive)
        return fail(error, "Stale or unavailable prepared replay seek");
    if (!m_replayArchive->verifySuffix(s->index - quint64(s->rows.size()), s->index, error)) {
        invalidateReplay(error ? *error : QStringLiteral("Replay source changed"));
        return false;
    }
    commitPreparedSeek(*s);
    return true;
}
void EventHub::rejectPreparedReplayRead(const ReplayArchivePtr &archive, const QString &reason) {
    if (m_replay && archive && archive == m_replayArchive)
        invalidateReplay(reason);
}
void EventHub::invalidateReplay(const QString &reason) {
    pauseReplay();
    m_replayArchive.reset();
    m_replayIndex = 0;
    clearScene(false);
    m_health.accepted = 0;
    // Stay in replay mode with TX locked, rather than falling through to live mode.
    m_armed = false;
    emit notice(reason);
    emit stateChanged();
}
void EventHub::leaveReplay() {
    if (!m_replay)
        return;
    pauseReplay();
    m_replay = false;
    m_armed = false;
    m_replayArchive.reset();
    m_replayConfig = QJsonObject{};
    m_replayCanMode.clear();
    m_position = m_duration = 0;
    m_replayIndex = 0;
    clearScene();
    emit replayPositionChanged(0, 0);
    emit stateChanged();
}
void EventHub::seekReplay(qint64 pos) {
    if (!m_replay || !m_replayArchive)
        return;
    QString error;
    const auto ready = prepareReplaySeek(m_replayArchive, pos, &error);
    if (!ready) {
        invalidateReplay(error);
        return;
    }
    applyPreparedReplaySeek(ready, &error);
}
void EventHub::playReplay() {
    // A valid recording can have one timestamp for every event. Do not
    // rebuild the retained scene just to discover that time cannot advance.
    if (!m_replay || m_playing || !m_replayArchive || !m_replayArchive->count || m_duration <= 0)
        return;
    // An exact bookmark (or paused bounded batch) can be at the final time
    // while later equal-time original ordinals remain. Only true EOF restarts.
    if (m_position >= m_duration && m_replayIndex >= m_replayArchive->count)
        seekReplay(0);
    if (!m_replayArchive || m_duration == 0)
        return;
    m_playing = true;
    m_replayWall.start();
    m_replayTimer.start();
    emit stateChanged();
}
void EventHub::pauseReplay() {
    if (!m_playing)
        return;
    m_playing = false;
    m_replayTimer.stop();
    emit stateChanged();
}
void EventHub::replayTick() {
    if (!m_playing || !m_replayArchive)
        return;
    const auto a = m_replayArchive;
    const qint64 dt = m_replayWall.nsecsElapsed();
    m_replayWall.restart();
    const double advance = double(dt) * m_speed;
    const qint64 remaining = m_duration - m_position;
    m_position += advance >= double(remaining) ? remaining : qint64(qMax(0.0, advance));
    QFile f;
    QString error;
    if (!a->open(f, &error)) {
        invalidateReplay(error);
        return;
    }
    QVector<RawEvent> batch, rows;
    bool done = false;
    while (m_replayIndex < a->count && batch.size() < BatchLimit && !done) {
        const int n = a->blockForIndex(m_replayIndex);
        if (!a->readBlock(f, n, rows, &error)) {
            invalidateReplay(error);
            return;
        }
        for (auto i = qsizetype(m_replayIndex - a->blocks[n].firstIndex);
             i < rows.size() && batch.size() < BatchLimit; ++i) {
            const auto &e = rows[i];
            if (e.monoNs - a->firstNs > m_position) {
                done = true;
                break;
            }
            ++m_replayIndex;
            appendScene(e, false);
            batch.append(e);
            ++m_health.accepted;
        }
    }
    // Stopping because the next event is after the cursor (or EOF) proves
    // the prefix index. Reaching the batch cap alone does not. Do not read
    // another archive block just to decide the indicator.
    m_replayCursorIndexConfirmed = done || m_replayIndex >= a->count;
    if (!batch.isEmpty())
        emit eventBatch(batch);
    emit replayPositionChanged(m_position, m_duration);
    if (m_position >= m_duration && m_replayIndex >= a->count)
        pauseReplay();
}
QJsonObject EventHub::replayConfig() const {
    return m_replayConfig;
}
bool EventHub::replayPlaying() const {
    return m_playing;
}
qint64 EventHub::replayDurationNs() const {
    return m_duration;
}
qint64 EventHub::replayStartNs() const {
    return m_replayArchive ? m_replayArchive->firstNs : 0;
}
qint64 EventHub::replayPositionNs() const {
    return m_position;
}
bool EventHub::replayCursorIndexConfirmed() const {
    return m_replay && bool(m_replayArchive) && m_replayCursorIndexConfirmed;
}
void EventHub::setReplaySpeed(double v) {
    if (std::isfinite(v))
        m_speed = qBound(.05, v, 16.0);
}
double EventHub::replaySpeed() const {
    return m_speed;
}
namespace {
bool putCsv(QFile &f, const QByteArray &bytes, QString *error) {
    return f.write(bytes) == bytes.size() || fail(error, f.errorString());
}
bool csvHeader(QFile &f, bool externalAsc, QString *error) {
    const auto timeColumn = externalAsc ? QByteArray("asc_time_ns") : QByteArray("mono_ns");
    return putCsv(f, QByteArray("seq,") + timeColumn +
        ",capture_ns,device_ns,source,source_seq,epoch,channel,direction,id,fd,extended,"
        "brs,len,hex,note,tx_owner,esi\r\n", error);
}
bool csvRow(QFile &f, const RawEvent &e, QString *error) {
    const auto csv = [](QString s) {
        // A spreadsheet may evaluate quoted cells as formulas; quote formula-like
        // metadata with an apostrophe. JSONL still preserves exact original text.
        const QString trimmed = s.trimmed();
        if ((!s.isEmpty() && (s[0] == '\t' || s[0] == '\r' || s[0] == '\n')) ||
            (!trimmed.isEmpty() && QStringLiteral("=+-@").contains(trimmed[0])))
            s.prepend(QLatin1Char('\''));
        s.replace('"', "\"\"");
        return (QStringLiteral("\"") + s + QStringLiteral("\"")).toUtf8();
    };
    QList<QByteArray> v = {QByteArray::number(e.seq),
                           QByteArray::number(e.monoNs),
                           QByteArray::number(e.captureMonoNs),
                           QByteArray::number(e.deviceTimestampNs),
                           csv(e.sourceKey),
                           QByteArray::number(e.sourceSeq),
                           QByteArray::number(e.epoch),
                           csv(e.channel),
                           csv(e.tx ? "TX" : "RX"),
                           csv(e.serial ? QString() : formatId(e.can.id)),
                           e.serial ? QByteArray() : QByteArray::number(e.can.fd),
                           e.serial ? QByteArray() : QByteArray::number(e.can.extended),
                           e.serial ? QByteArray() : QByteArray::number(e.can.brs),
                           QByteArray::number(e.data.size()),
                           csv(hexBytes(e.data)),
                           csv(e.note),
                           QByteArray::number(e.txOwner),
                           e.serial ? QByteArray() : QByteArray::number(e.can.esi)};
    return putCsv(f, v.join(',') + "\r\n", error);
}
} // namespace
namespace {
bool beginNewOutput(const QString &path, QTemporaryFile &stage, OutputKind kind, QString *error) {
    if (error)
        error->clear();
    const QFileInfo target(path);
    if (!localTracePath(path) || target.fileName().isEmpty() || target.exists() || target.isSymLink()) {
        if (kind == OutputKind::FaultWindow)
            return fail(error, QStringLiteral("请选择尚不存在的本地故障片段文件；原文件不会被覆盖。"));
        return fail(error, kind == OutputKind::Csv ? QStringLiteral("请选择一个尚不存在的本地 CSV 文件；原文件不会被覆盖。")
                                                  : QStringLiteral("请选择一个尚不存在的本地恢复文件；原文件不会被覆盖。"));
    }
    if (stage.isOpen())
        return fail(error, QStringLiteral("导出临时文件已在使用。"));
    const auto name = kind == OutputKind::Csv ? QStringLiteral(".radardesk-csv-XXXXXX.part")
                      : kind == OutputKind::Recovery ? QStringLiteral(".radardesk-recovery-XXXXXX.part")
                                                      : QStringLiteral(".radardesk-fault-XXXXXX.part");
    stage.setFileTemplate(target.absoluteDir().filePath(name));
    if (!stage.open() || stage.handle() < 0)
        return fail(error, QStringLiteral("无法在目标目录创建临时文件：%1").arg(stage.errorString()));
    return true;
}
} // namespace
bool EventHub::beginReplayCsv(const QString &path, QTemporaryFile &stage, QString *error) {
    return beginNewOutput(path, stage, OutputKind::Csv, error);
}
bool EventHub::writeReplayCsv(const ReplayArchivePtr &archive, int borrowedFd, QString *error,
                              ReplayCancel cancelled, ReplayProgress progress) {
    if (error)
        error->clear();
    if (!archive || borrowedFd < 0)
        return fail(error, QStringLiteral("无有效的离线记录或导出临时文件。"));
    const auto check = [&] {
        return !(cancelled && cancelled()) || fail(error, QStringLiteral("已取消导出。"));
    };
    QFile input, output; // worker-local objects; never access the GUI-owned QTemporaryFile here
    if (!check() || !archive->open(input, error))
        return false;
    if (!output.open(borrowedFd, QIODevice::WriteOnly, QFileDevice::DontCloseHandle))
        return fail(error, output.errorString());
    if (!csvHeader(output, !archive->ascRows.isEmpty(), error))
        return false;
    const qint64 total = qint64(archive->count);
    qint64 done = 0;
    if (progress)
        progress(0, total);
    if (!archive->visit(
            input, 0, archive->count,
            [&](const RawEvent &e) {
                if (!check() || !csvRow(output, e, error))
                    return false;
                if (++done % 512 == 0 && progress)
                    progress(done, total);
                return true;
            },
            error) ||
        !check())
        return false;
    QFile finalCheck; // source metadata/header/footer must still match after the complete walk
    if (!archive->open(finalCheck, error))
        return false;
    if (!output.flush())
        return fail(error, output.errorString());
    if (progress && (done % 512 || done == 0))
        progress(done, total);
    return check();
}
namespace {
bool publishNewOutput(QTemporaryFile &stage, const QString &path, QString *error) {
    const QFileInfo target(path);
    if (!stage.isOpen() || !localTracePath(path) || target.exists() || target.isSymLink() ||
        target.absoluteDir() != QFileInfo(stage.fileName()).absoluteDir())
        return fail(error, QStringLiteral("无法保存：目标文件已存在或路径无效。没有覆盖任何文件。"));
    if (!stage.flush())
        return fail(error, stage.errorString());
#ifdef Q_OS_UNIX
    // Neither publication primitive can overwrite a destination created after the preflight.
    // Never fall back to plain rename(), overwrite, cross-volume copy or an exposed partial file.
    const auto from = QFile::encodeName(stage.fileName()), to = QFile::encodeName(target.absoluteFilePath());
    if (::link(from.constData(), to.constData()) == 0)
        return true; // stage's automatic cleanup removes only its private name
#if defined(Q_OS_LINUX) && defined(SYS_renameat2)
    if (errno != EEXIST && ::syscall(SYS_renameat2, AT_FDCWD, from.constData(), AT_FDCWD, to.constData(),
                                     1 /* RENAME_NOREPLACE */) == 0) {
        stage.setAutoRemove(false); // old name no longer exists
        return true;
    }
#endif
    return fail(error, QStringLiteral("无法保存，已有文件未被覆盖：%1")
                           .arg(QString::fromLocal8Bit(std::strerror(errno))));
#else
    // On Windows QTemporaryFile uses a same-volume, non-replacing MoveFile.
    if (!stage.rename(target.absoluteFilePath()))
        return fail(error, stage.errorString());
    stage.setAutoRemove(false);
    return true;
#endif
}
} // namespace
bool EventHub::publishReplayCsv(QTemporaryFile &stage, const QString &path, QString *error) {
    return publishNewOutput(stage, path, error);
}
bool EventHub::exportCsv(const QString &path, QString *error) const {
    if (error)
        error->clear();
    if (m_replay) {
        if (!m_replayArchive) return fail(error, QStringLiteral("原始记录已失效，请重新打开并校验。"));
        QTemporaryFile stage;
        return beginReplayCsv(path, stage, error) && writeReplayCsv(m_replayArchive, stage.handle(), error) &&
               publishReplayCsv(stage, path, error);
    }
    // A live export is only the current bounded history. Keep its legacy CSV
    // encoding, but never expose an empty or partial final name to readers.
    QTemporaryFile stage;
    if (!beginNewOutput(path, stage, OutputKind::Csv, error) || !csvHeader(stage, false, error))
        return false;
    for (const auto &event : snapshot()) {
        if (!csvRow(stage, event, error))
            return false; // only the private stage is removed
    }
    return publishNewOutput(stage, path, error);
}
struct EventHub::FaultWindowSource {
    ReplayArchivePtr archive;
    QByteArray revision;
    QVector<RawEvent> live;
    HealthStats health;
    ReplayDeclaredLosses loss;
    bool physical = false, active = false;
};
namespace {
bool sameFaultRevision(const EventHub::FaultWindowSource &source, QFile &file, QString *error) {
    return source.archive->open(file, error) &&
           ((!source.revision.isEmpty() && localFileRevision(file) == source.revision) ||
            fail(error, QStringLiteral("原始回放文件已变更，未发布故障片段。")));
}
} // namespace
EventHub::FaultWindowSourcePtr EventHub::captureFaultWindowSource(QString *error) const {
    if (error) error->clear();
    if (m_replayCanMode == "imported-asc") {
        fail(error, QStringLiteral("外部 ASC 仅支持只读回放与 CSV，不伪装为本机录制的 JSONL 片段。"));
        return {};
    }
    auto frozen = std::make_shared<FaultWindowSource>();
    if (m_replay) {
        frozen->archive = m_replayArchive;
        if (!frozen->archive) {
            fail(error, QStringLiteral("回放已失效，请重新打开并校验原始记录。"));
            return {};
        }
        QFile file;
        if (!frozen->archive->open(file, error)) return {};
        frozen->revision = localFileRevision(file);
        if (frozen->revision.isEmpty()) {
            fail(error, QStringLiteral("无法确认原始回放文件的身份，未发布故障片段。"));
            return {};
        }
        frozen->loss = replaySourceSessionLosses();
        frozen->physical = frozen->archive->physical;
        frozen->active = frozen->archive->active;
    } else {
        frozen->live = snapshot();
        frozen->health = health();
        frozen->physical = m_physicalCaptureContext;
        frozen->active = m_physicalCaptureActive;
    }
    return frozen;
}
EventHub::FaultWindowSourcePtr EventHub::captureReplayFaultWindowSource(QString *error) const {
    if (!m_replay) {
        fail(error, QStringLiteral("没有打开可导出的原始回放文件。"));
        return {};
    }
    return captureFaultWindowSource(error);
}
bool EventHub::beginFaultWindow(const QString &path, QTemporaryFile &stage, QString *error) {
    return beginNewOutput(path, stage, OutputKind::FaultWindow, error);
}
bool EventHub::publishFaultWindow(const FaultWindowSourcePtr &source, QTemporaryFile &stage,
                                  const QString &path, QString *error) {
    if (!source) return fail(error, QStringLiteral("原始记录已失效。"));
    QFile final;
    // The worker rechecked EVERY selected block. Its result can wait in the
    // GUI event queue: recheck the named file, header/footer, file ID and
    // high-resolution change time again immediately before no-replace commit.
    if (source->archive && !sameFaultRevision(*source, final, error)) return false;
    return publishNewOutput(stage, path, error);
}
bool EventHub::exportWindow(const QString &path, qint64 centerMonoNs, qint64 beforeNs, qint64 afterNs,
                            QString *error) const {
    return exportWindowCancellable(path, centerMonoNs, beforeNs, afterNs, error, {}, {});
}
bool EventHub::exportWindowCancellable(const QString &path, qint64 centerMonoNs, qint64 beforeNs,
                                       qint64 afterNs, QString *error, ReplayCancel cancelled,
                                       ReplayProgress progress) const {
    if (cancelled && cancelled()) return fail(error, QStringLiteral("已取消故障片段导出；没有发布新文件。"));
    if (m_replayCanMode != "imported-asc" &&
        (!localTracePath(path) || (m_replay && !m_replayArchive) || centerMonoNs < 0 || beforeNs < 0 || afterNs < 0))
        return fail(error, "Invalid fault window");
    const auto epoch = m_epoch;
    const auto frozen = captureFaultWindowSource(error);
    QTemporaryFile stage;
    if (!frozen || !beginFaultWindow(path, stage, error) ||
        !writeFaultWindowStage(frozen, stage.handle(), centerMonoNs, beforeNs, afterNs, error, cancelled, progress))
        return false;
    // No callback or event loop between scene check and publication.
    if (m_replay != bool(frozen->archive) || (m_replay ? m_replayArchive != frozen->archive : m_epoch != epoch))
        return fail(error, QStringLiteral("导出来源已切换，未发布故障片段。"));
    return publishFaultWindow(frozen, stage, path, error);
}
bool EventHub::writeFaultWindowStage(const FaultWindowSourcePtr &frozen, int borrowedFd, qint64 centerMonoNs,
                                     qint64 beforeNs, qint64 afterNs, QString *error, ReplayCancel cancelled,
                                     ReplayProgress progress) {
    if (error) error->clear();
    const auto stopped = [&] {
        if (!cancelled || !cancelled()) return false;
        fail(error, QStringLiteral("已取消故障片段导出；没有发布新文件。"));
        return true;
    };
    if (stopped()) return false;
    if (!frozen || borrowedFd < 0 || centerMonoNs < 0 || beforeNs < 0 || afterNs < 0)
        return fail(error, "Invalid fault window");
    const qint64 start = beforeNs > centerMonoNs ? 0 : centerMonoNs - beforeNs;
    const qint64 end = afterNs > std::numeric_limits<qint64>::max() - centerMonoNs
                           ? std::numeric_limits<qint64>::max()
                           : centerMonoNs + afterNs;
    const auto &archive = frozen->archive;
    const auto &source = frozen->live;
    const bool replay = bool(archive);
    QFile in;
    quint64 first = 0, last = 0;
    qint64 availableFirstNs = 0, availableLastNs = 0, actualFirstNs = 0, actualLastNs = 0;
    if (replay) {
        const auto a = archive;
        if (!sameFaultRevision(*frozen, in, error) || !a->timeIndex(in, start, false, first, error) ||
            !a->timeIndex(in, end, true, last, error))
            return false;
        if (first == last)
            return fail(error, "No retained raw events in requested window");
        availableFirstNs = a->firstNs;
        availableLastNs = a->lastNs;
        if (!a->visit(
                in, first, first + 1,
                [&](const RawEvent &e) {
                    actualFirstNs = e.monoNs;
                    return true;
                },
                error) ||
            !a->visit(
                in, last - 1, last,
                [&](const RawEvent &e) {
                    actualLastNs = e.monoNs;
                    return true;
                },
                error))
            return false;
    } else {
        const auto lo = std::lower_bound(source.cbegin(), source.cend(), start,
                                         [](const RawEvent &e, qint64 ns) { return e.monoNs < ns; });
        const auto hi = std::upper_bound(lo, source.cend(), end,
                                         [](qint64 ns, const RawEvent &e) { return ns < e.monoNs; });
        if (lo == hi)
            return fail(error, "No retained raw events in requested window");
        first = quint64(lo - source.cbegin());
        last = quint64(hi - source.cbegin());
        actualFirstNs = lo->monoNs;
        actualLastNs = (hi - 1)->monoNs;
        availableFirstNs = source.first().monoNs;
        availableLastNs = source.last().monoNs;
    }
    const auto &h = frozen->health;
    QJsonObject config;
    config["kind"] = "fault-window";
    config["sourceScope"] = replay ? "complete-loaded-replay" : "retained-live-history";
    config["centerMonoNs"] = QString::number(centerMonoNs);
    config["requestedBeforeNs"] = QString::number(beforeNs);
    config["requestedAfterNs"] = QString::number(afterNs);
    config["requestedStartNs"] = QString::number(start);
    config["requestedEndNs"] = QString::number(end);
    config["actualFirstEventNs"] = QString::number(actualFirstNs);
    config["actualLastEventNs"] = QString::number(actualLastNs);
    config["availableFirstEventNs"] = QString::number(availableFirstNs);
    config["availableLastEventNs"] = QString::number(availableLastNs);
    config["leftBoundaryOutsideAvailableRange"] = start < availableFirstNs || beforeNs > centerMonoNs;
    config["rightBoundaryOutsideAvailableRange"] = end > availableLastNs;
    config["lossScope"] = "source-session aggregate; not attributable to this exact slice; display drops do "
                          "not imply raw drops";
    config["lossProvenanceVersion"] = 1;
    ReplayDeclaredLosses sourceLoss;
    if (replay) {
        const auto a = archive;
        config["sourceSchema"] = a->schema;
        config["sourceSha256"] = QString::fromLatin1(a->sha256.toHex());
        config["sourceHashScope"] = "complete archive at load; exported blocks rechecked";
        config["eventEncoding"] = a->schema == 2 ? "original-schema2-lines" : "normalized-from-schema1";
        sourceLoss = frozen->loss;
        if (sourceLoss.recoveredPrefix) {
            // A verified recovery's own writer may declare zero; the interrupted
            // original has no verified footer and its loss counts are unknown.
            sourceLoss = {};
            config["sourceLossOrigin"] = "recovered-prefix-original-unknown";
        } else if (a->faultWindow) {
            config["sourceLossOrigin"] = "source-slice-aggregate";
        } else {
            config["sourceLossOrigin"] = a->schema == 1 ? "legacy-no-footer" : "source-archive-footer";
        }
    } else {
        config["sourceLossOrigin"] = "live-session-observed";
        sourceLoss.ingress = h.ingressDropped;
        sourceLoss.display = h.displayDropped;
        sourceLoss.record = h.recordDropped;
        if (frozen->physical) sourceLoss.externalCan = h.externalCanDropped;
        config["sourceHistoryEvicted"] = QString::number(h.historyEvicted);
    }
    auto put = [](QJsonObject &obj, const char *name, const std::optional<quint64> &value) {
        if (value) obj[QLatin1String(name)] = QString::number(*value);
    };
    put(config, "sourceIngressDropped", sourceLoss.ingress);
    put(config, "sourceDisplayDropped", sourceLoss.display);
    put(config, "sourceRecordDropped", sourceLoss.record);
    put(config, "sourceExternalCanDropped", sourceLoss.externalCan);
    config["coverageNote"] = "Only retained events are exported; boundary coverage, absence of traffic, and "
                             "missing raw events cannot be inferred from time bounds alone.";
    QJsonObject header;
    header["type"] = "radardesk";
    header["schema"] = 2;
    header["source"] = "mixed";
    const bool physical = frozen->physical;
    const bool active = frozen->active;
    header["canMode"] = active ? "physical-active" : physical ? "physical-rx" : "mock";
    header["timebase"] = "monotonic_ns";
    header["createdUtc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    header["metadataKind"] = "fault-window";
    header["config"] = config;
    QFile out; // local to the worker; the owning QTemporaryFile is never shared
    if (!out.open(borrowedFd, QIODevice::WriteOnly, QFileDevice::DontCloseHandle))
        return fail(error, out.errorString());
    const auto write = [&](const QByteArray &b) { return out.write(b) == b.size(); };
    if (!write(jsonLine(header))) return fail(error, out.errorString());
    const auto total = qint64(last - first);
    if (progress) progress(0, total);
    if (stopped()) return false;
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    quint64 count = 0;
    const auto emitLine = [&](const QByteArray &line) {
        if (out.pos() + line.size() > ReplayMaxFileBytes - 2LL * MaxConfigBytes)
            return fail(error, "Export exceeds bounded replay file size");
        if (!write(line))
            return fail(error, out.errorString());
        checksum.addData(line);
        ++count;
        if (count % 512 == 0 && qint64(count) < total) {
            if (progress) progress(qint64(count), total);
            if (stopped()) return false;
        }
        return true;
    };
    const auto emitRow = [&](const RawEvent &e) { return emitLine(jsonLine(eventJson(e))); };
    bool ok = true;
    if (archive && archive->schema == 2)
        ok = archive->visitNativeLines(in, first, last, emitLine, error);
    else if (archive)
        ok = archive->visit(in, first, last, emitRow, error);
    else
        for (quint64 i = first; i < last; ++i)
            if (!emitRow(source.at(qsizetype(i)))) {
                ok = false;
                break;
            }
    if (!ok) return false; // private stage is removed by RAII
    QJsonObject footer;
    footer["type"] = "footer";
    footer["count"] = QString::number(count);
    footer["dropped"] = "0";
    // Preserve conservative upstream warning counters, explicitly source-session scope in metadata.
    put(footer, "ingressDropped", sourceLoss.ingress);
    put(footer, "displayDropped", sourceLoss.display);
    put(footer, "externalCanDropped", sourceLoss.externalCan);
    footer["sha256"] = QString::fromLatin1(checksum.result().toHex());
    if (qint64(count) != total)
        return fail(error, "Fault window event count mismatch");
    if (!write(jsonLine(footer)) || !out.flush())
        return fail(error, out.errorString());
    if (progress) progress(total, total);
    if (stopped()) return false;
    // Opening a different archive, source truncation, an edited footer, or
    // a selected block changed since copying must not publish stale evidence.
    // Recheck immutable block digests in bounded pieces, never write the source.
    if (archive) {
        QFile verify;
        if (!sameFaultRevision(*frozen, verify, error)) return false;
        QByteArray bytes;
        for (int n = archive->blockForIndex(first); n <= archive->blockForIndex(last - 1); ++n) {
            if (stopped() || !archive->checkBlock(verify, n, bytes, error)) return false;
        }
    }
    if (stopped()) return false;
    return true;
}
HealthStats EventHub::health() const {
    auto h = m_health;
    h.ingressDropped += m_ingressDroppedBase;
    h.recorded += m_recordedBase;
    h.recordDropped += m_recordDroppedBase;
    h.lastRecordedSequence = m_lastRecordedSequence;
    if (m_producer) {
        std::lock_guard<std::mutex> g(m_producer->mutex);
        h.ingressDepth = m_producer->mailbox.size();
        h.ingressBytes = m_producer->bytes;
        h.ingressDropped += m_producer->dropped;
    }
    if (m_recorder) {
        std::lock_guard<std::mutex> g(m_recorder->mutex);
        h.recordDepth = m_recorder->queue.size();
        h.recordBytes = m_recorder->bytes;
        h.recorded += m_recorder->recorded;
        h.recordDropped += m_recorder->dropped;
        h.lastRecordedSequence = m_recorder->lastRecordedSeq;
    }
    h.displayDepth = m_pending.size();
    h.txDepth = m_tx.size() + (m_physicalTxPending != 0);
    return h;
}
quint64 EventHub::droppedCount() const {
    const auto h = health();
    return h.ingressDropped + h.displayDropped + h.recordDropped;
}
quint64 EventHub::totalCount() const {
    return m_health.accepted;
}
} // namespace rd
