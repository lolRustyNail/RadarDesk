// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
#include <functional>
namespace rd {
class MainWindow;
bool auditFaultSliceOnCurrentCursor(MainWindow &, const QString &source, const QString &target, qint64 center,
                                    const std::function<bool()> &callerState, QString *why);
int runFaultWindowAsyncAudit(MainWindow &, const QString &captureDir);
} // namespace rd
