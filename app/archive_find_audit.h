// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runArchiveFindAudit(MainWindow &, const QString &screens);
int runReplayInvalidationNoticeAudit(MainWindow &, const QString &screens);
}
