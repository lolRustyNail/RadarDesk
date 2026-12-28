// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
namespace rd::asc {
constexpr int MaxBytes = 16 * 1024 * 1024, MaxRows = 50000, MaxLine = 4096;
struct Row {
    RawEvent event;
    qsizetype begin = 0, end = 0;
};
struct ReadResult {
    QVector<Row> rows;
    int can = 0, fd = 0, comments = 0;
    QString dateText, triggerText;
};
// Bounded external ASCII dialect; never opens a device, writes a file, or drops an unrecognized event.
bool read(const QByteArray &bytes, ReadResult &out, QString *error = nullptr,
          EventHub::ReplayCancel cancel = {}, EventHub::ReplayProgress progress = {});
QString scopeText();
} // namespace rd::asc
