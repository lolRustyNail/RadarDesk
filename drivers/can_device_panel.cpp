// SPDX-License-Identifier: MIT
#include "drivers/can_device_panel.h"
#include "drivers/can_rx_controller.h"
#include "core/engine.h"
#include "core/workspace_device_settings.h"
#include "ui/theme.h"
#include "ui/device_workspace_widgets.h"
#include <QCheckBox>
#include <QDebug>
#include <QDesktopServices>
#include <QUrl>
#include <QEvent>
#include <QComboBox>
#include <QFrame>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QJsonArray>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStringList>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
namespace rd::drivers {
namespace {
QLabel* textLabel(const QString &text,QWidget *parent,const QString &role={}){
    auto *l=new QLabel(text,parent);
    l->setTextFormat(Qt::PlainText);l->setWordWrap(true);
    QSizePolicy wrapPolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);wrapPolicy.setHeightForWidth(true);l->setSizePolicy(wrapPolicy);
    if(!role.isEmpty())theme::setRole(l,role);
    return l;
}
QLabel* heading(const QString &text,QWidget *parent){return textLabel(text,parent,QStringLiteral("section"));}
QComboBox* bitrates(QWidget *parent,const QVector<quint32> &values,quint32 selected){
    auto *c=new QComboBox(parent);
    for(quint32 v:values)c->addItem(v>=1000000?QStringLiteral("%1 Mbps").arg(double(v)/1000000.0,0,'g',5):QStringLiteral("%1 kbps").arg(double(v)/1000.0,0,'g',5),v);
    const int pos=c->findData(selected);if(pos>=0)c->setCurrentIndex(pos);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);c->setMinimumContentsLength(8);
    return c;
}
QString terminationName(RxTermination term){
    switch(term){
    case RxTermination::Preserve:return QStringLiteral("保持不变");
    case RxTermination::Disable:return QStringLiteral("关闭");
    case RxTermination::Enable:return QStringLiteral("开启");
    }
    return QStringLiteral("无效");
}
QString cleanupRestartAction(){
    return QStringLiteral("设备资源未释放，请重启 RadarDesk。");
}
QString cleanupRestartHint(){
    return QStringLiteral("Device resources not released. Restart RadarDesk.");
}
bool platformSupportsRealCan(){
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return true;
#else
    return false;
#endif
}
} // namespace
CanDevicePanel::CanDevicePanel(EventHub *hub,QWidget *parent, CanRxController::BackendFactory factory)
    : QWidget(parent),hub_(hub),controller_(new CanRxController(hub,std::move(factory),this)){
    setObjectName("canDevicePanel");setMinimumWidth(350);
    auto *outer=new QVBoxLayout(this);outer->setContentsMargins(6,6,6,6);outer->setSpacing(6);
    auto *top=new QHBoxLayout;auto *title=heading(QStringLiteral("ZLG USBCANFD-200U"),this);theme::setRole(title,"title");top->addWidget(title,1);
    modeBadge_=textLabel(QString(),this);modeBadge_->setObjectName("canModeBadge");modeBadge_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);theme::setState(modeBadge_,"info");top->addWidget(modeBadge_);outer->addLayout(top);
    auto *scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);outer->addWidget(scroll,1);
    auto *body=new QWidget(scroll);scroll->setWidget(body);
    auto *layout=new QVBoxLayout(body);layout->setContentsMargins(0,0,4,0);layout->setSpacing(8);
    configWidget_=new QWidget(body);auto *cfg=new QVBoxLayout(configWidget_);cfg->setContentsMargins(0,0,0,0);cfg->setSpacing(6);
    auto *devRow=new QFormLayout;devRow->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);devRow->setRowWrapPolicy(QFormLayout::WrapLongRows);
    index_=createCanDeviceIndex(configWidget_,QStringLiteral("canDeviceIndex"));
    devRow->addRow(QStringLiteral("设备索引"),index_);
    mode_=new QComboBox(configWidget_);mode_->setObjectName("canBusMode");
    mode_->addItem(QStringLiteral("只听模式"),int(CanBusMode::ListenOnly));
    mode_->setItemData(0,QStringLiteral("Listen-only"),Qt::ToolTipRole);
    mode_->addItem(QStringLiteral("正常模式"),int(CanBusMode::ActiveBench));
    mode_->setItemData(1,QStringLiteral("Normal Mode"),Qt::ToolTipRole);
    mode_->setToolTip(QStringLiteral("同一设备配置记住上次选择；连接须手动操作。"));
    mode_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);mode_->setMinimumContentsLength(8);
    devRow->addRow(QStringLiteral("工作模式"),mode_);
    cfg->addLayout(devRow);
    modeWarning_=textLabel(QString(),configWidget_);modeWarning_->setObjectName("canModeWarning");cfg->addWidget(modeWarning_);
    for(int n=0;n<2;++n){
        auto &ch=channels_[n];auto *card=new QFrame(configWidget_);theme::setRole(card,"card");
        auto *cardLayout=new QVBoxLayout(card);cardLayout->setContentsMargins(8,6,8,6);cardLayout->setSpacing(5);
        ch.enabled=new QCheckBox(QStringLiteral("CAN%1").arg(n),card);ch.enabled->setObjectName(QStringLiteral("canChannel%1Enabled").arg(n));ch.enabled->setChecked(n==0);
        cardLayout->addWidget(ch.enabled);
        ch.fields=new QWidget(card);auto *f=new QFormLayout(ch.fields);f->setContentsMargins(0,0,0,0);f->setHorizontalSpacing(7);f->setVerticalSpacing(4);f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);f->setRowWrapPolicy(QFormLayout::WrapLongRows);
        // Supported menus are intentionally constrained to validated vendor timing candidates.
        ch.arbitration=bitrates(ch.fields,workspaceArbRates(),500000);
        ch.data=bitrates(ch.fields,workspaceDataRates(),2000000);
        ch.arbitration->setObjectName(QStringLiteral("canArb%1").arg(n));ch.data->setObjectName(QStringLiteral("canData%1").arg(n));
        ch.iso=new QComboBox(ch.fields);ch.iso->setObjectName(QStringLiteral("canIso%1").arg(n));ch.iso->addItem(QStringLiteral("ISO"),false);ch.iso->addItem(QStringLiteral("Non-ISO"),true);
        ch.termination=new QComboBox(ch.fields);ch.termination->setObjectName(QStringLiteral("canTermination%1").arg(n));
        for(auto value:{RxTermination::Preserve,RxTermination::Disable,RxTermination::Enable})ch.termination->addItem(terminationName(value),int(value));
        ch.termination->setToolTip(QStringLiteral("选择开启或关闭后，连接时会写入设备。"));
        f->addRow(QStringLiteral("仲裁速率"),ch.arbitration);f->addRow(QStringLiteral("数据速率"),ch.data);f->addRow(QStringLiteral("FD 协议"),ch.iso);f->addRow(QStringLiteral("终端电阻"),ch.termination);cardLayout->addWidget(ch.fields);cfg->addWidget(card);
        connect(ch.enabled,&QCheckBox::toggled,this,&CanDevicePanel::configurationChanged);
        for(auto *box:{ch.arbitration,ch.data,ch.iso,ch.termination})connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,&CanDevicePanel::configurationChanged);
    }
    terminationWarning_=textLabel(QString(),configWidget_,"muted");
    terminationWarning_->setObjectName("canTerminationWarning");cfg->addWidget(terminationWarning_);
    layout->addWidget(configWidget_);

    summary_=textLabel(QString(),body,"mono");summary_->setObjectName("canReceiveSummary");layout->addWidget(summary_);
    auto *toggle=new QToolButton(body);toggle->setObjectName("canDiagnosticsToggle");
    toggle->setText(QStringLiteral("诊断信息"));toggle->setCheckable(true);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);toggle->setArrowType(Qt::RightArrow);
    toggle->setToolTip(QStringLiteral("查看统计、原始错误和驱动下载链接"));layout->addWidget(toggle,0,Qt::AlignLeft);
    auto *diagnostics=new QWidget(body);diagnostics->setObjectName("canDiagnostics");diagnostics->hide();
    auto *diag=new QVBoxLayout(diagnostics);diag->setContentsMargins(4,0,0,0);diag->setSpacing(5);
    detail_=textLabel(QString(),diagnostics);detail_->setObjectName("canStateDetail");
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);diag->addWidget(detail_);
    auto *sdkHelp=new QLabel(QStringLiteral("<a href=\"https://www.zlg.cn/can/down/down/id/223.html\">ZLG 驱动</a> · <a href=\"https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/\">VC++ 2013 x64 运行库</a>"),diagnostics);
    sdkHelp->setObjectName("canDependencyHelp");sdkHelp->setTextFormat(Qt::RichText);sdkHelp->setWordWrap(true);
    QSizePolicy helpPolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);helpPolicy.setHeightForWidth(true);sdkHelp->setSizePolicy(helpPolicy);
    sdkHelp->setOpenExternalLinks(false);
    connect(sdkHelp,&QLabel::linkActivated,this,[](const QString &link){
        if(link==QStringLiteral("https://www.zlg.cn/can/down/down/id/223.html")||link==QStringLiteral("https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/"))
            QDesktopServices::openUrl(QUrl(link));
    });
    counterLabel_=textLabel(QString(),diagnostics);counterLabel_->setObjectName("canCounters");theme::setRole(counterLabel_,"mono");diag->addWidget(counterLabel_);
    diag->addWidget(textLabel(QStringLiteral("统计仅反映软件端；设备与 PC 时钟可能不同步。"),diagnostics,"muted"));
    diag->addWidget(sdkHelp);layout->addWidget(diagnostics);layout->addStretch(1);
    connect(toggle,&QToolButton::toggled,this,[toggle,diagnostics](bool open){
        toggle->setArrowType(open?Qt::DownArrow:Qt::RightArrow);diagnostics->setVisible(open);
    });
    guard_=textLabel(QString(),this);guard_->setObjectName("canStartGuard");outer->addWidget(guard_);
    state_=textLabel(QString(),this);state_->setObjectName("canStateStatus");
    state_->setTextInteractionFlags(Qt::TextSelectableByMouse);outer->addWidget(state_);
    auto *actions=new QHBoxLayout;start_=new QPushButton(theme::icon("connect"),QStringLiteral("连接"),this);start_->setObjectName("canStart");theme::setRole(start_,"primary");stop_=new QPushButton(theme::icon("stop"),QStringLiteral("断开"),this);stop_->setObjectName("canStop");theme::setRole(stop_,"danger");actions->addWidget(start_,1);actions->addWidget(stop_);outer->addLayout(actions);
    buildOk_=platformSupportsRealCan()&&zlgBackendBuilt();
    connect(start_,&QPushButton::clicked,this,&CanDevicePanel::startReceive);
    connect(stop_,&QPushButton::clicked,this,&CanDevicePanel::requestStop);
    connect(index_,qOverload<int>(&QSpinBox::valueChanged),this,&CanDevicePanel::configurationChanged);
    connect(mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,&CanDevicePanel::configurationChanged);
    // Only a deliberate selection writes a local preference; project JSON and
    // programmatic resets cannot set or change it.
    connect(mode_,qOverload<int>(&QComboBox::activated),this,[this](int){rememberSelectedMode();});
    connect(controller_,&CanRxController::stateChanged,this,[this]{
        const bool busy=isBusy();
        const bool finished=wasBusy_&&!busy;
        // The completed-session reset below may itself emit stateChanged.
        // Record the transition first so the nested notification is not
        // mistaken for another disconnect.
        wasBusy_=busy;
        if(finished){
            ++sessionGeneration_;activeConfig_=CanRxConfig{};restoreSelectedMode();
            if(workspaceManaged_){
                {QSignalBlocker b(index_);index_->setValue(qMax(0,workspaceDeviceIndex_));}
                if(workspaceResetPending_){
                    workspaceResetPending_=false;
                    controller_->clearCompletedSessionDiagnostics();
                    applyWorkspaceConfig({});
                }
            }
        }
        refresh();refreshCounters();emit stateChanged();
    });
    connect(controller_,&CanRxController::countersChanged,this,&CanDevicePanel::refreshCounters);
    if(hub_)connect(hub_.data(),&EventHub::stateChanged,this,[this]{
        const bool replay=hub_&&hub_->replayMode();
        const bool exitedReplay=wasReplay_&&!replay;
        wasReplay_=replay;
        const bool wrongLive=hub_&&(replay||hub_->isMockRunning())&&isBusy();
        const bool replaySelected=replay&&mode_->currentData().toInt()==int(CanBusMode::ActiveBench);
        if(wrongLive||replaySelected){resetSafetyState();return;}
        if(exitedReplay&&!isBusy())restoreSelectedMode();
        refresh();
    });
    refreshTheme();refresh();refreshCounters();
}
CanDevicePanel::~CanDevicePanel(){
    disconnect(controller_,nullptr,this,nullptr);
    controller_->stopTx();controller_->requestStop();
}
bool CanDevicePanel::isBusy()const{return controller_&&controller_->isBusy();}
bool CanDevicePanel::isReceiving()const{return controller_&&controller_->isReceiving();}
bool CanDevicePanel::isActiveBench()const{return isReceiving()&&controller_->activeSession();}
int CanDevicePanel::workspaceDeviceIndex()const{
    return workspaceManaged_?workspaceDeviceIndex_:index_->value();
}
int CanDevicePanel::activeDeviceIndex()const{
    return isBusy()&&!activeConfig_.channels.isEmpty()?int(activeConfig_.deviceIndex):-1;
}
void CanDevicePanel::setWorkspaceDevice(int index,const QString &profileId){
    if(index<0||index>31)index=-1;
    const QUuid uuid(profileId);
    const QString stableId=index>=0&&!uuid.isNull()&&uuid.toString(QUuid::WithoutBraces)==profileId?profileId:QString();
    const bool wasManaged=workspaceManaged_;
    const bool identityChanged=workspaceProfileId_!=stableId;
    if(wasManaged&&workspaceDeviceIndex_==index&&!identityChanged)return;
    workspaceManaged_=true;workspaceDeviceIndex_=index;workspaceProfileId_=stableId;
    workspaceResetPending_=true;
    ++sessionGeneration_;
    clearLocalError();
    // A changed owning profile cannot inherit any previous connection.
    // Request asynchronous stop; retain actual activeConfig during stopping.
    if(isBusy()&&(!wasManaged||activeDeviceIndex()!=index||identityChanged)){
        resetSafetyState();
        return;
    }
    if(!isBusy()){
        {QSignalBlocker b(index_);index_->setValue(qMax(0,index));}
        workspaceResetPending_=false;
        // Only replacing the owning profile discards a completed session's
        // diagnostics. An ordinary stop or reopening the same profile keeps
        // its history, and an unreleased cleanup fault remains authoritative.
        controller_->clearCompletedSessionDiagnostics();
        // Identity/index changes must never inherit another profile's timing,
        // mode preference or a pending resistor change. MainWindow may then
        // apply the saved safe config for this stable device ID.
        applyWorkspaceConfig({});
    }
    refresh();emit stateChanged();
}
QJsonObject CanDevicePanel::workspaceConfig() const {
    QJsonArray channelSettings;
    for(int i=0;i<2;++i){
        const auto &c=channels_[i];
        channelSettings.append(QJsonObject{{"index",i},{"enabled",c.enabled->isChecked()},
                                            {"arbitrationBps",int(c.arbitration->currentData().toUInt())},
                                            {"dataBps",int(c.data->currentData().toUInt())},
                                            {"nonIso",c.iso->currentData().toBool()}});
    }
    // Never export local mode preference, SDK path or a physical termination write.
    return QJsonObject{{"schema",1},{"channels",channelSettings}};
}
bool CanDevicePanel::applyWorkspaceConfig(const QJsonObject &json,QString *error){
    if(error)error->clear();
    auto reject=[&](const QString &why){if(error)*error=why;return false;};
    if(isBusy())
        return reject(QStringLiteral("请先断开真实 CAN，再应用工作区参数。"));
    std::array<WorkspaceCanFormat,2> values{};
    if(!parseWorkspaceCanFormat(json,&values,error))return false;
    // All fields were validated above; commit the draft atomically without
    // invoking configuration callbacks or vendor probe/load.
    ++sessionGeneration_;
    restoreSelectedMode();
    for(int i=0;i<2;++i){
        auto &c=channels_[i];const auto &v=values[i];
        QSignalBlocker enabled(c.enabled),arb(c.arbitration),data(c.data),iso(c.iso),term(c.termination);
        c.enabled->setChecked(v.enabled);
        c.arbitration->setCurrentIndex(c.arbitration->findData(quint32(v.arbitration)));
        c.data->setCurrentIndex(c.data->findData(quint32(v.data)));
        c.iso->setCurrentIndex(c.iso->findData(v.nonIso));
        c.termination->setCurrentIndex(c.termination->findData(int(RxTermination::Preserve)));
    }
    // Restoring a device must not disable Connect. startReceive checks the
    // app-local files afresh before asking for consent.
    clearLocalError();
    refresh();
    return true;
}
bool CanDevicePanel::physicalTxReady() const {
    if (workspaceManaged_ && (workspaceDeviceIndex_ < 0 || activeDeviceIndex() != workspaceDeviceIndex_))
        return false;
    return !resettingSafety_ && controller_ && controller_->readyForTx() && hub_ && !hub_->isMockRunning();
}
QString CanDevicePanel::modePreferenceKey() const {
    if(!workspaceManaged_||workspaceDeviceIndex_<0||workspaceProfileId_.isEmpty())return {};
    return QStringLiteral("devices/zlg200u/mode/%1/%2").arg(workspaceProfileId_).arg(workspaceDeviceIndex_);
}
void CanDevicePanel::rememberSelectedMode(){
    const QString key=modePreferenceKey();
    if(key.isEmpty()||isBusy()||(hub_&&hub_->replayMode()))return;
    const auto value=mode_->currentData().toInt();
    if(value!=int(CanBusMode::ListenOnly)&&value!=int(CanBusMode::ActiveBench))return;
    QSettings settings;
    settings.setValue(key,value==int(CanBusMode::ActiveBench)?QStringLiteral("activeBench"):QStringLiteral("listenOnly"));
}
void CanDevicePanel::restoreSelectedMode(){
    if(!mode_)return;
    auto value=CanBusMode::ListenOnly;
    const QString key=modePreferenceKey();
    if(!key.isEmpty()&&!(hub_&&hub_->replayMode())){
        const QSettings settings;
        if(settings.value(key).toString()==QStringLiteral("activeBench"))value=CanBusMode::ActiveBench;
    }
    QSignalBlocker b(mode_);mode_->setCurrentIndex(mode_->findData(int(value)));
}
void CanDevicePanel::resetSafetyState(){
    if(resettingSafety_)return;
    QScopedValueRollback<bool> guard(resettingSafety_,true);
    const bool busy=isBusy();
    ++sessionGeneration_;clearLocalError();
    if(hub_&&hub_->externalCanActive())hub_->setExternalCanTxAuthorized(false);
    if(controller_){controller_->stopTx();if(busy)controller_->requestStop();}
    if(!busy){activeConfig_=CanRxConfig{};restoreSelectedMode();}
    refresh();emit stateChanged();
}
void CanDevicePanel::configurationChanged(){
    // A changed configuration always requires a new connection.
    ++sessionGeneration_;clearLocalError();
    if(workspaceManaged_&&workspaceDeviceIndex_>=0&&index_->value()!=workspaceDeviceIndex_){
        // Programmatic edits cannot defeat the locked workspace index.
        QSignalBlocker b(index_);index_->setValue(workspaceDeviceIndex_);
    }
    if(isBusy()){resetSafetyState();return;}
    refresh();
}
void CanDevicePanel::refreshTheme(){
    if(start_)start_->setIcon(theme::icon("connect",mode_&&mode_->currentData().toInt()==int(CanBusMode::ActiveBench)?theme::color(theme::Tone::Danger):theme::tokens().foregroundOnAccent));
    if(stop_)stop_->setIcon(theme::icon("stop",theme::Tone::Danger));
}
void CanDevicePanel::changeEvent(QEvent *event){
    QWidget::changeEvent(event);
    if(event->type()==QEvent::ApplicationPaletteChange||event->type()==QEvent::PaletteChange||event->type()==QEvent::StyleChange)refreshTheme();
}
QString CanDevicePanel::stateText()const{
    if(!controller_)return QStringLiteral("未连接");
    return controller_->stateText();
}
void CanDevicePanel::requestStop(){resetSafetyState();}
CanRxConfig CanDevicePanel::configuration()const{
    CanRxConfig config;config.sdkLibraryPath=bundledZlgLibraryPath();config.deviceIndex=unsigned(index_->value());config.mode=CanBusMode(mode_->currentData().toInt());
    for(int n=0;n<2;++n){
        const auto &ch=channels_[n];if(!ch.enabled->isChecked())continue;
        CanRxChannelConfig c;c.index=n;c.arbitrationBps=ch.arbitration->currentData().toUInt();c.dataBps=ch.data->currentData().toUInt();c.nonIso=ch.iso->currentData().toBool();c.termination=RxTermination(ch.termination->currentData().toInt());config.channels.append(c);
    }
    return config;
}
QString CanDevicePanel::connectionBlocker()const{
    // This is the precise actionable wording for the already-blocking Hub
    // reservation, not a new connection, permission or cleanup mechanism.
    if(controller_&&controller_->cleanupRestartRequired())return cleanupRestartAction();
    if(workspaceManaged_&&(workspaceDeviceIndex_<0||index_->value()!=workspaceDeviceIndex_))
        return QStringLiteral("请先在工作区添加并选择 ZLG 200U 设备。");
    if(!buildOk_)return QStringLiteral("实机连接需要 Windows x64 完整版。");
    if(!hub_)return QStringLiteral("中心接收服务不可用。");
    if(isBusy())return QStringLiteral("连接流程已在进行，不能重复连接。");
    if(hub_->isMockRunning())return QStringLiteral("请先停止 Mock 采集。");
    if(hub_->recording())return QStringLiteral("请先结束当前录制。");
    if(hub_->replayMode())return QStringLiteral("请先退出离线回放。");
    if(hub_->externalCanActive())return QStringLiteral("已有真实 CAN 接收源，禁止重复开启。");
    const auto config=configuration();
    if(config.channels.isEmpty())return QStringLiteral("请至少启用一个通道。");
    QString error;if(!validateCanRxConfig(config,&error))return error.isEmpty()?QStringLiteral("接口配置不满足要求。"):error;
    return {};
}
void CanDevicePanel::startReceive(){
    clearLocalError();
    QString reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    const CanRxConfig config=configuration();const quint64 generation=sessionGeneration_;
    // Check on every attempt, never cache a failure or let the UI select a different binary.
    // The backend independently validates the bundle before loading it.
    clearLocalError();
    QString detail;
    if(!inspectZlgWorkingDirectory(&reason)){
        localError_=QStringLiteral("工作目录无效，请重新启动 RadarDesk。");
    }else if(!inspectZlgDeployment(config.sdkLibraryPath,&detail,&reason)){
        localError_=QStringLiteral("设备文件校验失败，详见诊断信息。");
    }else if(!inspectZlgSystemRuntime(&reason)){
        localError_=QStringLiteral("缺少 VC++ 2013 x64 运行库，下载链接见诊断信息。");
    }
    if(!localError_.isEmpty()){
        localDiagnostic_=reason;
        qWarning().noquote()<<"ZLG file-only preflight:"<<reason;
    }
    refresh();
    if(!localError_.isEmpty())return;
    // The operator explicitly clicked Connect. The bus mode may participate in ACK;
    // connecting never queues a frame or enables the backend transmitter.
    if(generation!=sessionGeneration_)return;
    reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    ++sessionGeneration_;controller_->stopTx();activeConfig_=config;
    clearLocalError();QString error;if(!controller_->start(config,&error)){
        localError_=error.isEmpty()?QStringLiteral("接收控制器拒绝连接。"):error;activeConfig_=CanRxConfig{};restoreSelectedMode();
    }
    refresh();refreshCounters();
}
void CanDevicePanel::refresh(){
    const bool busy=isBusy();configWidget_->setEnabled(!busy);
    mode_->setEnabled(!busy&&!(hub_&&hub_->replayMode()));
    index_->setEnabled(!busy&&!workspaceManaged_);
    index_->setToolTip(workspaceManaged_?QStringLiteral("在设备管理器中修改索引。"):QStringLiteral("200U 设备索引（0–31）"));
    const bool requestedActive=mode_->currentData().toInt()==int(CanBusMode::ActiveBench);
    const bool liveActive=isActiveBench();
    const auto s=controller_->state();
    modeBadge_->setText(stateText());
    theme::setState(modeBadge_,s==CanRxState::Fault?"danger":isReceiving()?(liveActive?"warning":"success"):"info");
    modeWarning_->setText(QStringLiteral("仅限隔离台架；正常模式可能参与 ACK 和错误处理。"));
    theme::setState(modeWarning_,"warning");modeWarning_->setVisible(requestedActive);
    start_->setText(requestedActive?QStringLiteral("连接（正常模式）"):QStringLiteral("连接（只听模式）"));
    stop_->setText(s==CanRxState::Opening?QStringLiteral("取消连接"):QStringLiteral("断开"));
    theme::setRole(start_,requestedActive?"danger":"primary");refreshTheme();
    QStringList changedChannels;
    for(int i=0;i<2;++i){
        auto &ch=channels_[i];const bool enabled=ch.enabled->isChecked();
        ch.fields->setEnabled(!busy&&enabled);ch.fields->setVisible(enabled);
        if(enabled&&ch.termination->currentData().toInt()!=int(RxTermination::Preserve))
            changedChannels.append(QStringLiteral("CAN%1").arg(i));
    }
    terminationWarning_->setText(QStringLiteral("连接时将更改 %1 终端电阻。").arg(changedChannels.join(QStringLiteral("、"))));
    terminationWarning_->setVisible(!busy&&!changedChannels.isEmpty());
    const bool cleanupRestart=controller_->cleanupRestartRequired();
    const QString reason=connectionBlocker();start_->setEnabled(!busy&&reason.isEmpty());stop_->setEnabled(busy);
    guard_->setText(!busy?reason:QString());theme::setState(guard_,"muted");
    // Show a single prominent actionable line, not a duplicate guard and a
    // low-level English exception. Preserve the exact error in diagnostics.
    guard_->setVisible(!busy&&!reason.isEmpty()&&!cleanupRestart);
    QString issue=controller_->error();
    if(cleanupRestart)
        issue=cleanupRestartAction();
    else{
        if(issue.contains(QStringLiteral("ZCAN_OpenDevice returned invalid handle")))
            issue=QStringLiteral("无法打开设备，请检查 USB 连接、设备索引、驱动及是否被其他程序占用。");
        if(!localError_.isEmpty())issue=localError_;
    }
    state_->setText(issue);state_->setVisible(!issue.isEmpty());
    const QString rawIssue=(cleanupRestart||localError_.isEmpty())?controller_->error():localDiagnostic_;
    QString hint=rawIssue.toHtmlEscaped().replace('\n',QStringLiteral("<br/>"));
    if(cleanupRestart)
        hint=cleanupRestartHint()+ (hint.isEmpty()?QString():QStringLiteral("<br/>")+hint);
    state_->setToolTip(hint.isEmpty()?QString():QStringLiteral("<qt>%1</qt>").arg(hint));
    theme::setState(state_,"danger");
    // A failed preflight belongs to this attempt, not the previous RX session.
    QString detail=(cleanupRestart||localDiagnostic_.isEmpty())?controller_->detail():QString();
    if(!rawIssue.isEmpty())detail+=(detail.isEmpty()?QString():QStringLiteral("\n"))+rawIssue;
    detail_->setText(detail);
    theme::setState(detail_,!rawIssue.isEmpty()?"danger":"neutral");
    detail_->setVisible(!detail.isEmpty());
}
void CanDevicePanel::refreshCounters(){
    const auto c=controller_->counters();
    summary_->setText(QStringLiteral("已回读 %1 帧 · 软件未发布 %2 条").arg(c.received).arg(c.totalDropped()));
    summary_->setVisible(isReceiving()||c.received||c.totalDropped());
    counterLabel_->setText(QStringLiteral("回读 %1 · 已发布 %2\n不支持 %3 · 无效 %4\n队列丢弃 %5 · 中心拒收 %6\n未发布合计 %7\n队列深度 %8 · 峰值 %9\n待发送 %10\nSDK 接受 %11 · 未接受/取消/未知 %12\nSDK 接受不等于总线 ACK 或送达。")
        .arg(c.received).arg(c.published).arg(c.unsupported).arg(c.invalid).arg(c.mailboxDropped).arg(c.hubRejected).arg(c.totalDropped()).arg(c.mailboxDepth).arg(c.mailboxHighWater).arg(controller_->txPending()).arg(c.txAccepted).arg(c.txNotAccepted));
}
} // namespace rd::drivers
