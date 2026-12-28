// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runWorkspaceNavigationAudit(MainWindow &,const QString &screens);
int runWorkspaceNativeFrameAudit(MainWindow &,const QString &screens);
}
