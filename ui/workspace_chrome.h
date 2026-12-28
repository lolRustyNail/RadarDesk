// SPDX-License-Identifier: MIT
#pragma once
#include <QFont>
#include <QToolBar>
#include <initializer_list>

class QMainWindow;

namespace rd {
void installWorkspaceTitle(QMainWindow *window);

class WorkspaceCommandBar final : public QToolBar {
    Q_OBJECT
  public:
    explicit WorkspaceCommandBar(QWidget *parent);
    void addGroup(const QString &title, std::initializer_list<QAction *> commands);
    void adaptToWindow(const QSize &size);

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    struct Group { QString title; QAction *first; QAction *last; };
    enum class Mode { Initial, Tight, Compact, Inline, Expanded };
    QList<Group> groups_;
    QFont caption_;
    Mode mode_ = Mode::Initial;
};
} // namespace rd
