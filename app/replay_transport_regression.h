// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runReplayTransportRegression(MainWindow &, const QString &screens = {});
}
