// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
namespace rd {
class MainWindow;
int runBookmarkIdentityAudit(MainWindow &, const QString &screens);
int runDenseBookmarkBoundaryProbe(MainWindow &, const QString &screens);
} // namespace rd
