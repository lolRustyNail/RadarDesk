// SPDX-License-Identifier: MIT
#include "ui/workspace_chrome.h"
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QShortcut>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QRegion>
#include <QToolButton>
#include <QWindow>

namespace rd {
namespace {
class CaptionButton final : public QToolButton {
  public:
    enum Command { Minimize, Maximize, Close };
    CaptionButton(Command command, QWidget *parent) : QToolButton(parent), command_(command) {
        setAutoRaise(true);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(42, 30);
        setObjectName(command == Close ? "workspaceClose" :
                      command == Minimize ? "workspaceMinimize" : "workspaceMaximize");
        syncState();
    }
    void syncState() {
        const QString label = command_ == Close ? QStringLiteral("关闭") :
                              command_ == Minimize ? QStringLiteral("最小化") :
                              window()->isMaximized() ? QStringLiteral("还原") : QStringLiteral("最大化");
        setAccessibleName(label);
        setToolTip(label);
        update();
    }
  protected:
    void paintEvent(QPaintEvent *event) override {
        QToolButton::paintEvent(event);
        QPainter p(this);
        p.translate(width()/2, height()/2);
        p.setPen(QPen(command_ == Close && underMouse() ? theme::tokens().foregroundOnAccent :
                     theme::tokens().text, 1));
        if (command_ == Minimize) {
            p.drawLine(-5, 0, 5, 0);
        } else if (command_ == Close) {
            p.setRenderHint(QPainter::Antialiasing);
            p.drawLine(-5, -5, 5, 5);
            p.drawLine(-5, 5, 5, -5);
        } else if (window()->isMaximized()) {
            p.drawRect(-5, -3, 8, 8);
            const QPoint back[] = {{-3,-3},{-3,-5},{5,-5},{5,3},{3,3}};
            p.drawPolyline(back,5);
        } else {
            p.drawRect(-5, -5, 10, 10);
        }
    }
  private:
    Command command_;
};

// Only the empty menu area is draggable. Let the window manager perform
// moves and resizes so snapping and mixed-DPI screen transitions stay native.
class WorkspaceFrame final : public QWidget {
  public:
    explicit WorkspaceFrame(QMainWindow *owner)
        : QWidget(owner), owner_(owner), menu_(owner->menuBar()) {
        menu_->setObjectName("workspaceTitleMenu");
        auto *controls = new QWidget(menu_);
        auto *row = new QHBoxLayout(controls);
        row->setContentsMargins(0,0,0,0);
        row->setSpacing(0);
        auto *minimize = new CaptionButton(CaptionButton::Minimize, controls);
        maximize_ = new CaptionButton(CaptionButton::Maximize, controls);
        auto *close = new CaptionButton(CaptionButton::Close, controls);
        row->addWidget(minimize);
        row->addWidget(maximize_);
        row->addWidget(close);
        menu_->setCornerWidget(controls, Qt::TopRightCorner);
        connect(minimize, &QToolButton::clicked, owner_, &QWidget::showMinimized);
        connect(maximize_, &QToolButton::clicked, this, [this] { toggleMaximized(); });
        connect(close, &QToolButton::clicked, owner_, &QWidget::close);

        setObjectName("workspaceResizeFrame");
        auto *systemMenu = new QShortcut(QKeySequence(QStringLiteral("Alt+Space")), owner_);
        systemMenu->setObjectName("workspaceSystemMenuShortcut");
        systemMenu->setContext(Qt::WindowShortcut);
        connect(systemMenu,&QShortcut::activated,this,[this]{
            showWindowMenu(menu_->mapToGlobal(QPoint(8,menu_->height())));
        });
        setMouseTracking(true);
        syncFrame();
        owner_->installEventFilter(this);
        menu_->installEventFilter(this);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), theme::tokens().chrome);
        p.setPen(theme::tokens().line);
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == owner_) {
            if (event->type() == QEvent::WindowStateChange) syncFrame();
            if (event->type() == QEvent::Resize || event->type() == QEvent::Show) syncGeometry();
            return false;
        }
        if (object != menu_) return false;
        switch (event->type()) {
        case QEvent::ContextMenu: {
            const auto *context=static_cast<QContextMenuEvent *>(event);
            if(menu_->actionAt(context->pos())||menu_->childAt(context->pos())||
               QApplication::activePopupWidget()) return false;
            showWindowMenu(context->globalPos());
            return true;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            auto *mouse = static_cast<QMouseEvent *>(event);
            const auto pos = mouse->position().toPoint();
            if (mouse->button() != Qt::LeftButton || menu_->actionAt(pos) ||
                menu_->childAt(pos) || QApplication::activePopupWidget()) return false;
            if (event->type() == QEvent::MouseButtonDblClick) {
                dragging_ = false;
                toggleMaximized();
            } else {
                dragging_ = true;
                origin_ = pos;
            }
            return true;
        }
        case QEvent::MouseMove: {
            if (!dragging_) break;
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (!(mouse->buttons() & Qt::LeftButton)) {
                dragging_ = false;
                break;
            }
            if ((mouse->position().toPoint() - origin_).manhattanLength() >= QApplication::startDragDistance()) {
                dragging_ = false;
                if (auto *handle = owner_->windowHandle()) handle->startSystemMove();
            }
            return true;
        }
        case QEvent::MouseButtonRelease:
        case QEvent::UngrabMouse:
            dragging_ = false;
            break;
        default: break;
        }
        return false;
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        const auto edges = edgesAt(event->position().toPoint());
        const bool horizontal = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge);
        const bool vertical = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
        if (horizontal && vertical)
            setCursor(edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge)
                      ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
        else
            setCursor(horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    }
    void mousePressEvent(QMouseEvent *event) override {
        const QPoint pos=event->position().toPoint();
        if (event->button() == Qt::LeftButton && owner_->windowHandle() &&
            !owner_->isMaximized() && !owner_->isFullScreen() && mask().contains(pos)) {
            const auto edges=edgesAt(pos);
            if(edges)owner_->windowHandle()->startSystemResize(edges);
        }
    }
  private:
    static constexpr int border = 4;
    void showWindowMenu(const QPoint &global) {
        // Accessible fallback on titleless platforms; all commands use Qt's
        // ordinary window state/close path, never bypass application teardown.
        QMenu commands(owner_);
        commands.setObjectName("workspaceWindowMenu");
        auto *restore=commands.addAction(QStringLiteral("还原"),owner_, &QWidget::showNormal);
        restore->setObjectName("workspaceWindowRestore");
        restore->setEnabled(owner_->isMaximized() || owner_->isMinimized());
        auto *minimize=commands.addAction(QStringLiteral("最小化"),owner_, &QWidget::showMinimized);
        minimize->setObjectName("workspaceWindowMinimize");
        auto *maximize=commands.addAction(QStringLiteral("最大化"),owner_, &QWidget::showMaximized);
        maximize->setObjectName("workspaceWindowMaximize");
        maximize->setEnabled(!owner_->isMaximized());
        commands.addSeparator();
        auto *close=commands.addAction(QStringLiteral("关闭"),owner_, &QWidget::close);
        close->setObjectName("workspaceWindowClose");
        commands.exec(global);
    }
    void toggleMaximized() {
        if (owner_->isMaximized()) owner_->showNormal();
        else owner_->showMaximized();
    }
    void syncFrame() {
        maximize_->syncState();
        const int margin = owner_->isMaximized() || owner_->isFullScreen() ? 0 : border;
        owner_->setContentsMargins(margin, margin, margin, margin);
        syncGeometry();
        setVisible(margin != 0);
    }
    void syncGeometry() {
        // The resize target occupies just the outer four pixels, never the
        // command buttons, dock splitters or workspace content.
        setGeometry(owner_->rect());
        setMask(QRegion(rect()) - QRegion(rect().adjusted(border,border,-border,-border)));
        raise();
    }
    Qt::Edges edgesAt(QPoint pos) const {
        Qt::Edges edges;
        constexpr int corner = 10;
        if (pos.x() < corner) edges |= Qt::LeftEdge;
        if (pos.x() >= width()-corner) edges |= Qt::RightEdge;
        if (pos.y() < corner) edges |= Qt::TopEdge;
        if (pos.y() >= height()-corner) edges |= Qt::BottomEdge;
        return edges;
    }
    QMainWindow *owner_;
    QMenuBar *menu_;
    CaptionButton *maximize_;
    bool dragging_ = false;
    QPoint origin_;
};
} // namespace

