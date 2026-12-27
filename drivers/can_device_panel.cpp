// SPDX-License-Identifier: MIT
#include "drivers/can_device_panel.h"
#include "drivers/can_rx_controller.h"
#include "core/engine.h"
#include "ui/theme.h"
#include <QCheckBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QJsonArray>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>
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
    build_=textLabel(QString(),this);build_->setObjectName("canBuildStatus");outer->addWidget(build_);
    auto *scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);outer->addWidget(scroll,1);
    auto *body=new QWidget(scroll);scroll->setWidget(body);
    auto *layout=new QVBoxLayout(body);layout->setContentsMargins(0,0,4,0);layout->setSpacing(8);
    auto *warning=textLabel(QStringLiteral("仅在已授权的隔离台架操作，不扫描、不自动连接或重连。默认 Listen-only；主动台架模式即使未授权发送，也可能参与总线 ACK/错误处理，不能当成被动监听。SDK 和实物行为待验证。"),body);
    theme::setState(warning,"warning");layout->addWidget(warning);
    configWidget_=new QWidget(body);auto *cfg=new QVBoxLayout(configWidget_);cfg->setContentsMargins(0,0,0,0);cfg->setSpacing(6);
    cfg->addWidget(heading(QStringLiteral("01  本地 SDK"),configWidget_));
    sdkPath_=new QLineEdit(configWidget_);sdkPath_->setObjectName("canSdkPath");sdkPath_->setPlaceholderText(QStringLiteral("绝对路径：官方 zlgcan.dll"));sdkPath_->setMaxLength(4096);sdkPath_->setClearButtonEnabled(true);
    browse_=new QPushButton(theme::icon("open"),QStringLiteral("选择 DLL"),configWidget_);browse_->setObjectName("canSdkBrowse");
    auto *sdkRow=new QHBoxLayout;sdkRow->addWidget(sdkPath_,1);sdkRow->addWidget(browse_);cfg->addLayout(sdkRow);
    auto *probeRow=new QHBoxLayout;probe_=new QPushButton(theme::icon("check"),QStringLiteral("文件检查"),configWidget_);probe_->setObjectName("canSdkProbe");probeRow->addWidget(probe_);probeRow->addStretch(1);cfg->addLayout(probeRow);
    probeStatus_=textLabel(QStringLiteral("尚未检查本地文件。检查不会加载 DLL、打开设备或发送数据。"),configWidget_);probeStatus_->setObjectName("canSdkStatus");probeStatus_->setTextInteractionFlags(Qt::TextSelectableByMouse);theme::setState(probeStatus_,"muted");cfg->addWidget(probeStatus_);
    auto *sdkHelp=new QLabel(QStringLiteral("DLL 需由操作者合法部署；软件不会复制或安装 SDK。<br>请自行取得 SDK：<a href=\"https://www.zlg.cn/index/video/detail/id/260.html\">官方二次开发说明 / 下载指引</a>"),configWidget_);
    sdkHelp->setTextFormat(Qt::RichText);sdkHelp->setWordWrap(true);QSizePolicy helpPolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);helpPolicy.setHeightForWidth(true);sdkHelp->setSizePolicy(helpPolicy);sdkHelp->setOpenExternalLinks(false);
    connect(sdkHelp,&QLabel::linkActivated,this,[](const QString &link){if(link==QStringLiteral("https://www.zlg.cn/index/video/detail/id/260.html"))QDesktopServices::openUrl(QUrl(link));});
    cfg->addWidget(sdkHelp);
    cfg->addWidget(heading(QStringLiteral("02  接口配置"),configWidget_));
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
        ch.arbitration=bitrates(ch.fields,{50000,100000,125000,250000,500000,800000,1000000},500000);
        ch.data=bitrates(ch.fields,{100000,125000,250000,500000,800000,1000000,2000000,4000000,5000000},2000000);
        ch.arbitration->setObjectName(QStringLiteral("canArb%1").arg(n));ch.data->setObjectName(QStringLiteral("canData%1").arg(n));
        ch.iso=new QComboBox(ch.fields);ch.iso->setObjectName(QStringLiteral("canIso%1").arg(n));ch.iso->addItem(QStringLiteral("ISO"),false);ch.iso->addItem(QStringLiteral("Non-ISO"),true);
        ch.termination=new QComboBox(ch.fields);ch.termination->setObjectName(QStringLiteral("canTermination%1").arg(n));
        for(auto value:{RxTermination::Preserve,RxTermination::Disable,RxTermination::Enable})ch.termination->addItem(terminationName(value),int(value));
        f->addRow(QStringLiteral("仲裁速率"),ch.arbitration);f->addRow(QStringLiteral("数据速率"),ch.data);f->addRow(QStringLiteral("FD 协议"),ch.iso);f->addRow(QStringLiteral("终端电阻"),ch.termination);cardLayout->addWidget(ch.fields);cfg->addWidget(card);
        connect(ch.enabled,&QCheckBox::toggled,this,&CanDevicePanel::configurationChanged);
        for(auto *box:{ch.arbitration,ch.data,ch.iso,ch.termination})connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,&CanDevicePanel::configurationChanged);
    }
    auto *termWarning=textLabel(QStringLiteral("默认保留终端电阻，不写入硬件配置。选择开/关将请求改变物理终端电阻；只有明确需要时才选择。"),configWidget_,"muted");cfg->addWidget(termWarning);
    layout->addWidget(configWidget_);
    layout->addWidget(heading(QStringLiteral("03  开启前检查"),body));
    guard_=textLabel(QString(),body);guard_->setObjectName("canStartGuard");layout->addWidget(guard_);
    layout->addWidget(heading(QStringLiteral("04  连接与采集状态"),body));
    detail_=textLabel(QStringLiteral("未连接设备。"),body);detail_->setObjectName("canStateDetail");layout->addWidget(detail_);
    counterLabel_=textLabel(QString(),body);counterLabel_->setObjectName("canCounters");theme::setRole(counterLabel_,"mono");layout->addWidget(counterLabel_);
    auto *loss=textLabel(QStringLiteral("软件丢弃和无效记录可见；硬件 FIFO、总线或驱动的丢失情况未获完整计数，不能据此宣称零丢帧。设备时标独立，不视作 PC 精确同步。"),body,"muted");layout->addWidget(loss);layout->addStretch(1);
    state_=textLabel(QString(),this);state_->setObjectName("canStateStatus");outer->addWidget(state_);
    auto *actions=new QHBoxLayout;start_=new QPushButton(theme::icon("connect"),QStringLiteral("确认连接 RX"),this);start_->setObjectName("canStart");theme::setRole(start_,"primary");stop_=new QPushButton(theme::icon("stop"),QStringLiteral("取消 / 停止"),this);stop_->setObjectName("canStop");theme::setRole(stop_,"danger");actions->addWidget(start_,1);actions->addWidget(stop_);outer->addLayout(actions);
    armStatus_=textLabel(QString(),this);armStatus_->setObjectName("canPhysicalArmStatus");outer->addWidget(armStatus_);
    auto *armActions=new QHBoxLayout;
    arm_=new QPushButton(theme::icon("unlock"),QStringLiteral("授权物理 TX"),this);arm_->setObjectName("canPhysicalArm");theme::setRole(arm_,"danger");
    disarm_=new QPushButton(theme::icon("lock"),QStringLiteral("锁定 / 停止 TX"),this);disarm_->setObjectName("canPhysicalDisarm");theme::setRole(disarm_,"tool");
    arm_->setToolTip(QStringLiteral("仅主动台架连接后手动授权；不会自动发送。"));
    disarm_->setToolTip(QStringLiteral("撤销物理发送授权并取消待处理请求；已交给 SDK 的请求无法保证撤回。"));
    armActions->addWidget(arm_,1);armActions->addWidget(disarm_);outer->addLayout(armActions);
    // A non-Windows build can inspect a local file, never use a real backend.
    buildOk_=platformSupportsRealCan()&&zlgBackendBuilt();
    build_->setText(zlgBackendBuildStatus()+(buildOk_?QStringLiteral("\nWindows x64 实机接入仍需隔离验证。"):QStringLiteral("\n本构建不能打开真实 CAN；仅支持只读文件检查。")));
    theme::setState(build_,buildOk_?"info":"muted");
    connect(sdkPath_,&QLineEdit::textChanged,this,&CanDevicePanel::invalidateProbe);
    connect(browse_,&QPushButton::clicked,this,[this]{
        if(isBusy())return;
        const QString f=QFileDialog::getOpenFileName(this,QStringLiteral("选择本地合法 ZLG SDK DLL"),QString(),QStringLiteral("ZLG DLL (zlgcan.dll *.dll);;全部文件 (*)"));
        if(!f.isEmpty())sdkPath_->setText(f);
    });
    connect(probe_,&QPushButton::clicked,this,&CanDevicePanel::checkSdk);connect(start_,&QPushButton::clicked,this,&CanDevicePanel::startReceive);connect(stop_,&QPushButton::clicked,this,&CanDevicePanel::requestStop);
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
    localError_.clear();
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
    struct Setting {bool enabled=false;int arbitration=500000,data=2000000;bool nonIso=false;};
    std::array<Setting,2> values;
    values[0].enabled=true;
    const auto exactInt=[](const QJsonValue &v,int low,int high,int *dest){
        if(!v.isDouble())return false;
        const double n=v.toDouble();
        if(!std::isfinite(n)||n<low||n>high||n!=int(n))return false;
        *dest=int(n);return true;
    };
    if(!json.isEmpty()){
        int version=0;
        const auto entries=json.value("channels").toArray();
        if(!exactInt(json.value("schema"),1,1,&version)||!json.value("channels").isArray()||entries.size()!=2)
            return reject(QStringLiteral("CAN 工作区配置版本或通道数无效。"));
        bool seen[2]={false,false};
        for(const auto &value:entries){
            const auto entry=value.toObject();
            int n=-1,arb=0,data=0;
            if(!value.isObject()||!exactInt(entry.value("index"),0,1,&n)||seen[n]||
               !entry.value("enabled").isBool()||!entry.value("nonIso").isBool()||
               !exactInt(entry.value("arbitrationBps"),50000,1000000,&arb)||
               !exactInt(entry.value("dataBps"),100000,5000000,&data)||
               channels_[n].arbitration->findData(quint32(arb))<0||
               channels_[n].data->findData(quint32(data))<0)
                return reject(QStringLiteral("CAN 工作区配置含重复通道或不支持的位速率/协议。"));
            seen[n]=true;
            values[n]={entry.value("enabled").toBool(),arb,data,entry.value("nonIso").toBool()};
        }
    }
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
    // Explicit file check remains required after restored configuration.
    invalidateProbe();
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
    QString blocker=armBlocker();if(!blocker.isEmpty()){localError_=blocker;refresh();return false;}
    const quint64 generation=sessionGeneration_;
    const QString details=QStringLiteral("本会话将允许后续由操作者明确触发的物理 CAN 发送请求。本次授权本身不会发送，也不会启动任何任务。\n\n%1\n\nSDK 接受不代表已上总线、被 ACK 或送达。确认仅在隔离、授权、可安全发送的台架授权物理 TX？").arg(configSummary(activeConfig_));
    if(QMessageBox::warning(this,QStringLiteral("授权真实 CAN TX（本次会话）"),details,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return false;
    if(generation!=sessionGeneration_){localError_=QStringLiteral("连接或配置已改变，请重新确认发送授权。");refresh();return false;}
    blocker=armBlocker();if(!blocker.isEmpty()){localError_=blocker;refresh();return false;}
    armRequested_=true;localError_.clear();QString error;
    const bool accepted=controller_->setTxArmed(true,&error);
    if(!accepted){armRequested_=false;localError_=error.isEmpty()?QStringLiteral("物理发送授权请求被拒绝。"):error;}
    refresh();emit stateChanged();return accepted;
}
void CanDevicePanel::disarmPhysicalTx(){
    ++sessionGeneration_;armRequested_=false;localError_.clear();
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
    ++sessionGeneration_;armRequested_=false;localError_.clear();
    if(hub_&&hub_->externalCanActive())hub_->setExternalCanTxAuthorized(false);
    if(controller_){controller_->stopTx();if(busy)controller_->requestStop();}
    if(!busy){activeConfig_=CanRxConfig{};resetSelectedMode();}
    refresh();emit stateChanged();
}
void CanDevicePanel::configurationChanged(){
    // Programmatic edits and project restore cannot leave a physical session
    // armed against changed settings. A real session must explicitly reconnect.
    ++sessionGeneration_;localError_.clear();
    if(workspaceManaged_&&workspaceDeviceIndex_>=0&&index_->value()!=workspaceDeviceIndex_){
        // Programmatic edits cannot defeat the locked workspace index.
        QSignalBlocker b(index_);index_->setValue(workspaceDeviceIndex_);
    }
    if(isBusy()||armRequested_){resetSafetyState();return;}
    refresh();
}
void CanDevicePanel::refreshTheme(){
    if(browse_)browse_->setIcon(theme::icon("open"));
    if(probe_)probe_->setIcon(theme::icon("check"));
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
    CanRxConfig config;config.sdkLibraryPath=sdkPath_->text().trimmed();config.deviceIndex=unsigned(index_->value());config.mode=CanBusMode(mode_->currentData().toInt());
    for(int n=0;n<2;++n){
        const auto &ch=channels_[n];if(!ch.enabled->isChecked())continue;
        CanRxChannelConfig c;c.index=n;c.arbitrationBps=ch.arbitration->currentData().toUInt();c.dataBps=ch.data->currentData().toUInt();c.nonIso=ch.iso->currentData().toBool();c.termination=RxTermination(ch.termination->currentData().toInt());config.channels.append(c);
    }
    return config;
}
QString CanDevicePanel::connectionBlocker()const{
    if(workspaceManaged_&&(workspaceDeviceIndex_<0||index_->value()!=workspaceDeviceIndex_))
        return QStringLiteral("请先在工作区添加并选择 ZLG 200U 设备。");
    if(!buildOk_)return QStringLiteral("仅 Windows x64 且已构建官方 SDK 适配才可真实连接。");
    if(!hub_)return QStringLiteral("中心接收服务不可用。");
    if(isBusy())return QStringLiteral("连接流程已在进行，不能重复连接。");
    if(hub_->isMockRunning())return QStringLiteral("请先停止 Mock 采集。");
    if(hub_->recording())return QStringLiteral("请先结束当前录制。");
    if(hub_->replayMode())return QStringLiteral("请先退出离线回放。");
    if(hub_->externalCanActive())return QStringLiteral("已有真实 CAN 接收源，禁止重复开启。");
    if(hub_->txArmed())return QStringLiteral("请先恢复 TX 锁定状态。");
    const auto config=configuration();
    if(!probeOk_||probePath_!=config.sdkLibraryPath)return QStringLiteral("请先选择并检查本地 SDK 文件。");
    const QString sdkDir=QFileInfo(config.sdkLibraryPath).canonicalPath();
    const QString appDir=QDir(QCoreApplication::applicationDirPath()).canonicalPath();
    if(sdkDir.isEmpty()||appDir.isEmpty()||QDir::cleanPath(sdkDir).compare(QDir::cleanPath(appDir),Qt::CaseInsensitive)!=0)
        return QStringLiteral("真实连接要求合法 SDK 与执行程序位于同一目录；面板不会复制或安装 DLL。");
    QString error;if(!validateCanRxConfig(config,&error))return error.isEmpty()?QStringLiteral("接口配置不满足要求。"):error;
    return {};
}
void CanDevicePanel::invalidateProbe(){
    ++sessionGeneration_;
    if(isBusy()||armRequested_)resetSafetyState();
    probeOk_=false;probePath_.clear();probeDetail_.clear();localError_.clear();
    probeStatus_->setToolTip(QString());probeStatus_->setText(QStringLiteral("路径已变更，请重新执行只读文件检查。"));theme::setState(probeStatus_,"muted");refresh();
}
void CanDevicePanel::checkSdk(){
    if(isBusy())return;
    probeOk_=false;probePath_.clear();probeDetail_.clear();localError_.clear();
    const QString path=sdkPath_->text().trimmed();
    if(path.isEmpty()||!QFileInfo(path).isAbsolute()){
        probeStatus_->setText(QStringLiteral("请选择本地官方 DLL 的绝对路径。"));theme::setState(probeStatus_,"danger");refresh();return;
    }
    QString detail,error;const bool ok=inspectZlgSdk(path,&detail,&error);
    probeOk_=ok;probePath_=ok?path:QString();probeDetail_=detail;
    QString msg=ok?QStringLiteral("只读文件检查通过（未加载；不代表真实 SDK/硬件已验收）"):QStringLiteral("只读文件检查未通过");
    if(!detail.isEmpty())msg+=QStringLiteral("\n")+detail;
    if(!error.isEmpty())msg+=QStringLiteral("\n")+error;
    // Show the selected file's SHA-256 for local review only, not as a new trust claim.
    QFile file(path);if(QFileInfo(path).isFile()&&QFileInfo(path).size()>0&&QFileInfo(path).size()<=64*1024*1024&&file.open(QIODevice::ReadOnly)){
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if(hash.addData(&file))msg+=QStringLiteral("\nDLL SHA-256: %1").arg(QString::fromLatin1(hash.result().toHex()));
    }
    probeStatus_->setText(msg);probeStatus_->setToolTip(msg);theme::setState(probeStatus_,ok?"success":"danger");refresh();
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
    QString reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    // Repeat the read-only file check immediately before confirmation. The backend
    // must independently enforce the same checks before library load.
    checkSdk();reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    const CanRxConfig config=configuration();const quint64 generation=sessionGeneration_;
    if(QMessageBox::warning(this,config.mode==CanBusMode::ActiveBench?QStringLiteral("确认隔离主动台架（不会授权发送）"):QStringLiteral("确认真实 CAN 监听"),configSummary(config),
        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    if(generation!=sessionGeneration_){localError_=QStringLiteral("连接配置已改变，请重新确认。");refresh();return;}
    reason=connectionBlocker();if(!reason.isEmpty()){localError_=reason;refresh();return;}
    // Connection and TX authorization are independent. Never inherit any arm.
    ++sessionGeneration_;armRequested_=false;controller_->stopTx();activeConfig_=config;
    localError_.clear();QString error;if(!controller_->start(config,&error)){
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
    probe_->setEnabled(!busy&&!sdkPath_->text().trimmed().isEmpty());browse_->setEnabled(!busy);
    const QString reason=connectionBlocker();start_->setEnabled(!busy&&reason.isEmpty());stop_->setEnabled(busy);
    if(busy){guard_->setText(QStringLiteral("连接期间参数已锁定；需要修改请先停止。"));theme::setState(guard_,"info");}
    else {guard_->setText(reason.isEmpty()?QStringLiteral("文件与配置检查通过。必须手动确认真实连接。"):reason);theme::setState(guard_,reason.isEmpty()?"success":"muted");}
    state_->setText(stateText());
    const auto s=controller_->state();
    theme::setState(state_,s==CanRxState::Receiving?(liveActive?"warning":"success"):s==CanRxState::Fault?"danger":(s==CanRxState::Opening||s==CanRxState::Stopping)?"info":"muted");
    QString detail=controller_->detail();
    if(!controller_->error().isEmpty())detail+=(detail.isEmpty()?QString():QStringLiteral("\n"))+controller_->error();
    if(!localError_.isEmpty())detail+=(detail.isEmpty()?QString():QStringLiteral("\n"))+localError_;
    if(detail.isEmpty())detail=QStringLiteral("未连接设备。");
    detail_->setText(detail);theme::setState(detail_,(s==CanRxState::Fault||!localError_.isEmpty())?"danger":"neutral");
}
void CanDevicePanel::refreshCounters(){
    const auto c=controller_->counters();
    counterLabel_->setText(QStringLiteral("有效帧回读  %1\n入中心事件  %2\n未支持记录  %3    无效记录 %4\n邮箱丢弃    %5    中心拒收 %6\n未发布合计  %7（含不支持/无效）\n邮箱深度    %8    最高 %9\n物理 TX 待处理 %10\nSDK 接受 %11 · 未接受/取消/未知 %12\nSDK 接受不等于上总线、ACK 或送达")
        .arg(c.received).arg(c.published).arg(c.unsupported).arg(c.invalid).arg(c.mailboxDropped).arg(c.hubRejected).arg(c.totalDropped()).arg(c.mailboxDepth).arg(c.mailboxHighWater).arg(controller_->txPending()).arg(c.txAccepted).arg(c.txNotAccepted));
}
} // namespace rd::drivers
