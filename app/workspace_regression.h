// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runReplaySourcesAudit(MainWindow &, const QString &screens);
int runWorkspaceRegression(MainWindow &, const QString &screens = {}, int cycles = 128);
}
