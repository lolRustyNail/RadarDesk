// SPDX-License-Identifier: MIT
#include "ui/replay_transport_strip.h"
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QToolButton>
#include <cstdlib>
#include <limits>

using namespace rd;
static void check(bool ok, const char *label) {
    if (!ok) {
        qCritical() << "FAIL" << label;
        std::exit(1);
    }
    qInfo() << "PASS" << label;
}
static void settle() {
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
}
static void mouse(QWidget *w, QEvent::Type type, QPoint local, Qt::MouseButton button, Qt::MouseButtons buttons) {
    QMouseEvent e(type, QPointF(local), QPointF(w->mapToGlobal(local)), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}
static void click(QWidget *w) {
    mouse(w, QEvent::MouseButtonPress, w->rect().center(), Qt::LeftButton, Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, w->rect().center(), Qt::LeftButton, Qt::NoButton);
    settle();
}
static void key(QWidget *w, int k) {
    QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier);
    QApplication::sendEvent(w, &release);
    settle();
}
static bool inside(const ReplayTransportStrip &strip, QWidget *child) {
    return child && child->isVisible() &&
           strip.rect().contains(QRect(child->mapTo(&strip, QPoint()), child->size()));
}
static bool selectMenu(QToolButton *button, QAction *action, bool keyboard) {
    auto *menu = button ? button->menu() : nullptr;
    if (!menu || !action || !action->isEnabled())
        return false;
    QTimer picker, guard;
    bool visibleHit = false, activated = false;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, menu, &QMenu::hide);
    QObject::connect(action, &QAction::triggered, &picker, [&] { activated = true; });
    QObject::connect(&picker, &QTimer::timeout, menu, [&] {
        if (!menu->isVisible() || !menu->rect().contains(menu->actionGeometry(action)))
            return;
        picker.stop();
        for (int i = 0; i <= menu->actions().size() && menu->activeAction() != action; ++i)
            key(menu, Qt::Key_Down);
        visibleHit = menu->activeAction() == action;
        if (visibleHit)
            key(menu, Qt::Key_Return);
        else if (menu->isVisible())
            picker.start(40);
    });
    picker.start(40);
    guard.start(1800);
    if (keyboard) {
        button->setFocus();
        key(button, Qt::Key_Return);
    } else
        click(button);
    settle();
    picker.stop();
    guard.stop();
    return visibleHit && activated && !menu->isVisible();
}
static bool paintedLabel(QLabel *label) {
    return label && label->fontMetrics().horizontalAdvance(label->text()) <= label->width();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Dark);
    auto font = app.font();
    font.setPointSize(11);
    app.setFont(font);
    ReplayTransportStrip strip;
    strip.setReplayActive(true);
    strip.setBookmarksAvailable(true);
    strip.setTime(2943000000LL, 7123000000LL);
    strip.resize(857, 64);
    strip.show();
    settle();
    auto *badge = strip.findChild<QLabel *>("replayReadOnly");
    auto *time = strip.findChild<QLabel *>("replayTime");
    auto *more = strip.findChild<QToolButton *>("replayMore");
    auto *prior = strip.findChild<QAction *>("replayPreviousMarkerMenu");
    auto *next = strip.findChild<QAction *>("replayNextMarkerMenu");
    auto *exportCsv = strip.findChild<QAction *>("replayExportCsvMenu");
    auto *exact = strip.findChild<QAction *>("replayExactTimeInfo");
    auto *play = strip.playPause();
    auto *slider = strip.positionSlider();
    auto *speed = strip.speedBox();
    check(badge && time && more && prior && next && exportCsv && exact && play && slider && speed,
          "actual native transport widget/action identities exist");
    if (qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        check(strip.devicePixelRatioF() > 1.1, "actual native fractional device scale");
    check(strip.property("replayTransportDensity") == "wide" &&
              !more->isVisible() && inside(strip, strip.previousMarker()) &&
              inside(strip, strip.nextMarker()) && inside(strip, strip.exportButton()),
          "wide transport keeps original direct commands");
    int plays = 0, previous = 0, following = 0, exports = 0, sliderChanges = 0, speedChanges = 0;
    QObject::connect(play, &QPushButton::clicked, [&] { ++plays; });
    QObject::connect(strip.previousMarker(), &QPushButton::clicked, [&] { ++previous; });
    QObject::connect(strip.nextMarker(), &QPushButton::clicked, [&] { ++following; });
    QObject::connect(strip.exportButton(), &QPushButton::clicked, [&] { ++exports; });
    QObject::connect(slider, &QSlider::valueChanged, [&] { ++sliderChanges; });
    QObject::connect(speed, &QComboBox::currentIndexChanged, [&] { ++speedChanges; });
    click(strip.previousMarker());
    click(strip.nextMarker());
    click(strip.exportButton());
    check(previous == 1 && following == 1 && exports == 1, "real wide buttons each emit one original action");
    slider->setValue(3600);
    speed->setCurrentIndex(speed->findData(2.0));
    const int storedEvents = sliderChanges, storedSpeed = speedChanges;
    strip.resize(456, 64);
    settle();
    qInfo() << "Compact logical size" << strip.size() << "slider" << slider->size() << "time" << time->size()
            << "DPR" << strip.devicePixelRatioF();
    check(strip.width() == 456 && strip.property("replayTransportDensity") == "compact",
          "456 logical pixel host uses single-row compact transport");
    const QList<QWidget *> essentials{badge, play, slider, time, speed, more};
    for (auto *w : essentials)
        qInfo() << "compact control" << w->objectName() << w->geometry() << w->sizeHint();
    for (auto *w : essentials)
        check(inside(strip, w), "every essential compact control lies in the actual parent rectangle");
    for (qsizetype i = 0; i < essentials.size(); ++i)
        for (qsizetype j = i + 1; j < essentials.size(); ++j) {
            if (essentials[i]->geometry().intersects(essentials[j]->geometry()))
                qInfo() << "overlap pair" << essentials[i]->objectName() << essentials[j]->objectName();
            check(!essentials[i]->geometry().intersects(essentials[j]->geometry()),
                  "compact native controls never overlap their neighbors");
        }
    check(slider->width() >= 90 && badge->text() == QStringLiteral("只读") &&
              paintedLabel(badge) && paintedLabel(time) &&
              slider->geometry().top() < time->geometry().bottom() &&
              time->geometry().top() < slider->geometry().bottom(),
          "compact mode keeps readable read-only badge, time, and usable slider on one row");
    check(time->toolTip().contains("2.943 / 7.123 s") &&
              time->accessibleName().contains("2.943 / 7.123 s") &&
              exact->text().contains("2.943 / 7.123 s"),
          "full exact time pair available even when visible text is shorter");
    check(!strip.previousMarker()->isVisible() && !strip.nextMarker()->isVisible() &&
              !strip.exportButton()->isVisible() && more->isVisible(),
          "compact low-frequency actions move to menu, not truncated buttons");
    check(slider->value() == 3600 && speed->currentData().toDouble() == 2.0 &&
              sliderChanges == storedEvents && speedChanges == storedSpeed,
          "layout transition neither seeks nor changes speed");
    click(play);
    check(plays == 1, "compact actual playback click retains original command");
    play->setText(QStringLiteral("暂停"));
    settle();
    const QRect beforeTick = slider->geometry();
    strip.setTime(5123000000LL, 7123000000LL);
    settle();
    check(slider->geometry() == beforeTick && sliderChanges == storedEvents,
          "ordinary time tick does not jitter slider or issue a seek");
    check(selectMenu(more, prior, false) && previous == 2, "native pointer opens menu and selects exact previous action");
    check(selectMenu(more, next, true) && following == 2, "native Return opens menu and selects exact next action");
    check(selectMenu(more, exportCsv, true) && exports == 2, "native keyboard menu export reaches original export button once");
    strip.setBookmarksAvailable(false);
    check(!prior->isEnabled() && !next->isEnabled() && !strip.previousMarker()->isEnabled() &&
              !strip.nextMarker()->isEnabled() && exportCsv->isEnabled(),
          "both presentations mirror unavailable bookmarks while export remains available");
    strip.setBookmarksAvailable(true);
    strip.setTime(std::numeric_limits<qint64>::max() / 2, std::numeric_limits<qint64>::max());
    settle();
    check(paintedLabel(time) && time->toolTip().contains(" / ") && exact->text() == time->toolTip(),
          "very long time representation never clips or loses exact tooltip/menu pair");
    strip.setTime(2943000000LL, 7123000000LL);
    if (argc > 1)
        check(strip.grab().save(QString::fromLocal8Bit(argv[1])), "actual compact native screenshot");
    slider->setFocus();
    key(slider, Qt::Key_Right);
    check(slider->value() > 3600 && sliderChanges == storedEvents + 1,
          "native compact key adjusts original slider once");
    auto option = QStyleOptionSlider();
    option.initFrom(slider);
    option.orientation = slider->orientation();
    option.minimum = slider->minimum();
    option.maximum = slider->maximum();
    option.sliderPosition = slider->sliderPosition();
    option.sliderValue = slider->value();
    const QPoint handle = slider->style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider).center();
    mouse(slider, QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton);
    check(slider->isSliderDown(), "native mouse targets actual slider handle");
    // Resize during a live drag must neither rebuild controls nor reset or
    // implicitly seek. A moved pointer can still release the original slider.
    const int beforeResize = sliderChanges;
    strip.resize(857, 64);
    settle();
    check(slider->isSliderDown() && sliderChanges == beforeResize && strip.positionSlider() == slider,
          "density change preserves a drag on the original slider");
    mouse(slider, QEvent::MouseButtonRelease, slider->rect().center(), Qt::LeftButton, Qt::NoButton);
    check(!slider->isSliderDown(), "same native slider receives release");
    check(strip.property("replayTransportDensity") == "wide" && inside(strip, strip.exportButton()),
          "re-expanding restores original direct export");
    strip.resize(310, 80);
    settle();
    check(strip.property("replayTransportDensity") == "stacked" && inside(strip, slider) && inside(strip, more) &&
              inside(strip, speed) && inside(strip, time) && slider->width() >= 90,
          "extremely narrow host stacks instead of clipping controls");
    const auto priorState = slider->value();
    theme::setAppearance(app, theme::Appearance::Light);
    app.setFont(font);
    strip.resize(456, 64);
    settle();
    check(strip.property("replayTransportDensity") == "compact" && inside(strip, more) &&
              slider->value() == priorState && speed->currentData().toDouble() == 2.0,
          "theme and density changes retain slider and speed state");
    strip.setReplayActive(false);
    check(!more->isEnabled() && !prior->isEnabled() && !next->isEnabled() && !exportCsv->isEnabled(),
          "leaving replay invalidates every menu command");
    prior->trigger();
    next->trigger();
    exportCsv->trigger();
    check(previous == 2 && following == 2 && exports == 2, "stale disabled menu actions cannot invoke commands");
    strip.hide();
    strip.setReplayActive(true);
    strip.show();
    settle();
    check(!prior->isEnabled() && !next->isEnabled() && exportCsv->isEnabled(),
          "new replay starts without previous scene bookmarks");
    return 0;
}
