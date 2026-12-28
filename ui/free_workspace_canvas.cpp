// SPDX-License-Identifier: MIT
#include "ui/free_workspace_canvas.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCloseEvent>
#include <QPalette>
#include <QJsonArray>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QToolButton>
#include <QMenu>
#include <QMdiSubWindow>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QFontMetrics>
#include <QScopedValueRollback>
#include <QWindowStateChangeEvent>
#include <cmath>
#include <functional>

namespace rd {
namespace {
constexpr int minWidth = 252, minHeight = 164;
constexpr int maxDimension = 8192, maxPosition = 32768, maxControls = 32;
constexpr int margin = 6, gap = 6;
constexpr int snapDistance = 8; // logical pixels at every display scale

// Work with half-open edges so adjacent frames meet without overlapping.
// During resize only the moving edge is eligible, never its opposite.
struct SnapAxis {
    int first, last, minimum;
    bool moveFirst, moveLast;
    int offset = snapDistance + 1;
    void consider(int target) {
        const auto offer = [&](int delta) {
            if (qAbs(delta) >= qAbs(offset)) return;
            const int low = first + (moveFirst ? delta : 0);
            const int high = last + (moveLast ? delta : 0);
            if (qAbs(low) <= maxPosition && high-low >= minimum && high-low <= maxDimension)
                offset = delta;
        };
        if (moveFirst) offer(target-first);
        if (moveLast) offer(target-last);
    }
    int shift() const { return qAbs(offset) <= snapDistance ? offset : 0; }
};

// Qt Fusion paints native MDI active title glyphs white and inactive glyphs
// black; the backgrounds depend on the Highlight and Window palette roles.
// Use one consistently readable native blue/slate chrome strip in both
// themes. This is deliberately separate from the pane's themed data surface.
// Keep the original Fusion style and native hit geometry; no style ownership,
// proxy/painter, or new wrapping of the live source pane.
void applyNativeTitlePalette(QMdiSubWindow *window, QScrollArea *scroll) {
    const auto applicationBody = QApplication::palette(scroll);
    auto shield = applicationBody;
    const QPalette::ColorRole roles[] = {QPalette::Window, QPalette::Highlight,
        QPalette::Text, QPalette::HighlightedText};
    // Explicitly resolve just the chrome-overridden roles to the application's
    // current palette at the scroll host. Its adopted content inherits the
    // real theme, not the title colors, including selection and edited text.
    for (const auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
        for (const auto role : roles)
            shield.setColor(group, role, applicationBody.color(group, role));
    scroll->setPalette(shield);
    auto frame = QApplication::palette(window);
    for (const auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        frame.setColor(group, QPalette::Window, QColor("#aab7c4"));
        frame.setColor(group, QPalette::Highlight, QColor("#276090"));
        frame.setColor(group, QPalette::Text, QColor("#162334"));
        frame.setColor(group, QPalette::HighlightedText, Qt::white);
    }
    window->setPalette(frame);
}

QIcon nativeTitleIcon(const QString &glyph, bool active) {
    return theme::icon(glyph, active ? QColor("#f3f7fc") : QColor("#27384a"));
}

class CanvasWindow final : public QMdiSubWindow {
public:
    explicit CanvasWindow(QWidget *parent = nullptr)
        : QMdiSubWindow(parent, Qt::SubWindow | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                                   Qt::WindowCloseButtonHint | Qt::WindowMaximizeButtonHint) {
        setAttribute(Qt::WA_DeleteOnClose, false);
        setMinimumSize(minWidth, minHeight);
        setMaximumSize(maxDimension, maxDimension);
        setKeyboardSingleStep(8);
        setKeyboardPageStep(32);
    }

    std::function<void()> requestClose;
    Qt::WindowFlags nativeTitleFlags;
    QRect rememberedNormal;

    QRect currentLogical() const {
        const auto *area = mdiArea();
        return geometry().translated(area ? area->horizontalScrollBar()->value() : 0,
                                     area ? area->verticalScrollBar()->value() : 0);
    }
    void rememberNormal() {
        if (!(windowState() & (Qt::WindowMaximized | Qt::WindowMinimized)))
            rememberedNormal = currentLogical();
    }

    QRect snapped(const QRect &start, const QRect &raw, Qt::KeyboardModifiers modifiers) const {
        const auto *area = qobject_cast<FreeWorkspaceCanvas *>(mdiArea());
        if (!area || !area->snappingEnabled() || modifiers.testFlag(Qt::AltModifier) ||
            isMaximized() || isMinimized() || start == raw) return raw;
        const bool moving = raw.size() == start.size();
        SnapAxis x{raw.x(), raw.x()+raw.width(), minWidth,
                   moving || raw.left()!=start.left(), moving || raw.right()!=start.right()};
        SnapAxis y{raw.y(), raw.y()+raw.height(), minHeight,
                   moving || raw.top()!=start.top(), moving || raw.bottom()!=start.bottom()};
        const QPoint scroll(area->horizontalScrollBar()->value(),area->verticalScrollBar()->value());
        const auto viewport = area->viewport()->rect().translated(scroll);
        x.consider(viewport.left()); x.consider(viewport.right()+1);
        y.consider(viewport.top()); y.consider(viewport.bottom()+1);
        for (const auto *peer : area->subWindowList()) {
            if (peer == this || !peer->isVisible() || peer->isMinimized() || peer->isMaximized()) continue;
            const QRect r = peer->geometry().translated(scroll);
            if (!r.intersects(viewport)) continue;
            if (y.last >= r.top()-snapDistance && y.first <= r.bottom()+1+snapDistance) {
                x.consider(r.left()); x.consider(r.right()+1);
            }
            if (x.last >= r.left()-snapDistance && x.first <= r.right()+1+snapDistance) {
                y.consider(r.top()); y.consider(r.bottom()+1);
            }
        }
        return raw.adjusted(x.moveFirst ? x.shift() : 0, y.moveFirst ? y.shift() : 0,
                            x.moveLast ? x.shift() : 0, y.moveLast ? y.shift() : 0);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button()==Qt::LeftButton) dragStart_ = currentLogical();
        QMdiSubWindow::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        QMdiSubWindow::mouseMoveEvent(event);
        if (!dragStart_.isValid() || !(event->buttons() & Qt::LeftButton)) return;
        const auto raw = currentLogical();
        const auto target = snapped(dragStart_, raw, event->modifiers());
        if (raw != target) setGeometry(target.translated(geometry().topLeft()-raw.topLeft()));
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button()==Qt::LeftButton) dragStart_ = {};
        QMdiSubWindow::mouseReleaseEvent(event);
    }
    void closeEvent(QCloseEvent *event) override {
        // Closing a display window is not deleting its registered control.
        event->ignore();
        if (requestClose) requestClose();
    }
    void moveEvent(QMoveEvent *event) override {
        QMdiSubWindow::moveEvent(event);
        rememberNormal();
    }
    void resizeEvent(QResizeEvent *event) override {
        QMdiSubWindow::resizeEvent(event);
        rememberNormal();
    }
private:
    QRect dragStart_;
};

// Qt's frameless MDI windows deliberately have no native title or resize
// border. Maintain a thin standard-widget chrome shell for compact mode;
// normal mode hides every grip and leaves no extra margins. The live content
// always remains attached to the same scroll area, never recreated.
class CompactFrame final : public QWidget {
public:
    enum Edge { Left = 1, Top = 2, Right = 4, Bottom = 8 };
    CompactFrame(CanvasWindow *window, QScrollArea *scroll, const QString &id)
        : QWidget(window), window_(window), scroll_(scroll) {
        setObjectName("freeWorkspaceFrame_" + id);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        setMinimumSize(0, 0);
        auto *grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(0);
        grid->setColumnStretch(1, 1);
        grid->setRowStretch(1, 1);

        const auto addEdge = [&](int row, int col, int edge, const char *suffix) {
            auto *handle = new QWidget(this);
            handle->setObjectName("freeWorkspaceCompactResize_" + id + "_" + QString::fromLatin1(suffix));
            // The whole four-pixel handle remains a native mouse target.
            // Only its outward-facing one-pixel strip is visually a border.
            // Interior paint pieces are standard child widgets, transparent
            // to input, so the hit rectangle is not thinned with the line.
            handle->setAutoFillBackground(false);
            handle->setMouseTracking(true);
            handle->setFocusPolicy(Qt::NoFocus);
            handle->setAccessibleName(QStringLiteral("调整控件大小"));
            handle->setToolTip(QStringLiteral("拖动边角调整控件大小"));
            if (edge & (Left | Right)) handle->setFixedWidth(4);
            if (edge & (Top | Bottom)) handle->setFixedHeight(4);
            handle->setSizePolicy((edge & (Left | Right)) ? QSizePolicy::Fixed : QSizePolicy::Expanding,
                                  (edge & (Top | Bottom)) ? QSizePolicy::Fixed : QSizePolicy::Expanding);
            if (edge == (Left | Top) || edge == (Right | Bottom))
                handle->setCursor(Qt::SizeFDiagCursor);
            else if (edge == (Right | Top) || edge == (Left | Bottom))
                handle->setCursor(Qt::SizeBDiagCursor);
            else if (edge & (Left | Right)) handle->setCursor(Qt::SizeHorCursor);
            else handle->setCursor(Qt::SizeVerCursor);
            operations_.insert(handle, edge);
            handle->installEventFilter(this);
            edges_.append(handle);
            EdgePaint paint;
            paint.edge = edge;
            paint.handle = handle;
            auto *outer = new QVBoxLayout(handle);
            outer->setContentsMargins(0, 0, 0, 0);
            outer->setSpacing(0);
            paint.inner = paintPiece(handle);
            outer->addWidget(paint.inner, 1);
            // Palette-owned one-pixel overlay children sit above the fill;
            // the fill can occupy the entire native handle without covering
            // the visible outline. This avoids Qt's ignored-policy geometry
            // on very narrow nested layouts and keeps all input in handle.
            for (const int side : {Left, Top, Right, Bottom}) {
                if (edge & side) paint.outlines.append({side, paintPiece(handle)});
            }
            if (edge == Left || edge == Right) {
                auto *inside = new QVBoxLayout(paint.inner);
                inside->setContentsMargins(0, 0, 0, 0);
                inside->setSpacing(0);
                paint.headerFill = paintPiece(paint.inner);
                paint.headerFill->setFixedHeight(12);
                inside->addWidget(paint.headerFill);
                inside->addStretch(1);
            }
            paint_.append(paint);
            grid->addWidget(handle, row, col);
        };
        addEdge(0, 0, Left | Top, "tl");
        addEdge(0, 1, Top, "t");
        addEdge(0, 2, Right | Top, "tr");
        addEdge(1, 0, Left, "l");
        addEdge(1, 2, Right, "r");
        addEdge(2, 0, Left | Bottom, "bl");
        addEdge(2, 1, Bottom, "b");
        addEdge(2, 2, Right | Bottom, "br");

        auto *center = new QWidget(this);
        center->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        auto *column = new QVBoxLayout(center);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        grip_ = new QWidget(center);
        grip_->setObjectName("freeWorkspaceCompactGrip_" + id);
        grip_->setAccessibleName(QStringLiteral("拖动控件；双击最大化或恢复"));
        grip_->setToolTip(QStringLiteral("拖动移动；双击最大化或恢复"));
        grip_->setCursor(Qt::SizeAllCursor);
        grip_->setMouseTracking(true);
        grip_->setFixedHeight(12);
        // Same background as the source header, but not its toolbar role:
        // the compact grip contributes no second separator line.
        grip_->setAutoFillBackground(true);
        auto *gripRow = new QHBoxLayout(grip_);
        gripRow->setContentsMargins(2, 0, 2, 0);
        gripRow->setSpacing(1);
        gripRow->addStretch(1);
        gripMark_ = paintPiece(grip_);
        gripMark_->setObjectName("freeWorkspaceCompactGripMark_" + id);
        gripMark_->setFixedSize(24, 1);
        gripRow->addWidget(gripMark_, 0, Qt::AlignVCenter);
        gripRow->addStretch(1);
        restore_ = new QToolButton(grip_);
        restore_->setObjectName("freeWorkspaceCompactRestore_" + id);
        restore_->setAccessibleName(QStringLiteral("显示窗口标题栏"));
        restore_->setToolTip(QStringLiteral("显示窗口标题栏"));
        restore_->setAutoRaise(true);
        restore_->setFocusPolicy(Qt::StrongFocus);
        restore_->setFixedSize(22, 12);
        restore_->setIconSize(QSize(11, 11));
        restore_->setToolButtonStyle(Qt::ToolButtonIconOnly);
        theme::setRole(restore_, "tool");
        gripRow->addWidget(restore_);
        operations_.insert(grip_, 0);
        grip_->installEventFilter(this);
        column->addWidget(grip_);
        column->addWidget(scroll, 1);
        grid->addWidget(center, 1, 1);
        connect(window, &QMdiSubWindow::windowStateChanged, this,
                [this](Qt::WindowStates, Qt::WindowStates) { updateHandles(); });
        if (scroll_->widget()) {
            sourceHeader_ = scroll_->widget()->findChild<QWidget *>(
                "sourcePaneHeader", Qt::FindDirectChildrenOnly);
            if (sourceHeader_) sourceHeader_->installEventFilter(this);
        }
        connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this,
                [this](int) { syncHeaderEdges(); });
        refreshTheme();
        setCompact(false);
    }

