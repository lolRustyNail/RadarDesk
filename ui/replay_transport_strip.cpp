// SPDX-License-Identifier: MIT
#include "ui/replay_transport_strip.h"
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QShowEvent>
#include <QSlider>
#include <QToolButton>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace rd {
namespace {
constexpr int Gap = 4, Margin = 4, SliderWidth = 96;
QString seconds(qint64 ns) {
    return QString::number(double(ns) / 1e9, 'f', 3);
}
// Positive ordinary sessions retain their familiar millisecond display.
// The precise detail and short-session display must not lose nanoseconds
// to binary floating conversion, including at the signed 64-bit boundary.
QString exactDecimal(qint64 ns, quint64 factor, int digits, int minDigits) {
    const quint64 n = ns < 0 ? quint64(-(ns + 1)) + 1 : quint64(ns);
    auto fraction = QString::number(n % factor).rightJustified(digits, QLatin1Char('0'));
    while (fraction.size() > minDigits && fraction.endsWith(QLatin1Char('0')))
        fraction.chop(1);
    return (ns < 0 ? QStringLiteral("-") : QString()) + QString::number(n / factor) +
           QLatin1Char('.') + fraction;
}
QString exactSeconds(qint64 ns) { return exactDecimal(ns, 1000000000, 9, 3); }
bool shortDuration(qint64 duration) { return duration > 0 && duration < 1000000; }
QString displayUnit(qint64 duration) {
    if (!shortDuration(duration)) return QStringLiteral("s");
    return duration < 1000 ? QStringLiteral("ns") : QStringLiteral("µs");
}
QString displayNumber(qint64 ns, qint64 duration) {
    if (!shortDuration(duration)) return seconds(ns);
    // Choose the unit from the whole session, never from a changing cursor.
    return duration < 1000 ? QString::number(ns) : exactDecimal(ns, 1000, 3, 3);
}
QString displayPosition(qint64 pos,qint64 duration) {
    return displayNumber(pos,duration) + QLatin1Char(' ') + displayUnit(duration);
}
QString displayPair(qint64 pos,qint64 duration) {
    return displayNumber(pos,duration) + QStringLiteral(" / ") + displayPosition(duration,duration);
}
QString badgeText(bool compact) {
    return compact ? QStringLiteral("只读") : QStringLiteral("REPLAY · 只读");
}
QPushButton *button(const QString &text, const QString &name, const QString &tip, QWidget *parent) {
    auto *b = new QPushButton(text, parent);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setAutoDefault(false);
    b->setFocusPolicy(Qt::StrongFocus);
    return b;
}
int preferredWidth(QWidget *w) {
    return std::max(w->sizeHint().width(), w->minimumSizeHint().width());
}
class ReplayMenuButton final : public QToolButton {
  public:
    using QToolButton::QToolButton;
  protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (!event->isAutoRepeat() && isEnabled())
                showMenu();
            event->accept();
            return;
        }
        QToolButton::keyPressEvent(event);
    }
};
}
ReplayTransportStrip::ReplayTransportStrip(QWidget *parent) : QWidget(parent) {
    setObjectName("replayTransport");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    grid_ = new QGridLayout(this);
    // A wide QLayout must not install its current minimum on the widget:
    // that would prevent resizeEvent from ever seeing compact widths.
    grid_->setSizeConstraint(QLayout::SetNoConstraint);
    grid_->setContentsMargins(Margin, 3, Margin, 3);
    grid_->setHorizontalSpacing(Gap);
    grid_->setVerticalSpacing(2);
    badge_ = new QLabel(badgeText(false), this);
    badge_->setObjectName("replayReadOnly");
    badge_->setAccessibleName(QStringLiteral("历史会话只读回放，所有 TX 禁止"));
    theme::setRole(badge_, "pill");
    theme::setState(badge_, "info");
    play_ = button(QStringLiteral("播放"), "replayPlayPause", QStringLiteral("播放或暂停历史记录"), this);
    previous_ = button(QStringLiteral("‹ 书签"), "replayPreviousMarker", QStringLiteral("定位上一个原始事件书签"), this);
    next_ = button(QStringLiteral("书签 ›"), "replayNextMarker", QStringLiteral("定位下一个原始事件书签"), this);
    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setObjectName("replayPosition");
    slider_->setRange(0, 10000);
    slider_->setMinimumWidth(SliderWidth);
    slider_->setAccessibleName(QStringLiteral("历史会话回放位置"));
    slider_->setToolTip(QStringLiteral("拖动或用键盘方向键定位历史记录；暂停实时推进"));
    time_ = new QLabel(this);
    time_->setObjectName("replayTime");
    time_->setAlignment(Qt::AlignCenter);
    time_->setTextFormat(Qt::PlainText);
    // The width is chosen by the responsive layout below. Ignored would
    // let QGridLayout allocate zero space while QWidget honors fixed width.
    time_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    speed_ = new QComboBox(this);
    speed_->setObjectName("replaySpeed");
    speed_->setToolTip(QStringLiteral("回放速度"));
    speed_->setAccessibleName(QStringLiteral("回放速度"));
    for (double f : {0.25, 0.5, 1.0, 2.0, 4.0, 8.0})
        speed_->addItem(QString::number(f, 'g', 3) + "x", f);
    speed_->setCurrentIndex(2);
    export_ = button(QStringLiteral("导出 CSV"), "exportCsv", QStringLiteral("导出完整离线会话 CSV（不改变原始记录）"), this);
    more_ = new ReplayMenuButton(this);
    more_->setObjectName("replayMore");
    more_->setText(QStringLiteral("更多"));
    more_->setToolTip(QStringLiteral("前后书签、导出完整会话和精确回放时间"));
    more_->setAccessibleName(more_->toolTip());
    more_->setFocusPolicy(Qt::StrongFocus);
    more_->setPopupMode(QToolButton::InstantPopup);
    menu_ = new QMenu(more_);
    menu_->setObjectName("replayMoreMenu");
    timeInfo_ = menu_->addAction(QString());
    timeInfo_->setObjectName("replayExactTimeInfo");
    timeInfo_->setEnabled(false);
    menu_->addSeparator();
    previousAction_ = menu_->addAction(QStringLiteral("上一个书签"));
    previousAction_->setObjectName("replayPreviousMarkerMenu");
    nextAction_ = menu_->addAction(QStringLiteral("下一个书签"));
    nextAction_->setObjectName("replayNextMarkerMenu");
    menu_->addSeparator();
    exportAction_ = menu_->addAction(QStringLiteral("导出完整会话 CSV…"));
    exportAction_->setObjectName("replayExportCsvMenu");
    more_->setMenu(menu_);
    connect(menu_, &QMenu::aboutToShow, this, [this] { bookmarkMenuCurrent_ = true; });
    // Both presentations call the same native button and the same existing
    // owner slot. A stale menu command cannot operate after leaving replay.
    auto forward = [this](QAction *action, QPushButton *target) {
        connect(action, &QAction::triggered, this, [this, target] {
            if (target != export_ && !bookmarkMenuCurrent_) return;
            if (active_ && isVisible() && density_ != Density::Wide && target->isEnabled())
                target->click();
        });
    };
    forward(previousAction_, previous_);
    forward(nextAction_, next_);
    forward(exportAction_, export_);
    setTime(0, 0);
    applyCommandState();
}
int ReplayTransportStrip::textWidth(const QString &text) const {
    return QFontMetrics(time_->font()).horizontalAdvance(text) + 6;
}
int ReplayTransportStrip::badgeWidth(bool compact) const {
    // The polished QLabel's native size hint includes style padding, frame
    // and its default text indent. A hand-estimated +12 underestimated the
    // actual native grid by 6px or 8px on Qt 6.4/6.8, letting the slider/time
    // or time/speed rectangles overlap at the compact boundary even though
    // every individual control remained inside the transport.
    // Measure the actual chrome independently of the text currently shown,
    // then apply the same native chrome to the requested presentation.
    badge_->ensurePolished();
    const auto metrics = badge_->fontMetrics();
    const int chrome = qMax(0, preferredWidth(badge_) - metrics.horizontalAdvance(badge_->text()));
    return metrics.horizontalAdvance(badgeText(compact)) + chrome;
}
int ReplayTransportStrip::playWidth() const {
    // Play and pause have equal character counts, but translated font
    // metrics may differ. Do not make the layout jump on playback toggles.
    const auto fm = play_->fontMetrics();
    const int delta = std::max({0, fm.horizontalAdvance(QStringLiteral("播放")) - fm.horizontalAdvance(play_->text()),
                               fm.horizontalAdvance(QStringLiteral("暂停")) - fm.horizontalAdvance(play_->text())});
    return preferredWidth(play_) + delta;
}
int ReplayTransportStrip::fullTimeWidth() const {
    return textWidth(displayPair(duration_,duration_));
}
int ReplayTransportStrip::compactTimeWidth() const {
    // Retain the actual short unit and full cursor digits even in the
    // smallest responsive row; do not widen normal session geometry.
    const qint64 example = shortDuration(duration_) ? duration_ : 0;
    return std::max(64, textWidth(displayPosition(example,duration_)));
}
int ReplayTransportStrip::wideRequirement() const {
    return 2 * Margin + 7 * Gap + badgeWidth(false) + playWidth() + preferredWidth(previous_) +
           preferredWidth(next_) + SliderWidth + fullTimeWidth() + preferredWidth(speed_) + preferredWidth(export_);
}
int ReplayTransportStrip::compactRequirement() const {
    return 2 * Margin + 5 * Gap + badgeWidth(true) + playWidth() + SliderWidth +
           compactTimeWidth() + preferredWidth(speed_) + preferredWidth(more_);
}
int ReplayTransportStrip::stackedRequirement() const {
    return 2 * Margin + 2 * Gap + std::max(badgeWidth(true) + playWidth() + SliderWidth,
                                           compactTimeWidth() + preferredWidth(speed_) + preferredWidth(more_));
}
QSize ReplayTransportStrip::minimumSizeHint() const {
    // The wide layout's natural minimum must not hold the parent window
    // hostage: report the compact lower bound before any Dock is resized.
    if (!grid_ || !time_)
        return QSize(0, 0);
    return QSize(stackedRequirement(), grid_->minimumSize().height());
}
void ReplayTransportStrip::closeMenu(bool restoreFocus) {
    if (menu_ && menu_->isVisible()) {
        menu_->hide();
        if (restoreFocus && isVisible())
            play_->setFocus(Qt::OtherFocusReason);
    }
}
void ReplayTransportStrip::applyDensity() {
    if (updating_ || !time_)
        return;
    QScopedValueRollback<bool> guard(updating_, true);
    // Use the strip's own allocated logical width. It can change when a Dock
    // resizes while the main window's outer dimensions remain unchanged.
    const int available = width();
    const Density nextDensity = available >= wideRequirement() ? Density::Wide
                                 : available >= compactRequirement() ? Density::Compact
                                                                      : Density::Stacked;
    if (!laidOut_ || nextDensity != density_) {
        const auto focused = QApplication::focusWidget();
        const bool lostFocus = focused == previous_ || focused == next_ || focused == export_ || focused == more_;
        closeMenu(false);
        density_ = nextDensity;
        laidOut_ = true;
        setProperty("replayTransportDensity", density_ == Density::Wide ? "wide" :
                                             density_ == Density::Compact ? "compact" : "stacked");
        for (auto *w : QList<QWidget *>{badge_, play_, previous_, next_, slider_, time_, speed_, export_, more_})
            grid_->removeWidget(w);
        for (int i = 0; i < 8; ++i)
            grid_->setColumnStretch(i, 0);
        const bool compact = density_ != Density::Wide;
        badge_->setText(badgeText(compact));
        previous_->setVisible(!compact);
        next_->setVisible(!compact);
        export_->setVisible(!compact);
        more_->setVisible(compact);
        grid_->addWidget(badge_, 0, 0);
        grid_->addWidget(play_, 0, 1);
        if (!compact) {
            grid_->addWidget(previous_, 0, 2);
            grid_->addWidget(next_, 0, 3);
            grid_->addWidget(slider_, 0, 4);
            grid_->setColumnStretch(4, 1);
            grid_->addWidget(time_, 0, 5);
            grid_->addWidget(speed_, 0, 6);
            grid_->addWidget(export_, 0, 7);
        } else if (density_ == Density::Compact) {
            grid_->addWidget(slider_, 0, 2);
            grid_->setColumnStretch(2, 1);
            grid_->addWidget(time_, 0, 3);
            grid_->addWidget(speed_, 0, 4);
            grid_->addWidget(more_, 0, 5);
        } else {
            grid_->addWidget(slider_, 0, 2, 1, 3);
            grid_->setColumnStretch(2, 1);
            grid_->addWidget(time_, 1, 0, 1, 3, Qt::AlignLeft);
            grid_->addWidget(speed_, 1, 3);
            grid_->addWidget(more_, 1, 4);
        }
        if (lostFocus && focused && focused->isHidden())
            play_->setFocus(Qt::OtherFocusReason);
        updateGeometry();
    }
    // Reserve the full duration's digits, not the changing current position,
    // so play/pause and scrub geometry do not jitter during the session.
    int timeWidth = fullTimeWidth();
    if (density_ == Density::Compact)
        timeWidth = std::clamp(available - (compactRequirement() - compactTimeWidth()),
                               compactTimeWidth(), std::max(compactTimeWidth(), fullTimeWidth()));
    else if (density_ == Density::Stacked)
        timeWidth = std::clamp(available - 2 * Margin - 2 * Gap - preferredWidth(speed_) - preferredWidth(more_),
                               compactTimeWidth(), std::max(compactTimeWidth(), fullTimeWidth()));
    if (time_->width() != timeWidth || time_->minimumWidth() != timeWidth)
        time_->setFixedWidth(timeWidth);
    updateTimeText();
    applyCommandState();
}
void ReplayTransportStrip::applyCommandState() {
    previous_->setEnabled(active_ && previousTarget_);
    next_->setEnabled(active_ && nextTarget_);
    export_->setEnabled(active_ && exportSourceAvailable_);
    previousAction_->setEnabled(active_ && previousTarget_);
    nextAction_->setEnabled(active_ && nextTarget_);
    exportAction_->setEnabled(active_ && exportSourceAvailable_);
    more_->setEnabled(active_);
}
void ReplayTransportStrip::setReplayActive(bool active, bool exportSourceAvailable) {
    if (active == active_ && exportSourceAvailable == exportSourceAvailable_)
        return;
    if (!active) {
        closeMenu(false);
        bookmarkMenuCurrent_ = false;
        previousTarget_ = nextTarget_ = 0;
    }
    active_ = active;
    exportSourceAvailable_ = exportSourceAvailable;
    applyCommandState();
    if (active)
        applyDensity();
}
void ReplayTransportStrip::setBookmarkTargets(quint64 previous, quint64 next, quint64 scene, quint64 anchor) {
    if (previousTarget_ == previous && nextTarget_ == next && bookmarkScene_ == scene && bookmarkAnchor_ == anchor)
        return;
    // A compact popup might already be closing. An old action still queued
    // from it must not target another source, even when the row IDs coincide.
    bookmarkMenuCurrent_ = false;
    closeMenu(false);
    previousTarget_ = previous;
    nextTarget_ = next;
    bookmarkScene_ = scene;
    bookmarkAnchor_ = anchor;
    applyCommandState();
}
void ReplayTransportStrip::setTime(qint64 pos, qint64 duration) {
    const bool durationChanged = duration_ != duration;
    duration_ = duration;
    pos_ = pos;
    fullTime_ = displayPair(pos,duration);
    positionTime_ = displayPosition(pos,duration);
    if (!laidOut_ || durationChanged)
        applyDensity();
    else
        updateTimeText();
}
void ReplayTransportStrip::updateTimeText() {
    const auto full = QStringLiteral("当前位置 / 总时长：") + exactSeconds(pos_) +
                      QStringLiteral(" / ") + exactSeconds(duration_) + QStringLiteral(" s");
    if (time_->toolTip() != full) {
        time_->setToolTip(full);
        time_->setAccessibleName(full);
        timeInfo_->setText(full);
    }
    // Never present a clipped or invented precision as the total duration.
    // In a compact strip the menu and tooltip expose the exact pair.
    QString shown = fullTime_;
    if (textWidth(shown) > time_->width())
        shown = positionTime_ + QStringLiteral(" / …");
    if (textWidth(shown) > time_->width())
        shown = positionTime_;
    if (textWidth(shown) > time_->width()) {
        const double percent = duration_ > 0 ? 100.0 * double(pos_) / double(duration_) : 0.0;
        shown = QStringLiteral("≈%1%").arg(qBound(0, int(std::lround(percent)), 100));
    }
    if (time_->text() != shown)
        time_->setText(shown);
}
void ReplayTransportStrip::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    applyDensity();
}
void ReplayTransportStrip::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    applyDensity();
}
void ReplayTransportStrip::hideEvent(QHideEvent *event) {
    closeMenu(false);
    QWidget::hideEvent(event);
}
void ReplayTransportStrip::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        // Child font/style propagation can occur after this parent event.
        QTimer::singleShot(0, this, [this] { applyDensity(); });
    }
}
} // namespace rd