void installWorkspaceTitle(QMainWindow *window) {
    const auto platform = QGuiApplication::platformName();
    const bool integrated = window->isWindow() && (platform == "windows" || platform == "xcb" ||
        platform.startsWith("wayland") ||
        (platform=="offscreen" && qApp->property("radardeskChromeAudit").toBool()));
    if (integrated) window->setWindowFlag(Qt::FramelessWindowHint);
    auto *menu = window->menuBar();
    if (integrated) menu->setNativeMenuBar(false);
    auto *wordmark = new QLabel(QStringLiteral("CanDesk"),menu);
    wordmark->setObjectName("workbenchWordmark");
    wordmark->setAttribute(Qt::WA_TransparentForMouseEvents);
    theme::setRole(wordmark,"section");
    wordmark->setMinimumHeight(20);
    wordmark->setContentsMargins(31,0,10,0);
    auto *mark = new QLabel(wordmark);
    mark->setPixmap(theme::appIcon().pixmap(QSize(18,18), window->devicePixelRatioF()));
    mark->setGeometry(7,0,18,qMax(20,wordmark->sizeHint().height()));
    mark->setAlignment(Qt::AlignCenter);
    menu->setCornerWidget(wordmark,Qt::TopLeftCorner);
    if (integrated) new WorkspaceFrame(window);
}

