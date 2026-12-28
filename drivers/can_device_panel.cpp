// SPDX-License-Identifier: MIT
#include "drivers/can_device_panel.h"
#include "drivers/can_rx_controller.h"
#include "core/engine.h"
#include "core/workspace_device_settings.h"
#include "ui/theme.h"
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
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QScopedValueRollback>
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
    case RxTermination::Preserve:return QStringLiteral("保留，不写入");
    case RxTermination::Disable:return QStringLiteral("关闭（改变硬件）");
    case RxTermination::Enable:return QStringLiteral("开启（改变硬件）");
    }
    return QStringLiteral("无效");
}
QString bpsText(quint32 n){return n>=1000000?QStringLiteral("%1 Mbps").arg(double(n)/1000000.0,0,'g',5):QStringLiteral("%1 kbps").arg(double(n)/1000.0,0,'g',5);}
bool platformSupportsRealCan(){
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return true;
#else
    return false;
#endif
}
} // namespace
CanDevicePanel::CanDevicePanel(EventHub *hub,QWidget *parent)
    : QWidget(parent),hub_(hub),controller_(new CanRxController(hub,this)){
    setObjectName("canDevicePanel");setMinimumWidth(350);
    auto *outer=new QVBoxLayout(this);outer->setContentsMargins(6,6,6,6);outer->setSpacing(6);
    auto *top=new QHBoxLayout;auto *title=heading(QStringLiteral("ZLG USBCANFD-200U"),this);theme::setRole(title,"title");top->addWidget(title,1);
    modeBadge_=textLabel(QStringLiteral("默认监听"),this);modeBadge_->setObjectName("canModeBadge");modeBadge_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);theme::setState(modeBadge_,"info");top->addWidget(modeBadge_);outer->addLayout(top);
    auto *scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);outer->addWidget(scroll,1);
    auto *body=new QWidget(scroll);scroll->setWidget(body);
    auto *layout=new QVBoxLayout(body);layout->setContentsMargins(0,0,4,0);layout->setSpacing(8);
    auto *warning=textLabel(QStringLiteral("仅限授权隔离台架；不扫描、不自动连接或重连。默认只听。主动模式即使 TX 锁定也可能参与 ACK 和错误处理，非被动监听。"),body);
    theme::setState(warning,"warning");layout->addWidget(warning);
    configWidget_=new QWidget(body);auto *cfg=new QVBoxLayout(configWidget_);cfg->setContentsMargins(0,0,0,0);cfg->setSpacing(6);
    cfg->addWidget(heading(QStringLiteral("接口配置"),configWidget_));
    auto *devRow=new QFormLayout;devRow->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);devRow->setRowWrapPolicy(QFormLayout::WrapLongRows);
    index_=new QSpinBox(configWidget_);index_->setObjectName("canDeviceIndex");index_->setRange(0,31);index_->setValue(0);index_->setToolTip(QStringLiteral("由操作者明确选择的 200U 设备索引；不会扫描。"));
    devRow->addRow(QStringLiteral("设备索引"),index_);
    mode_=new QComboBox(configWidget_);mode_->setObjectName("canBusMode");
    mode_->addItem(QStringLiteral("Listen-only · 默认监听"),int(CanBusMode::ListenOnly));
    mode_->addItem(QStringLiteral("Active bench · 隔离台架"),int(CanBusMode::ActiveBench));
    mode_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);mode_->setMinimumContentsLength(12);
    devRow->addRow(QStringLiteral("连接模式"),mode_);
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
        f->addRow(QStringLiteral("仲裁速率"),ch.arbitration);f->addRow(QStringLiteral("数据速率"),ch.data);f->addRow(QStringLiteral("FD 协议"),ch.iso);f->addRow(QStringLiteral("终端电阻"),ch.termination);cardLayout->addWidget(ch.fields);cfg->addWidget(card);
        connect(ch.enabled,&QCheckBox::toggled,this,&CanDevicePanel::configurationChanged);
        for(auto *box:{ch.arbitration,ch.data,ch.iso,ch.termination})connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,&CanDevicePanel::configurationChanged);
    }
    auto *termWarning=textLabel(QStringLiteral("默认保留终端电阻。选择开或关会请求更改硬件配置。"),configWidget_,"muted");cfg->addWidget(termWarning);
    layout->addWidget(configWidget_);
    guard_=textLabel(QString(),body);guard_->setObjectName("canStartGuard");layout->addWidget(guard_);
    layout->addWidget(heading(QStringLiteral("采集状态"),body));
    detail_=textLabel(QString(),body);detail_->setObjectName("canStateDetail");
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(detail_);
    auto *sdkHelp=new QLabel(QStringLiteral("连接帮助：<a href=\"https://www.zlg.cn/can/down/down/id/223.html\">ZLG 官方设备驱动</a> · <a href=\"https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/\">微软 VC++ 2013 x64 运行库</a>（不自动安装）"),body);
    sdkHelp->setObjectName("canDependencyHelp");sdkHelp->setTextFormat(Qt::RichText);sdkHelp->setWordWrap(true);
    QSizePolicy helpPolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);helpPolicy.setHeightForWidth(true);sdkHelp->setSizePolicy(helpPolicy);
    sdkHelp->setOpenExternalLinks(false);
    connect(sdkHelp,&QLabel::linkActivated,this,[](const QString &link){
        if(link==QStringLiteral("https://www.zlg.cn/can/down/down/id/223.html")||link==QStringLiteral("https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/"))
            QDesktopServices::openUrl(QUrl(link));
    });
    layout->addWidget(sdkHelp);
    counterLabel_=textLabel(QString(),body);counterLabel_->setObjectName("canCounters");theme::setRole(counterLabel_,"mono");layout->addWidget(counterLabel_);
    auto *loss=textLabel(QStringLiteral("仅统计软件丢弃和无效记录，无法判断硬件、总线或驱动是否丢帧。设备时标与 PC 不保证同步。"),body,"muted");layout->addWidget(loss);layout->addStretch(1);
    state_=textLabel(QString(),this);state_->setObjectName("canStateStatus");outer->addWidget(state_);
    auto *actions=new QHBoxLayout;start_=new QPushButton(theme::icon("connect"),QStringLiteral("确认连接 RX"),this);start_->setObjectName("canStart");theme::setRole(start_,"primary");stop_=new QPushButton(theme::icon("stop"),QStringLiteral("取消 / 停止"),this);stop_->setObjectName("canStop");theme::setRole(stop_,"danger");actions->addWidget(start_,1);actions->addWidget(stop_);outer->addLayout(actions);
    armStatus_=textLabel(QString(),this);armStatus_->setObjectName("canPhysicalArmStatus");outer->addWidget(armStatus_);
    auto *armActions=new QHBoxLayout;
    arm_=new QPushButton(theme::icon("unlock"),QStringLiteral("授权物理 TX"),this);arm_->setObjectName("canPhysicalArm");theme::setRole(arm_,"danger");
    disarm_=new QPushButton(theme::icon("lock"),QStringLiteral("锁定 / 停止 TX"),this);disarm_->setObjectName("canPhysicalDisarm");theme::setRole(disarm_,"tool");
    arm_->setToolTip(QStringLiteral("仅主动台架连接后手动授权；不会自动发送。"));
    disarm_->setToolTip(QStringLiteral("撤销物理发送授权并取消待处理请求；已交给 SDK 的请求无法保证撤回。"));
    armActions->addWidget(arm_,1);armActions->addWidget(disarm_);outer->addLayout(armActions);
    buildOk_=platformSupportsRealCan()&&zlgBackendBuilt();
    connect(start_,&QPushButton::clicked,this,&CanDevicePanel::startReceive);
    connect(stop_,&QPushButton::clicked,this,&CanDevicePanel::requestStop);
    connect(index_,qOverload<int>(&QSpinBox::valueChanged),this,&CanDevicePanel::configurationChanged);
    connect(mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,&CanDevicePanel::configurationChanged);
    connect(arm_,&QPushButton::clicked,this,[this]{requestPhysicalArm();});connect(disarm_,&QPushButton::clicked,this,&CanDevicePanel::disarmPhysicalTx);
    connect(controller_,&CanRxController::stateChanged,this,[this]{
        const bool busy=isBusy();
        if(wasBusy_&&!busy){
            ++sessionGeneration_;armRequested_=false;activeConfig_=CanRxConfig{};resetSelectedMode();
            if(workspaceManaged_){
                {QSignalBlocker b(index_);index_->setValue(qMax(0,workspaceDeviceIndex_));}
                if(workspaceResetPending_){
                    workspaceResetPending_=false;
                    applyWorkspaceConfig({});
                }
            }
        }
        wasBusy_=busy;
        if(!isReceiving())armRequested_=false;
        refresh();refreshCounters();emit stateChanged();
    });
    connect(controller_,&CanRxController::txArmChanged,this,[this]{
        if(!controller_->txArmed()&&!controller_->txArming())armRequested_=false;
        refresh();refreshCounters();emit stateChanged();
    });
    connect(controller_,&CanRxController::countersChanged,this,&CanDevicePanel::refreshCounters);
    if(hub_)connect(hub_.data(),&EventHub::stateChanged,this,[this]{
        const bool wrongLive=hub_&&(hub_->replayMode()||hub_->isMockRunning())&&(isBusy()||armRequested_);
        const bool replaySelected=hub_&&hub_->replayMode()&&mode_->currentData().toInt()==int(CanBusMode::ActiveBench);
        if(wrongLive||replaySelected){resetSafetyState();return;}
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
void CanDevicePanel::setWorkspaceDevice(int index){
    if(index<0||index>31)index=-1;
    const bool wasManaged=workspaceManaged_;
    if(wasManaged&&workspaceDeviceIndex_==index)return;
    workspaceManaged_=true;workspaceDeviceIndex_=index;
    workspaceResetPending_=true;
    ++sessionGeneration_;
    clearLocalError();
    // A changed owning profile cannot inherit any previous connection/arm.
    // Request asynchronous stop; retain actual activeConfig during stopping.
    if(isBusy()&&(!wasManaged||activeDeviceIndex()!=index)){
        resetSafetyState();
        return;
    }
    if(!isBusy()){
        {QSignalBlocker b(index_);index_->setValue(qMax(0,index));}
        armRequested_=false;
        workspaceResetPending_=false;
        // Identity/index changes must never inherit another profile's timing
        // or a pending resistor change. MainWindow may then apply saved safe
        // config for the new stable device ID.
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
    // Never persist active mode, arm, SDK path or a physical termination write.
    return QJsonObject{{"schema",1},{"channels",channelSettings}};
}
bool CanDevicePanel::applyWorkspaceConfig(const QJsonObject &json,QString *error){
    if(error)error->clear();
    auto reject=[&](const QString &why){if(error)*error=why;return false;};
    if(isBusy()||armRequested_)
        return reject(QStringLiteral("请先断开真实 CAN 并锁定 TX，再应用工作区参数。"));
    std::array<WorkspaceCanFormat,2> values{};
    if(!parseWorkspaceCanFormat(json,&values,error))return false;
    // All fields were validated above; commit the draft atomically without
    // invoking configuration callbacks or vendor probe/load.
    ++sessionGeneration_;
    armRequested_=false;
    resetSelectedMode();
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
bool CanDevicePanel::physicalTxArmed()const{
    if(workspaceManaged_&&(workspaceDeviceIndex_<0||activeDeviceIndex()!=workspaceDeviceIndex_))return false;
    return armRequested_&&isActiveBench()&&controller_->txArmed()&&hub_&&hub_->externalCanTxMode()&&!hub_->replayMode()&&!hub_->isMockRunning();
}
QString CanDevicePanel::armBlocker()const{
    if(workspaceManaged_&&(workspaceDeviceIndex_<0||activeDeviceIndex()!=workspaceDeviceIndex_))
        return QStringLiteral("须先添加并连接当前工作区的 ZLG 200U。");
    if(!buildOk_)return QStringLiteral("本构建无真实设备接入能力。");
    if(!hub_||hub_->replayMode()||hub_->isMockRunning())return QStringLiteral("须退出回放或 Mock。");
    if(!isActiveBench()||!hub_->externalCanTxMode())return QStringLiteral("须先显式打开隔离主动台架，监听模式不允许物理 TX。");
    if(hub_->txArmed()&&!controller_->txArmed())return QStringLiteral("中心发送状态未锁定，请先执行停止 TX。");
    if(controller_->txArmed()||controller_->txArming())return QStringLiteral("授权已生效或正在等待确认。");
    return {};
}
bool CanDevicePanel::requestPhysicalArm(){
    clearLocalError();
    QString blocker=armBlocker();if(!blocker.isEmpty()){localError_=blocker;refresh();return false;}
    const quint64 generation=sessionGeneration_;
    const QString details=QStringLiteral("本会话将允许后续由操作者明确触发的物理 CAN 发送请求。本次授权本身不会发送，也不会启动任何任务。\n\n%1\n\nSDK 接受不代表已上总线、被 ACK 或送达。确认仅在隔离、授权、可安全发送的台架授权物理 TX？").arg(configSummary(activeConfig_));
    if(QMessageBox::warning(this,QStringLiteral("授权真实 CAN TX（本次会话）"),details,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return false;
    if(generation!=sessionGeneration_){localError_=QStringLiteral("连接或配置已改变，请重新确认发送授权。");refresh();return false;}
    blocker=armBlocker();if(!blocker.isEmpty()){localError_=blocker;refresh();return false;}
    armRequested_=true;clearLocalError();QString error;
    const bool accepted=controller_->setTxArmed(true,&error);
    if(!accepted){armRequested_=false;localError_=error.isEmpty()?QStringLiteral("物理发送授权请求被拒绝。"):error;}
    refresh();emit stateChanged();return accepted;
}
void CanDevicePanel::disarmPhysicalTx(){
    ++sessionGeneration_;armRequested_=false;clearLocalError();
    if(hub_&&hub_->externalCanActive())hub_->setExternalCanTxAuthorized(false);
    if(controller_)controller_->stopTx();
    refresh();emit stateChanged();
}
void CanDevicePanel::resetSelectedMode(){
    if(mode_){QSignalBlocker b(mode_);mode_->setCurrentIndex(mode_->findData(int(CanBusMode::ListenOnly)));}
}
void CanDevicePanel::resetSafetyState(){
    if(resettingSafety_)return;
    QScopedValueRollback<bool> guard(resettingSafety_,true);
    const bool busy=isBusy();
    ++sessionGeneration_;armRequested_=false;clearLocalError();
    if(hub_&&hub_->externalCanActive())hub_->setExternalCanTxAuthorized(false);
    if(controller_){controller_->stopTx();if(busy)controller_->requestStop();}
    if(!busy){activeConfig_=CanRxConfig{};resetSelectedMode();}
    refresh();emit stateChanged();
}
void CanDevicePanel::configurationChanged(){
    // Programmatic edits and project restore cannot leave a physical session
    // armed against changed settings. A real session must explicitly reconnect.
    ++sessionGeneration_;clearLocalError();
    if(workspaceManaged_&&workspaceDeviceIndex_>=0&&index_->value()!=workspaceDeviceIndex_){
        // Programmatic edits cannot defeat the locked workspace index.
        QSignalBlocker b(index_);index_->setValue(workspaceDeviceIndex_);
    }
    if(isBusy()||armRequested_){resetSafetyState();return;}
    refresh();
}
void CanDevicePanel::refreshTheme(){
    if(start_)start_->setIcon(theme::icon("connect",mode_&&mode_->currentData().toInt()==int(CanBusMode::ActiveBench)?theme::color(theme::Tone::Danger):theme::tokens().foregroundOnAccent));
    if(stop_)stop_->setIcon(theme::icon("stop",theme::Tone::Danger));
    if(arm_)arm_->setIcon(theme::icon("unlock",theme::Tone::Danger));
    if(disarm_)disarm_->setIcon(theme::icon("lock"));
}
void CanDevicePanel::changeEvent(QEvent *event){
    QWidget::changeEvent(event);
    if(event->type()==QEvent::ApplicationPaletteChange||event->type()==QEvent::PaletteChange||event->type()==QEvent::StyleChange)refreshTheme();
}
QString CanDevicePanel::stateText()const{
    if(!controller_)return QStringLiteral("未连接");
    if(isActiveBench())return physicalTxArmed()?QStringLiteral("主动台架 · TX 授权"):QStringLiteral("主动台架 · TX 锁定");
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
    if(workspaceManaged_&&(workspaceDeviceIndex_<0||index_->value()!=workspaceDeviceIndex_))
        return QStringLiteral("请先在工作区添加并选择 ZLG 200U 设备。");
    if(!buildOk_)return QStringLiteral("实机连接需要 Windows x64 完整版。");
    if(!hub_)return QStringLiteral("中心接收服务不可用。");
    if(isBusy())return QStringLiteral("连接流程已在进行，不能重复连接。");
    if(hub_->isMockRunning())return QStringLiteral("请先停止 Mock 采集。");
    if(hub_->recording())return QStringLiteral("请先结束当前录制。");
    if(hub_->replayMode())return QStringLiteral("请先退出离线回放。");
    if(hub_->externalCanActive())return QStringLiteral("已有真实 CAN 接收源，禁止重复开启。");
    if(hub_->txArmed())return QStringLiteral("请先恢复 TX 锁定状态。");
    const auto config=configuration();
    if(config.channels.isEmpty())return QStringLiteral("请至少启用一个通道。");
    QString error;if(!validateCanRxConfig(config,&error))return error.isEmpty()?QStringLiteral("接口配置不满足要求。"):error;
    return {};
}
QString CanDevicePanel::configSummary(const CanRxConfig &config)const{
    QStringList rows;rows.append(QStringLiteral("USBCANFD-200U · 设备索引 %1").arg(config.deviceIndex));
    bool physicalChange=false;
    for(const auto &c:config.channels){
        rows.append(QStringLiteral("CAN%1 · 仲裁 %2 / 数据 %3 · %4 · 终端电阻 %5")
            .arg(c.index).arg(bpsText(c.arbitrationBps),bpsText(c.dataBps),c.nonIso?QStringLiteral("Non-ISO"):QStringLiteral("ISO"),terminationName(c.termination)));
        if(c.termination!=RxTermination::Preserve)physicalChange=true;
    }
    if(config.mode==CanBusMode::ActiveBench)
        rows.append(QStringLiteral("模式：Active bench（隔离主动台架）。即使应用 TX 保持锁定，控制器仍可能参与 ACK/错误处理；不是被动监听。实机行为未验证。连接不会授权发送。"));
    else rows.append(QStringLiteral("模式：Listen-only（默认监听）。禁止物理 TX；硬件静默及 ACK 语义实机尚未验证。"));
    if(physicalChange)rows.append(QStringLiteral("注意：本配置明确请求改变至少一路物理终端电阻。"));
    rows.append(QStringLiteral("确认设备、接口、速率正确，并已授权在隔离安全台架操作？"));
    return rows.join('\n');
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
        localError_=QStringLiteral("设备工作目录不符合要求，请重新启动完整 RadarDesk。");
    }else if(!inspectZlgDeployment(config.sdkLibraryPath,&detail,&reason)){
        localError_=QStringLiteral("设备文件校验未通过，请查看采集状态中的具体原因。");
    }else if(!inspectZlgSystemRuntime(&reason)){
        localError_=QStringLiteral("缺少系统运行库，请按连接帮助安装 Microsoft VC++ 2013 x64 后重试。");
    }
    if(!localError_.isEmpty()){
        localDiagnostic_=reason;
        qWarning().noquote()<<"ZLG file-only preflight:"<<reason;
    }
    refresh();
    if(!localError_.isEmpty())return;
    if(QMessageBox::warning(this,config.mode==CanBusMode::ActiveBench?QStringLiteral("确认隔离主动台架（不会授权发送）"):QStringLiteral("确认真实 CAN 监听"),configSummary(config),
        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    if(generation!=sessionGeneration_){localError_=QStringLiteral("连接配置已改变，请重新确认。");refresh();return;}
    reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    // Connection and TX authorization are independent. Never inherit any arm.
    ++sessionGeneration_;armRequested_=false;controller_->stopTx();activeConfig_=config;
    clearLocalError();QString error;if(!controller_->start(config,&error)){
        localError_=error.isEmpty()?QStringLiteral("接收控制器拒绝连接。"):error;activeConfig_=CanRxConfig{};resetSelectedMode();
    }
    refresh();refreshCounters();
}
void CanDevicePanel::refresh(){
    const bool busy=isBusy();configWidget_->setEnabled(!busy);
    index_->setEnabled(!busy&&!workspaceManaged_);
    index_->setToolTip(workspaceManaged_?QStringLiteral("设备索引由工作区配置锁定；请在设备管理器修改。"):
                                          QStringLiteral("由操作者明确选择的 200U 设备索引；不会扫描。"));
    const bool requestedActive=mode_->currentData().toInt()==int(CanBusMode::ActiveBench);
    const bool liveActive=isActiveBench();
    const bool armed=physicalTxArmed(),arming=controller_->txArming();
    modeBadge_->setText(liveActive?QStringLiteral("主动台架"):busy?QStringLiteral("正在连接"):requestedActive?QStringLiteral("主动配置"):QStringLiteral("默认监听"));
    theme::setState(modeBadge_,liveActive||requestedActive?"warning":"info");
    modeWarning_->setText(requestedActive?QStringLiteral("主动台架可能参与 ACK / 错误处理，即使 TX 锁定。必须隔离、授权；另有独立发送授权。"):QStringLiteral("默认监听：禁止物理发送。设备真正静默行为须实机验证。"));
    theme::setState(modeWarning_,requestedActive?"warning":"muted");
    start_->setText(requestedActive?QStringLiteral("确认连接台架"):QStringLiteral("确认连接监听"));
    theme::setRole(start_,requestedActive?"danger":"primary");refreshTheme();
    const QString armWhy=armBlocker();
    arm_->setEnabled(armWhy.isEmpty());disarm_->setEnabled(liveActive);theme::setRole(disarm_,armed||arming||controller_->txPending()>0?"danger":"tool");
    arm_->setToolTip(armWhy.isEmpty()?QStringLiteral("手动授权后续操作；不会自动发送。"):armWhy);
    QString armText=armed?QStringLiteral("物理 TX：已授权 · 仅本次会话"):arming?QStringLiteral("物理 TX：等待 SDK 授权确认"):QStringLiteral("物理 TX：锁定");
    if(liveActive&&!armed&&!arming)armText+=QStringLiteral(" · 主动连接仍可能参与总线");
    if(!armed&&controller_->txPending()>0)armText+=QStringLiteral(" · 已提交请求可能尚未结束");
    armStatus_->setText(armText);theme::setState(armStatus_,armed?"danger":arming?"warning":"muted");
    for(auto &ch:channels_)ch.fields->setEnabled(!busy&&ch.enabled->isChecked());
    const QString reason=connectionBlocker();start_->setEnabled(!busy&&reason.isEmpty());stop_->setEnabled(busy);
    if(busy){guard_->setText(QStringLiteral("连接期间参数已锁定；需要修改请先停止。"));theme::setState(guard_,"info");}
    else {guard_->setText(reason);theme::setState(guard_,"muted");}
    guard_->setVisible(busy||!reason.isEmpty());
    const auto s=controller_->state();
    QString issue=controller_->error();
    if(issue.contains(QStringLiteral("ZCAN_OpenDevice returned invalid handle")))
        issue=QStringLiteral("无法打开设备，请检查 USB 连接、设备索引、驱动及是否被其他程序占用。");
    if(!localError_.isEmpty())issue=localError_;
    state_->setText(issue.isEmpty()?stateText():issue);
    const QString rawIssue=localError_.isEmpty()?controller_->error():localDiagnostic_;
    state_->setToolTip(rawIssue.isEmpty()?QString():QStringLiteral("<qt>%1</qt>").arg(rawIssue.toHtmlEscaped().replace('\n',QStringLiteral("<br/>"))));
    theme::setState(state_,!issue.isEmpty()||s==CanRxState::Fault?"danger":s==CanRxState::Receiving?(liveActive?"warning":"success"):(s==CanRxState::Opening||s==CanRxState::Stopping)?"info":"muted");
    // A failed preflight belongs to this attempt, not the previous RX session.
    QString detail=localDiagnostic_.isEmpty()?controller_->detail():QString();
    if(!rawIssue.isEmpty())detail+=(detail.isEmpty()?QString():QStringLiteral("\n"))+rawIssue;
    detail_->setText(detail);
    theme::setState(detail_,!rawIssue.isEmpty()?"danger":"neutral");
    detail_->setVisible(!detail.isEmpty());
}
void CanDevicePanel::refreshCounters(){
    const auto c=controller_->counters();
    counterLabel_->setText(QStringLiteral("有效帧回读  %1\n入中心事件  %2\n未支持记录  %3    无效记录 %4\n邮箱丢弃    %5    中心拒收 %6\n未发布合计  %7（含不支持/无效）\n邮箱深度    %8    最高 %9\n物理 TX 待处理 %10\nSDK 接受 %11 · 未接受/取消/未知 %12\nSDK 接受不等于上总线、ACK 或送达")
        .arg(c.received).arg(c.published).arg(c.unsupported).arg(c.invalid).arg(c.mailboxDropped).arg(c.hubRejected).arg(c.totalDropped()).arg(c.mailboxDepth).arg(c.mailboxHighWater).arg(controller_->txPending()).arg(c.txAccepted).arg(c.txNotAccepted));
}
} // namespace rd::drivers
