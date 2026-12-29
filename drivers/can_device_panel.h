// SPDX-License-Identifier: MIT
#pragma once
#include "drivers/can_rx_controller.h"
#include <QPointer>
#include <QJsonObject>
#include <QWidget>
#include <array>
class QCheckBox;
class QEvent;
class QComboBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSpinBox;
namespace rd {
class EventHub;
namespace drivers {
class CanDevicePanel final : public QWidget {
    Q_OBJECT
  public:
    explicit CanDevicePanel(EventHub *hub,QWidget *parent=nullptr,
                            CanRxController::BackendFactory factory = createZlgRxBackend);
    ~CanDevicePanel() override;
    bool isBusy() const;
    bool isReceiving() const;
    bool isActiveBench() const;
    // Derived from the receiving connection and its current workspace owner.
    bool physicalTxReady() const;
    void resetSafetyState();
    CanRxController *controller() const {return controller_;}
    void requestStop();
    QString stateText() const;
    void refreshTheme();
    // Workspace ownership binds connection consent to one configured index.
    // Legacy unmanaged construction remains available for isolated tools/tests.
    void setWorkspaceDevice(int index, const QString &profileId = {});
    int workspaceDeviceIndex() const;
    int activeDeviceIndex() const;
    quint64 sessionGeneration() const { return sessionGeneration_; }
    QJsonObject workspaceConfig() const;
    bool applyWorkspaceConfig(const QJsonObject &, QString *error = nullptr);
  protected:
    void changeEvent(QEvent*) override;
  signals:
    void stateChanged();
  private:
    struct Channel {
        QCheckBox* enabled=nullptr;
        QComboBox *arbitration=nullptr,*data=nullptr,*iso=nullptr,*termination=nullptr;
        QWidget* fields=nullptr;
    };
    QPointer<EventHub> hub_;
    CanRxController* controller_;
    QPushButton *start_=nullptr,*stop_=nullptr;
    QSpinBox* index_;
    QComboBox* mode_=nullptr;
    QLabel *guard_,*state_,*detail_,*counterLabel_,*modeBadge_,*modeWarning_,*terminationWarning_,*summary_;
    QWidget* configWidget_;
    std::array<Channel,2> channels_;
    bool buildOk_=false,wasBusy_=false,resettingSafety_=false;
    quint64 sessionGeneration_=0;
    bool workspaceManaged_=false,workspaceResetPending_=false;
    int workspaceDeviceIndex_=-1;
    QString workspaceProfileId_;
    bool wasReplay_=false;
    CanRxConfig activeConfig_;
    QString localError_, localDiagnostic_;
    void clearLocalError() { localError_.clear(); localDiagnostic_.clear(); }
    CanRxConfig configuration()const;
    QString connectionBlocker()const;
    void configurationChanged();
    void restoreSelectedMode();
    QString modePreferenceKey() const;
    void rememberSelectedMode();
    void startReceive();
    void refresh();
    void refreshCounters();
};
} // namespace drivers
} // namespace rd
