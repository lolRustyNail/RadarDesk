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
#include <QGridLayout>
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
// The exact time information row is intentionally not executable. Open
// the real compact native menu by keyboard and inspect its displayed geometry.
static bool visibleExactInfo(QToolButton *button, QAction *info, const QString &expected) {
    auto *menu = button ? button->menu() : nullptr;
    if (!menu || !info || !button->isVisible()) return false;
    QTimer probe, guard;
    bool observed = false;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, menu, &QMenu::hide);
    QObject::connect(&probe, &QTimer::timeout, menu, [&] {
        if (!menu->isVisible()) return;
        probe.stop();
        const auto area = menu->actionGeometry(info);
        observed = info->isVisible() && !info->isEnabled() && info->text() == expected &&
                   area.isValid() && menu->rect().contains(area) &&
                   menu->fontMetrics().horizontalAdvance(info->text()) <= area.width();
        key(menu, Qt::Key_Escape);
    });
    probe.start(35);
    guard.start(1800);
    button->setFocus();
    key(button, Qt::Key_Return);
    probe.stop();guard.stop();settle();
    return observed && !menu->isVisible();
}
static bool paintedLabel(QLabel *label) {
    return label && label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width();
}
// Check actual native rectangles, not merely the chosen density enum or
// each individual rectangle's containment. When Qt's native grid minimum
// exceeds a host by a few pixels, neighbors may overlap while both are
// still inside the strip. Use visible text content rectangles as well.
static bool completeBoundary(ReplayTransportStrip &strip) {
    const auto density=strip.property("replayTransportDensity").toString();
    const bool wide=density=="wide",stacked=density=="stacked";
    if(!wide&&!stacked&&density!="compact")return false;
    auto *badge=strip.findChild<QLabel*>("replayReadOnly");
    auto *time=strip.findChild<QLabel*>("replayTime");auto *more=strip.findChild<QToolButton*>("replayMore");
    QList<QWidget*> items{badge,strip.playPause(),strip.positionSlider(),time,strip.speedBox()};
    if(wide)items.append({strip.previousMarker(),strip.nextMarker(),strip.exportButton()});else items.append(more);
    bool complete=true;
    for(auto *item:items)complete&=inside(strip,item);
    for(qsizetype i=0;i<items.size();++i)for(qsizetype j=i+1;j<items.size();++j)
        if(items[i]->geometry().intersects(items[j]->geometry())){
            qWarning()<<"native density boundary overlap"<<strip.size()<<density<<items[i]->objectName()<<items[i]->geometry()
                      <<items[j]->objectName()<<items[j]->geometry();
            complete=false;
        }
    const auto sameRow=[](QWidget *a,QWidget *b){return a->geometry().top()<b->geometry().bottom()&&b->geometry().top()<a->geometry().bottom();};
    const bool upper=sameRow(badge,strip.playPause())&&sameRow(badge,strip.positionSlider());
    const bool lower=sameRow(time,strip.speedBox())&&(wide||sameRow(time,more));
    const bool arrangement=stacked ? strip.positionSlider()->geometry().bottom()<time->geometry().top()&&upper&&lower
                                   : sameRow(strip.positionSlider(),time)&&upper&&lower;
    return complete&&arrangement&&strip.positionSlider()->width()>=90&&paintedLabel(badge)&&paintedLabel(time)&&
        badge->text()==(wide?QStringLiteral("REPLAY · 只读"):QStringLiteral("只读"))&&
        (wide?more->isHidden():strip.previousMarker()->isHidden()&&strip.nextMarker()->isHidden()&&strip.exportButton()->isHidden());
}
static void checkNativeBoundaries(ReplayTransportStrip &strip,const QString &fullTime,QApplication &app,const QFont &font) {
    auto *badge=strip.findChild<QLabel*>("replayReadOnly");auto *time=strip.findChild<QLabel*>("replayTime");
    auto *more=strip.findChild<QToolButton*>("replayMore");auto *grid=qobject_cast<QGridLayout*>(strip.layout());
    auto *info=strip.findChild<QAction*>("replayExactTimeInfo");
    const auto preferred=[](QWidget *w){return qMax(w->sizeHint().width(),w->minimumSizeHint().width());};
    const auto sliderValue=strip.positionSlider()->value();const auto speedValue=strip.speedBox()->currentData();
    const auto originalSlider=strip.positionSlider();
    for(const auto appearance:{theme::Appearance::Dark,theme::Appearance::Light}) {
        theme::setAppearance(app,appearance);app.setFont(font);
        strip.resize(456,80);settle();
        check(strip.property("replayTransportDensity")=="compact","native boundary fixture gets actual compact label and measured styled hints");
        const auto margins=grid->contentsMargins();
        const int minTime=qMax(64,time->fontMetrics().horizontalAdvance(QStringLiteral("0.000 s"))+6);
        // Independent native measurement of the compact row minimum. In
        // particular badge sizeHint includes stylesheet padding + Qt indent.
        // Sweep both sides of it with actual layouts so earlier +12 estimate
        // and the later time-column allocation defect cannot regress.
        const int compactMin=margins.left()+margins.right()+5*grid->horizontalSpacing()+preferred(badge)+
            preferred(strip.playPause())+strip.positionSlider()->minimumWidth()+minTime+preferred(strip.speedBox())+preferred(more);
        strip.resize(857,80);settle();
        check(strip.property("replayTransportDensity")=="wide","native boundary fixture measures actual wide row");
        const int wideMin=grid->minimumSize().width();
        const int timeHeadroom=qMax(0,time->width()-minTime);
        qInfo()<<"native measured density thresholds compact/wide"<<compactMin<<wideMin<<"time headroom"<<timeHeadroom<<"Qt"<<qVersion()<<"font"<<font.family();
        bool all=true,sawStacked=false,sawCompact=false,sawWide=false;
        auto examine=[&](int width){
            strip.resize(width,96);settle();
            // Match the control's actual natural height instead of relying on
            // a generously tall test container to hide row placement defects.
            strip.resize(width,strip.sizeHint().height());settle();
            const auto mode=strip.property("replayTransportDensity").toString();
            sawStacked|=mode=="stacked";sawCompact|=mode=="compact";sawWide|=mode=="wide";
            const bool fit=strip.width()==width&&completeBoundary(strip)&&strip.positionSlider()==originalSlider&&
                strip.positionSlider()->value()==sliderValue&&strip.speedBox()->currentData()==speedValue&&
                time->toolTip()==fullTime&&time->accessibleName()==fullTime&&info->text()==fullTime;
            if(!fit)qWarning()<<"native density boundary width failure"<<width<<strip.size()<<mode;
            all&=fit;
        };
        const int lower=qMax(strip.minimumSizeHint().width()+8,compactMin-12),upper=qMin(wideMin-5,compactMin+timeHeadroom+12);
        for(int width=lower;width<=upper;++width)examine(width);
        for(int width=upper;width>=lower;--width)examine(width);
        for(int width=wideMin-10;width<=wideMin+10;++width)examine(width);
        for(int width=wideMin+10;width>=wideMin-10;--width)examine(width);
        check(all&&sawStacked&&sawCompact&&sawWide,"native style-measured boundary sweeps in both directions preserve every complete non-overlapping control, time, slider and speed");
    }
    strip.resize(456,64);settle();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Dark);
    auto font = app.font();
    font.setPointSize(11);
    app.setFont(font);
    ReplayTransportStrip strip;
    strip.setReplayActive(true);
    strip.setBookmarkTargets(1, 3);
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
    strip.setBookmarkTargets(0, 0);
    check(!prior->isEnabled() && !next->isEnabled() && !strip.previousMarker()->isEnabled() &&
              !strip.nextMarker()->isEnabled() && exportCsv->isEnabled(),
          "both presentations mirror unavailable bookmarks while export remains available");
    strip.setBookmarkTargets(1, 0);
    check(prior->isEnabled() && !next->isEnabled() && strip.previousMarker()->isEnabled() && !strip.nextMarker()->isEnabled(),
          "last bookmark disables only forward on both presentations");
    strip.setBookmarkTargets(0, 3);
    check(!prior->isEnabled() && next->isEnabled() && !strip.previousMarker()->isEnabled() && strip.nextMarker()->isEnabled(),
          "first bookmark disables only backward on both presentations");
    strip.setBookmarkTargets(1, 3);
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
    const int beforeBoundarySlider=sliderChanges,beforeBoundarySpeed=speedChanges;
    const int beforeBoundaryPrevious=previous,beforeBoundaryNext=following,beforeBoundaryExports=exports;
    checkNativeBoundaries(strip,time->toolTip(),app,font);
    check(sliderChanges==beforeBoundarySlider&&speedChanges==beforeBoundarySpeed&&previous==beforeBoundaryPrevious&&
              following==beforeBoundaryNext&&exports==beforeBoundaryExports,
          "native boundary sweep does not seek, select speed or trigger any replay command");
    // Real native time controls must distinguish tiny positive durations
    // from zero static time and keep full integer-nanosecond information.
    // Exercise both sides of the unit boundaries, ordinary display, and
    // the signed 64-bit positive range without using a floating expectation.
    struct TimeCase { qint64 pos, duration; const char *wide, *precise, *position; };
    const QVector<TimeCase> timeCases{
        {0,1,"0 / 1 ns","0.000 / 0.000000001 s","0 ns"},
        {1,999,"1 / 999 ns","0.000000001 / 0.000000999 s","1 ns"},
        {1,1000,"0.001 / 1.000 \xC2\xB5s","0.000000001 / 0.000001 s","0.001 \xC2\xB5s"},
        {123456,999999,"123.456 / 999.999 \xC2\xB5s","0.000123456 / 0.000999999 s","123.456 \xC2\xB5s"},
        {999999,1000000,"0.001 / 0.001 s","0.000999999 / 0.001 s","0.001 s"},
        {0,0,"0.000 / 0.000 s","0.000 / 0.000 s","0.000 s"},
        {std::numeric_limits<qint64>::max()/2,std::numeric_limits<qint64>::max(),
          "4611686018.427 / 9223372036.855 s","4611686018.427387903 / 9223372036.854775807 s","4611686018.427 s"}
    };
    const auto detailPrefix=QStringLiteral("当前位置 / 总时长：");
    const auto preservedSlider=slider->value();const auto preservedSpeed=speed->currentData();
    const int timeSliderEvents=sliderChanges,timeSpeedEvents=speedChanges,timePlays=plays;
    for (const auto &v:timeCases) {
        const QString wide=QString::fromUtf8(v.wide), precise=detailPrefix+QString::fromUtf8(v.precise),
                      position=QString::fromUtf8(v.position);
        const bool shortTime=v.duration>0&&v.duration<1000000;
        strip.setTime(v.pos,v.duration);
        strip.resize(1200,96);settle();strip.resize(1200,strip.sizeHint().height());settle();
        qInfo()<<"Native actual time case ns"<<v.pos<<v.duration<<time->text()<<time->toolTip();
        // Keep the existing honest compact representation contract for an
        // unusually long value; the exact detail below is still mandatory.
        const bool longFallback=v.duration==std::numeric_limits<qint64>::max()&&
            (time->text()==position||time->text()==position+QStringLiteral(" / …")||
             (time->text().startsWith(QStringLiteral("≈"))&&time->text().endsWith(QLatin1Char('%'))));
        check(strip.property("replayTransportDensity")=="wide"&&completeBoundary(strip)&&
                  (time->text()==wide||longFallback),
              "wide true sub-ms time units, ordinary display and no false zero-duration at unit/overflow boundaries");
        check(time->toolTip()==precise&&time->accessibleName()==precise&&exact->text()==precise,
              "wide exact detail presents every original nanosecond without binary-double rounding");
        const QRect beforeTimeTick=slider->geometry();
        strip.setTime(v.duration,v.duration);settle();
        check(slider->geometry()==beforeTimeTick&&completeBoundary(strip),
              "same-duration time advance keeps native transport geometry and unit stable");
        strip.setTime(v.pos,v.duration);settle();
        for (const int width:{456,qMax(310,strip.minimumSizeHint().width()+8)}) {
            strip.resize(width,120);settle();strip.resize(width,strip.sizeHint().height());settle();
            const bool tinyVisible=!shortTime||time->text()==wide||time->text()==position||
                                   time->text()==position+QStringLiteral(" / …");
            check(strip.property("replayTransportDensity")!="wide"&&completeBoundary(strip)&&tinyVisible,
                  "compact/stacked native tiny-time label preserves exact visible position/unit or full pair without clipping");
            check(time->toolTip()==precise&&time->accessibleName()==precise&&exact->text()==precise,
                  "compact and stacked precise detail remains an exact shared value at all boundaries");
        }
        if (v.duration==1000)
            check(visibleExactInfo(more,exact,precise),"native keyboard More menu displays complete exact sub-ms information row");
    }
    check(slider->value()==preservedSlider&&speed->currentData()==preservedSpeed&&sliderChanges==timeSliderEvents&&
              speedChanges==timeSpeedEvents&&plays==timePlays,
          "time precision displays never perform a seek, playback, or speed change");
    strip.setTime(2943000000LL,7123000000LL);strip.resize(456,64);settle();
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