    ~CompactFrame() override {
        // Content may already be detached by takeControl; remove every
        // inbound event/callback while the derived members still exist.
        if (sourceHeader_) sourceHeader_->removeEventFilter(this);
        if (scroll_) QObject::disconnect(scroll_->verticalScrollBar(), nullptr, this, nullptr);
        if (window_) QObject::disconnect(window_, nullptr, this, nullptr);
        if (grip_) grip_->removeEventFilter(this);
        for (auto *edge : edges_) edge->removeEventFilter(this);
    }

    QToolButton *restoreButton() const { return restore_; }
    void setCompact(bool compact) {
        compact_ = compact;
        dragTarget_.clear();
        updateHandles();
    }
    void setActiveChrome(bool active) {
        if (active_ == active) return;
        active_ = active;
        refreshOutline();
    }
    void refreshTheme() {
        const auto &tokens = theme::tokens();
        // SourcePane uses the application canvas for its outside gutter.
        // For other independent widgets respect their effective body palette.
        const QColor backdrop = sourceHeader_ || !scroll_ || !scroll_->widget()
            ? tokens.canvas : scroll_->widget()->palette().color(QPalette::Window);
        fillPiece(grip_, tokens.chrome);
        fillPiece(gripMark_, tokens.scrollHandle);
        for (auto &paint : paint_) {
            fillPiece(paint.inner, (paint.edge & Top) ? tokens.chrome : backdrop);
            if (paint.headerFill) fillPiece(paint.headerFill, tokens.chrome);
        }
        refreshOutline();
        restore_->setIcon(theme::icon("layout"));
        syncHeaderEdges();
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        syncHeaderEdges();
    }
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == sourceHeader_ &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
             event->type() == QEvent::Hide))
            syncHeaderEdges();
        if ((event->type() == QEvent::Resize || event->type() == QEvent::Show) &&
            operations_.contains(watched)) {
            for (const auto &paint : paint_)
                if (paint.handle == watched) syncOutlineGeometry(paint);
        }
        if (!compact_ || !window_ || !operations_.contains(watched))
            return QWidget::eventFilter(watched, event);
        const int operation = operations_.value(watched);
        if (event->type() == QEvent::MouseButtonDblClick && operation == 0) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                dragTarget_.clear();
                if (window_->isMaximized()) window_->showNormal();
                else {
                    window_->rememberNormal();
                    window_->showMaximized();
                }
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() != Qt::LeftButton) return QWidget::eventFilter(watched, event);
            if (window_->isMaximized()) return true;
            if (auto *area = window_->mdiArea()) {
                window_->raise();
                area->setActiveSubWindow(window_);
            }
            dragTarget_ = qobject_cast<QWidget *>(watched);
            pressGlobal_ = mouse->globalPosition().toPoint();
            const auto raw = window_->currentLogical();
            start_ = QRect(qBound(-maxPosition, raw.x(), maxPosition),
                           qBound(-maxPosition, raw.y(), maxPosition),
                           qBound(minWidth, raw.width(), maxDimension),
                           qBound(minHeight, raw.height(), maxDimension));
            return true;
        }
        if (event->type() == QEvent::MouseMove && dragTarget_ == watched) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (!(mouse->buttons() & Qt::LeftButton)) {
                dragTarget_.clear();
                return true;
            }
            const QPoint delta = mouse->globalPosition().toPoint() - pressGlobal_;
            QRect next = start_;
            if (operation == 0) {
                next.moveTopLeft(QPoint(qBound(-maxPosition, start_.x() + delta.x(), maxPosition),
                                        qBound(-maxPosition, start_.y() + delta.y(), maxPosition)));
            } else {
                // Exclusive edges make exact size bounds and opposite-edge
                // anchoring independent of QRect's inclusive right/bottom.
                int x1 = start_.x(), y1 = start_.y();
                int x2 = x1 + start_.width(), y2 = y1 + start_.height();
                if (operation & Left)
                    x1 = qBound(qMax(-maxPosition, x2 - maxDimension), x1 + delta.x(),
                                qMin(maxPosition, x2 - minWidth));
                if (operation & Right)
                    x2 = qBound(x1 + minWidth, x2 + delta.x(), x1 + maxDimension);
                if (operation & Top)
                    y1 = qBound(qMax(-maxPosition, y2 - maxDimension), y1 + delta.y(),
                                qMin(maxPosition, y2 - minHeight));
                if (operation & Bottom)
                    y2 = qBound(y1 + minHeight, y2 + delta.y(), y1 + maxDimension);
                next = QRect(x1, y1, x2 - x1, y2 - y1);
            }
            // The scrolling canvas moves viewport coordinates as extents
            // grow. Keep the gesture in logical canvas coordinates.
            next = window_->snapped(start_, next, mouse->modifiers());
            if (const auto *area = window_->mdiArea())
                window_->setGeometry(next.translated(-area->horizontalScrollBar()->value(),
                                                    -area->verticalScrollBar()->value()));
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease && dragTarget_ == watched) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                dragTarget_.clear();
                return true;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    struct EdgePaint {
        int edge = 0;
        QWidget *handle = nullptr;
        QWidget *inner = nullptr;
        QWidget *headerFill = nullptr;
        QVector<QPair<int, QWidget *>> outlines;
    };
    static QWidget *paintPiece(QWidget *parent) {
        auto *piece = new QWidget(parent);
        piece->setAttribute(Qt::WA_TransparentForMouseEvents);
        piece->setFocusPolicy(Qt::NoFocus);
        piece->setAutoFillBackground(true);
        piece->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        piece->setMinimumSize(0, 0);
        return piece;
    }
    static void fillPiece(QWidget *piece, const QColor &color) {
        auto palette = QApplication::palette(piece);
        palette.setColor(QPalette::Window, color);
        piece->setPalette(palette);
    }
    static void syncOutlineGeometry(const EdgePaint &paint) {
        const int width = paint.handle->width(), height = paint.handle->height();
        for (const auto &outline : paint.outlines) {
            auto *stripe = outline.second;
            if (outline.first == Left) stripe->setGeometry(0, 0, 1, height);
            else if (outline.first == Top) stripe->setGeometry(0, 0, width, 1);
            else if (outline.first == Right) stripe->setGeometry(qMax(0, width - 1), 0, 1, height);
            else stripe->setGeometry(0, qMax(0, height - 1), width, 1);
            stripe->raise();
        }
    }
    void refreshOutline() {
        const auto &tokens = theme::tokens();
        const QColor color = active_ ? tokens.accent : tokens.line;
        for (const auto &paint : paint_) {
            for (const auto &stripe : paint.outlines) fillPiece(stripe.second, color);
            syncOutlineGeometry(paint);
        }
    }
    void syncHeaderEdges() {
        if (!grip_) return;
        const int gripTop = grip_->mapTo(this, QPoint()).y();
        int headerHeight = grip_->height();
        // If the source header is scrolled away, only the grip's height is
        // chrome. Layout/scroll changes update this paint-only child size;
        // the surrounding four-pixel resize target never changes.
        if (sourceHeader_ && isAncestorOf(sourceHeader_) && !sourceHeader_->isHidden())
            headerHeight = qMax(headerHeight,
                sourceHeader_->mapTo(this, QPoint(0, sourceHeader_->height())).y() - gripTop);
        for (const auto &paint : paint_) {
            if (paint.headerFill) {
                const int available = qMax(grip_->height(), paint.handle->height());
                const int height = qBound(0, headerHeight, available);
                if (paint.headerFill->height() != height)
                    paint.headerFill->setFixedHeight(height);
            }
        }
    }

    void updateHandles() {
        if (!window_) return;
        grip_->setVisible(compact_);
        const bool resizable = compact_ && !window_->isMaximized();
        for (auto *edge : edges_) edge->setVisible(resizable);
        syncHeaderEdges();
    }

    QPointer<CanvasWindow> window_;
    QPointer<QScrollArea> scroll_;
    QPointer<QWidget> sourceHeader_;
    QVector<EdgePaint> paint_;
    QWidget *grip_ = nullptr;
    QWidget *gripMark_ = nullptr;
    QToolButton *restore_ = nullptr;
    QVector<QWidget *> edges_;
    QHash<QObject *, int> operations_;
    QPointer<QWidget> dragTarget_;
    QPoint pressGlobal_;
    QRect start_;
    bool compact_ = false;
    bool active_ = false;
};

