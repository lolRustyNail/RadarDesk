// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
#include <QStringList>
#include <QMap>
#include <QHash>
#include <QByteArray>
#include <QVector>

namespace rd {
struct DbcSignal {
    QString name, unit;
    int startBit = 0, bitLength = 0;
    bool intel = true, isSigned = false;
    double factor = 1, offset = 0, minimum = 0, maximum = 0;
    QMap<qint64, QString> choices;
    QString mux;
};
struct DbcMessage {
    QString name;
    quint32 id = 0;
    bool extended = false;
    int length = 0;
    QVector<DbcSignal> fields;
    bool sendable = true, decodable = true;
    QString issue;
};
class DbcDatabase {
  public:
    bool loadFile(const QString &, QString *error = nullptr);
    bool loadText(const QString &, QString *error = nullptr);
    const QVector<DbcMessage> &messages() const {
        return messages_;
    }
    const DbcMessage *find(quint32, bool extended = false) const;
    // Empty mux ALWAYS, M selector, mN branch on selector's raw unsigned value.
    // Only the selector value is required to obtain active names.
    bool activeFields(const DbcMessage &, const QMap<QString, double> &values, QStringList *names,
                      QString *error = nullptr) const;
    bool encode(const DbcMessage &, const QMap<QString, double> &values, QByteArray *out,
                QString *error = nullptr) const;
    bool decode(const DbcMessage &, const QByteArray &, QMap<QString, double> *out, QString *error = nullptr,
                QMap<QString, qint64> *rawOut = nullptr) const;
    QByteArray fingerprint() const {
        return fingerprint_;
    }
    QStringList warnings() const {
        return warnings_;
    }

  private:
    QVector<DbcMessage> messages_;
    QHash<quint64, int> byId_;
    QByteArray fingerprint_;
    QStringList warnings_;
};
} // namespace rd
