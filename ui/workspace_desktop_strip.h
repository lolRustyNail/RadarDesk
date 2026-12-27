// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>
#include <QWidget>

class QAction;
class QTabBar;
class QToolButton;

namespace rd {

// A view of the project's authoritative named workspaces. This strip owns no
// layouts or device state; rebuilding/synchronizing it never requests a restore.
class WorkspaceDesktopStrip final : public QWidget {
    Q_OBJECT
public:
    explicit WorkspaceDesktopStrip(QWidget *parent = nullptr);

    // The names are ordered as supplied by the caller. Empty currentName is
    // the live workspace. An unknown name also selects the live entry.
    QToolButton *addCommand(const QString &objectName, QAction *action = nullptr);
    void setLayouts(const QStringList &names, const QString &currentName);

signals:
    // Only a user selection change requests navigation. Clicking the selected
    // tab again is deliberately a no-op, not an implicit layout reset.
    void layoutRequested(const QString &name);
    void currentRequested();
    void saveRequested();

private:
    QTabBar *tabs_ = nullptr;
    QToolButton *save_ = nullptr;
    QStringList names_;
};

} // namespace rd
