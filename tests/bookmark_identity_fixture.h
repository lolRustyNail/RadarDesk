// SPDX-License-Identifier: MIT
#pragma once
#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

// Locally generated, intentionally overlapping capture times/sequence numbers.
// A and B are independently valid files; never edit an original capture.
namespace rd::bookmark_identity_fixture {
inline QByteArray line(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}
inline bool put(const QString &p, const QByteArray &b) {
    QFile f(p);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(b) == b.size() && f.flush();
}
inline QByteArray bytes(const QString &p) {
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}
inline QByteArray sha(const QString &p) {
    QFile f(p);
    QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray{};
}
inline QByteArray sample(bool asc, bool second) {
    const auto base = second ? 0x710 : 0x310;
    if (asc) {
        QByteArray out = "\xEF\xBB\xBF"
                         "base hex timestamps absolute\r\n";
        for (int i = 0; i < 3; ++i)
            out += "0.00" + QByteArray::number(i) + "000000 1 " + QByteArray::number(base + i, 16) +
                   " Rx d 1 " + (second ? "7F" : "11") + "\r\n";
        return out;
    }
    const auto header = line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    QByteArray body;
    for (int i = 0; i < 3; ++i) {
        const auto n = QString::number(i + 1), t = QString::number(1000000LL * i);
        body += line({{"type", "event"},
                      {"note", "SYNTHETIC BOOKMARK SOURCE"},
                      {"seq", n},
                      {"monoNs", t},
                      {"captureMonoNs", t},
                      {"deviceTimestampNs", "-1"},
                      {"sourceKey", second ? "synthetic/B" : "synthetic/A"},
                      {"sourceSeq", n},
                      {"epoch", "1"},
                      {"txOwner", "0"},
                      {"channel", "CAN0"},
                      {"serial", false},
                      {"tx", false},
                      {"data64", second ? "fw==" : "EQ=="},
                      {"id", base + i},
                      {"fd", false},
                      {"extended", false},
                      {"brs", false}});
    }
    return header + body +
           line({{"type", "footer"},
                 {"count", "3"},
                 {"dropped", "0"},
                 {"sha256",
                  QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex())}});
}
} // namespace rd::bookmark_identity_fixture
