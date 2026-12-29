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
#include <memory>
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
#include <QSettings>
#include <QUuid>
#include <QKeyEvent>
#include <QToolButton>
#include <QScrollArea>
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
// This probe exercises the GUI's ownership of completed-session diagnostics on
// Linux and Windows. It never invokes a vendor library, sends or opens hardware.
enum class DiagnosticBehavior { FailedOpen, CountedReads, BlockedClose, FailedCleanup };
struct DiagnosticProbeState {
    explicit DiagnosticProbeState(DiagnosticBehavior b) : behavior(b) {}
    const DiagnosticBehavior behavior;
    std::atomic<int> opens{0}, sends{0};
    std::atomic<bool> closeEntered{false}, releaseClose{false};
};
struct DiagnosticProbe final : rd::drivers::ICanRxBackend {
    explicit DiagnosticProbe(std::shared_ptr<DiagnosticProbeState> s): state(std::move(s)) {}
    bool open(const rd::drivers::CanRxConfig &, rd::drivers::CanRxOpenInfo *info, QString *error) override {
        ++state->opens;
        if(state->behavior==DiagnosticBehavior::FailedOpen){
            *error=QStringLiteral("OLD PROFILE: simulated open failure");
            return false;
        }
        info->deviceDescription=QStringLiteral("OLD PROFILE: isolated receive probe");
        return true;
    }
    rd::drivers::CanRxReadBatch readBatch(int) override {
        rd::drivers::CanRxReadBatch result;
        if(!counted){
            counted=true;result.unsupportedFrames=5;result.invalidFrames=2;
        }
        return result;
    }
    rd::drivers::CanTxResult transmit(int,const rd::CanPacket &) override {
        ++state->sends;return {};
    }
    bool close(QString *error) override {
        state->closeEntered=true;
        if(state->behavior==DiagnosticBehavior::BlockedClose){
            QElapsedTimer timer;timer.start();
            while(!state->releaseClose&&timer.elapsed()<3000)QThread::msleep(2);
        }
        if(state->behavior==DiagnosticBehavior::FailedCleanup){
            *error=QStringLiteral("OLD PROFILE: simulated close failure");
            return false;
        }
        return true;
    }
    std::shared_ptr<DiagnosticProbeState> state;
    bool counted=false;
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
    auto *toggle=panel.findChild<QToolButton*>("canDiagnosticsToggle");
    auto *diag=panel.findChild<QWidget*>("canDiagnostics");
    auto *termWarning=panel.findChild<QLabel*>("canTerminationWarning");
    auto *summary=panel.findChild<QLabel*>("canReceiveSummary");
    auto *badge=panel.findChild<QLabel*>("canModeBadge");
    auto *scroll=panel.findChild<QScrollArea*>();
    check(start&&stop&&guard&&status&&diagnostic&&help&&c0&&c1&&t0&&t1&&a0&&a1&&d0&&d1&&index&&mode&&modeWarning&&counters&&toggle&&diag&&termWarning&&summary&&badge&&scroll,"native CAN device controls");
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
    check(mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly)&&!panel.physicalTxReady()&&!panel.isActiveBench(),"default Listen-only and physical TX locked");
    check(!arm && !disarm && !armStatus, "no separate CAN TX lock controls");
    check(mode->itemText(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)))==QStringLiteral("正常模式")&&
          mode->itemText(mode->findData(int(rd::drivers::CanBusMode::ListenOnly)))==QStringLiteral("只听模式"),
          "operator-facing mode labels are Normal and Listen-only, not grant or connection status");
    check(badge->text()==QStringLiteral("未连接")&&!modeWarning->isVisible()&&!termWarning->isVisible()&&
          !status->isVisible()&&!summary->isVisible()&&!a1->isVisible()&&c1->isVisible()&&a0->isVisible(),
          "idle panel shows status and enabled-channel parameters without redundant warnings");
    check(!toggle->isChecked()&&!diag->isVisible()&&!help->isVisible()&&!counters->isVisible(),"diagnostics hidden on first open");
    if(qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        check(panel.devicePixelRatioF()>=1.45,"actual fractional scale panel");
    if(argc>1){QString dir=QString::fromLocal8Bit(argv[1]);QDir().mkpath(dir);
        check(panel.grab().save(dir+"/can_listen_compact.png"),"actual default listen configuration screenshot");}
    toggle->click();app.processEvents();
    check(toggle->isChecked()&&diag->isVisible()&&help->isVisible()&&counters->isVisible()&&
          !panel.isBusy()&&!hub.externalCanActive()&&opens==0&&sends==0,"expanding diagnostics reveals counters/help without opening hardware");
    if(argc>1){scroll->ensureWidgetVisible(counters);app.processEvents();
        check(panel.grab().save(QString::fromLocal8Bit(argv[1])+"/can_diagnostics_expanded.png"),"actual expandable diagnostics screenshot");}
    toggle->click();app.processEvents();scroll->ensureWidgetVisible(mode);app.processEvents();
    check(!diag->isVisible()&&!counters->isVisible()&&!help->isVisible(),"diagnostics can be collapsed again");
    t0->setCurrentIndex(t0->findData(int(rd::drivers::RxTermination::Enable)));app.processEvents();
    check(termWarning->isVisible()&&termWarning->text().contains("CAN0")&&!termWarning->text().contains("CAN1"),
          "hardware termination warning names only enabled changed channel");
    t0->setCurrentIndex(t0->findData(int(rd::drivers::RxTermination::Preserve)));app.processEvents();
    check(!termWarning->isVisible(),"no repetitive termination warning when keeping hardware unchanged");
    check(counters->text().contains(QStringLiteral("SDK 接受不等于"))&&counters->text().contains(QStringLiteral("ACK")),"SDK accepted is never labeled wire/ACK delivery");
    mode->setCurrentIndex(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)));
    app.processEvents();
    check(modeWarning->isVisible()&&modeWarning->text().contains(QStringLiteral("隔离台架"))&&modeWarning->text().contains(QStringLiteral("ACK"))&&!panel.isBusy()&&!hub.externalCanActive()&&!panel.physicalTxReady(),"choosing active mode warns electrical participation but does not connect or arm");
    check(modeWarning->hasHeightForWidth()&&modeWarning->height()>=modeWarning->heightForWidth(modeWarning->width()),"active warning wraps without clipping");
    check(!panel.physicalTxReady() && !hub.txArmed(),"active selection alone cannot send or arm");
    if(argc>1){QString dir=QString::fromLocal8Bit(argv[1]);QDir().mkpath(dir);check(panel.grab().save(dir+"/can_active_selection_light.png"),"actual unconnected active-mode panel image");}
    panel.resetSafetyState();
    check(mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly)&&!panel.physicalTxReady(),"restore safety resets active selection and arm");
    check(c0->isChecked()&&!c1->isChecked()&&a0->isEnabled()&&!a1->isEnabled(),"independent physical channel defaults");
    check(t0->currentData().toInt()==int(rd::drivers::RxTermination::Preserve)&&t1->currentData().toInt()==int(rd::drivers::RxTermination::Preserve),"both termination defaults preserve");
    const auto originalLocale=panel.locale();
    panel.setLocale(QLocale(QStringLiteral("ar_EG")));
    check(index->locale()==QLocale::c()&&index->text()=="0","device identifiers ignore localized parent digits");
    panel.setLocale(originalLocale);
    check(index->minimum()==0&&index->maximum()==31&&index->value()==0&&index->text()=="0"&&
          index->property("rdRole").toString()=="deviceIndex","numeric zero in the device index field");
    check(start->text()==QStringLiteral("连接（只听模式）"),"listen-only button indicates direct connection");
    check(a0->findData(50000)>=0&&a0->findData(800000)>=0&&a0->findData(10000000)<0&&d0->findData(5000000)>=0&&d0->findData(8000000)<0,"documented exact bitrate options");
    c1->setChecked(true);c0->setChecked(false);check(!a0->isEnabled()&&!a0->isVisible()&&a1->isEnabled()&&a1->isVisible()&&d1->isEnabled(),"channels independently enabled");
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
        check(!unexpectedConsent&&diagnostic->text().contains(error)&&status->isVisible()&&!diag->isVisible()&&status->text().contains(QStringLiteral("目录"))&&
              !panel.isBusy()&&!hub.externalCanActive()&&!panel.physicalTxReady(),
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
                  panel.findChild<QLabel*>("canModeBadge")->text()==QStringLiteral("只听模式 · 已连接"),
                  "one listen click opens both channels once, with no confirmation and no TX");
            stop->click();
            check(waitFor([&]{return !panel.isBusy();}) && !hub.externalCanActive() && start->isEnabled(),
                  "listen stop releases both channels");
        }else{
            check(prompts==0&&!reason.isEmpty()&&diagnostic->text().contains(reason)&&opens==0&&!panel.isBusy(),
                  "listen-only still reports failed prerequisites without opening or asking");
        }
        mode->setCurrentIndex(mode->findData(int(rd::drivers::CanBusMode::ActiveBench)));
        check(start->text()==QStringLiteral("连接（正常模式）") && !panel.isBusy() && !hub.externalCanActive(),
              "selecting active mode alone does not open a device");
        start->click();
        if(ready){
            check(waitFor([&]{return panel.isReceiving();}) && prompts==0 && opens==2 && sends==0 &&
                  panel.activeDeviceIndex()==0 && panel.isActiveBench() && panel.physicalTxReady() && !hub.txArmed() &&
                  panel.stateText()==QStringLiteral("正常模式 · 已连接") &&
                  panel.findChild<QLabel*>("canModeBadge")->text()==panel.stateText() &&
                  !start->isEnabled() && stop->isEnabled() && hub.health().txDepth==0,
                  "normal mode shows as connected without arming TX or sending on connect");
            panel.controller()->stopTx();
            check(panel.physicalTxReady() && !hub.txArmed() && sends==0 && panel.controller()->txPending()==0,
                  "cancelling an empty queue does not close the active device or submit anything");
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
        churn &= index->value()==selected&&!panel.physicalTxReady()&&!hub.externalCanActive();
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
    check(panel.workspaceConfig()==defaults&&!panel.isBusy()&&!panel.physicalTxReady(),
          "direct offline CAN index change resets previous device draft");
    // Isolated QSettings: no real product preferences or hardware.
    QTemporaryDir preferences;
    check(preferences.isValid(),"temporary local preference store");
    app.setOrganizationName("RadarDeskModeTest");app.setApplicationName("RadarDeskModeTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
    const QString profile=QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString other=QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString key=QStringLiteral("devices/zlg200u/mode/%1/0").arg(profile);
    const auto passive=int(rd::drivers::CanBusMode::ListenOnly);
    const auto active=int(rd::drivers::CanBusMode::ActiveBench);
    auto selected=[](rd::drivers::CanDevicePanel &p){return p.findChild<QComboBox*>("canBusMode");};
    auto choose=[&](rd::drivers::CanDevicePanel &p,Qt::Key keyCode){
        QKeyEvent event(QEvent::KeyPress,keyCode,Qt::NoModifier);
        QApplication::sendEvent(selected(p),&event);app.processEvents();
    };
    const auto oldOpens=opens.load(),oldSends=sends.load();
    auto factory=[&]{return std::make_unique<ConnectionProbe>(opens,sends);};
    {
        rd::EventHub localHub;
        rd::drivers::CanDevicePanel first(&localHub,nullptr,factory);
        first.setWorkspaceDevice(0,profile);first.show();app.processEvents();
        check(selected(first)->currentData().toInt()==passive && !localHub.externalCanActive(),"fresh profile starts listen-only");
        first.applyWorkspaceConfig(requested);
        check(selected(first)->currentData().toInt()==passive,"project-provided active mode is ignored");
        selected(first)->setCurrentIndex(selected(first)->findData(active));
        check(!QSettings().contains(key),"programmatic selection never persists a preference");
        selected(first)->setCurrentIndex(selected(first)->findData(passive));
        choose(first,Qt::Key_Down);
        check(selected(first)->currentData().toInt()==active&&QSettings().value(key).toString()=="activeBench"&&
              !first.isBusy()&&!first.physicalTxReady()&&!localHub.externalCanActive(),"user selection persists local draft only");
        first.requestStop();
        check(selected(first)->currentData().toInt()==active&&!first.isBusy()&&!first.physicalTxReady(),"stop preserves requested mode but disconnects permission");
        check(!first.workspaceConfig().contains("mode")&&!first.workspaceConfig().contains("armed"),"project remains portable without local mode or permission");
        first.setWorkspaceDevice(0,other);
        check(selected(first)->currentData().toInt()==passive,"same numeric index in a different profile does not inherit active preference");
        first.setWorkspaceDevice(1,profile);
        check(selected(first)->currentData().toInt()==passive,"changed index does not inherit active preference");
        first.setWorkspaceDevice(-1);
        check(selected(first)->currentData().toInt()==passive,"no owning profile stays passive");
    }
    {
        rd::EventHub reopenedHub;
        rd::drivers::CanDevicePanel reopened(&reopenedHub,nullptr,factory);
        reopened.setWorkspaceDevice(0,profile);reopened.applyWorkspaceConfig(requested);
        reopened.show();app.processEvents();
        check(selected(reopened)->currentData().toInt()==active&&!reopened.isBusy()&&!reopened.physicalTxReady()&&
              !reopenedHub.externalCanActive()&&!reopenedHub.txArmed(),"new panel and restored same project remember active draft, not authorization");
        reopenedHub.startMock();
        const QString recordPath=preferences.filePath("offline-test.rdl");
        const bool recorded=reopenedHub.startRecording(recordPath,&configError);
        QElapsedTimer timer;timer.start();while(timer.elapsed()<150){app.processEvents();QThread::msleep(5);}
        reopenedHub.stopRecording();reopenedHub.stopMock();
        check(recorded&&reopenedHub.loadReplay(recordPath,&configError)&&reopenedHub.replayMode(),"synthetic replay entered");
        check(selected(reopened)->currentData().toInt()==passive&&!selected(reopened)->isEnabled()&&
              !reopened.physicalTxReady()&&!reopenedHub.externalCanActive(),"replay forces passive draft and disables mode selection");
        reopenedHub.leaveReplay();
        check(selected(reopened)->currentData().toInt()==active&&selected(reopened)->isEnabled()&&!reopened.isBusy(),"leaving replay restores local draft without a link");
        choose(reopened,Qt::Key_Up);
        check(selected(reopened)->currentData().toInt()==passive&&QSettings().value(key).toString()=="listenOnly","explicit listen selection overwrites previous local preference");
    }
    {
        rd::EventHub finalHub;
        rd::drivers::CanDevicePanel reopened(&finalHub,nullptr,factory);
        reopened.setWorkspaceDevice(0,profile);
        check(selected(reopened)->currentData().toInt()==passive,"listen preference survives another panel recreation");
        QSettings settings;settings.setValue(key,"invalid");settings.sync();
        reopened.applyWorkspaceConfig({});
        check(selected(reopened)->currentData().toInt()==passive&&!reopened.physicalTxReady(),"unknown settings value falls back to listen-only");
    }
    check(opens==oldOpens&&sends==oldSends,"all preference tests performed zero extra backend opens and sends");
    // Exercise real visible labels using only an injected in-memory backend.
    // The controller entry point bypasses the Windows-only vendor preflight;
    // no real device opening is attempted on either platform.
    using rd::drivers::CanRxState;
    using rd::drivers::CanRxConfig;
    using rd::drivers::CanRxChannelConfig;
    const QString diagnosticOwner=QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString replacementOwner=QUuid::createUuid().toString(QUuid::WithoutBraces);
    CanRxConfig diagnosticConfig;
    diagnosticConfig.sdkLibraryPath=QDir(QCoreApplication::applicationDirPath()).filePath("zlgcan.dll");
    diagnosticConfig.channels.append(CanRxChannelConfig{});
    auto awaitPanel=[&](auto condition){
        QElapsedTimer timer;timer.start();
        while(!condition()&&timer.elapsed()<2500){app.processEvents();QThread::msleep(3);}
        app.processEvents();return condition();
    };
    auto noOldLabels=[](rd::drivers::CanDevicePanel &p){
        auto *badge=p.findChild<QLabel*>("canModeBadge");
        auto *issue=p.findChild<QLabel*>("canStateStatus");
        auto *raw=p.findChild<QLabel*>("canStateDetail");
        auto *summary=p.findChild<QLabel*>("canReceiveSummary");
        return badge&&issue&&raw&&summary&&badge->text()==QStringLiteral("未连接")&&
               issue->text().isEmpty()&&!issue->isVisible()&&raw->text().isEmpty()&&
               !summary->isVisible()&&p.controller()->error().isEmpty()&&p.controller()->detail().isEmpty()&&
               p.controller()->counters().received==0&&p.controller()->counters().totalDropped()==0;
    };
    auto oldFault=[](rd::drivers::CanDevicePanel &p,const QString &reason){
        auto *badge=p.findChild<QLabel*>("canModeBadge");
        auto *issue=p.findChild<QLabel*>("canStateStatus");
        auto *raw=p.findChild<QLabel*>("canStateDetail");
        return badge&&issue&&raw&&badge->text()==QStringLiteral("连接故障")&&
               issue->isVisible()&&issue->text().contains(reason)&&raw->text().contains(reason)&&
               p.controller()->error().contains(reason);
    };
    const QString restartCopy=QStringLiteral("设备资源未释放，请重启 RadarDesk。");
    const QString restartEnglish=QStringLiteral("Device resources not released. Restart RadarDesk.");
    const auto noRestartPrompt=[&](rd::drivers::CanDevicePanel &p){
        for(const auto &name:{"canStartGuard","canStateStatus","canModeBadge"}){
            const auto *label=p.findChild<QLabel*>(name);
            if(!label||label->text().contains(restartCopy)||label->toolTip().contains(restartEnglish))return false;
        }
        return true;
    };
    const auto restartPrompt=[&](rd::drivers::CanDevicePanel &p,const QString &reason){
        auto *badge=p.findChild<QLabel*>("canModeBadge");
        auto *issue=p.findChild<QLabel*>("canStateStatus");
        auto *guard=p.findChild<QLabel*>("canStartGuard");
        auto *raw=p.findChild<QLabel*>("canStateDetail");
        return badge&&issue&&guard&&raw&&badge->text()==QStringLiteral("连接故障")&&
               issue->isVisible()&&issue->text()==restartCopy&&
               issue->toolTip().contains(restartEnglish)&&issue->toolTip().contains(reason)&&
               !guard->isVisible()&&raw->text().contains(reason)&&
               p.controller()->error().contains(reason)&&p.controller()->cleanupRestartRequired()&&
               issue->height()>=issue->heightForWidth(issue->width());
    };
    {
        rd::EventHub diagnosticHub;
        auto stats=std::make_shared<DiagnosticProbeState>(DiagnosticBehavior::FailedOpen);
        rd::drivers::CanDevicePanel p(&diagnosticHub,nullptr,[stats]{return std::make_unique<DiagnosticProbe>(stats);});
        p.resize(375,630);p.show();p.setWorkspaceDevice(0,diagnosticOwner);
        check(p.controller()->start(diagnosticConfig,&configError)&&
              awaitPanel([&]{return p.controller()->state()==CanRxState::Fault;})&&
              oldFault(p,QStringLiteral("simulated open failure"))&&!diagnosticHub.externalCanActive(),
              "completed failure is shown on its original profile only");
        check(!p.controller()->cleanupRestartRequired()&&noRestartPrompt(p),
              "ordinary released open fault does not imply a restart");
        // An unrelated synthetic Hub reservation alone is not proof that
        // this controller failed to release its own device.
        check(diagnosticHub.beginExternalCan({QStringLiteral("CAN0")},false,&configError)&&
              !p.controller()->cleanupRestartRequired()&&noRestartPrompt(p)&&oldFault(p,QStringLiteral("simulated open failure")),
              "ordinary old fault plus independent fake reservation is not a cleanup restart diagnosis");
        diagnosticHub.endExternalCan();
        p.setWorkspaceDevice(0,diagnosticOwner);
        check(p.applyWorkspaceConfig({}),"same idle profile can reload its safe timing draft");
        app.processEvents();
        check(oldFault(p,QStringLiteral("simulated open failure")),"same idle profile keeps last fault diagnostics");
        if(argc>1)check(p.grab().save(QString::fromLocal8Bit(argv[1])+"/can_prior_profile_fault.png"),
                        "actual previous profile with visible synthetic failure");
        p.setWorkspaceDevice(0,replacementOwner);app.processEvents();
        check(noOldLabels(p)&&!diagnosticHub.externalCanActive()&&!p.physicalTxReady(),
              "new UUID at identical index hides old profile failure and raw diagnostics");
        if(argc>1)check(p.grab().save(QString::fromLocal8Bit(argv[1])+"/can_replacement_profile_clear.png"),
                        "actual new profile without unrelated old failure");
        check(p.controller()->start(diagnosticConfig,&configError)&&
              awaitPanel([&]{return p.controller()->state()==CanRxState::Fault;}),
              "replacement profile has its own completed failure");
        p.setWorkspaceDevice(7,replacementOwner);app.processEvents();
        check(noOldLabels(p)&&p.workspaceDeviceIndex()==7&&!diagnosticHub.externalCanActive()&&stats->sends==0,
              "same UUID changed index clears its previous fault without sending");
        auto anotherConfig=diagnosticConfig;anotherConfig.deviceIndex=7;
        check(p.controller()->start(anotherConfig,&configError)&&
              awaitPanel([&]{return p.controller()->state()==CanRxState::Fault;}),
              "different physical index can acquire its own completed fault");
        p.setWorkspaceDevice(-1);app.processEvents();
        const bool removedClean=noOldLabels(p);
        p.setWorkspaceDevice(7,diagnosticOwner);app.processEvents();
        check(removedClean&&noOldLabels(p)&&stats->sends==0,
              "remove and readd profile never inherit the previous fault");
    }
    {
        rd::EventHub diagnosticHub;
        auto stats=std::make_shared<DiagnosticProbeState>(DiagnosticBehavior::CountedReads);
        rd::drivers::CanDevicePanel p(&diagnosticHub,nullptr,[stats]{return std::make_unique<DiagnosticProbe>(stats);});
        p.resize(375,630);p.show();p.setWorkspaceDevice(0,diagnosticOwner);
        check(p.controller()->start(diagnosticConfig,&configError)&&awaitPanel([&]{
                  return p.isReceiving()&&p.controller()->counters().received==7;
              }),"software-only receives update the current profile's diagnostic counters");
        check(!p.controller()->clearCompletedSessionDiagnostics()&&diagnosticHub.externalCanActive()&&
              p.controller()->counters().received==7,
              "controller cannot clear a live worker's diagnostics");
        p.requestStop();
        check(awaitPanel([&]{return !p.isBusy()&&!diagnosticHub.externalCanActive();})&&
              p.findChild<QLabel*>("canReceiveSummary")->isVisible()&&p.controller()->counters().received==7&&noRestartPrompt(p),
              "normal disconnect retains completed counters, no restart warning");
        const auto lifetimeDrops=diagnosticHub.health().externalCanDropped;
        p.setWorkspaceDevice(0,replacementOwner);app.processEvents();
        check(noOldLabels(p)&&lifetimeDrops==7&&diagnosticHub.health().externalCanDropped==lifetimeDrops&&stats->sends==0,
              "replace profile clears local counts without erasing hub-wide accounting");
    }
    {
        rd::EventHub diagnosticHub;
        auto stats=std::make_shared<DiagnosticProbeState>(DiagnosticBehavior::BlockedClose);
        rd::drivers::CanDevicePanel p(&diagnosticHub,nullptr,[stats]{return std::make_unique<DiagnosticProbe>(stats);});
        p.resize(375,630);p.show();p.setWorkspaceDevice(0,diagnosticOwner);
        check(p.controller()->start(diagnosticConfig,&configError)&&awaitPanel([&]{
                  return p.isReceiving()&&p.controller()->counters().received==7;
              }),"prepared fake receive mode for asynchronous identity switch");
        p.setWorkspaceDevice(7,replacementOwner);
        check(awaitPanel([&]{return stats->closeEntered.load();})&&p.isBusy()&&diagnosticHub.externalCanActive()&&
              !p.controller()->clearCompletedSessionDiagnostics()&&p.controller()->counters().received==7&&
              p.controller()->state()==CanRxState::Stopping&&noRestartPrompt(p),
              "in-flight cleanup retains current diagnostics and reservation until actual release");
        stats->releaseClose=true;
        check(awaitPanel([&]{return !p.isBusy()&&!diagnosticHub.externalCanActive();})&&
              noOldLabels(p)&&p.workspaceDeviceIndex()==7&&stats->sends==0,
              "asynchronous identity switch clears completed diagnostics after real release");
    }
    {
        rd::EventHub diagnosticHub;
        auto stats=std::make_shared<DiagnosticProbeState>(DiagnosticBehavior::FailedCleanup);
        rd::drivers::CanDevicePanel p(&diagnosticHub,nullptr,[stats]{return std::make_unique<DiagnosticProbe>(stats);});
        p.resize(375,630);p.show();p.setWorkspaceDevice(0,diagnosticOwner);
        check(p.controller()->start(diagnosticConfig,&configError)&&awaitPanel([&]{
                  return p.isReceiving()&&p.controller()->counters().received==7;
              }),"prepared isolated failure-to-release probe");
        p.requestStop();
        const QString reason=QStringLiteral("simulated close failure");
        auto *details=p.findChild<QWidget*>("canDiagnostics");
        auto *toggle=p.findChild<QToolButton*>("canDiagnosticsToggle");
        auto *raw=p.findChild<QLabel*>("canStateDetail");
        auto *startButton=p.findChild<QPushButton*>("canStart");
        auto *stopButton=p.findChild<QPushButton*>("canStop");
        check(awaitPanel([&]{return p.controller()->state()==CanRxState::Fault;})&&diagnosticHub.externalCanActive()&&
              p.controller()->error().contains(reason)&&raw&&raw->text().contains(reason)&&details&&toggle&&
              !details->isVisible()&&startButton&&!startButton->isEnabled()&&stopButton&&!stopButton->isEnabled(),
              "failed cleanup retains real reservation and original diagnostic with Connect and Disconnect blocked");
        check(restartPrompt(p,reason),
              "actual collapsed cleanup-fault panel displays one concise Chinese restart action and English tooltip");
        if(argc>1)check(p.grab().save(QString::fromLocal8Bit(argv[1])+"/can_cleanup_restart_notice.png"),
                        "actual concise cleanup restart notice screenshot with an injected backend");
        if(toggle)toggle->click();app.processEvents();
        if(auto *scroll=p.findChild<QScrollArea*>();scroll&&raw){scroll->ensureWidgetVisible(raw);app.processEvents();}
        check(details&&details->isVisible()&&raw&&raw->isVisible()&&raw->text().contains(reason)&&
              raw->text().contains(QStringLiteral("CAN RX cleanup failed; restart required before further acquisition"))&&
              raw->textInteractionFlags().testFlag(Qt::TextSelectableByMouse),
              "expanded diagnostics retain the precise copyable synthetic error and restart technical reason");
        if(argc>1)check(p.grab().save(QString::fromLocal8Bit(argv[1])+"/can_cleanup_restart_diagnostics.png"),
                        "actual expanded cleanup fault diagnostics screenshot");
        if(toggle)toggle->click();app.processEvents();
        check(!p.controller()->clearCompletedSessionDiagnostics(),
              "controller explicitly refuses to clear a retained cleanup fault");
        p.setWorkspaceDevice(7,replacementOwner);app.processEvents();
        check(diagnosticHub.externalCanActive()&&restartPrompt(p,reason)&&
              p.controller()->counters().received==7&&!p.physicalTxReady()&&
              !startButton->isEnabled()&&!stopButton->isEnabled()&&
              !p.controller()->start(diagnosticConfig,&configError)&&stats->opens==1&&stats->sends==0,
              "identity switch retains the concise restart action, original diagnostics and safety reservation");
    }
    return failures?1:0;
}
