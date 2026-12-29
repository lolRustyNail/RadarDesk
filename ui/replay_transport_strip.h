// SPDX-License-Identifier: MIT
#pragma once

#include <QWidget>
class QAction;
class QComboBox;
class QGridLayout;
class QLabel;
class QMenu;
class QPushButton;
class QSlider;
class QToolButton;

namespace rd {
// Presentation only. The owning MainWindow continues to own all playback,
// seek, bookmark, export and session authorization semantics.
class ReplayTransportStrip final : public QWidget {
  public:
    explicit ReplayTransportStrip(QWidget *parent = nullptr);
    QPushButton *playPause() const { return play_; }
    QPushButton *previousMarker() const { return previous_; }
    QPushButton *nextMarker() const { return next_; }
    QSlider *positionSlider() const { return slider_; }
    QComboBox *speedBox() const { return speed_; }
    QPushButton *exportButton() const { return export_; }
    void setReplayActive(bool active, bool exportSourceAvailable = true);
    void setBookmarkTargets(quint64 previous, quint64 next, quint64 scene = 0, quint64 anchor = 0);
    void setTime(qint64 pos, qint64 duration);
    QSize minimumSizeHint() const override;

  protected:
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *) override;

  private:
    enum class Density { Wide, Compact, Stacked };
    QGridLayout *grid_ = nullptr;
    QLabel *badge_ = nullptr, *time_ = nullptr;
    QPushButton *play_ = nullptr, *previous_ = nullptr, *next_ = nullptr, *export_ = nullptr;
    QSlider *slider_ = nullptr;
    QComboBox *speed_ = nullptr;
    QToolButton *more_ = nullptr;
    QMenu *menu_ = nullptr;
    QAction *previousAction_ = nullptr, *nextAction_ = nullptr, *exportAction_ = nullptr,
            *timeInfo_ = nullptr;
    Density density_ = Density::Wide;
    bool active_ = false, exportSourceAvailable_ = false, bookmarkMenuCurrent_ = false, laidOut_ = false, updating_ = false;
    quint64 previousTarget_ = 0, nextTarget_ = 0, bookmarkScene_ = 0, bookmarkAnchor_ = 0;
    qint64 pos_ = 0, duration_ = 0;
    QString fullTime_, positionTime_;
    int textWidth(const QString &) const;
    int badgeWidth(bool compact) const;
    int playWidth() const;
    int fullTimeWidth() const;
    int compactTimeWidth() const;
    int wideRequirement() const;
    int compactRequirement() const;
    int stackedRequirement() const;
    void applyDensity();
    void applyCommandState();
    void updateTimeText();
    void closeMenu(bool restoreFocus);
};
} // namespace rd