bool integer(const QJsonValue &value, int low, int high) {
    if (!value.isDouble()) return false;
    const double n = value.toDouble();
    return std::isfinite(n) && n >= low && n <= high && std::trunc(n) == n;
}
QRect bounded(const QRect &rect) {
    return QRect(qBound(-maxPosition, rect.x(), maxPosition),
                 qBound(-maxPosition, rect.y(), maxPosition),
                 qBound(minWidth, rect.width(), maxDimension),
                 qBound(minHeight, rect.height(), maxDimension));
}
QRect rectFromJson(const QJsonObject &o) {
    return QRect(o.value("x").toInt(), o.value("y").toInt(),
                 o.value("w").toInt(), o.value("h").toInt());
}
} // namespace

FreeWorkspaceCanvas::FreeWorkspaceCanvas(QWidget *parent) : QMdiArea(parent) {
    setObjectName("freeWorkspaceCanvas");
    setAccessibleName(QStringLiteral("自由定位控件工作区"));
    setViewMode(QMdiArea::SubWindowView);
    setActivationOrder(QMdiArea::StackingOrder);
    setOption(QMdiArea::DontMaximizeSubWindowOnActivation, true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setFrameShape(QFrame::NoFrame);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    // A small screen or a wide content widget must not force a larger main
    // window. Outer canvas scrollbars and per-control scrollbars are independent.
    setMinimumSize(0, 0);
    refreshTheme();
    connect(this, &QMdiArea::subWindowActivated, this, [this](QMdiSubWindow *w) {
        if (destroying_ || changing_) return;
        const auto id = idForWindow(w);
        if (!id.isEmpty() && controlVisible(id)) assignActive(id);
        else if (!controlVisible(active_)) chooseActive();
        // When the whole canvas is switched out, Qt may emit nullptr; preserve
        // the last logical active control for project/layout restoration.
    });
}

FreeWorkspaceCanvas::~FreeWorkspaceCanvas() {
    destroying_ = true;
    QObject::disconnect(this, nullptr, this, nullptr);
    for (const auto &e : entries_) {
        if (e.content) QObject::disconnect(e.content, nullptr, this, nullptr);
        if (e.window) static_cast<CanvasWindow *>(e.window)->requestClose = {};
    }
    // Base QMdiArea owns and destroys the windows still registered here.
}

QString FreeWorkspaceCanvas::idForWindow(QMdiSubWindow *window) const {
    if (!window) return {};
    for (auto it = entries_.cbegin(); it != entries_.cend(); ++it)
        if (it->window == window) return it.key();
    return {};
}

QStringList FreeWorkspaceCanvas::stackingIds() const {
    QStringList order;
    for (auto *w : subWindowList(QMdiArea::StackingOrder)) {
        const auto id = idForWindow(w);
        if (!id.isEmpty() && !order.contains(id)) order.append(id);
    }
    // Some styles omit hidden native children from stacking order.
    for (const auto &id : ids_)
        if (!order.contains(id)) order.prepend(id);
    return order;
}

QRect FreeWorkspaceCanvas::logicalRect(QMdiSubWindow *w) const {
    auto *native = static_cast<CanvasWindow *>(w);
    if ((w->windowState() & (Qt::WindowMaximized | Qt::WindowMinimized)) &&
        native->rememberedNormal.isValid())
        return bounded(native->rememberedNormal);
    return bounded(native->currentLogical());
}

void FreeWorkspaceCanvas::setLogicalRect(QMdiSubWindow *w, const QRect &rect) {
    auto *native = static_cast<CanvasWindow *>(w);
    const auto normal = bounded(rect);
    w->setGeometry(normal.translated(-horizontalScrollBar()->value(), -verticalScrollBar()->value()));
    native->rememberedNormal = normal;
}

bool FreeWorkspaceCanvas::addControl(const QString &id, const QString &title,
                                     QWidget *content, bool visible, const QString &glyph, QSize preferred) {
    if (!content || id.isEmpty() || id.size() > 128 || ids_.size() >= maxControls ||
        entries_.contains(id) || content == this || content->isAncestorOf(this))
        return false;
    for (const auto &entry : entries_) if (entry.content == content) return false;

    auto *native = new CanvasWindow;
    native->setObjectName("freeWorkspaceWindow_" + id);
    native->setWindowTitle(title);
    native->setAccessibleName(title);
    native->setWindowIcon(nativeTitleIcon(glyph, false));
    native->setToolTip(QStringLiteral("拖动标题栏移动；拖动边缘或角落缩放；双击标题栏最大化 / 恢复。"));
    auto *scroll = new QScrollArea;
    scroll->setObjectName("freeWorkspaceScroll_" + id);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    scroll->setMinimumSize(0, 0);
    content->hide();
    scroll->setWidget(content);
    auto *frame = new CompactFrame(native, scroll, id);
    native->setWidget(frame);
    connect(frame->restoreButton(), &QToolButton::clicked, this, [this, id] {
        if (!destroying_ && entries_.contains(id) && controlCompact(id))
            emit controlCompactRequested(id, false);
    });

    {
        QScopedValueRollback<bool> changing(changing_, true);
        addSubWindow(native);
        applyNativeTitlePalette(native, scroll);
        entries_.insert(id, Entry{native, scroll, content, visible, glyph});
        ids_.append(id);
        native->requestClose = [this, id] { setControlVisible(id, false); };
        // A stable initial offset; adding another window never changes the
        // existing panes. Deliberate tile/cascade are the only batch moves.
        const int n = (ids_.size() - 1) % 9;
        const int vw = qMax(minWidth, viewport()->width() - 2 * margin);
        const int vh = qMax(minHeight, viewport()->height() - 2 * margin);
        const int width = preferred.isValid() ? qBound(minWidth, preferred.width(), vw)
            : qBound(minWidth, qMax(430, vw * 2 / 3), qMax(minWidth, qMin(vw, 720)));
        const int height = preferred.isValid() ? qBound(minHeight, preferred.height(), vh)
            : qBound(minHeight, qMax(270, vh * 2 / 3), qMax(minHeight, qMin(vh, 470)));
        const int dx = preferred.isValid() ? qMin(26*n, vw-width) : 26*n;
        const int dy = preferred.isValid() ? qMin(26*n, vh-height) : 26*n;
        setLogicalRect(native, QRect(margin+dx, margin+dy, width, height));
        native->setVisible(visible);
        if (visible && content) content->show();
    }

    // If an external owner destroys an adopted widget first, never leave a
    // usable-looking empty window or reference a freed body.
    connect(content, &QObject::destroyed, this, [this, id] {
        if (!destroying_ && entries_.contains(id)) setControlVisible(id, false);
    });
    if (visible) activateControl(id);
    return true;
}

QWidget *FreeWorkspaceCanvas::takeControl(const QString &id) {
    auto it = entries_.find(id);
    if (it == entries_.end()) return nullptr;
    const auto e = *it;
    QWidget *content = e.content.data();
    {
        QScopedValueRollback<bool> changing(changing_, true);
        entries_.erase(it);
        ids_.removeAll(id);
        auto *native = static_cast<CanvasWindow *>(e.window);
        native->requestClose = {};
        if (content) {
            QObject::disconnect(content, nullptr, this, nullptr);
            content->hide();
            if (e.scroll->widget() == content) e.scroll->takeWidget();
            content->setParent(nullptr);
        }
        native->hide();
        removeSubWindow(native);
        delete native;
    }
    if (active_ == id || !controlVisible(active_)) chooseActive();
    return content;
}

bool FreeWorkspaceCanvas::controlVisible(const QString &id) const {
    const auto it = entries_.constFind(id);
    return it != entries_.cend() && it->visible && it->content;
}

QMdiSubWindow *FreeWorkspaceCanvas::window(const QString &id) const {
    const auto it = entries_.constFind(id);
    return it == entries_.cend() ? nullptr : it->window;
}

bool FreeWorkspaceCanvas::controlCompact(const QString &id) const {
    const auto it = entries_.constFind(id);
    return it != entries_.cend() && it->compact;
}

bool FreeWorkspaceCanvas::setControlCompact(const QString &id, bool compact) {
    auto it = entries_.find(id);
    if (it == entries_.end()) return false;
    if (it->compact == compact) return true;
    auto *native = static_cast<CanvasWindow *>(it->window);
    auto *frame = static_cast<CompactFrame *>(native->widget());
    const auto normal = logicalRect(native);
    const bool maximized = native->isMaximized();
    const bool visible = it->visible && it->content;
    const auto active = activeControl();
    const auto order = stackingIds();
    {
        QScopedValueRollback<bool> changing(changing_, true);
        it->compact = compact;
        if (maximized || native->isMinimized()) native->showNormal();
        native->hide();
        if (compact) {
            native->nativeTitleFlags = native->windowFlags();
            native->setWindowFlags(Qt::SubWindow | Qt::FramelessWindowHint |
                                  (native->nativeTitleFlags & Qt::WindowStaysOnTopHint));
        } else {
            native->setWindowFlags(native->nativeTitleFlags);
        }
        frame->setCompact(compact);
        frame->refreshTheme();
        setLogicalRect(native, normal);
        native->setVisible(visible);
        if (visible && it->content) it->content->show();
        if (visible && maximized) native->showMaximized();
        native->rememberedNormal = normal;
        // Changing native flags can reorder the native children. Preserve
        // the pre-toggle logical selection and stacking, even when toggling
        // a nonactive or hidden control.
        for (const auto &item : order)
            if (auto *w = window(item)) w->raise();
        chooseActive(active);
    }
    return true;
}

QStringList FreeWorkspaceCanvas::controlIds() const { return ids_; }

void FreeWorkspaceCanvas::renameControl(const QString &id, const QString &title) {
    if (auto *w = window(id)) {
        w->setWindowTitle(title);
        w->setAccessibleName(title);
    }
}

void FreeWorkspaceCanvas::setControlVisible(const QString &id, bool visible) {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->visible == visible || (visible && !it->content)) return;
    {
        QScopedValueRollback<bool> changing(changing_, true);
        it->visible = visible;
        if (!visible && it->window->isMaximized()) it->window->showNormal();
        it->window->setVisible(visible);
        if (visible && it->content) it->content->show();
    }
    if (visible) activateControl(id);
    else if (!controlVisible(active_)) chooseActive();
    if (!changing_ && !destroying_) emit controlVisibilityChanged(id, visible);
}

