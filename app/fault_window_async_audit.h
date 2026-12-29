// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runFaultWindowAsyncAudit(MainWindow &, const QString &captureDir);
} // namespace rd
