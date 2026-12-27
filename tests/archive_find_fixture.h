// SPDX-License-Identifier: MIT
#pragma once
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>

// Pure software fixtures for strict archive search. No transport access.
namespace rd::archive_find_fixture {
inline constexpr int Count = 33017;
inline constexpr std::array<int, 6> Hits{1, 511, 512, 26000, 29999, Count - 1};
inline constexpr qint64 StartNs = 1000000;
inline quint64 seq(int i) { return 7 + quint64(i) * 3; } // gaps are intentional; seq is NOT the ordinal
inline qint64 stamp(int i) { return StartNs + (i == 0 ? 0 : i < 30001 ? 1000 : 1000 + qint64(i - 30000) * 7); }
inline QByteArray line(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'; }
inline QByteArray hitData(int i) {
    return i == 512 || i == 26000 ? QByteArray::fromHex("FF12CD340102030405060708")
                                  : QByteArray::fromHex("A012AB34FF");
}
inline QJsonObject event(int i) {
    const bool hit = std::find(Hits.cbegin(), Hits.cend(), i) != Hits.cend();
    bool serial = false, fd = false, extended = false, tx = false;
    QString ch = QStringLiteral("CAN0");
    quint32 id = 0x321;
    QByteArray data;
    if (hit) {
        data = hitData(i);
        fd = i == 512 || i == 26000;
        tx = i == 512 || i == Count - 1;
    } else if (i == 777) {
        id = 0x777; // legitimate zero-DLC CAN record
    } else if (i == 888) {
        id = 0x1fffffffU;
        extended = fd = true;
        data = QByteArray(64, char(0xab));
    } else {
        data = QByteArray::fromHex("12AB34");
        switch (i % 5) {
        case 0: ch = QStringLiteral("CAN1"); break; // same ID/bytes on another CAN channel
        case 1: extended = true; break; // same numeric ID, different wire identifier format
        case 2: serial = true; break; // UART literally named CAN0; cannot masquerade as CAN
        case 3: data = QByteArray::fromHex("12AB35"); break;
        case 4: id = 0x32; break; // substring is not an exact ID
        }
    }
    QJsonObject row{{"type", "event"}, {"seq", QString::number(seq(i))},
        {"monoNs", QString::number(stamp(i))}, {"captureMonoNs", QString::number(stamp(i))},
        {"deviceTimestampNs", "-1"}, {"sourceKey", "synthetic/archive-find"},
        {"sourceSeq", QString::number(i + 1)}, {"epoch", "1"}, {"txOwner", "0"},
        {"channel", ch}, {"serial", serial}, {"tx", tx},
        {"data64", QString::fromLatin1(data.toBase64())}, {"note", "SYNTHETIC ARCHIVE FIND"}};
    if (!serial) {
        row["id"] = int(id); row["fd"] = fd; row["extended"] = extended; row["brs"] = fd;
    }
    return row;
}
inline bool writeMixed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    const auto header = line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    if (f.write(header) != header.size()) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int i = 0; i < Count; ++i) {
        const auto row = line(event(i));
        if (f.write(row) != row.size()) return false;
        hash.addData(row);
    }
    const auto footer = line({{"type", "footer"}, {"count", QString::number(Count)}, {"dropped", "0"},
                              {"sha256", QString::fromLatin1(hash.result().toHex())}});
    return f.write(footer) == footer.size() && f.flush();
}
inline bool writeLegacy(const QString &path, bool serial, const QString &channel = QStringLiteral("CAN0")) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    // A declared CAN1 profile alone must not make a pure UART file searchable.
    const QJsonObject hint{{"channel", "CAN1"}, {"rx", "0x321"}};
    const QJsonObject profiles{{"logDock", hint}};
    const QJsonObject config{{"profiles", profiles}};
    const auto head = line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}, {"config", config}});
    QJsonObject event{{"type", "event"}, {"seq", "77"}, {"monoNs", "5"}, {"channel", channel},
        {"serial", serial}, {"tx", false}, {"note", "SYNTHETIC ARCHIVE FIND"}, {"data64", "Eqs0"}};
    if (!serial) { event["id"] = 801; event["fd"] = false; event["extended"] = false; event["brs"] = false; }
    const auto bytes = head + line(event);
    return f.write(bytes) == bytes.size() && f.flush();
}
inline QByteArray hashFile(const QString &path) {
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && hash.addData(&f) ? hash.result() : QByteArray();
}
inline bool corruptFirstBlock(const QString &path) {
    QFileInfo before(path);
    const auto size = before.size();
    const auto modified = before.lastModified();
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite)) return false;
    f.readLine();
    const auto offset = f.pos();
    const auto row = f.readLine();
    const auto pos = row.indexOf("SYNTHETIC ARCHIVE FIND");
    if (pos < 0 || !f.seek(offset + pos) || f.write("s", 1) != 1 || !f.flush() ||
        !f.setFileTime(modified, QFileDevice::FileModificationTime)) return false;
    f.close();
    return QFileInfo(path).size() == size && QFileInfo(path).lastModified() == modified;
}
} // namespace rd::archive_find_fixture
