// SPDX-License-Identifier: MIT
#pragma once
#include "core/fault_trigger.h"
#include <QWidget>
class QLabel;
class QPushButton;
class QTableWidget;
namespace rd {
class FaultTriggerPanel final : public QWidget {
    Q_OBJECT
  public:
    explicit FaultTriggerPanel(QWidget *parent = nullptr);
    void observe(const TriggerObservation &);
    QJsonObject config() const {
        return engine_.config();
    }
    bool applyConfig(const QJsonObject &, QString *error = nullptr);
    void setReplayMode(bool);
    void resetScene();
    bool armed() const {
        return engine_.armed();
    }
    bool setRules(const QVector<TriggerRule> &, QString *error = nullptr);
  signals:
    void bookmarkRequested(const rd::TriggerHit &);
    void eventRequested(quint64 seq);
    void configChanged();

  private:
    FaultTriggerEngine engine_;
    QTableWidget *rulesTable_ = nullptr, *hitsTable_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *arm_ = nullptr, *add_ = nullptr, *edit_ = nullptr, *remove_ = nullptr;
    QVector<TriggerHit> hits_;
    void refreshRules();
    void refreshState();
    void clearHits();
    void editRule(int row);
};
} // namespace rd