void FreeWorkspaceCanvas::assignActive(const QString &id) {
    if (active_ == id) return;
    if (auto *previous = window(active_)) {
        previous->setWindowIcon(nativeTitleIcon(entries_[active_].glyph, false));
        static_cast<CompactFrame *>(previous->widget())->setActiveChrome(false);
    }
    active_ = id;
    if (auto *current = window(active_)) {
        current->setWindowIcon(nativeTitleIcon(entries_[active_].glyph, true));
        static_cast<CompactFrame *>(current->widget())->setActiveChrome(true);
    }
    if (!changing_ && !destroying_) emit controlActivated(active_);
}

QString FreeWorkspaceCanvas::activeControl() const {
    if (controlVisible(active_)) return active_;
    const auto ids = stackingIds();
    for (auto i = ids.size(); i > 0; --i)
        if (controlVisible(ids.at(i - 1))) return ids.at(i - 1);
    return {};
}

void FreeWorkspaceCanvas::activateControl(const QString &id) {
    if (!controlVisible(id)) return;
    auto *w = window(id);
    if (w->isMinimized()) w->showNormal();
    w->raise();
    setActiveSubWindow(w);
    assignActive(id);
}

void FreeWorkspaceCanvas::chooseActive(const QString &preferred) {
    if (controlVisible(preferred)) { activateControl(preferred); return; }
    const auto order = stackingIds();
    for (auto i = order.size(); i > 0; --i)
        if (controlVisible(order.at(i - 1))) { activateControl(order.at(i - 1)); return; }
    setActiveSubWindow(nullptr);
    assignActive({});
}

