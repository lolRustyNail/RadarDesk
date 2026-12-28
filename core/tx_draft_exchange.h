// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"

namespace rd::txdraft {
inline constexpr int MaxRows = 64;
inline constexpr int MaxBytes = 64 * 1024;

// Only persisted, offline editor data. No job key, device ID, path,
// authorization, owner, counter, receipt, timestamp or runtime state.
struct Record {
    QString name, channel;
    CanPacket packet;
    bool periodic = false, sequence = false, dbc = false;
    int interval = 100, offset = 50;
    QByteArray dbcRevision;
};

QString idText(const CanPacket &);
bool sameRecord(const Record &, const Record &);
// Every row must be valid, including strict schema and no exact duplicates.
// The caller independently validates DBC mapping provenance against the
// active project; this codec never loads a database or sends anything.
bool encode(const QVector<Record> &, QByteArray *out, QString *error = nullptr);
bool decode(const QByteArray &, QVector<Record> *out, QString *error = nullptr);
} // namespace rd::txdraft
