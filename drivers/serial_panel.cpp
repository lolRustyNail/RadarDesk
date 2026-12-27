// SPDX-License-Identifier: MIT
#include "drivers/serial_panel.h"
#include "core/engine.h"
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QComboBox>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QMessageBox>
#include <QTextDocument>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <QSignalBlocker>
#include <QRegularExpression>
#include <cmath>
namespace rd::drivers {
SerialPanel::SerialPanel(rd::EventHub *h, QWidget *parent) : QWidget(parent), hub_(h) {
    setObjectName("realSerialReceiver");
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(7, 7, 7, 7);
    auto *warning = new QLabel(QStringLiteral(
        "真实串口 · 默认 RX-only。打开端口可能由 OS/驱动改变 RTS/DTR 并复位目标；仅在隔离台架操作。"
        "最多 8 路，无扫描/自动连接/重连。发送须逐端口显式开放后再解锁；无流控。"));
    warning->setWordWrap(true);
    warning->setProperty("rdRole", "pill");
    warning->setProperty("rdState", "warning");
    l->addWidget(warning);
    auto *f = new QFormLayout;
    port_ = new QLineEdit;
    port_->setObjectName("serialPortName");
    port_->setPlaceholderText("COM3 / /dev/ttyUSB0");
    port_->setMaxLength(120);
    baud_ = new QSpinBox;
    baud_->setRange(300, 4000000);
    baud_->setValue(115200);
    bits_ = new QComboBox;
    bits_->addItems({"5", "6", "7", "8"});
    bits_->setCurrentText("8");
    parity_ = new QComboBox;
    parity_->addItems({"N", "E", "O"});
    stop_ = new QComboBox;
    stop_->addItems({"1", "2"});
    f->addRow(QStringLiteral("明确指定端口"), port_);
    f->addRow(QStringLiteral("波特率"), baud_);
    auto *params = new QWidget;
    auto *p = new QHBoxLayout(params);
    p->setContentsMargins(0, 0, 0, 0);
    p->addWidget(bits_);
    p->addWidget(parity_);
    p->addWidget(stop_);
    f->addRow(QStringLiteral("数据位 / 校验 / 停止位"), params);
    allowTx_ = new QCheckBox(QStringLiteral("本次打开允许 TX（仍需单独解锁）"));
    allowTx_->setObjectName("serialAllowTx");
    allowTx_->setChecked(false);
    f->addRow(QStringLiteral("打开模式"), allowTx_);
    l->addLayout(f);
    auto *bar = new QHBoxLayout;
    open_ = new QPushButton(QStringLiteral("确认新增端口"));
    open_->setObjectName("serialOpen");
    close_ = new QPushButton(QStringLiteral("断开所选"));
    closeAll_ = new QPushButton(QStringLiteral("全部断开"));
    bar->addWidget(open_);
    bar->addWidget(close_);
    bar->addWidget(closeAll_);
    bar->addStretch();
    l->addLayout(bar);
    status_ = new QLabel;
    status_->setWordWrap(true);
    l->addWidget(status_);
    table_ = new QTableWidget(0, 6);
    table_->setObjectName("serialSources");
    table_->setHorizontalHeaderLabels({QStringLiteral("独立来源"), QStringLiteral("参数"),
                                       QStringLiteral("代次"), QStringLiteral("RX 字节"),
                                       QStringLiteral("TX 确认字节"), QStringLiteral("状态")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    table_->setMinimumHeight(130);
    l->addWidget(table_, 1);
    auto *txBar = new QHBoxLayout;
    armTx_ = new QPushButton(QStringLiteral("解锁所选 TX"));
    armTx_->setObjectName("serialArmTx");
    stopTx_ = new QPushButton(QStringLiteral("停止所选 TX"));
    stopTx_->setObjectName("serialStopTx");
    txBar->addWidget(armTx_);
    txBar->addWidget(stopTx_);
    txBar->addStretch();
    l->addLayout(txBar);
    auto *compose = new QHBoxLayout;
    txFormat_ = new QComboBox;
    txFormat_->setObjectName("serialTxFormat");
    txFormat_->addItems({QStringLiteral("UTF-8"), QStringLiteral("HEX")});
    txSuffix_ = new QComboBox;
    txSuffix_->setObjectName("serialTxSuffix");
    txSuffix_->addItem(QStringLiteral("无后缀"), QByteArray());
    txSuffix_->addItem(QStringLiteral("LF"), QByteArray("\n"));
    txSuffix_->addItem(QStringLiteral("CRLF"), QByteArray("\r\n"));
    txInput_ = new QLineEdit;
    txInput_->setObjectName("serialTxInput");
    txInput_->setMaxLength(196608);
    txInput_->setPlaceholderText(QStringLiteral("文本或 HEX；发送前显示字节数"));
    sendTx_ = new QPushButton(QStringLiteral("发送一次"));
    sendTx_->setObjectName("serialSendTx");
    compose->addWidget(txFormat_);
    compose->addWidget(txSuffix_);
    compose->addWidget(txInput_, 1);
    compose->addWidget(sendTx_);
    l->addLayout(compose);
    txStatus_ = new QLabel;
    txStatus_->setObjectName("serialTxStatus");
    txStatus_->setWordWrap(true);
    l->addWidget(txStatus_);
    preview_ = new QPlainTextEdit;
    preview_->setReadOnly(true);
    preview_->document()->setMaximumBlockCount(128);
    preview_->setPlaceholderText(QStringLiteral("近期 RX / TX驱动确认 HEX · 中心保留原始事件，TX确认不代表总线送达"));
    l->addWidget(preview_, 1);
    connect(baud_, &QSpinBox::valueChanged, this, [this]{storeFormDraft();});
    for(auto *field:{bits_,parity_,stop_})
        connect(field,&QComboBox::currentIndexChanged,this,[this]{storeFormDraft();});
    connect(open_, &QPushButton::clicked, this, &SerialPanel::openPort);
    connect(close_, &QPushButton::clicked, this, [this] { closeSource(selectedSource()); });
    connect(closeAll_, &QPushButton::clicked, this, &SerialPanel::closePort);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (workspaceManaged_) {
            auto *item = table_->item(table_->currentRow(), 0);
            if (item && workspaceSources_.contains(item->text()) && item->text()!=workspaceSelection_) {
                selectWorkspaceSource(item->text());
                return;
            }
        }
        close_->setEnabled(registry_.activeSources().contains(selectedSource()));
        refreshTxControls();
    });
    connect(armTx_, &QPushButton::clicked, this, &SerialPanel::armSelectedTx);
    connect(stopTx_, &QPushButton::clicked, this, [this] { registry_.stopTx(selectedSource()); });
    connect(sendTx_, &QPushButton::clicked, this, &SerialPanel::sendSelectedTx);
    connect(txInput_, &QLineEdit::textChanged, this, &SerialPanel::refreshTxControls);
    connect(txFormat_, &QComboBox::currentIndexChanged, this, &SerialPanel::refreshTxControls);
    connect(txSuffix_, &QComboBox::currentIndexChanged, this, &SerialPanel::refreshTxControls);
    connect(&registry_, &SerialRegistry::stateChanged, this, [this](const QString &source, bool opened) {
        auto &row = rows_[source];
        if (opened) {
            if (!hub_ || hub_->replayMode() || !workspaceAllows(source) ||
                !hub_->beginExternalSerial(source, registry_.txStatus(source).capable)) {
                row.status = QStringLiteral("中心注册失败");
                lastMessage_ = source + QStringLiteral(" 注册失败，已关闭");
                registry_.close(source);
                return;
            }
            registered_.insert(source);
            row.generation = registry_.generation(source);
            row.bytes = 0;
            row.tx = registry_.txStatus(source);
            row.status = row.tx.capable ? QStringLiteral("RX / TX 锁定") : QStringLiteral("REAL RX-only");
        } else {
            if (registered_.remove(source) && hub_)
                hub_->endExternalSerial(source);
            if (!row.status.startsWith(QStringLiteral("异常")) &&
                !row.status.startsWith(QStringLiteral("中心")) &&
                !row.status.startsWith(QStringLiteral("打开失败")))
                row.status = QStringLiteral("已关闭");
        }
        refresh();
        emit stateChanged();
    });
    connect(&registry_, &SerialRegistry::fault, this, [this](const QString &source, const QString &error) {
        rows_[source].status = QStringLiteral("异常：") + error;
        lastMessage_ = source + QStringLiteral(" 异常已关闭：") + error;
        refresh();
    });
    connect(&registry_, &SerialRegistry::txStateChanged, this, [this](const QString &source) {
        auto &row = rows_[source];
        const auto old = row.tx;
        row.tx = registry_.txStatus(source);
        refreshTxControls();
        if (old.armed != row.tx.armed || old.capable != row.tx.capable ||
            bool(old.pendingBytes || old.inFlightBytes) != bool(row.tx.pendingBytes || row.tx.inFlightBytes))
            emit stateChanged();
    });
    connect(&registry_, &SerialRegistry::txNotice, this, [this](const QString &source, const QString &message) {
        lastMessage_ = source + QStringLiteral(" · ") + message;
        refresh();
    });
    connect(&registry_, &SerialRegistry::txWritten, this, [this](const QString &source, const QByteArray &bytes) {
        QString error;
        if (!hub_ || hub_->replayMode() || !registered_.contains(source) ||
            !hub_->injectExternalSerialTx(source, bytes, &error)) {
            lastMessage_ = source + QStringLiteral(" TX驱动确认无法录入中心，已停止：") + error;
            registry_.close(source);
            refresh();
            return;
        }
        const auto status = registry_.txStatus(source);
        lastMessage_ = source + QStringLiteral(" · %1 字节获驱动写入确认，累计 %2B（不代表设备收到）")
                                    .arg(bytes.size()).arg(status.bytesWritten);
        if(!workspaceManaged_)
            preview_->appendPlainText(source + QStringLiteral(" TX确认 | ") +
                                  QString::fromLatin1(bytes.left(256).toHex(' ').toUpper()) +
                                  (bytes.size() > 256 ? QStringLiteral(" …（预览截断）") : QString()));
    });
    connect(&registry_, &SerialRegistry::received, this, [this](const QString &source, const QByteArray &b) {
        if (!hub_ || hub_->replayMode() || !registered_.contains(source) || !workspaceAllows(source)) {
            registry_.close(source);
            return;
        }
        QString error;
        if (!hub_->injectExternalSerial(source, b, &error)) {
            rows_[source].status = QStringLiteral("中心拒收：") + error;
            lastMessage_ = source + QStringLiteral(" 已关闭：") + error;
            registry_.close(source);
            return;
        }
        rows_[source].bytes = registry_.bytesReceived(source);
        if(!workspaceManaged_)
            preview_->appendPlainText(source + " RX | " + QString::fromLatin1(b.left(256).toHex(' ').toUpper()) +
                                  (b.size() > 256 ? QStringLiteral(" …（预览截断）") : QString()));
    });
    connect(hub_.data(), &EventHub::stateChanged, this, [this] {
        if (!hub_ || hub_->replayMode())
            closePort();
        refresh();
    });
    auto *ticker = new QTimer(this);
    connect(ticker, &QTimer::timeout, this, &SerialPanel::refresh);
    ticker->start(250);
    refresh();
}
SerialPanel::~SerialPanel() {
    disconnect(&registry_, nullptr, this, nullptr);
    registry_.closeAll();
    if (hub_)
        for (const auto &source : registered_)
            hub_->endExternalSerial(source);
    registered_.clear();
}
QString SerialPanel::selectedSource() const {
    if(workspaceManaged_)return workspaceSelection_;
    auto *item = table_->item(table_->currentRow(), 0);
    return item ? item->text() : QString();
}
bool SerialPanel::workspaceAllows(const QString &source) const {
    return !workspaceManaged_ || workspaceSources_.contains(source);
}
void SerialPanel::setWorkspaceSources(const QStringList &canonicalSources) {
    QSet<QString> next;
    // Only stable syntactic IDs are retained; actual local port canonicality
    // is checked by SerialRegistry at explicit open. A Windows profile can
    // remain configured on Linux without claiming it is available there.
    static const QRegularExpression com(QStringLiteral("^SERIAL:COM[1-9][0-9]{0,4}$"));
    for (const auto &source : canonicalSources) {
        bool control=false;
        for(const QChar c:source)if(c.category()==QChar::Other_Control){control=true;break;}
        if(source.size()>127||source!=source.trimmed()||control)continue;
        const bool localPath=source.startsWith(QStringLiteral("SERIAL:/dev/"))&&
                             source.size()>12&&!source.contains(QStringLiteral("/../"))&&
                             !source.endsWith(QStringLiteral("/.."))&&!source.contains(QStringLiteral("/./"))&&
                             !source.endsWith(QStringLiteral("/."))&&!source.contains(QStringLiteral("//"));
        if(com.match(source).hasMatch()||localPath)next.insert(source);
        if(next.size()>=256)break;
    }
    if(workspaceManaged_&&workspaceSources_==next)return;
    const bool first=!workspaceManaged_;
    workspaceManaged_=true;workspaceSources_=next;++workspaceRevision_;
    if(first){
        // Do not silently adopt an unmanaged connection into a new
        // configured identity. Explicit reconnect is required.
        registry_.stopAllTx();
        registry_.closeAll();
        preview_->clear();preview_->hide();txInput_->clear();txInput_->hide();
        txFormat_->hide();txSuffix_->hide();sendTx_->hide();
        port_->setReadOnly(true);port_->setPlaceholderText(QStringLiteral("在设备管理器选择端口"));
        open_->setText(QStringLiteral("确认连接"));
    }
    if(!workspaceSources_.contains(workspaceSelection_)){
        workspaceSelection_.clear();port_->clear();setFormDraft(SerialRxConfig{});
        QSignalBlocker blocker(table_);table_->clearSelection();table_->setCurrentCell(-1,-1);
    }
    // Removed profiles cannot continue physical reception or queued TX.
    // Already driver-submitted bytes may complete before close; never retry.
    for(const auto &source:registry_.activeSources()){
        if(!workspaceSources_.contains(source)){
            registry_.stopTx(source);
            registry_.close(source);
        }
    }
    for(auto it=workspaceDrafts_.begin();it!=workspaceDrafts_.end();){
        if(!workspaceSources_.contains(it.key()))it=workspaceDrafts_.erase(it);
        else ++it;
    }
    for(auto it=rows_.begin();it!=rows_.end();){
        if(!workspaceSources_.contains(it.key())&&!registry_.activeSources().contains(it.key()))
            it=rows_.erase(it);
        else ++it;
    }
    refresh();emit stateChanged();
}
bool SerialPanel::selectWorkspaceSource(const QString &source) {
    if(!workspaceManaged_||!workspaceSources_.contains(source))return false;
    if(workspaceSelection_!=source){
        storeFormDraft();
        workspaceSelection_=source;++workspaceRevision_;
        setFormDraft(workspaceDrafts_.value(source));
    }
    port_->setText(source.mid(7)); // "SERIAL:" is not part of the physical port name.
    {
        QSignalBlocker blocker(table_);
        table_->clearSelection();table_->setCurrentCell(-1,-1);
        for(int i=0;i<table_->rowCount();++i){
            auto *item=table_->item(i,0);
            if(item&&item->text()==source){table_->selectRow(i);break;}
        }
    }
    refresh();
    return true;
}
SerialRxConfig SerialPanel::formDraft() const {
    SerialRxConfig draft;
    draft.baud=baud_->value();
    draft.dataBits=bits_->currentText().toInt();
    draft.parity=parity_->currentText().at(0);
    draft.stopBits=stop_->currentText().toInt();
    // Port identity and physical TX opt-in never belong to the persisted draft.
    draft.allowTx=false;
    return draft;
}
void SerialPanel::setFormDraft(const SerialRxConfig &draft){
    QSignalBlocker baudBlock(baud_),bitsBlock(bits_),parityBlock(parity_),stopBlock(stop_),txBlock(allowTx_);
    baud_->setValue(draft.baud);
    bits_->setCurrentText(QString::number(draft.dataBits));
    parity_->setCurrentText(QString(draft.parity));
    stop_->setCurrentText(QString::number(draft.stopBits));
    allowTx_->setChecked(false);
}
void SerialPanel::storeFormDraft(){
    if(!workspaceManaged_||!workspaceSources_.contains(workspaceSelection_))return;
    if(registry_.activeSources().contains(workspaceSelection_)){
        // Even a programmatic edit of disabled fields cannot leave a stale
        // draft that gets saved or reused after disconnect.
        setFormDraft(workspaceDrafts_.value(workspaceSelection_));
        return;
    }
    workspaceDrafts_.insert(workspaceSelection_,formDraft());
    ++workspaceRevision_;
}
QJsonObject SerialPanel::workspaceConfig(const QString &source) const {
    if(!workspaceManaged_||!workspaceSources_.contains(source))return {};
    const auto draft=workspaceDrafts_.value(source);
    return QJsonObject{{"schema",1},{"baud",draft.baud},{"dataBits",draft.dataBits},
                       {"parity",QString(draft.parity)},{"stopBits",draft.stopBits}};
}
bool SerialPanel::applyWorkspaceConfig(const QString &source,const QJsonObject &json,QString *error){
    if(error)error->clear();
    auto reject=[&](const QString &why){if(error)*error=why;return false;};
    if(!workspaceManaged_||!workspaceSources_.contains(source))
        return reject(QStringLiteral("UART 参数必须隶属于已添加的工作区来源。"));
    if(registry_.activeSources().contains(source))
        return reject(QStringLiteral("请先断开该真实 UART，再恢复工作区参数。"));
    SerialRxConfig draft;
    const auto exactInt=[](const QJsonValue &v,int low,int high,int *dest){
        if(!v.isDouble())return false;
        const double n=v.toDouble();
        if(!std::isfinite(n)||n<low||n>high||n!=int(n))return false;
        *dest=int(n);return true;
    };
    if(!json.isEmpty()){
        int version=0;
        const auto parity=json.value("parity").toString();
        if(!exactInt(json.value("schema"),1,1,&version)||
           !exactInt(json.value("baud"),300,4000000,&draft.baud)||
           !exactInt(json.value("dataBits"),5,8,&draft.dataBits)||
           !exactInt(json.value("stopBits"),1,2,&draft.stopBits)||
           !json.value("parity").isString()||(parity!="N"&&parity!="E"&&parity!="O"))
            return reject(QStringLiteral("UART 工作区参数版本、波特率、数据位、校验或停止位无效。"));
        draft.parity=parity.at(0);
    }
    draft.allowTx=false;
    workspaceDrafts_.insert(source,draft);
    ++workspaceRevision_;
    if(source==workspaceSelection_)setFormDraft(draft);
    refresh();
    return true;
}
quint64 SerialPanel::sourceGeneration(const QString &source) const {
    return workspaceAllows(source)?registry_.generation(source):0;
}
SerialTxStatus SerialPanel::sourceTxStatus(const QString &source) const {
    return workspaceAllows(source)?registry_.txStatus(source):SerialTxStatus{};
}
bool SerialPanel::sendWorkspaceBytes(const QString &source, quint64 generation, const QByteArray &bytes,
                                    QString *error) {
    if(error)error->clear();
    auto reject=[&](const QString &why){if(error)*error=why;return false;};
    if(!workspaceManaged_||!workspaceAllows(source))
        return reject(QStringLiteral("UART 发送必须绑定已添加的工作区端口。"));
    if(!hub_||hub_->replayMode())
        return reject(QStringLiteral("回放或中心不可用：禁止真实 UART TX。"));
    if(!generation||!registered_.contains(source)||registry_.generation(source)!=generation)
        return reject(QStringLiteral("UART 连接已变化或未连接；请重新确认。"));
    const auto tx=registry_.txStatus(source);
    if(!tx.capable||!tx.armed)
        return reject(QStringLiteral("所选真实 UART 尚未显式授权发送。"));
    if(!registry_.enqueueTx(source,bytes,error))return false;
    lastMessage_=source+QStringLiteral(" · %1 字节已排队，等待驱动确认").arg(bytes.size());
    refresh();
    return true;
}
void SerialPanel::closeSource(const QString &source) {
    registry_.close(source);
    refresh();
}
void SerialPanel::closePort() {
    registry_.closeAll();
    refresh();
}
void SerialPanel::openPort() {
    if (!hub_ || hub_->replayMode() || activeSources().size() >= 8)
        return;
    SerialRxConfig c;
    c.port = port_->text().trimmed();
    c.baud = baud_->value();
    c.dataBits = bits_->currentText().toInt();
    c.parity = parity_->currentText().at(0);
    c.stopBits = stop_->currentText().toInt();
    c.allowTx = allowTx_->isChecked();
    const QString source = SerialRegistry::sourceForPort(c.port);
    const auto workspaceRevision=workspaceRevision_;
    if(workspaceManaged_&&(source.isEmpty()||!workspaceAllows(source)||source!=workspaceSelection_)){
        lastMessage_=QStringLiteral("请先在工作区添加并选择该有效本地串口。");refresh();return;
    }
    if (source.isEmpty()) {
        lastMessage_ = QStringLiteral("请提供有效的本地 COM 或 /dev 端口，不扫描设备。");
        refresh();
        return;
    }
    if (activeSources().contains(source)) {
        lastMessage_ = source + QStringLiteral(" 已连接，禁止重复打开");
        refresh();
        return;
    }
    if (QMessageBox::question(
            this, c.allowTx ? QStringLiteral("真实串口 RX/TX 能力") : QStringLiteral("真实串口 RX-only"),
            QStringLiteral("打开 %1 可能改变 RTS/DTR 并复位设备。确认台架隔离安全、端口正确。%2")
                .arg(source, c.allowTx ? QStringLiteral("此连接允许后续单独解锁真实 TX；打开不会发送。")
                                     : QStringLiteral("仅接收，不会发送。")),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    allowTx_->setChecked(false); // Each new open requires fresh explicit opt-in.
    if (!hub_ || hub_->replayMode() || activeSources().size()>=8 || activeSources().contains(source))
        return;
    if(workspaceManaged_&&(workspaceRevision_!=workspaceRevision||!workspaceAllows(source)||
                          source!=workspaceSelection_||SerialRegistry::sourceForPort(port_->text())!=source)){
        lastMessage_=QStringLiteral("确认期间端口或工作区配置已改变，请重新连接。");refresh();return;
    }
    if(workspaceManaged_){
        auto draft=c;draft.port.clear();draft.allowTx=false;
        workspaceDrafts_.insert(source,draft);
    }
    // Keep recent rows bounded independently of the live port registry.
    if (!rows_.contains(source) && rows_.size() >= 16) {
        const auto active = activeSources();
        for (const auto &key : rows_.keys())
            if (!active.contains(key)) {
                rows_.remove(key);
                break;
            }
    }
    auto &row = rows_[source];
    row = {0, 0, QStringLiteral("准备打开"),
           QStringLiteral("%1 · %2%3%4").arg(c.baud).arg(c.dataBits).arg(c.parity).arg(c.stopBits), {}};
    lastMessage_.clear();
    QString error;
    if (!registry_.open(c, &error)) {
        if (row.status == QStringLiteral("准备打开"))
            row.status = QStringLiteral("打开失败：") + error;
        lastMessage_ = source + " · " + row.status;
    }
    refresh();
    for (int i = 0; i < table_->rowCount(); ++i)
        if (table_->item(i, 0) && table_->item(i, 0)->text() == source) {
            table_->selectRow(i);
            break;
        }
    refreshTxControls();
}
void SerialPanel::stopAllSerialTx() {
    registry_.stopAllTx();
    refresh();
}
bool SerialPanel::anyTxArmed() const {
    for (const auto &source : activeSources())
        if (registry_.txStatus(source).armed)
            return true;
    return false;
}
bool SerialPanel::hasPendingSerialTx() const {
    for (const auto &source : activeSources()) {
        const auto status = registry_.txStatus(source);
        if (status.pendingBytes || status.inFlightBytes)
            return true;
    }
    return false;
}
void SerialPanel::armSelectedTx() {
    const QString source = selectedSource();
    const auto current = registry_.txStatus(source);
    const auto generation = registry_.generation(source);
    const auto workspaceRevision=workspaceRevision_;
    if (!hub_ || hub_->replayMode() || !workspaceAllows(source) || !generation || !current.capable || current.armed)
        return;
    if (QMessageBox::question(this, QStringLiteral("解锁真实串口 TX"),
                             QStringLiteral("对 %1 解锁真实发送。仅限已确认隔离台架。"
                                            "写入可能立即影响连接设备；驱动确认不等于设备执行。"
                                            "确认端口与命令后再手动发送。").arg(source),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    if (!hub_ || hub_->replayMode() || registry_.generation(source) != generation ||
        selectedSource() != source || workspaceRevision_!=workspaceRevision || !workspaceAllows(source))
        return;
    QString error;
    if (!registry_.armTx(source, &error))
        lastMessage_ = error;
    refresh();
}
void SerialPanel::sendSelectedTx() {
    if(workspaceManaged_)return; // Managed bytes come only from the bound UART widget.
    const auto source = selectedSource();
    if (!hub_ || hub_->replayMode() || !registry_.txStatus(source).armed)
        return;
    QByteArray bytes;
    QString error;
    if (!parseSerialPayload(txInput_->text(), txFormat_->currentIndex() == 1,
                            txSuffix_->currentData().toByteArray(), &bytes, &error) ||
        !registry_.enqueueTx(source, bytes, &error))
        lastMessage_ = source + QStringLiteral(" · ") + error;
    else
        lastMessage_ = source + QStringLiteral(" · %1 字节已排队，等待驱动确认").arg(bytes.size());
    refresh();
}
void SerialPanel::refreshTxControls() {
    const auto source = selectedSource();
    const auto status = activeSources().contains(source) ? registry_.txStatus(source) :
                                                           rows_.value(source).tx;
    const bool live = hub_ && !hub_->replayMode();
    QByteArray payload;
    QString error;
    const bool valid = parseSerialPayload(txInput_->text(), txFormat_->currentIndex() == 1,
                                          txSuffix_->currentData().toByteArray(), &payload, &error);
    armTx_->setEnabled(live && workspaceAllows(source) && status.capable && !status.armed && !status.inFlightBytes);
    stopTx_->setEnabled(activeSources().contains(source) &&
                        (status.armed || status.pendingBytes || status.inFlightBytes));
    sendTx_->setEnabled(!workspaceManaged_ && live && status.armed && valid);
    txStatus_->setText(QStringLiteral("%1 · %2 · 排队 %3B / 待确认 %4B / 驱动确认 %5B · %6%7")
                           .arg(source.isEmpty() ? QStringLiteral("未选择端口") : source,
                                !live ? QStringLiteral("回放禁用") :
                                status.armed ? QStringLiteral("真实 TX 已解锁") :
                                status.capable ? QStringLiteral("TX 锁定") : QStringLiteral("RX-only / 未连接"))
                           .arg(status.pendingBytes)
                           .arg(status.inFlightBytes)
                           .arg(status.bytesWritten)
                           .arg(workspaceManaged_?QStringLiteral("由已绑定 UART 调试窗口手动发送"):
                                valid ? QStringLiteral("待发送 %1B").arg(payload.size()) :
                                        txInput_->text().isEmpty() ? QStringLiteral("请输入内容") : error)
                           .arg(status.cancelledBytes || status.uncertainBytes ?
                                    QStringLiteral(" · 已取消 %1B / 关闭时未确认 %2B")
                                        .arg(status.cancelledBytes).arg(status.uncertainBytes) : QString()));
}
void SerialPanel::refresh() {
    const auto active = activeSources();
    const auto selected = selectedSource();
    const bool configured=!workspaceManaged_||(!workspaceSelection_.isEmpty()&&workspaceAllows(workspaceSelection_)&&
                                                 !active.contains(workspaceSelection_));
    open_->setEnabled(active.size() < 8 && hub_ && !hub_->replayMode() && configured);
    allowTx_->setEnabled(configured&&hub_&&!hub_->replayMode());
    const bool editable=!workspaceManaged_||(!workspaceSelection_.isEmpty()&&
                                   workspaceAllows(workspaceSelection_)&&!active.contains(workspaceSelection_));
    baud_->setEnabled(editable);
    bits_->setEnabled(editable);
    parity_->setEnabled(editable);
    stop_->setEnabled(editable);
    close_->setEnabled(active.contains(selected));
    closeAll_->setEnabled(!active.isEmpty());
    status_->setText(QStringLiteral("%1 · %2/8 路真实串口 · %3")
                         .arg(!hub_ || hub_->replayMode() ? QStringLiteral("回放禁用真实串口")
                                                          : anyTxArmed() ? QStringLiteral("REAL SERIAL · TX 已解锁")
                                                                         : QStringLiteral("REAL SERIAL · RX / TX 锁定"))
                         .arg(active.size())
                         .arg(lastMessage_.isEmpty() ? QStringLiteral("显式打开，默认关闭") : lastMessage_));
    QSignalBlocker b(table_);
    QStringList keys = rows_.keys();
    keys.sort();
    table_->setRowCount(keys.size());
    for (int i = 0; i < keys.size(); ++i) {
        auto &r = rows_[keys[i]];
        if (active.contains(keys[i])) {
            r.bytes = registry_.bytesReceived(keys[i]);
            r.tx = registry_.txStatus(keys[i]);
            r.status = r.tx.armed ? QStringLiteral("TX 已解锁") :
                       r.tx.capable ? QStringLiteral("RX / TX 锁定") : QStringLiteral("REAL RX-only");
        }
        QStringList cells = {keys[i], r.settings, QString::number(r.generation), QString::number(r.bytes),
                             QString::number(r.tx.bytesWritten), r.status};
        for (int j = 0; j < cells.size(); ++j) {
            if (!table_->item(i, j))
                table_->setItem(i, j, new QTableWidgetItem);
            table_->item(i, j)->setText(cells[j]);
        }
        if (keys[i] == selected)
            table_->selectRow(i);
    }
    refreshTxControls();
}
} // namespace rd::drivers