void FreeWorkspaceCanvas::refreshTheme() {
    setBackground(QBrush(theme::tokens().canvas));
    for (auto it = entries_.cbegin(); it != entries_.cend(); ++it) {
        if (!it->window) continue;
        applyNativeTitlePalette(it->window, it->scroll);
        static_cast<CompactFrame *>(it->window->widget())->refreshTheme();
        it->window->setWindowIcon(nativeTitleIcon(it->glyph, it.key() == active_));
        it->window->update();
    }
    viewport()->update();
}

QJsonObject FreeWorkspaceCanvas::presentation() const {
    QJsonObject records;
    for (auto it = entries_.cbegin(); it != entries_.cend(); ++it) {
        const auto r = logicalRect(it->window);
        records[it.key()] = QJsonObject{{"x", r.x()}, {"y", r.y()},
            {"w", r.width()}, {"h", r.height()}, {"visible", controlVisible(it.key())},
            {"maximized", controlVisible(it.key()) && it->window->isMaximized()},
            {"compact", it->compact}};
    }
    QJsonArray order;
    for (const auto &id : stackingIds()) order.append(id);
    return QJsonObject{{"schema", 1}, {"windows", records}, {"order", order}, {"active", activeControl()}};
}

bool FreeWorkspaceCanvas::validatePresentation(const QJsonValue &value, const QSet<QString> &allowed,
                                               bool allowSubset, QString *error) {
    const auto reject = [&](const QString &why) { if (error) *error = why; return false; };
    const auto obj = value.toObject();
    if (!value.isObject() || !integer(obj.value("schema"), 1, 1) ||
        !obj.value("windows").isObject() || !obj.value("order").isArray() ||
        !obj.value("active").isString())
        return reject(QStringLiteral("自由布局版本或结构无效"));
    const auto windows = obj.value("windows").toObject();
    if (windows.size() > maxControls || (!allowSubset && windows.size() != allowed.size()))
        return reject(QStringLiteral("自由布局与登记控件不一致"));
    QSet<QString> listed, visible;
    for (auto it = windows.begin(); it != windows.end(); ++it) {
        const auto n = it.value().toObject();
        if (!allowed.contains(it.key()) || !it.value().isObject() ||
            !integer(n.value("x"), -maxPosition, maxPosition) ||
            !integer(n.value("y"), -maxPosition, maxPosition) ||
            !integer(n.value("w"), minWidth, maxDimension) ||
            !integer(n.value("h"), minHeight, maxDimension) ||
            !n.value("visible").isBool() || !n.value("maximized").isBool() ||
            (n.contains("compact") && !n.value("compact").isBool()) ||
            (!n.value("visible").toBool() && n.value("maximized").toBool()))
            return reject(QStringLiteral("自由布局包含未知控件或非法窗口几何/状态"));
        if (n.value("visible").toBool()) visible.insert(it.key());
    }
    for (const auto &item : obj.value("order").toArray()) {
        const auto id = item.toString();
        if (!item.isString() || !windows.contains(id) || listed.contains(id))
            return reject(QStringLiteral("自由布局窗口层级重复或未知"));
        listed.insert(id);
    }
    if (listed.size() != windows.size())
        return reject(QStringLiteral("自由布局缺少窗口层级"));
    const auto active = obj.value("active").toString();
    if (!active.isEmpty() && !visible.contains(active))
        return reject(QStringLiteral("自由布局焦点控件不可见"));
    return true;
}