WorkspaceCommandBar::WorkspaceCommandBar(QWidget *parent)
    : QToolBar(QStringLiteral("工程与测量"),parent) {
    setObjectName("mainToolbar");
    setProperty("commandGroups",true);
    setMovable(false);
    setFloatable(false);
    setAllowedAreas(Qt::TopToolBarArea);
    toggleViewAction()->setEnabled(false);
}
void WorkspaceCommandBar::addGroup(const QString &title, std::initializer_list<QAction *> commands) {
    if (commands.size() == 0) return;
    if (!groups_.isEmpty()) addSeparator();
    for (auto *command : commands) addAction(command);
    groups_.append(Group{title, *commands.begin(), *(commands.end()-1)});
    mode_ = Mode::Initial;
}
void WorkspaceCommandBar::adaptToWindow(const QSize &size) {
    const int fontSize = qMax(9,font().pointSize());
    const bool expanded = size.height() >= 800 && size.width()*9 >= 1130*fontSize;
    const bool compact = !expanded && size.width()*9 < 1200*fontSize;
    const bool tight = compact && size.width()*9 < 1020*fontSize;
    const Mode mode = expanded ? Mode::Expanded : tight ? Mode::Tight : compact ? Mode::Compact : Mode::Inline;
    QFont caption = font();
    // Follow the selected interface point size and screen DPI. A fixed
    // 11-pixel caption ignored the 10/11 pt accessibility settings.
    caption.setPointSizeF(qMax(8.0, font().pointSizeF() - (expanded ? 0.0 : 1.0)));
    if (mode == mode_ && caption == caption_) return;
    mode_ = mode;
    caption_ = caption;
    setContentsMargins(0,0,0,QFontMetrics(caption_).height()+2);
    const int icon = expanded ? 24 : tight ? 14 : compact ? 16 : 18;
    setIconSize(QSize(icon,icon));
    const auto style = expanded ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonTextBesideIcon;
    setToolButtonStyle(style);
    for (auto *action : actions()) {
        auto *button = qobject_cast<QToolButton *>(widgetForAction(action));
        if (!button) continue;
        const auto id = action->objectName();
        const bool safety = id=="stopAllTx";
        const bool stateText = id=="measurementToggle" || id=="recordingToggle" || id=="workspaceReplayAction";
        const bool keepText = safety || stateText;
        // Split bookmark control needs an independently usable icon region
        // and arrow even in the tightest layout.
        button->setMinimumWidth(expanded ? 56 : (compact && id=="workspaceBookmarkAction" ? 36 : 0));
        // Shrink icon-only commands first; on the minimum-width/font regime,
        // preserve the written measurement/replay state without duplicating
        // it with an icon. Stop always retains its written label.
        button->setToolButtonStyle(tight&&stateText ? Qt::ToolButtonTextOnly :
                                   compact&&!keepText ? Qt::ToolButtonIconOnly : style);
    }
    updateGeometry();
    update();
}
void WorkspaceCommandBar::paintEvent(QPaintEvent *event) {
    QToolBar::paintEvent(event);
    QPainter painter(this);
    painter.setFont(caption_);
    painter.setPen(theme::tokens().secondary);
    const int footer = contentsMargins().bottom();
    // Follow the actual action geometry when recording and TX labels change.
    for (const auto &group : groups_) {
        auto *first = widgetForAction(group.first);
        auto *last = widgetForAction(group.last);
        if (!first || !last || !first->isVisible() || !last->isVisible()) continue;
        const QRect bounds = actionGeometry(group.first).united(actionGeometry(group.last));
        const QFontMetrics fm(caption_);
        QString label=group.title;
        if (fm.horizontalAdvance(label)>bounds.width()) {
            if (label==QStringLiteral("发送控制")) label=QStringLiteral("发送");
            else if (label==QStringLiteral("数据分析")) label=QStringLiteral("分析");
            else if (label==QStringLiteral("记录与回放")) label=QStringLiteral("录放");
        }
        painter.drawText(QRect(bounds.left(),height()-footer-1,bounds.width(),footer), Qt::AlignCenter,
                         fm.elidedText(label,Qt::ElideRight,bounds.width()));
    }
}
} // namespace rd
