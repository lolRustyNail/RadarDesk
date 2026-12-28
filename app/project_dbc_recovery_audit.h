// SPDX-License-Identifier: MIT
#pragma once
#include <QString>

namespace rd {
class MainWindow;
int runDbcChannelUiAudit(MainWindow &);
int runProjectDbcRecoveryAudit(MainWindow &, const QString &screens = {});
}