bool FreeWorkspaceCanvas::applyPresentation(const QJsonObject &value) {
    const QSet<QString> allowed(ids_.cbegin(), ids_.cend());
    if (!validatePresentation(value, allowed, true, nullptr)) return false;
    const QString previousActive = activeControl();
    const auto records = value.value("windows").toObject();
    const auto order = value.value("order").toArray();
    QHash<QString, bool> previousVisibility;
    for (auto it = records.begin(); it != records.end(); ++it) previousVisibility[it.key()] = controlVisible(it.key());
    {
        QScopedValueRollback<bool> changing(changing_, true);
        // Logical rectangles are independent of the previous viewport scroll.
        horizontalScrollBar()->setValue(0);
        verticalScrollBar()->setValue(0);
        for (const auto &v : order) {
            const auto id = v.toString();
            auto &entry = entries_[id];
            const auto n = records.value(id).toObject();
            setControlCompact(id, n.value("compact").toBool(false));
            if (entry.window->isMaximized() || entry.window->isMinimized()) entry.window->showNormal();
            entry.visible = n.value("visible").toBool() && entry.content;
            entry.window->setVisible(entry.visible);
            if (entry.visible) entry.content->show();
            setLogicalRect(entry.window, rectFromJson(n));
        }
        for (const auto &v : order) {
            auto *w = window(v.toString());
            w->raise();
            if (records.value(v.toString()).toObject().value("maximized").toBool() &&
                controlVisible(v.toString()))
                w->showMaximized();
        }
        chooseActive(value.value("active").toString());
    }
    if (!changing_ && !destroying_) {
        for (auto it = previousVisibility.cbegin(); it != previousVisibility.cend(); ++it)
            if (controlVisible(it.key()) != it.value()) emit controlVisibilityChanged(it.key(), controlVisible(it.key()));
        if (activeControl() != previousActive) emit controlActivated(activeControl());
    }
    return true;
}

