// SPDX-License-Identifier: MIT
#include "drivers/can_device_panel.h"
#include "core/engine.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFont>
#include <QElapsedTimer>
#include <QThread>
#include <atomic>
#include <QPixmap>
#include <QFile>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QTimer>
#include <QJsonArray>
#include <limits>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
namespace {
// Exercise the real button and file preflight without ever loading the vendor driver.
struct ConnectionProbe final : rd::drivers::ICanRxBackend {
    ConnectionProbe(std::atomic<int> &opens, std::atomic<int> &sends) : opens_(opens), sends_(sends) {}
    bool open(const rd::drivers::CanRxConfig &cfg, rd::drivers::CanRxOpenInfo *, QString *) override {
        ++opens_;
        active_ = cfg.mode == rd::drivers::CanBusMode::ActiveBench;
        return cfg.deviceIndex == 0 && cfg.channels.size() == 2;
    }
    rd::drivers::CanRxReadBatch readBatch(int) override { return {}; }
    bool setTransmitAuthorized(bool on, QString *) override { return !on || active_; }
    rd::drivers::CanTxResult transmit(int, const rd::CanPacket &) override {
        ++sends_;
        return {};
    }
    bool close(QString *) override { return true; }
    std::atomic<int> &opens_, &sends_;
    bool active_ = false;
};
int failures=0;
void check(bool ok,const char *name){if(ok)qInfo()<<"PASS"<<name;else{qCritical()<<"FAIL"<<name;++failures;}}
}
int main(int argc,char **argv){
    QApplication app(argc,argv);rd::theme::apply(app);
    rd::EventHub hub;
    std::atomic<int> opens{0}, sends{0};
    rd::drivers::CanDevicePanel panel(&hub,nullptr,[&]{return std::make_unique<ConnectionProbe>(opens,sends);});
    panel.resize(375,700);panel.show();app.processEvents();
    auto *start=panel.findChild<QPushButton*>("canStart");
    auto *stop=panel.findChild<QPushButton*>("canStop");
    auto *guard=panel.findChild<QLabel*>("canStartGuard");
    auto *status=panel.findChild<QLabel*>("canStateStatus");
    auto *diagnostic=panel.findChild<QLabel*>("canStateDetail");
    auto *help=panel.findChild<QLabel*>("canDependencyHelp");
    auto *c0=panel.findChild<QCheckBox*>("canChannel0Enabled"),*c1=panel.findChild<QCheckBox*>("canChannel1Enabled");
    auto *t0=panel.findChild<QComboBox*>("canTermination0"),*t1=panel.findChild<QComboBox*>("canTermination1");
    auto *a0=panel.findChild<QComboBox*>("canArb0"),*d0=panel.findChild<QComboBox*>("canData0");
    auto *a1=panel.findChild<QComboBox*>("canArb1"),*d1=panel.findChild<QComboBox*>("canData1");
    auto *index=panel.findChild<QSpinBox*>("canDeviceIndex");
    auto *mode=panel.findChild<QComboBox*>("canBusMode");
    auto *arm=panel.findChild<QPushButton*>("canPhysicalArm");
    auto *disarm=panel.findChild<QPushButton*>("canPhysicalDisarm");
    auto *armStatus=panel.findChild<QLabel*>("canPhysicalArmStatus");
    auto *modeWarning=panel.findChild<QLabel*>("canModeWarning");
    auto *counters=panel.findChild<QLabel*>("canCounters");
    check(start&&stop&&guard&&status&&diagnostic&&help&&c0&&c1&&t0&&t1&&a0&&a1&&d0&&d1&&index&&mode&&modeWarning&&counters,"native CAN device controls");
    if(failures)return 1;
    check(!panel.isBusy()&&!panel.isReceiving()&&!hub.externalCanActive(),"starts disconnected, no physical access");
    check(!panel.findChild<QWidget*>("canSdkPath")&&!panel.findChild<QWidget*>("canSdkProbe")&&
          !panel.findChild<QWidget*>("canSdkAdvanced")&&!panel.findChild<QWidget*>("canSdkStatus")&&
          !panel.findChild<QWidget*>("canBuildStatus")&&!stop->isEnabled()&&mode->isVisible(),
          "interface configuration is directly available without library controls");
    check(start->isEnabled()==rd::drivers::zlgBackendBuilt(),"connection eligibility is not cached from a startup probe");
    check(!help->openExternalLinks() && help->text().contains("www.zlg.cn/can/down/down/id/223.html") &&
          help->text().contains("learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/") &&
          diagnostic->textInteractionFlags().testFlag(Qt::TextSelectableByMouse),
          "compact official driver/VC120 help and copyable diagnostics remain available");
    check(mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly)&&!panel.physicalTxArmed()&&!panel.isActiveBench(),"default Listen-only and physical TX locked");
    check(arm && disarm && armStatus && !arm->isEnabled() && !disarm->isEnabled() && armStatus->text().contains(QStringLiteral("锁定")), "separate session grant starts locked");
    check(counters->text().contains(QStringLiteral("SDK 接受不等于"))&&counters->text().contains(QStringLiteral("ACK")),"SDK accepted is never labeled wire/ACK delivery");
    mode->setCurrentIndex(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)));
    app.processEvents();
    check(modeWarning->text().contains(QStringLiteral("ACK"))&&!panel.isBusy()&&!hub.externalCanActive()&&!panel.physicalTxArmed(),"choosing active mode warns electrical participation but does not connect or arm");
    check(modeWarning->hasHeightForWidth()&&modeWarning->height()>=modeWarning->heightForWidth(modeWarning->width()),"active warning wraps without clipping");
    check(!panel.requestPhysicalArm() && !panel.physicalTxArmed() && !hub.txArmed(),"active selection alone cannot send or arm");
    if(argc>1){QString dir=QString::fromLocal8Bit(argv[1]);QDir().mkpath(dir);check(panel.grab().save(dir+"/can_active_selection_light.png"),"actual unconnected active-mode panel image");}
    panel.resetSafetyState();
    check(mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly)&&!panel.physicalTxArmed(),"restore safety resets active selection and arm");
    check(c0->isChecked()&&!c1->isChecked()&&a0->isEnabled()&&!a1->isEnabled(),"independent physical channel defaults");
    check(t0->currentData().toInt()==int(rd::drivers::RxTermination::Preserve)&&t1->currentData().toInt()==int(rd::drivers::RxTermination::Preserve),"both termination defaults preserve");
    const auto originalLocale=panel.locale();
    panel.setLocale(QLocale(QStringLiteral("ar_EG")));
    check(index->locale()==QLocale::c()&&index->text()=="0","device identifiers ignore localized parent digits");
    panel.setLocale(originalLocale);
    check(index->minimum()==0&&index->maximum()==31&&index->value()==0&&index->text()=="0"&&
          index->property("rdRole").toString()=="deviceIndex","numeric zero in the device index field");
    check(start->text()==QStringLiteral("连接监听"),"listen-only button indicates direct connection");
    check(a0->findData(50000)>=0&&a0->findData(800000)>=0&&a0->findData(10000000)<0&&d0->findData(5000000)>=0&&d0->findData(8000000)<0,"documented exact bitrate options");
    c1->setChecked(true);c0->setChecked(false);check(!a0->isEnabled()&&a1->isEnabled()&&d1->isEnabled(),"channels independently enabled");
    c0->setChecked(true);a1->setCurrentIndex(a1->findData(250000));check(a0->currentData().toUInt()==500000&&a1->currentData().toUInt()==250000,"independent bitrate configuration");
    QTemporaryDir tmp;check(tmp.isValid(),"temporary synthetic file directory");
    const QString synthetic=tmp.filePath("zlgcan.dll");
    QFile f(synthetic);if(!f.open(QIODevice::WriteOnly))return 1;f.write("not a vendor DLL");f.close();
    QString detail,error;
    check(!rd::drivers::inspectZlgDeployment(synthetic,&detail,&error)&&!error.isEmpty()&&
          !panel.isBusy()&&!hub.externalCanActive(),"invalid file rejected without activating hardware");
    const QString original=QDir::currentPath();
    const QString bundled=rd::drivers::bundledZlgLibraryPath();
    check(QDir::setCurrent(tmp.path())&&rd::drivers::bundledZlgLibraryPath()==bundled&&
          !rd::drivers::inspectZlgWorkingDirectory(&error)&&!error.isEmpty(),
          "foreign working directory with a synthetic DLL cannot select a different library");
    if(rd::drivers::zlgBackendBuilt()){
        bool unexpectedConsent=false;
        QTimer refusal;refusal.setSingleShot(true);
        QObject::connect(&refusal,&QTimer::timeout,&panel,[&]{
            if(auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                unexpectedConsent=true;dialog->reject();
            }
        });
        refusal.start(70);start->click();refusal.stop();
        check(!unexpectedConsent&&diagnostic->text().contains(error)&&status->text().contains(QStringLiteral("目录"))&&
              !panel.isBusy()&&!hub.externalCanActive()&&!panel.physicalTxArmed(),
              "actual Connect refuses unsafe working directory before consent or any backend open");
    }
    check(rd::drivers::prepareZlgWorkingDirectory()&&rd::drivers::inspectZlgWorkingDirectory()&&
          QDir::current().canonicalPath()==QDir(QCoreApplication::applicationDirPath()).canonicalPath(),
          "startup chooses only the canonical executable directory");
    if(rd::drivers::zlgBackendBuilt()){
        QString packageDetail, reason;
        const bool ready=rd::drivers::inspectZlgDeployment(bundled,&packageDetail,&reason)&&rd::drivers::inspectZlgSystemRuntime(&reason);
        int prompts=0;
        QTimer dismiss;
        QObject::connect(&dismiss,&QTimer::timeout,&panel,[&]{
            if(auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                ++prompts;
                dialog->reject();
            }
        });
        auto waitFor=[&](auto done){
            QElapsedTimer timer;timer.start();
            while(!done()&&timer.elapsed()<2000){app.processEvents();QThread::msleep(5);}
            return done();
        };
        dismiss.start(20);
        start->click();
        if(ready){
            check(waitFor([&]{return panel.isReceiving();}) && prompts==0 && opens==1 && sends==0 &&
                  panel.activeDeviceIndex()==0 && !panel.isActiveBench() && !hub.txArmed() &&
                  !start->isEnabled() && stop->isEnabled() &&
                  panel.findChild<QLabel*>("canModeBadge")->text()==QStringLiteral("监听中"),
                  "one listen click opens both channels once, with no confirmation and no TX");
            stop->click();
            check(waitFor([&]{return !panel.isBusy();}) && !hub.externalCanActive() && start->isEnabled(),
                  "listen stop releases both channels");
        }else{
            check(prompts==0&&!reason.isEmpty()&&diagnostic->text().contains(reason)&&opens==0&&!panel.isBusy(),
                  "listen-only still reports failed prerequisites without opening or asking");
        }
        mode->setCurrentIndex(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)));
        check(start->text()==QStringLiteral("连接主动台架") && !panel.isBusy() && !hub.externalCanActive(),
              "selecting active mode alone does not open a device");
        start->click();
        if(ready){
            check(waitFor([&]{return panel.isReceiving();}) && prompts==0 && opens==2 && sends==0 &&
                  panel.activeDeviceIndex()==0 && panel.isActiveBench() && !panel.physicalTxArmed() && !hub.txArmed() &&
                  !start->isEnabled() && stop->isEnabled() && hub.health().txDepth==0,
                  "active connection does not authorize or send");
            check(arm->isEnabled() && !panel.requestPhysicalArm() && prompts==1 &&
                  !panel.physicalTxArmed() && !hub.txArmed() && sends==0,
                  "declining the separate active-session grant keeps TX locked");
            dismiss.stop();
            QTimer::singleShot(0, [&]{
                if (auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                    if(box->defaultButton()==box->button(QMessageBox::No))
                        box->button(QMessageBox::Yes)->click();
                    else box->reject();
                }
            });
            check(panel.requestPhysicalArm() && waitFor([&]{return panel.physicalTxArmed();}) && sends==0,
                  "deliberate default-No grant is session-only and never enqueues a packet");
            panel.disarmPhysicalTx();
            check(!panel.physicalTxArmed() && !hub.txArmed() && sends==0, "Stop TX revokes without reconnecting");
            stop->click();
            check(waitFor([&]{return !panel.isBusy();}) && !hub.externalCanActive() &&
                  !hub.txArmed() && sends==0 && start->isEnabled() &&
                  mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly),
                  "active stop closes the device and restores listen-only");
        }else{
            check(prompts==0 && opens==0 && !panel.isBusy() && diagnostic->text().contains(reason),
                  "active mode still reports failed prerequisites without opening or asking");
        }
        dismiss.stop();
        panel.resetSafetyState();
    }
    check(QDir::setCurrent(original),"restore test working directory");
    hub.startMock();app.processEvents();check(!start->isEnabled()&&!panel.isBusy(),"mock does not open physical CAN");hub.stopMock();
