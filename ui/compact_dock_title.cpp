// SPDX-License-Identifier: MIT
#include "ui/compact_dock_title.h"
#include "ui/theme.h"
#include <QDockWidget>
#include <QFrame>
#include <QMouseEvent>
#include <QPointer>
#include <QEvent>
#include <QPalette>
#include <QTimer>
#include <QVBoxLayout>

namespace rd {
namespace {

constexpr auto Preference = "rdCompactDockTitle";
constexpr auto StateName = "_rdCompactDockTitleState";

// Qt handles native docking through events propagated to QDockWidget. This
// widget has no custom painting, close/float action or independent state.
class Grip final : public QWidget {
public:
    explicit Grip(QDockWidget *dock) : QWidget(dock), dock_(dock) {
        setObjectName("rdCompactDockGrip");
        setFocusPolicy(Qt::NoFocus);
        layout_ = new QVBoxLayout(this);
        layout_->setContentsMargins(1, 1, 1, 1);
        layout_->setSpacing(0);
        line_ = new QFrame(this);
        line_->setFrameShape(QFrame::NoFrame);
        line_->setObjectName("rdCompactDockMark");
        setAutoFillBackground(true);
        line_->setAutoFillBackground(true);
        line_->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout_->addWidget(line_, 0, Qt::AlignCenter);
        updateGrip();
    }

    QSize sizeHint() const override { return vertical() ? QSize(11, 30) : QSize(30, 11); }
    QSize minimumSizeHint() const override { return vertical() ? QSize(11, 12) : QSize(12, 11); }

    void updateGrip() {
        line_->setFixedSize(vertical() ? QSize(1, 24) : QSize(24, 1));
        updatePalette();
        setSizePolicy(vertical() ? QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding)
                                 : QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed));
        const QString title = dock_->windowTitle();
        setToolTip(tr("%1\n拖动停靠；双击浮动。控件树右键或 Ctrl+Alt+T 恢复标题栏。").arg(title));
        setAccessibleName(title);
        setAccessibleDescription(tr("紧凑停靠标题栏。拖动停靠；双击浮动。控件树右键或 Ctrl+Alt+T 恢复标题栏。"));
        updateGeometry();
    }

protected:
    void changeEvent(QEvent *event) override {
        QWidget::changeEvent(event);
        // The global theme updates palette and QSS. Keep the flat strip
        // and mark in sync without custom painting or a local stylesheet.
        if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)
            updatePalette();
    }
    void mousePressEvent(QMouseEvent *event) override { event->ignore(); }
    void mouseMoveEvent(QMouseEvent *event) override { event->ignore(); }
    void mouseReleaseEvent(QMouseEvent *event) override { event->ignore(); }
    void mouseDoubleClickEvent(QMouseEvent *event) override { event->ignore(); }

private:
    void updatePalette() {
        if (!line_)
            return;
        const auto &tokens = theme::tokens();
        QPalette strip = palette();
        strip.setColor(QPalette::Window, tokens.chrome);
        if (strip != palette())
            setPalette(strip);
        QPalette mark = line_->palette();
        mark.setColor(QPalette::Window, tokens.scrollHandle);
        if (mark != line_->palette())
            line_->setPalette(mark);
    }
    bool vertical() const { return dock_->features().testFlag(QDockWidget::DockWidgetVerticalTitleBar); }
    QDockWidget *dock_;
    QVBoxLayout *layout_;
    QFrame *line_ = nullptr;
};

class State final : public QObject {
public:
    explicit State(QDockWidget *dock) : QObject(dock), dock_(dock) {
        setObjectName(StateName);
        // Defer floating transitions until the Qt dock drag/double-click
        // stack unwinds. Null removes custom decorations safely.
        connect(dock, &QDockWidget::topLevelChanged, this, [this](bool) {
            QTimer::singleShot(0, this, [this] { apply(); });
        });
        connect(dock, &QDockWidget::featuresChanged, this, [this](QDockWidget::DockWidgetFeatures) {
            if (grip_)
                grip_->updateGrip();
        });
        connect(dock, &QDockWidget::windowTitleChanged, this, [this](const QString &) {
            if (grip_)
                grip_->updateGrip();
        });
    }

    void apply() {
        const bool desired = dockCompact(dock_);
        if (desired && !dock_->isFloating()) {
            if (grip_ && dock_->titleBarWidget() == grip_)
                return;
            // If a caller installed a different title widget, retain it for
            // restoration rather than deleting or taking over its lifetime.
            if (dock_->titleBarWidget() != grip_)
                original_ = dock_->titleBarWidget();
            retireGrip();
            grip_ = new Grip(dock_);
            dock_->setTitleBarWidget(grip_);
        } else if (grip_) {
            if (dock_->titleBarWidget() == grip_)
                dock_->setTitleBarWidget(desired && dock_->isFloating() ? nullptr : original_.data());
            retireGrip();
        } else if (!desired && original_ && !dock_->titleBarWidget()) {
            dock_->setTitleBarWidget(original_);
        }
        if (!desired)
            original_.clear();
    }

private:
    void retireGrip() {
        if (!grip_)
            return;
        // Qt explicitly does not delete the widget removed by
        // setTitleBarWidget. A queued delete is safe even during a gesture.
        grip_->hide();
        grip_->deleteLater();
        grip_.clear();
    }
    QDockWidget *dock_;
    QPointer<Grip> grip_;
    QPointer<QWidget> original_;
};

} // namespace

bool dockCompact(const QDockWidget *dock) {
    return dock && dock->property(Preference).toBool();
}

void setDockCompact(QDockWidget *dock, bool compact) {
    if (!dock)
        return;
    auto *state = static_cast<State *>(dock->findChild<QObject *>(StateName, Qt::FindDirectChildrenOnly));
    if (!state) {
        if (!compact)
            return;
        state = new State(dock);
    }
    dock->setProperty(Preference, compact);
    state->apply();
}
} // namespace rd