void FreeWorkspaceCanvas::settleArrangement(const QString &preferred) {
    chooseActive(preferred);
    // Reset view origin after explicit arrangement, allowing overflow when
    // the chosen number of controls' individual minimum sizes exceed it.
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
}

void FreeWorkspaceCanvas::arrangeTiled() {
    QStringList ids;
    for (const auto &id : ids_) if (controlVisible(id)) ids.append(id);
    if (ids.isEmpty()) return;
    const auto active = activeControl();
    QScopedValueRollback<bool> changing(changing_, true);
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    const int n = int(ids.size());
    const int vw = qMax(minWidth + 2 * margin, viewport()->width());
    const int vh = qMax(minHeight + 2 * margin, viewport()->height());
    const int cols = qBound(1, int(std::ceil(std::sqrt(double(n) * vw / vh))), n);
    const int rows = (n + cols - 1) / cols;
    const int width = qMax(minWidth, (vw - 2 * margin - (cols - 1) * gap) / cols);
    const int height = qMax(minHeight, (vh - 2 * margin - (rows - 1) * gap) / rows);
    for (int i = 0; i < n; ++i) {
        auto *w = window(ids.at(i));
        if (w->isMaximized() || w->isMinimized()) w->showNormal();
        setLogicalRect(w, QRect(margin + (i % cols) * (width + gap),
                                margin + (i / cols) * (height + gap), width, height));
    }
    settleArrangement(active);
}

