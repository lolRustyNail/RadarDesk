// SPDX-License-Identifier: MIT
#pragma once

class QDockWidget;
namespace rd {
// View-local preference. Docked views show only a slim native grip; floating
// views temporarily retain the normal OS window caption. Null is a no-op.
void setDockCompact(QDockWidget *dock, bool compact);
bool dockCompact(const QDockWidget *dock);
} // namespace rd