#if !defined(Q_OS_WIN) || !defined(Q_PROCESSOR_X86_64)
    check(guard->text().contains(QStringLiteral("Windows x64"))&&!start->isEnabled(),"offline builds keep connection disabled");
#endif
    panel.requestStop();check(!panel.isBusy()&&!panel.isReceiving()&&!hub.externalCanActive(),"stop while disconnected is safe");
    rd::theme::setAppearance(app,rd::theme::Appearance::Dark);app.processEvents();check(panel.width()>=350&&panel.width()<=400,"compact dark pane width remains bounded");
    check(!panel.findChild<QPushButton*>("canSend"),"no direct CAN TX action exposed");
    mode->setCurrentIndex(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)));
    panel.requestStop();check(mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly),"stop restores passive mode even when no device connected");
    QFont large=app.font();large.setPointSizeF(12);app.setFont(large);panel.resize(365,610);app.processEvents();
    auto fits=[&panel](QWidget *w){const QPoint p=w->mapTo(&panel,QPoint(0,0));return w->isVisible()&&p.x()>=0&&p.y()>=0&&p.x()+w->width()<=panel.width()&&p.y()+w->height()<=panel.height();};
    check(panel.height()<=610&&panel.width()<=430&&fits(start)&&fits(stop),"large-font compact 610-height pane keeps connection and stop controls visible");
    if(argc>1){QString dir=QString::fromLocal8Bit(argv[1]);check(panel.grab().save(dir+"/can_passive_compact_dark.png"),"actual compact dark panel image");}
    // Managed profile churn is intentionally offline. The index is an
    // endpoint, not a stable profile identity: remove/readd or replace must
    // reset drafts even when the same numeric index is reused.
    panel.setWorkspaceDevice(-1);
    const auto defaults=panel.workspaceConfig();
    check(panel.workspaceDeviceIndex()==-1&&!index->isEnabled()&&!start->isEnabled(),
          "managed empty CAN workspace cannot connect or arm");
    auto channels=defaults.value("channels").toArray();
    auto channel0=channels[0].toObject(),channel1=channels[1].toObject();
    channel0["arbitrationBps"]=250000;channel0["dataBps"]=4000000;channel0["nonIso"]=true;
    channel1["enabled"]=true;channel1["arbitrationBps"]=125000;channel1["dataBps"]=1000000;
    const QJsonArray configured{channel0,channel1};
    const QJsonObject requested{{"schema",1},{"channels",configured},{"mode",1},{"armed",true},
                                {"sdkPath","not-a-restorable-path"},{"termination",2}};
    QString configError;
    bool churn=true;
    for(int i=0;i<=31;++i){
        panel.setWorkspaceDevice(i);
        churn &= index->value()==i && index->text()==QString::number(i);
    }
    check(churn,"all 32 managed indices render as ASCII decimal digits");
    panel.setWorkspaceDevice(-1);
    churn=true;
    for(int n=0;n<100;++n){
        const int selected=n%32;
        panel.setWorkspaceDevice(selected);
        churn &= panel.workspaceConfig()==defaults && panel.workspaceDeviceIndex()==selected &&
                 index->value()==selected&&index->text()==QString::number(selected)&&!index->isEnabled()&&!panel.isBusy()&&!hub.externalCanActive();
        churn &= panel.applyWorkspaceConfig(requested,&configError)&&
                 panel.workspaceConfig().value("channels").toArray()==configured&&
                 !panel.workspaceConfig().contains("mode")&&!panel.workspaceConfig().contains("armed")&&
                 !panel.workspaceConfig().contains("sdkPath")&&
                 mode->currentData().toInt()==0&&t0->currentData().toInt()==0&&
                 start->isEnabled()==rd::drivers::zlgBackendBuilt();
        const auto generation=panel.sessionGeneration();
        panel.setWorkspaceDevice(selected);
        churn &= panel.sessionGeneration()==generation&&panel.workspaceConfig().value("channels").toArray()==configured;
        // Even a programmatic edit of the disabled spin must not bypass it.
        index->setValue((selected+1)%32);
        churn &= index->value()==selected&&!panel.physicalTxArmed()&&!hub.externalCanActive();
        mode->setCurrentIndex(mode->findData(1));t0->setCurrentIndex(t0->findData(2));
        panel.setWorkspaceDevice(-1);
        churn &= panel.workspaceConfig()==defaults&&mode->currentData().toInt()==0&&
                 t0->currentData().toInt()==0&&!start->isEnabled();
        // New profile with the same numerical endpoint never inherits it.
        panel.setWorkspaceDevice(selected);
        churn &= panel.workspaceConfig()==defaults&&!panel.isBusy()&&!hub.externalCanActive();
        panel.setWorkspaceDevice(-1);
    }
    check(churn,"100 offline CAN remove/readd cycles preserve safe defaults; same index no stale settings or authorization");
    panel.setWorkspaceDevice(3);
    check(panel.applyWorkspaceConfig(requested,&configError),"CAN safe configuration applies to added profile");
    auto bad=requested;auto invalid=channel0;invalid["arbitrationBps"]=333333;bad["channels"]=QJsonArray{invalid,channel1};
    const auto good=panel.workspaceConfig();
    check(!panel.applyWorkspaceConfig(bad,&configError)&&panel.workspaceConfig()==good,"invalid CAN rate atomic reject");
    bad["channels"]=QJsonArray{channel0,channel0};
    check(!panel.applyWorkspaceConfig(bad,&configError)&&panel.workspaceConfig()==good,"duplicate CAN channel atomic reject");
    invalid=channel0;invalid["dataBps"]=std::numeric_limits<double>::infinity();bad["channels"]=QJsonArray{invalid,channel1};
    check(!panel.applyWorkspaceConfig(bad,&configError)&&panel.workspaceConfig()==good,"nonfinite CAN rate atomic reject");
    panel.setWorkspaceDevice(4);
    check(panel.workspaceConfig()==defaults&&!panel.isBusy()&&!panel.physicalTxArmed(),
          "direct offline CAN index change resets previous device draft");
    return failures?1:0;
}