bool FreeWorkspaceCanvas::arrangeDiagnosticTiled(const QStringList &ordered) {
    if (ordered.size() != 4)
        return false;
    QSet<QString> selected;
    for (const auto &id : ordered) {
        if (selected.contains(id) || !controlVisible(id))
            return false;
        selected.insert(id);
    }
    for (const auto &id : ids_)
        if (controlVisible(id) && !selected.contains(id))
            return false;

    // Work from the canvas's own maximum logical viewport; subtract the
    // scrollbar extent when two/three rows need vertical overflow. This avoids
    // the accidental second horizontal scrollbar after vertical reflow.
    const auto maximum = maximumViewportSize();
    const int width = qMax(minWidth, maximum.width() - 2 * margin);
    const int height = qMax(minHeight, maximum.height() - 2 * margin);
    const int rowFloor = qMax(minHeight, qMax(172, fontMetrics().height() * 8 + 20));
    const int traceFloor = rowFloor + 18;
    const auto columnCount = [&](int available) {
        if (available >= 3 * minWidth + 2 * gap + 24) return 3;
        if (available >= 2 * minWidth + gap) return 2;
        return 1;
    };
    const auto requiredHeight = [&](int columns) {
        if (columns == 3) return traceFloor + gap + rowFloor;
        const int rows = columns == 2 ? 2 : 4;
        return rows * rowFloor + (rows - 1) * gap;
    };
    int usableWidth = width;
    int columns = columnCount(usableWidth);
    if (requiredHeight(columns) > height) {
        const int extent = qMax(style()->pixelMetric(QStyle::PM_ScrollBarExtent),
                                verticalScrollBar()->sizeHint().width());
        usableWidth = qMax(minWidth, width - extent);
        columns = columnCount(usableWidth);
    }

    QList<QRect> rectangles;
    if (columns == 3) {
        // Wide workspace: give Trace its full data table width, then three
        // independent terminal readers across a comfortably high bottom row.
        const int totalH = qMax(height, requiredHeight(columns));
        const int topH = qBound(traceFloor, (totalH - gap) * 54 / 100,
                                totalH - gap - rowFloor);
        const int bottomH = totalH - gap - topH;
        const int cell = (usableWidth - 2 * gap) / 3;
        rectangles.append(QRect(margin, margin, usableWidth, topH));
        for (int i = 0; i < 3; ++i) {
            const int cellW = i == 2 ? usableWidth - 2 * gap - 2 * cell : cell;
            rectangles.append(QRect(margin + i * (cell + gap), margin + topH + gap,
                                    cellW, bottomH));
        }
    } else {
        // Narrow workspace: two rows (or a single column if the Explorer and
        // Inspector leave very little width). Favor actual data height and
        // vertical overflow rather than clipping the UART in a third column.
        const int rows = columns == 2 ? 2 : 4;
        const int cellH = qMax(rowFloor, (height - (rows - 1) * gap) / rows);
        const int cellW = (usableWidth - (columns - 1) * gap) / columns;
        // Trace has timestamp, channel and direction before the CAN ID. On
        // two-column layouts give its top-left cell some additional width
        // without reducing the CLI below its independent window minimum.
        const int traceW = columns == 2
            ? qBound(cellW, cellW + qMax(40, fontMetrics().height() * 2),
                     usableWidth - gap - minWidth)
            : cellW;
        for (int i = 0; i < 4; ++i) {
            const int col = i % columns;
            const int leftW = columns == 2 && i < 2 ? traceW : cellW;
            const int x = col * (leftW + gap);
            const int w = col == columns - 1 ? usableWidth - x : leftW;
            rectangles.append(QRect(margin + x,
                                    margin + (i / columns) * (cellH + gap), w, cellH));
        }
    }
    const auto active = activeControl();
    QScopedValueRollback<bool> changing(changing_, true);
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    for (int i = 0; i < 4; ++i) {
        auto *w = window(ordered.at(i));
        if (w->isMaximized() || w->isMinimized())
            w->showNormal();
        setLogicalRect(w, rectangles.at(i));
    }
    settleArrangement(active);
    return true;
}

void FreeWorkspaceCanvas::arrangeCascaded() {
    QStringList ids;
    for (const auto &id : ids_) if (controlVisible(id)) ids.append(id);
    if (ids.isEmpty()) return;
    const auto active = activeControl();
    QScopedValueRollback<bool> changing(changing_, true);
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    const int width = qMax(minWidth, (viewport()->width() - 2 * margin) * 3 / 4);
    const int height = qMax(minHeight, (viewport()->height() - 2 * margin) * 3 / 4);
    for (int i = 0; i < ids.size(); ++i) {
        auto *w = window(ids.at(i));
        if (w->isMaximized() || w->isMinimized()) w->showNormal();
        setLogicalRect(w, QRect(margin + i * 28, margin + i * 28, width, height));
        w->raise();
    }
    settleArrangement(active);
}

void FreeWorkspaceCanvas::toggleFocused() {
    if (auto *w = window(activeControl())) {
        if (w->isMaximized()) w->showNormal();
        else {
            static_cast<CanvasWindow *>(w)->rememberNormal();
            w->showMaximized();
        }
    }
}
} // namespace rd
