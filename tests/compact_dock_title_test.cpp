// SPDX-License-Identifier: MIT
#include "ui/compact_dock_title.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QDockWidget>
#include <QEvent>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>
#include <QMouseEvent>
#include <QImage>
#include <QPixmap>
#include <cmath>

namespace {
int failed;
void check(bool ok, const char *label) {
    if (ok)
        qInfo() << "PASS" << label;
    else {
        qCritical() << "FAIL" << label;
        ++failed;
    }
}
void doubleClick(QWidget *widget) {
    const QPoint pos = widget->rect().center();
    QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(pos), QPointF(widget->mapToGlobal(pos)),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}
bool flatGrip(QWidget *grip, bool vertical) {
    if (!grip)
        return false;
    const QPixmap rendered = grip->grab();
    const QImage image = rendered.toImage();
    const auto &t = rd::theme::tokens();
    int chrome = 0, mark = 0, other = 0;
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel == t.chrome)
                ++chrome;
            else if (pixel == t.scrollHandle) {
                ++mark;
                bounds |= QRect(x, y, 1, 1);
            } else
                ++other;
        }
    const qreal scale = rendered.devicePixelRatio();
    const int thickness = vertical ? bounds.width() : bounds.height();
    const int extent = vertical ? bounds.height() : bounds.width();
    qInfo() << "Actual flat grip" << image.size() << "DPR" << scale
            << "chrome/mark/other" << chrome << mark << other << "mark bounds" << bounds;
    return chrome > image.width() * image.height() * 0.9 && mark > 0 && other == 0 &&
           thickness <= int(std::ceil(scale)) + 1 &&
           std::abs(extent - 24 * scale) <= 2;
}
void settle() {
    for (int i = 0; i < 4; ++i) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    rd::theme::apply(app);
    QMainWindow window;
    window.setCentralWidget(new QLabel("Desktop"));
    auto *dock = new QDockWidget("UART / Console", &window);
    dock->setObjectName("qaDock");
    auto *body = new QLabel("12345 / original content", dock);
    dock->setWidget(body);
    window.addDockWidget(Qt::LeftDockWidgetArea, dock);
    window.resize(900, 480);
    window.show();
    settle();
    const int originalHeight = body->height();
    const auto features = dock->features();
    check(!rd::dockCompact(dock) && !dock->titleBarWidget(), "native title default");
    rd::setDockCompact(dock, true);
    settle();
    auto *grip = dock->titleBarWidget();
    check(rd::dockCompact(dock) && grip && grip->height() <= 12 && grip->height() >= 8,
          "compact 11px grip");
    check(flatGrip(grip, false), "light horizontal grip uses flat chrome and one centered mark");
    check(body->height() >= originalHeight && dock->widget() == body && body->text() == "12345 / original content",
          "body remains original and gains height");
    check(grip && grip->accessibleName() == dock->windowTitle() && grip->toolTip().contains(dock->windowTitle()),
          "full title available in accessibility and tooltip");
    check(dock->features() == features && dock->windowTitle() == "UART / Console",
          "native features and caption preserved");
    QPointer<QWidget> retired = grip;
    rd::setDockCompact(dock, true);
    check(grip == dock->titleBarWidget(), "idempotent enable");
    // A direct real Qt double-click on the grip should propagate to its
    // parent, which initiates floating, after which native title is restored.
    doubleClick(grip);
    settle();
    check(dock->isFloating() && rd::dockCompact(dock) && !dock->titleBarWidget(), "double-click floats with native title");
    check(retired.isNull(), "floating transition retired compact widget safely");
    dock->setFloating(false);
    settle();
    check(!dock->isFloating() && rd::dockCompact(dock) && dock->titleBarWidget(), "redocking restores compact preference");
    if (dock->titleBarWidget())
        doubleClick(dock->titleBarWidget());
    settle();
    check(dock->isFloating() && !dock->titleBarWidget(), "second gesture floats without stale widget");
    rd::setDockCompact(dock, false);
    settle();
    dock->setFloating(false);
    settle();
    check(!rd::dockCompact(dock) && !dock->titleBarWidget(), "disable while floating restores normal after redock");
    auto *external = new QLabel("Foreign title", dock);
    dock->setTitleBarWidget(external);
    rd::setDockCompact(dock, true);
    settle();
    check(dock->titleBarWidget() != external, "existing title temporarily replaced");
    rd::setDockCompact(dock, false);
    settle();
    check(dock->titleBarWidget() == external, "foreign title restored without loss");
    dock->setTitleBarWidget(nullptr);
    rd::setDockCompact(dock, true);
    rd::setDockCompact(dock, false);
    settle();
    check(!dock->titleBarWidget(), "previously removed foreign title is not resurrected");
    external->deleteLater();
    settle();
    rd::setDockCompact(dock, true);
    dock->setFeatures(features | QDockWidget::DockWidgetVerticalTitleBar);
    settle();
    check(dock->titleBarWidget() && dock->titleBarWidget()->width() <= 12, "vertical title uses thin grip");
    check(flatGrip(dock->titleBarWidget(), true), "vertical grip has one flat rotated mark");
    dock->setFeatures(features);
    settle();
    dock->setWindowTitle("Renamed / UART");
    check(dock->titleBarWidget()->accessibleName() == "Renamed / UART", "rename accessible title updates");
    rd::theme::setAppearance(app, rd::theme::Appearance::Dark);
    settle();
    check(rd::dockCompact(dock) && dock->titleBarWidget() && body->text() == "12345 / original content",
          "live dark switch preserves compact/body");
    check(flatGrip(dock->titleBarWidget(), false), "live dark grip uses matching flat chrome and mark");
    bool stable = true;
    for (int i = 0; i < 100; ++i) {
        QPointer<QWidget> previous(dock->titleBarWidget());
        rd::setDockCompact(dock, false);
        settle();
        stable &= previous.isNull() && !dock->titleBarWidget() && !rd::dockCompact(dock);
        rd::setDockCompact(dock, true);
        settle();
        stable &= dock->titleBarWidget() && rd::dockCompact(dock) && dock->widget() == body;
    }
    check(stable && dock->findChildren<QWidget *>("rdCompactDockGrip").size() == 1,
          "100 toggle cycles retain exactly one owned grip");
    auto *other = new QDockWidget("Other", &window);
    other->setWidget(new QLabel("Independent", other));
    window.splitDockWidget(dock, other, Qt::Vertical);
    settle();
    check(rd::dockCompact(dock) && !rd::dockCompact(other) && !other->titleBarWidget(),
          "split dock titles are independent");
    const int initialOtherHeight = other->height();
    rd::setDockCompact(other, true);
    window.resizeDocks({dock, other}, {100, 280}, Qt::Vertical);
    settle();
    check(rd::dockCompact(dock) && rd::dockCompact(other) && other->height() != initialOtherHeight,
          "native split resize remains usable");
    rd::setDockCompact(other, false);
    check(dock->titleBarWidget() && !other->titleBarWidget(), "restoring one title leaves another compact");
    dock->close();
    settle();
    check(!dock->isVisible() && rd::dockCompact(dock), "close retains preference");
    dock->show();
    settle();
    check(dock->isVisible() && dock->titleBarWidget(), "show restores compact view");
    // Destroy with a pending floating callback; QObject context prevents UAF.
    dock->setFloating(true);
    QPointer<QDockWidget> dead(dock);
    delete dock;
    settle();
    check(dead.isNull(), "destroy during queued transition safe");
    return failed ? 1 : 0;
}
