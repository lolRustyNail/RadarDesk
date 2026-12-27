// SPDX-License-Identifier: MIT
#pragma once
#include <QString>

namespace rd {
class MainWindow;
int runSessionResultRegression(MainWindow &, const QString &screens = {});
}
