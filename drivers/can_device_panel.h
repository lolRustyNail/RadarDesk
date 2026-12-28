// SPDX-License-Identifier: MIT
#pragma once
#include "drivers/can_rx_backend.h"
#include <QPointer>
#include <QJsonObject>
#include <QWidget>
#include <array>
class QCheckBox;
class QEvent;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
namespace rd {
class EventHub;
namespace drivers {
class CanRxController;
class CanDevicePanel final : public QWidget {
    Q_OBJECT
  public:
    explicit CanDevicePanel(EventHub *hub,QWidget *parent=nullptr);
    ~CanDevicePanel() override;
    bool isBusy() const;
    bool isReceiving() const;
    bool isActiveBench() const;
    // Only true after explicit panel consent AND backend-confirmed authorization.
    bool physicalTxArmed() const;
    // Returns that the request was accepted, not that asynchronous arm has completed.
    bool requestPhysicalArm();
    void disarmPhysicalTx();
    void resetSafetyState();
    CanRxController *controller() const {return controller_;}
    void requestStop();
    QString stateText() const;
    void refreshTheme();
    // Workspace ownership binds connection consent to one configured index.
    // Legacy unmanaged construction remains available for isolated tools/tests.
    void setWorkspaceDevice(int index);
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
    QLineEdit *sdkPath_;
    QPushButton *browse_=nullptr,*probe_=nullptr,*start_=nullptr,*stop_=nullptr,*arm_=nullptr,*disarm_=nullptr;
    QSpinBox* index_;
    QComboBox* mode_=nullptr;
    QLabel *build_,*probeStatus_,*guard_,*state_,*detail_,*counterLabel_,*modeBadge_,*modeWarning_,*armStatus_;
    QWidget* configWidget_;
    std::array<Channel,2> channels_;
    bool probeOk_=false,buildOk_=false,armRequested_=false,wasBusy_=false,resettingSafety_=false;
    quint64 sessionGeneration_=0;
    bool workspaceManaged_=false,workspaceResetPending_=false;
    int workspaceDeviceIndex_=-1;
    CanRxConfig activeConfig_;
    QString probePath_,probeDetail_,runtimeIssue_,localError_;
    CanRxConfig configuration()const;
    QString connectionBlocker()const;
    QString armBlocker()const;
    void configurationChanged();
    void resetSelectedMode();
    QString configSummary(const CanRxConfig&)const;
    void checkSdk();
    void invalidateProbe();
    void startReceive();
    void refresh();
    void refreshCounters();
};
} // namespace drivers
} // namespace rd
