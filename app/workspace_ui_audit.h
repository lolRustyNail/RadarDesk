// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runUiAuditRegression(MainWindow &, const QString &screens = {});
}
