// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include "app/endpoint_navigation.h"
#include "core/workspace_device_settings.h"
#include "ui/device_workspace_widgets.h"
#include "ui/free_workspace_canvas.h"
#include "ui/compact_dock_title.h"
#include "ui/workspace_desktop_strip.h"
#include "ui/workspace_chrome.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include "ui/dbc_browser.h"
#include "ui/channel_stats.h"
#include "ui/session_manager.h"
#include "ui/fault_trigger_panel.h"
#include "drivers/can_device_panel.h"
#ifdef RADARDESK_HAVE_SERIALPORT
#include "drivers/serial_panel.h"
#include "drivers/serial_receiver.h"
#endif
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QPointer>
#include <QKeySequence>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QItemSelectionModel>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>

namespace rd {
namespace {
// Runtime-only Explorer identity; never serialized. A weak handle prevents a tree cell from
// keeping an archive alive. Seeking within the same archive keeps this owner, reopening does not.
struct ExplorerBookmarkItem final : QTreeWidgetItem {
    using QTreeWidgetItem::QTreeWidgetItem;
    std::weak_ptr<const EventHub::ReplayArchive> archive;
    QString file;
    quint64 liveScene=0, seq=0;
    qint64 ns=-1;
    bool replay=false;
};
struct ViewInfo { ViewKind kind; const char *id; const char *name; const char *icon; const char *hint; };
const ViewInfo views[] = {
    {ViewKind::Trace,"trace","报文接收","trace","按通道监视原始帧或固定 ID；方向可筛选 RX / TX；仅改变显示"},
    {ViewKind::Console,"consoleDock","CAN CLI · 交互终端","terminal","独立 RX/TX ID，正常模式下手动发送"},
    {ViewKind::Log,"logDock","CAN Log · 只收日志","log","独立 RX ID；此控件永不发送"},
    {ViewKind::Uart,"uartDock","UART · 串口终端","serial","绑定一个真实串口；收发权限独立"},
    {ViewKind::Tx,"tx","报文发送","send","原始/DBC 草稿、字节编辑与发送列表"},
    {ViewKind::Scope,"scope","信号趋势 / 示波器","scope","工程级 DBC 信号曲线和时间关联"},
    {ViewKind::Dbc,"dbc","DBC 字典","database","工程级 CAN0/CAN1 数据库映射"},
    {ViewKind::Statistics,"stats","测量统计","stats","工程级主机观测，非物理总线负载率"},
    {ViewKind::Sessions,"sessions","会话记录 / 回放","session","原始记录、严格只读回放及会话目录"},
    {ViewKind::Timeline,"timeline","统一时间轴","timeline","工程级事件时间，非跨设备硬件同步"},
    {ViewKind::Watch,"watchDock","信号观察","watch","工程级多通道 DBC 工程量"},
    {ViewKind::Health,"healthDock","健康与诊断","health","工程级队列、丢弃及诊断"},
    {ViewKind::FaultRules,"faultTriggerDock","被动故障书签","bookmark","仅被动事件匹配；不触发发送"},
    {ViewKind::Inspector,"propertyDock","原始事件检查器","inspector","所选原始事件、精确字节和邻近事件"}
};
const ViewInfo &info(ViewKind kind) {
    for (const auto &v : views) if (v.kind == kind) return v;
    return views[0];
}
QString shortTitle(ViewKind kind) {
    switch(kind) {
    case ViewKind::Trace: return QStringLiteral("报文接收");
    case ViewKind::Console: return QStringLiteral("CAN CLI");
    case ViewKind::Log: return QStringLiteral("CAN Log");
    case ViewKind::Uart: return QStringLiteral("UART");
    case ViewKind::Tx: return QStringLiteral("报文发送");
    default: return QString::fromUtf8(info(kind).name);
    }
}
QString endpointName(const EndpointProfile &ep) {
    return ep.kind==DeviceKind::Serial&&ep.channel.startsWith("SERIAL:")?ep.channel.mid(7):ep.channel;
}
bool primaryControl(ViewKind k) {
    return k==ViewKind::Trace || k==ViewKind::Tx || k==ViewKind::Scope ||
           k==ViewKind::Dbc || k==ViewKind::Statistics || k==ViewKind::Sessions;
}
bool multiple(ViewKind k) {
    return k == ViewKind::Trace || k == ViewKind::Console || k == ViewKind::Log || k == ViewKind::Uart;
}
QString title(ViewKind kind) { return QString::fromUtf8(info(kind).name); }
QString iconName(ViewKind kind) { return QString::fromLatin1(info(kind).icon); }
bool isCompatible(ViewKind kind, DeviceKind device) {
    return WorkspaceRegistry::requiresBinding(kind) &&
           (kind == ViewKind::Uart ? device == DeviceKind::Serial : device == DeviceKind::Zlg200U);
}
const QStringList &recordedAliases(const ReplaySources &sources, ViewKind kind) {
    return kind == ViewKind::Uart ? sources.uart : sources.can;
}
bool subscribesToReplay(ViewKind kind) {
    return WorkspaceRegistry::requiresBinding(kind) && kind != ViewKind::Tx;
}
QStringList sourceNotes(const ReplaySources &s, ViewKind kind) {
    const bool uart = kind == ViewKind::Uart;
    QStringList notes;
    for (const auto &name : (uart ? s.declaredUartOnly : s.declaredCanOnly))
        notes.append(QStringLiteral("仅配置，未观察到数据 / ")+name);
    if (uart && s.uartLimited)
        notes.append(QStringLiteral("仅列前 %1 个不同串口；原始文件未改动").arg(ReplaySources::MaxUartAliases));
    if (uart && s.uartUnselectable)
        notes.append(QStringLiteral("部分原始串口名不可显示；原始文件未改动"));
    if (uart ? s.uartHintsLimited : s.canHintsLimited)
        notes.append(QStringLiteral("仅列部分配置提示；不影响原始记录"));
    return notes;
}
QString shortReplayAlias(const QString &alias,const QStringList &aliases) {
    if(!alias.startsWith(QStringLiteral("SERIAL:"))||alias.size()<=7)return alias;
    const auto shortened=alias.mid(7);
    // A legacy COM7 and a canonical SERIAL:COM7 can both be real, distinct
    // serial streams. Keep the short port first but don't visually conflate them.
    return aliases.contains(shortened)?shortened+QStringLiteral(" [SERIAL]"):shortened;
}
QString displayDevice(const DeviceProfile &d) {
    if (d.kind == DeviceKind::Zlg200U)
        return QStringLiteral("%1 · #%2").arg(d.label).arg(d.canIndex);
    if (d.kind == DeviceKind::Serial)
        return QStringLiteral("%1 · %2").arg(d.label, d.port);
    return d.label + QStringLiteral(" · 规划");
}
QTreeWidgetItem *explicitTreeSelection(QTreeWidget *tree) {
    if (!tree || !tree->isVisible())
        return nullptr;
    auto *item = tree->currentItem();
    return item && item->isSelected() && tree->selectedItems().size() == 1 && !item->isHidden() &&
                   tree->visualItemRect(item).intersects(tree->viewport()->rect())
               ? item
               : nullptr;
}
QString warnText(const QString &error) {
    return error.isEmpty() ? QStringLiteral("操作未完成") : error;
}
}
TerminalPanel *MainWindow::terminalForDock(QDockWidget *d) const {
    if (!d) return nullptr;
    // Dock wrappers are deliberately empty while the same live pane is in the
    // free canvas. Resolve the registry's managed terminal in both modes.
    if(deviceFirst_)for(const auto &m:workspaceViews_)if(m.dock==d&&m.terminal)return m.terminal;
    if(!d->widget())return nullptr;
    if (auto *t = qobject_cast<TerminalPanel *>(d->widget())) return t;
    return d->widget()->findChild<TerminalPanel *>();
}
void MainWindow::initializeDeviceWorkspace() {
    workspaceName_ = "device";
    while (tabs_->count()) { auto *w = tabs_->widget(0); tabs_->removeTab(0); w->hide(); }
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    const auto closeTab = [this](int i) {
        auto *pane=tabs_->widget(i);
        for(const auto &v:registry_.views()){
            const auto it=workspaceViews_.constFind(v.id);
            if(it!=workspaceViews_.cend()&&it->pane==pane){hideWorkspaceView(v.id);break;}
        }
    };
    connect(tabs_, &QTabWidget::tabCloseRequested, this, closeTab);
    connect(freeCanvas_,&FreeWorkspaceCanvas::controlActivated,this,[this](const QString &id){
        if(!freeWorkspaceMode_||!workspaceReady_||workspacePresentationChanging_||restoring_)return;
        selectVisibleWorkspaceView(id);updateWorkspaceTree();
    });
    connect(freeCanvas_,&FreeWorkspaceCanvas::controlVisibilityChanged,this,[this](const QString &id,bool visible){
        if(!freeWorkspaceMode_||!workspaceReady_||workspacePresentationChanging_||restoring_)return;
        if(const auto p=registry_.view(id);p&&p->kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(visible);}
        syncWorkspaceCanvas();selectVisibleWorkspaceView(visible?id:QString());updateWorkspaceTree();
    });
    connect(freeCanvas_, &FreeWorkspaceCanvas::controlCompactRequested, this,
        [this](const QString &id, bool compact){ setWorkspaceControlCompact(id, compact); });
    // Native dock and terminal body focus selects the target without moving
    // geometry, changing bindings, or interrupting ordinary text selection.
    workspaceFocusTracking_=connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now){
        if(!workspaceReady_||workspacePresentationChanging_||restoring_||!now)return;
        for(auto it=workspaceViews_.cbegin();it!=workspaceViews_.cend();++it)
            if((it->pane&&(now==it->pane||it->pane->isAncestorOf(now)))||
               (it->dock&&(now==it->dock||it->dock->isAncestorOf(now)))){
                workspaceLastView_=it.key();break;
            }
        updateWorkspaceCompactAction();
    });
    // Tree-scoped keyboard actions never steal Delete/F2 from text editors.
    auto *rename=new QAction(QStringLiteral("重命名所选设备 / 控件"),tree_);
    rename->setShortcut(Qt::Key_F2);rename->setShortcutContext(Qt::WidgetWithChildrenShortcut);tree_->addAction(rename);
    rename->setObjectName("workspaceRenameSelection");
    connect(rename,&QAction::triggered,this,&MainWindow::renameWorkspaceTreeSelection);
    auto *remove=new QAction(QStringLiteral("删除所选配置 / 控件 / 书签"),tree_);
    remove->setShortcut(Qt::Key_Delete);remove->setShortcutContext(Qt::WidgetWithChildrenShortcut);tree_->addAction(remove);
    remove->setObjectName("workspaceRemoveSelection");
    connect(remove,&QAction::triggered,this,&MainWindow::removeWorkspaceTreeSelection);
    auto *edit=new QAction(QStringLiteral("编辑所选设备配置"),tree_);
    edit->setShortcut(QKeySequence("Ctrl+Shift+E"));edit->setShortcutContext(Qt::WidgetWithChildrenShortcut);tree_->addAction(edit);
    edit->setObjectName("workspaceEditSelection");
    connect(edit,&QAction::triggered,this,[this]{if(const auto id=workspaceTreeDeviceId();!id.isEmpty())chooseEditWorkspaceDevice(id);});

    for (auto *dock : {propertyDock_,healthDock_,watchDock_,triggerDock_,consoleDock_,logDock_,uartDock_,
                       serialDock_,canDeviceDock_})
        if (dock) dock->hide();
    projectDock_->show();
    trace_->setWorkspaceBinding({}, false);
    tx_->setWorkspaceBinding({}, false);
    for (auto *dock : {consoleDock_, logDock_, uartDock_})
        if (auto *t = terminalForDock(dock)) t->setWorkspaceBinding({}, false);
    if (timelineAction_) { QSignalBlocker b(timelineAction_); timelineAction_->setChecked(false); }
    if (auto *t = findChild<QWidget *>("unifiedTimeline")) t->hide();
    if (replayBar_) replayBar_->hide();
    connect(projectDock_,&QDockWidget::visibilityChanged,welcome_,&WorkspaceWelcome::setResourceTreeVisible);
    welcome_->setResourceTreeVisible(!projectDock_->isHidden());
    connect(welcome_, &WorkspaceWelcome::addDeviceRequested, this, &MainWindow::chooseWorkspaceDevice);
    connect(welcome_, &WorkspaceWelcome::addViewRequested, this, &MainWindow::chooseWorkspaceView);
    connect(welcome_, &WorkspaceWelcome::demoRequested, this, &MainWindow::launchAcceptanceWindow);
    connect(welcome_, &WorkspaceWelcome::openProjectRequested, this, &MainWindow::chooseOpenProject);
    // No physical source configured, no open/arm controls; UI cannot access legacy mock paths.
    syncWorkspaceDevices();
    workspaceReady_ = true;
    updateCanvasActions();
    refreshWorkspaceList();
    syncWorkspaceCanvas();
    updateWorkspaceTree();
}
void MainWindow::chooseOpenProject() {
    const auto p = QFileDialog::getOpenFileName(this, QStringLiteral("打开 CanDesk 工程"), {},
                                               QStringLiteral("CanDesk project (*.rdp);;JSON (*.json)"));
    if (p.isEmpty()) return;
    QString e;
    if (!openProject(p,&e)) QMessageBox::warning(this,QStringLiteral("打开失败"),warnText(e));
}
bool MainWindow::chooseSaveProject(bool as, QWidget *dialogParent) {
    auto *parent=dialogParent?dialogParent:this;
    const auto path = as || projectPath_.isEmpty()
        ? QFileDialog::getSaveFileName(parent,QStringLiteral("保存 CanDesk 工程"),
                projectPath_.isEmpty()?QStringLiteral("CanDesk.rdp"):projectPath_,
                QStringLiteral("CanDesk project (*.rdp)"))
        : projectPath_;
    if(path.isEmpty())return false;
    QString e;
    if(!saveProject(path,&e)){QMessageBox::warning(parent,QStringLiteral("保存失败"),warnText(e));return false;}
    return true;
}
void MainWindow::openLegacyDemo() {
    // This is a separate synthetic-only top-level window, not a mode switch.
    auto *w = new MainWindow(nullptr,false,true);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setWindowTitle(QStringLiteral("CanDesk · 独立 Mock 示例工作区"));
    w->resize(size());
    w->show();
}
void MainWindow::buildDeviceMenusAndToolbar() {
    installWorkspaceTitle(this);
    auto *file = menuBar()->addMenu(QStringLiteral("文件"));
    auto *newProject=file->addAction(QStringLiteral("新建空白工程窗口"),this,[this]{
        auto *w=new MainWindow(nullptr);w->setAttribute(Qt::WA_DeleteOnClose);w->resize(size());w->show();
    });newProject->setShortcut(QKeySequence::New);
    auto *openProject=file->addAction(QStringLiteral("打开工程…"),this,&MainWindow::chooseOpenProject);openProject->setShortcut(QKeySequence::Open);
    auto *saveProjectAction=file->addAction(QStringLiteral("保存工程"),this,[this]{chooseSaveProject();});saveProjectAction->setShortcut(QKeySequence::Save);
    file->addAction(QStringLiteral("另存为…"),this,[this]{chooseSaveProject(true);})->setShortcut(QKeySequence::SaveAs);
    file->addSeparator();file->addAction(QStringLiteral("退出"),this,&QWidget::close);

    auto *dev=menuBar()->addMenu(QStringLiteral("设备"));
    auto *addDevice=dev->addAction(theme::icon("connect"),QStringLiteral("添加物理设备…"),this,&MainWindow::chooseWorkspaceDevice);
    addDevice->setObjectName("workspaceAddDevice");
    addDevice->setShortcut(QKeySequence("Ctrl+Shift+D"));
    theme::decorate(addDevice,"connect",QStringLiteral("添加物理设备（配置不会自动连接） · Ctrl+Shift+D"));
    auto *configureDevice=dev->addAction(QStringLiteral("配置已添加的设备…"),this,[this]{
        if(registry_.devices().isEmpty()){chooseWorkspaceDevice();return;}
        QStringList names,ids;
        for(const auto &d:registry_.devices()){names<<displayDevice(d);ids<<d.id;}
        for(int i=0;i<names.size();++i){if(names.count(names[i])>1)names[i]+=QStringLiteral(" [%1]").arg(ids[i].left(8));}
        // Snapshot stable IDs before entering the modal dialog, rather than
        // indexing the mutable registry when it returns.
        bool ok=false;const auto n=QInputDialog::getItem(this,QStringLiteral("配置设备"),QStringLiteral("选择设备"),names,0,false,&ok);
        const int i=names.indexOf(n);if(ok&&i>=0&&registry_.device(ids[i]))showWorkspaceDevice(ids[i]);
    });
    auto *editDevice=dev->addAction(QStringLiteral("编辑树中所选设备…"),this,[this]{
        const auto id=workspaceTreeDeviceId();
        if(!id.isEmpty())chooseEditWorkspaceDevice(id);else statusBar()->showMessage(QStringLiteral("请先在设备树选择一个设备"),3000);
    });
    dev->addSeparator();
    auto *manageDbc = dev->addAction(QStringLiteral("DBC 数据库管理"), this, [this] {
        // Only this user command carries the Explorer's explicit, visible selection.
        // Other DBC entry points, replay readers and the dictionary's own tab retain their context.
        QString channel;
        if (!hub_->replayMode()) {
            if (const auto *item = explicitTreeSelection(tree_)) {
                const auto key = item->data(0, Qt::UserRole).toString();
                if (key.startsWith("endpoint:")) {
                    const auto ep = registry_.endpoint(key.mid(9));
                    if (ep && ep->kind == DeviceKind::Zlg200U)
                        channel = ep->channel;
                }
            }
        }
        showDbcBrowser();
        if (!channel.isEmpty())
            dbcBrowser_->setChannel(channel);
    });
    manageDbc->setObjectName("manageDbcMappings");
    auto *viewsMenu=menuBar()->addMenu(QStringLiteral("控件"));
    viewMenu_=viewsMenu;
    auto *addView=viewsMenu->addAction(theme::icon("grid"),QStringLiteral("添加控件…"),this,&MainWindow::chooseWorkspaceView);
    addView->setObjectName("workspaceAddView");addView->setShortcut(QKeySequence("Ctrl+Shift+W"));
    theme::decorate(addView,"grid",QStringLiteral("添加独立显示/调试控件 · Ctrl+Shift+W"));
    viewsMenu->addSeparator();
    QMap<ViewKind,QAction *> viewCommands;
    for(const auto &v:views) {
        const auto kind=v.kind;
        auto *a=viewsMenu->addAction(theme::icon(QString::fromLatin1(v.icon)),title(kind),this,[this,kind]{ensureWorkspaceView(kind);});
        a->setToolTip(QString::fromUtf8(v.hint));
        theme::decorate(a,QString::fromLatin1(v.icon),QString::fromUtf8(v.hint));
        a->setObjectName(QStringLiteral("workspaceViewAction_")+QString::fromLatin1(v.id));
        viewCommands.insert(kind,a);
    }
    auto *windowMenu=menuBar()->addMenu(QStringLiteral("视图"));
    windowMenu->addAction(projectDock_->toggleViewAction());
    windowMenu->addAction(QStringLiteral("显示所有已添加控件"),this,&MainWindow::resetWorkspaceLayout);
    freeLayoutAction_=windowMenu->addAction(theme::icon("layout"),QStringLiteral("自由布局"));
    freeLayoutAction_->setCheckable(true);freeLayoutAction_->setChecked(freeWorkspaceMode_);
    freeLayoutAction_->setObjectName("workspaceFreeLayoutAction");freeLayoutAction_->setShortcut(QKeySequence("Ctrl+Shift+L"));
    theme::decorate(freeLayoutAction_,"layout",QStringLiteral("切换自由画布 / 停靠布局 · Ctrl+Shift+L"));
    connect(freeLayoutAction_,&QAction::toggled,this,&MainWindow::setWorkspaceFreeLayout);
    canvasTileAction_=windowMenu->addAction(QStringLiteral("自由画布 · 网格平铺"),this,&MainWindow::tileWorkspaceControls);
    canvasTileAction_->setObjectName("workspaceTileAction");
    canvasTileAction_->setShortcut(QKeySequence("Ctrl+Shift+G"));
    theme::decorate(canvasTileAction_,"grid",QStringLiteral("平铺可见控件 · Ctrl+Shift+G；四种调试控件优先数据，窄屏纵向滚动；不改变数据或绑定"));
    canvasCascadeAction_=windowMenu->addAction(QStringLiteral("自由画布 · 层叠排列"),this,[this]{if(freeCanvas_&&freeWorkspaceMode_)freeCanvas_->arrangeCascaded();});
    canvasCascadeAction_->setObjectName("workspaceCascadeAction");
    canvasCascadeAction_->setShortcut(QKeySequence("Ctrl+Shift+J"));
    auto *snap = windowMenu->addAction(QStringLiteral("窗口边缘自动吸附"));
    snap->setObjectName("workspaceSnapEdges");
    snap->setCheckable(true);
    snap->setChecked(freeCanvas_->snappingEnabled());
    snap->setStatusTip(QStringLiteral("自由布局中拖动或缩放时对齐相邻窗口或画布边缘，按住 Alt 暂停吸附"));
    connect(snap,&QAction::toggled,freeCanvas_,&FreeWorkspaceCanvas::setSnappingEnabled);
    workspaceFocusAction_=windowMenu->addAction(theme::icon("focusframe"),QStringLiteral("最大化 / 恢复当前控件"),this,&MainWindow::toggleWorkspaceFocus);
    workspaceFocusAction_->setObjectName("workspaceFocusAction");workspaceFocusAction_->setShortcut(QKeySequence("Ctrl+Shift+M"));
    theme::decorate(workspaceFocusAction_,"focusframe",QStringLiteral("最大化 / 恢复或聚焦当前控件 · Ctrl+Shift+M"));

    workspaceCompactActiveAction_=windowMenu->addAction(theme::icon("layout"),QStringLiteral("隐藏当前控件标题栏（紧凑显示）"));
    workspaceCompactActiveAction_->setObjectName("workspaceCompactActiveAction");
    workspaceCompactActiveAction_->setCheckable(true);
    workspaceCompactActiveAction_->setShortcut(QKeySequence("Ctrl+Alt+T"));
    workspaceCompactActiveAction_->setShortcutContext(Qt::WindowShortcut);
    theme::decorate(workspaceCompactActiveAction_,"layout",QStringLiteral("独立隐藏 / 恢复当前控件外层标题栏；保留来源和安全状态 · Ctrl+Alt+T"));
    connect(windowMenu,&QMenu::aboutToShow,this,&MainWindow::updateWorkspaceCompactAction);
    connect(workspaceCompactActiveAction_,&QAction::triggered,this,[this]{
        const auto id=workspaceCompactTarget();
        if(!id.isEmpty())setWorkspaceControlCompact(id,!workspaceControlCompact(id));
        updateWorkspaceCompactAction();
    });
    workspaceCompactActiveAction_->setEnabled(false);

    timelineAction_=new QAction(QStringLiteral("统一时间轴"),this);
    timelineAction_->setObjectName("toggleTimeline");
    timelineAction_->setCheckable(true);
    connect(timelineAction_,&QAction::toggled,this,[this](bool on){
        for(const auto &p:registry_.views())if(p.kind==ViewKind::Timeline){
            if(freeWorkspaceMode_){if(on)showWorkspaceView(p.id);else hideWorkspaceView(p.id);}
            else if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->setVisible(on);
            break;
        }
    });
    auto *preferences=windowMenu->addAction(QStringLiteral("工作台设置…"),this,&MainWindow::showPreferences);
    auto *inspect=windowMenu->addAction(QStringLiteral("检查器"),this,&MainWindow::toggleInspectorSidebar);
    auto *appearance=windowMenu->addAction(QStringLiteral("切换浅色 / 深色"),this,[this]{setWorkbenchAppearance(theme::currentAppearance()==theme::Appearance::Dark?theme::Appearance::Light:theme::Appearance::Dark,!qApp->property("radarTestMode").toBool());});
    classicRailAction_=windowMenu->addAction(QStringLiteral("显示快捷导航栏"));
    classicRailAction_->setCheckable(true);classicRailAction_->setChecked(false);
    connect(classicRailAction_,&QAction::toggled,this,[this](bool shown){classicRailVisible_=shown;ensureActivityRail();});

    auto *session=menuBar()->addMenu(QStringLiteral("会话"));
    auto *sessionDivider=session->addSeparator();
    addArchiveSearchAction(session);
    auto *recover= session->addAction(QStringLiteral("恢复中断记录…"),this,&MainWindow::chooseRecoverTrace);
    auto *exportCsv=addSessionCsvAction(session);
    session->addAction(QStringLiteral("故障片段…"),this,&MainWindow::exportFaultWindow)->setShortcut(QKeySequence("Ctrl+Shift+F"));
    addFaultCancelAction(session);
    addReplayPlayAction(session);
    auto *help=menuBar()->addMenu(QStringLiteral("帮助"));
    addUpdateAction(help);
    auto *demo=help->addAction(QStringLiteral("独立验收演示…"),this,&MainWindow::launchAcceptanceWindow);
    demo->setObjectName("acceptanceLauncher");demo->setShortcut(QKeySequence("Ctrl+Shift+A"));
    help->addAction(QStringLiteral("独立 Mock 示例"),this,&MainWindow::openLegacyDemo);
    help->addAction(QStringLiteral("关于 CanDesk"),this,[this]{
        QMessageBox::information(this,QStringLiteral("CanDesk %1").arg(qApp->applicationVersion()),
              QStringLiteral("真实设备 / 独立控件工作台\n\n设备先配置、控件独立绑定。不自动连接、合成数据或授权。"
              "\n支持 ZLG 200U（Windows x64）和串口；以太网尚不支持采集。"));
    });
    // The menu and command bar share actions, shortcuts and enabled state.
    const auto decorateCommand=[](QAction *a,const QString &icon){
        if(a&&a->icon().isNull())theme::decorate(a,icon,a->text());
    };
    decorateCommand(newProject,"new");decorateCommand(openProject,"folder");decorateCommand(saveProjectAction,"save");
    decorateCommand(manageDbc,"database");decorateCommand(configureDevice,"device");decorateCommand(editDevice,"settings");
    decorateCommand(preferences,"settings");decorateCommand(inspect,"inspector");decorateCommand(appearance,"theme");
    decorateCommand(classicRailAction_,"layout");decorateCommand(recover,"session");decorateCommand(exportCsv,"export");
    decorateCommand(demo,"check");
    newProject->setObjectName("workspaceNewProject");newProject->setIconText(QStringLiteral("新建"));
    openProject->setObjectName("workspaceOpenProject");openProject->setIconText(QStringLiteral("打开"));
    saveProjectAction->setObjectName("workspaceSaveProject");saveProjectAction->setIconText(QStringLiteral("保存"));
    preferences->setObjectName("workspacePreferences");preferences->setIconText(QStringLiteral("设置"));
    configureDevice->setObjectName("workspaceConfigureDevice");configureDevice->setIconText(QStringLiteral("设备"));
    configureDevice->setToolTip(QStringLiteral("配置设备 · 空工程中添加设备"));
    manageDbc->setIconText(QStringLiteral("DBC"));
    viewCommands[ViewKind::Trace]->setIconText(QStringLiteral("报文接收"));
    viewCommands[ViewKind::Trace]->setToolTip(QStringLiteral("按时间或固定 ID 查看报文"));
    viewCommands[ViewKind::Uart]->setIconText(QStringLiteral("串口"));
    viewCommands[ViewKind::Scope]->setIconText(QStringLiteral("曲线"));
    viewCommands[ViewKind::Statistics]->setIconText(QStringLiteral("统计"));

    auto *bar=new WorkspaceCommandBar(this);
    addToolBar(Qt::TopToolBarArea,bar);
    startAction_=new QAction(theme::icon("connect",theme::Tone::Success),QStringLiteral("采集设置"),bar);
    connect(startAction_,&QAction::triggered,this,[this]{
        bool active=canDevicePanel_&&canDevicePanel_->isBusy();
#ifdef RADARDESK_HAVE_SERIALPORT
        active=active||(serialPanel_&&serialPanel_->isOpen());
#endif
        if(active){
            stopTx();
            if(canDevicePanel_)canDevicePanel_->requestStop();
#ifdef RADARDESK_HAVE_SERIALPORT
            if(serialPanel_)serialPanel_->closePort();
#endif
            return;
        }
        if(!registry_.devices().isEmpty()) {
            auto d=registry_.devices().first();
            if(tree_&&tree_->currentItem()){
                QString key=tree_->currentItem()->data(0,Qt::UserRole).toString();
                if(key.startsWith("device:")){
                    if(const auto selected=registry_.device(key.mid(7)))d=*selected;
                }else if(key.startsWith("endpoint:")){
                    if(const auto ep=registry_.endpoint(key.mid(9)))
                        if(const auto selected=registry_.device(ep->deviceId))d=*selected;
                }
            }
            showWorkspaceDevice(d.id);
        }
    });
    // Empty device-first workspace starts with no source. These actions must
    // already be locked before the first event-loop/timer-driven state refresh.
    startAction_->setEnabled(false);
    startAction_->setObjectName("measurementToggle");startAction_->setShortcut(QKeySequence("F5"));
    startAction_->setToolTip(QStringLiteral("F5：配置已添加设备的采集；采集中用于停止。不会自动连接"));
    recordAction_=new QAction(theme::icon("record",theme::Tone::Danger),QStringLiteral("记录"),bar);
    connect(recordAction_,&QAction::triggered,this,&MainWindow::chooseRecord);
    recordAction_->setEnabled(false);
    recordAction_->setObjectName("recordingToggle");
    replayAction_=new QAction(theme::icon("session"),QStringLiteral("回放"),bar);
    connect(replayAction_,&QAction::triggered,this,&MainWindow::chooseReplay);
    replayAction_->setObjectName("workspaceReplayAction");
    theme::decorate(replayAction_,"session",QStringLiteral("打开或退出离线回放；回放禁发"));
    freezeAction_=new QAction(QStringLiteral("冻结固定 Trace"),this);freezeAction_->setCheckable(true);
    connect(freezeAction_,&QAction::toggled,trace_,&TracePanel::setFrozen);
    auto *mark=new QAction(theme::icon("bookmark"),QStringLiteral("书签"),bar);
    connect(mark,&QAction::triggered,this,&MainWindow::mark);
    mark->setObjectName("workspaceBookmarkAction");
    theme::decorate(mark,"bookmark",QStringLiteral("F8 添加书签 · 下拉定位或删除"));
    mark->setShortcut(Qt::Key_F8);
    session->insertAction(sessionDivider,recordAction_);session->insertAction(sessionDivider,replayAction_);
    session->insertAction(sessionDivider,mark);
    auto *stop=new QAction(theme::icon("stop",theme::Tone::Danger),QStringLiteral("停止 TX"),bar);
    connect(stop,&QAction::triggered,this,&MainWindow::stopTx);
    stop->setObjectName("stopAllTx");stop->setShortcut(QKeySequence("Ctrl+Shift+X"));
    theme::decorate(stop,"stop",QStringLiteral("取消待发报文；已经交给驱动的字节不可撤回"),theme::Tone::Danger);
    // QToolBar overflows from the end. Keep the safety group first, rather
    // than relying on a particular screen font to expose the last button.
    viewCommands[ViewKind::Tx]->setIconText(QStringLiteral("报文发送"));
    viewCommands[ViewKind::Tx]->setToolTip(QStringLiteral("打开报文发送窗口"));
    bar->addGroup(QStringLiteral("发送控制"),{stop,viewCommands[ViewKind::Tx]});
    bar->addGroup(QStringLiteral("工程"),{newProject,openProject,saveProjectAction});
    bar->addGroup(QStringLiteral("测量"),{startAction_,viewCommands[ViewKind::Statistics]});
    bar->addGroup(QStringLiteral("管理"),{configureDevice,manageDbc,preferences});
    bar->addGroup(QStringLiteral("数据分析"),{viewCommands[ViewKind::Trace],viewCommands[ViewKind::Uart],viewCommands[ViewKind::Scope]});
    bar->addGroup(QStringLiteral("记录与回放"),{recordAction_,replayAction_,mark});
    auto *spacer=new QWidget(bar);
    spacer->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    bar->addWidget(spacer);
    if(auto *button=qobject_cast<QToolButton*>(bar->widgetForAction(mark))){
        auto *bookmarks=new QMenu(button);
        connect(bookmarks,&QMenu::aboutToShow,this,[this,bookmarks]{
            bookmarks->clear();
            const auto neighbors = bookmarkNeighbors();
            const auto navigate = [this, scene=sceneGeneration_, anchor=selected_](quint64 target, bool forward) {
                // A visible menu can outlive the archive or the source row it described.
                if (!target || scene != sceneGeneration_ || anchor != selected_) return;
                const auto current = bookmarkNeighbors();
                if (target == (forward ? current.next : current.previous)) goMarker(target);
            };
            auto *previous=bookmarks->addAction(QStringLiteral("上一个书签"),this,
                [navigate, target=neighbors.previous]{ navigate(target, false); });
            auto *next=bookmarks->addAction(QStringLiteral("下一个书签"),this,
                [navigate, target=neighbors.next]{ navigate(target, true); });
            previous->setEnabled(neighbors.previous != 0);
            next->setEnabled(neighbors.next != 0);
            bookmarks->addSeparator();
            bookmarkRemovalAction(bookmarks,selected_)->setObjectName("removeCurrentBookmark");
            bookmarks->addSeparator();
            auto *review = bookmarks->addAction(QStringLiteral("核对书签来源…"), this,
                                                &MainWindow::showBookmarkSourceReview);
            review->setObjectName("reviewBookmarkSources");
            review->setEnabled(hub_->replayMode() && bool(hub_->replayArchive()) && !bookmarks_.isEmpty());
        });
        button->setMenu(bookmarks);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    // Layout commands stay with the bottom desktop tabs, never mixed into
    // the main measurement bar. Keep focus directly reachable for dense traces.
    auto *focus=desktopStrip_->addCommand("workspaceDesktopFocus",workspaceFocusAction_);
    focus->setAccessibleName(QStringLiteral("聚焦 / 恢复当前控件"));
    auto *layout=desktopStrip_->addCommand("workspaceLayoutMenu");
    layout->setIcon(theme::icon("layout"));
    layout->setText(freeWorkspaceMode_?QStringLiteral("自由布局"):QStringLiteral("停靠布局"));layout->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    layout->setAccessibleName(QStringLiteral("布局操作：平铺、层叠、保存和恢复"));
    layout->setFocusPolicy(Qt::StrongFocus);
    layout->setPopupMode(QToolButton::InstantPopup);layout->setToolTip(QStringLiteral("布局操作 · 平铺、层叠、保存、恢复"));
    auto *menu=new QMenu(layout);
    auto *saveNamedAction=menu->addAction(QStringLiteral("保存当前布局…"),this,[this]{
        bool ok=false;const auto name=QInputDialog::getText(this,QStringLiteral("保存布局"),QStringLiteral("名称"),
                                    QLineEdit::Normal,{},&ok).trimmed();
        if(!ok||name.isEmpty())return;
        bool overwrite=namedLayouts_.contains(name);
        if(overwrite&&QMessageBox::question(this,QStringLiteral("替换布局"),QStringLiteral("替换同名布局？"))!=QMessageBox::Yes)return;
        if(!saveNamedWorkspace(name,overwrite))statusBar()->showMessage(QStringLiteral("布局未保存，最多8个"),3500);
    });
    saveNamedAction->setObjectName("workspaceSaveNamedAction");
    if(desktopStrip_)connect(desktopStrip_,&WorkspaceDesktopStrip::saveRequested,saveNamedAction,&QAction::trigger);
    menu->addSection(QStringLiteral("恢复命名布局"));
    auto *namedEnd=menu->addSeparator();
    // At most eight saved names. Show them as direct native commands, not
    // another menu level. This keeps restoring layouts discoverable on small
    // screens where the toolbar name selector is intentionally hidden.
    connect(menu,&QMenu::aboutToShow,this,[this,menu,namedEnd]{
        for(auto *old:menu->actions())if(old->property("workspaceNamedRestore").toBool()){
            menu->removeAction(old);old->deleteLater();
        }
        const auto names=namedWorkspaces();
        if(names.isEmpty()){
            auto *empty=new QAction(QStringLiteral("暂无已保存布局"),menu);empty->setEnabled(false);
            empty->setProperty("workspaceNamedRestore",true);menu->insertAction(namedEnd,empty);
        }
        for(const auto &name:names){
            auto *a=new QAction(name,menu);a->setObjectName("workspaceRestoreNamedLayout");
            a->setProperty("workspaceNamedRestore",true);a->setData("custom:"+name);
            a->setCheckable(true);a->setChecked(workspaceName_=="custom:"+name);
            connect(a,&QAction::triggered,this,[this,name]{
                // Layout restore reparents live native widgets. Let the popup
                // finish its own mouse/focus/activation handling first.
                QTimer::singleShot(0,this,[this,name]{if(namedLayouts_.contains(name))applyNamedWorkspace(name);});
            });menu->insertAction(namedEnd,a);
        }
    });
    menu->addAction(freeLayoutAction_);menu->addAction(canvasTileAction_);menu->addAction(canvasCascadeAction_);
    menu->addAction(snap);
    menu->addSeparator();menu->addAction(QStringLiteral("显示全部已添加控件"),this,&MainWindow::resetWorkspaceLayout);
    menu->addAction(QStringLiteral("删除命名布局…"),this,[this]{
        auto names=namedWorkspaces();if(names.isEmpty())return;
        bool ok=false;auto n=QInputDialog::getItem(this,QStringLiteral("删除布局"),QStringLiteral("名称"),names,0,false,&ok);
        if(ok){namedLayouts_.remove(n);workspaceName_="device";refreshWorkspaceList();updateTree();}
    });
    layout->setMenu(menu);
    auto *openLayout=windowMenu->addAction(QStringLiteral("打开布局命令"),layout,&QToolButton::showMenu);
    openLayout->setObjectName("workspaceOpenLayoutCommands");openLayout->setShortcut(QKeySequence("Ctrl+Shift+Y"));
    workspaceCombo_=new QComboBox(bar);workspaceCombo_->setObjectName("workspaceTemplates");
    workspaceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);workspaceCombo_->setMinimumContentsLength(10);
    workspaceCombo_->hide(); // Backing model for legacy project/layout adapters, not a second selector.
    connect(workspaceCombo_,qOverload<int>(&QComboBox::activated),this,[this](int){setWorkspace(workspaceCombo_->currentData().toString());});
    refreshWorkspaceList();
    for(auto *a:bar->actions()){
        if(auto *b=qobject_cast<QToolButton*>(bar->widgetForAction(a))){
            b->setAccessibleName(a->text());b->setFocusPolicy(Qt::StrongFocus);
            connect(a,&QAction::changed,b,[a,b]{
                if(b->accessibleName()!=a->text())b->setAccessibleName(a->text());
            });
        }
    }
    if(auto *b=qobject_cast<QToolButton*>(bar->widgetForAction(stop)))theme::setRole(b,"danger");
    updateDeviceToolbarDensity();
}
void MainWindow::chooseWorkspaceDevice() {
    QDialog dialog(this);dialog.setObjectName("addWorkspaceDeviceDialog");dialog.setWindowTitle(QStringLiteral("添加物理设备"));dialog.setMinimumWidth(420);
    auto *layout=new QVBoxLayout(&dialog);
    auto *intro=new QLabel(QStringLiteral("仅保存设备配置，不扫描、不连接、不发送。"),&dialog);
    intro->setWordWrap(true);theme::setRole(intro,"muted");layout->addWidget(intro);
    auto *form=new QFormLayout;layout->addLayout(form);
    auto *kind=new QComboBox(&dialog);kind->setObjectName("deviceKindPicker");kind->addItems({QStringLiteral("ZLG USBCANFD-200U · CAN 适配器"),
        QStringLiteral("串口 · COM / tty"),QStringLiteral("Ethernet 网口 · 规划占位")});
    auto *name=new QLineEdit(&dialog);name->setObjectName("deviceProfileName");
    auto *port=new QLineEdit(&dialog);port->setObjectName("devicePortName");port->setPlaceholderText(QStringLiteral("COM3 或 /dev/ttyUSB0"));
    auto *index=createCanDeviceIndex(&dialog,QStringLiteral("addDeviceIndex"));
    form->addRow(QStringLiteral("设备类型"),kind);form->addRow(QStringLiteral("显示名称"),name);
    form->addRow(QStringLiteral("设备索引"),index);form->addRow(QStringLiteral("串口名称"),port);
    auto *hint=new QLabel(&dialog);hint->setWordWrap(true);theme::setRole(hint,"muted");layout->addWidget(hint);
    const auto update=[&]{
        const int k=kind->currentIndex();
        // A typed display name describes the device, not the chosen transport.
        // Untouched suggestions (or a cleared name) follow the new type.
        if(!name->isModified()||name->text().trimmed().isEmpty())
            name->setText(k==0?QStringLiteral("ZLG 200U"):k==1?QStringLiteral("调试串口"):QStringLiteral("Ethernet 接口"));
        form->setRowVisible(index,k==0);form->setRowVisible(port,k==1);
        hint->setText(k==0?QStringLiteral("创建 CAN0 和 CAN1。连接需启用适配器并安装官方驱动。")
                          :k==1?QStringLiteral("在设备页设置波特率、连接和发送权限。")
                               :QStringLiteral("暂不支持连接或绑定。"));
    };
    connect(kind,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,[&](int){update();});
    update();
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("添加设备"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName("confirmAddDevice");
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));layout->addWidget(buttons);
    QString created;connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QString e;const auto k=kind->currentIndex()==0?DeviceKind::Zlg200U:kind->currentIndex()==1?DeviceKind::Serial:DeviceKind::EthernetPlanned;
        // Keep hidden values as dialog drafts only; registry identities must
        // never contain fields belonging to a different transport.
        const QString selectedPort=k==DeviceKind::Serial?port->text():QString();
        const int selectedIndex=k==DeviceKind::Zlg200U?index->value():0;
        if(addWorkspaceDevice(k,name->text(),selectedPort,selectedIndex,&created,&e))dialog.accept();
        else QMessageBox::warning(&dialog,QStringLiteral("无法添加"),warnText(e));
    });
    if(dialog.exec()==QDialog::Accepted) showWorkspaceDevice(created);
}
QString MainWindow::workspaceTreeDeviceId() const {
    const auto *item = explicitTreeSelection(tree_);
    if (!item)
        return {};
    const auto key = item->data(0, Qt::UserRole).toString();
    if(key.startsWith("device:"))return key.mid(7);
    if(key.startsWith("endpoint:"))if(const auto ep=registry_.endpoint(key.mid(9)))return ep->deviceId;
    return {};
}
bool MainWindow::workspaceDeviceBusy(const DeviceProfile &d) const {
    if(d.kind==DeviceKind::Zlg200U)return hub_->externalCanActive()||(canDevicePanel_&&canDevicePanel_->isBusy());
    if(d.kind==DeviceKind::Serial){
        const auto source=QStringLiteral("SERIAL:")+d.port;
        if(hub_->externalSerialEpoch(source))return true;
#ifdef RADARDESK_HAVE_SERIALPORT
        return serialPanel_&&serialPanel_->activeSources().contains(source);
#endif
    }
    return false;
}
void MainWindow::refreshWorkspaceDeviceTitle(const QString &id) {
    const auto d=registry_.device(id);if(!d)return;
    if(d->kind==DeviceKind::Zlg200U&&canDeviceDock_)
        canDeviceDock_->setWindowTitle(displayDevice(*d)+QStringLiteral(" · 设备配置"));
#ifdef RADARDESK_HAVE_SERIALPORT
    if(d->kind==DeviceKind::Serial&&serialDock_&&serialPanel_&&workspaceSerialConfigId_==id)
        serialDock_->setWindowTitle(displayDevice(*d)+QStringLiteral(" · 设备配置"));
#endif
}
bool MainWindow::renameWorkspaceDevice(const QString &id,const QString &label,QString *error) {
    if(!deviceFirst_||!registry_.renameDevice(id,label,error))return false;
    refreshWorkspaceDeviceTitle(id);refreshWorkspaceBindings();updateWorkspaceTree();
    return true;
}
bool MainWindow::editWorkspaceDevice(const QString &id,const QString &label,const QString &port,int index,QString *resultId,QString *error) {
    if(error)error->clear();
    const auto old=registry_.device(id);
    if(!deviceFirst_||!old){if(error)*error=QStringLiteral("设备配置已不存在");return false;}
    WorkspaceRegistry candidate=registry_;
    QString nextId;
    if(!candidate.editDevice(id,label,port,index,error,&nextId))return false;
    if(nextId==id){
        registry_=candidate;refreshWorkspaceDeviceTitle(id);refreshWorkspaceBindings();updateWorkspaceTree();
        if(resultId)*resultId=id;
        return true;
    }
    // A new physical address is a new identity, never an in-place alias
    // change that can inherit a previous binding, parameters, or grant.
    if(workspaceDeviceBusy(*old)||hub_->recording()||hub_->replayMode()){
        if(error)*error=QStringLiteral("修改物理标识前须断开该设备并结束记录 / 回放");
        return false;
    }
    QList<QString> affected;
    for(const auto &v:registry_.views())if(!v.binding.isEmpty()&&candidate.view(v.id)&&candidate.view(v.id)->binding.isEmpty())
        affected.append(v.id);
    stopTx();
    registry_=candidate;
    dormantDeviceSettings_.remove(id);
    for(const auto &view:affected)if(workspaceViews_.contains(view)){
        replayViewBindings_.remove(view);resetWorkspaceViewBinding(workspaceViews_[view]);
    }
    syncWorkspaceDevices();
    const auto next=registry_.device(nextId);
    if(next&&next->kind==DeviceKind::Zlg200U&&canDevicePanel_)canDevicePanel_->applyWorkspaceConfig({});
#ifdef RADARDESK_HAVE_SERIALPORT
    if(next&&next->kind==DeviceKind::Serial&&serialPanel_)serialPanel_->applyWorkspaceConfig("SERIAL:"+next->port,{});
#endif
    // Never leave a stale live configuration panel for the replaced identity.
    if(old->kind==DeviceKind::Zlg200U&&canDeviceDock_)canDeviceDock_->hide();
    if(old->kind==DeviceKind::Serial&&serialDock_&&workspaceSerialConfigId_==id){serialDock_->hide();workspaceSerialConfigId_.clear();}
    refreshWorkspaceBindings();updateWorkspaceTree();syncWorkspaceCanvas();
    if(resultId)*resultId=nextId;
    statusBar()->showMessage(QStringLiteral("新设备标识已建立；旧绑定 / 旧参数不继承，已停止待发任务"),4000);
    return true;
}
void MainWindow::chooseEditWorkspaceDevice(const QString &id) {
    const auto d=registry_.device(id);if(!d)return;
    QDialog dialog(this);dialog.setObjectName("editWorkspaceDeviceDialog");dialog.setWindowTitle(QStringLiteral("编辑设备配置"));dialog.setMinimumWidth(420);
    auto *layout=new QVBoxLayout(&dialog);
    auto *intro=new QLabel(QStringLiteral("显示名称可随时修改；更换实际端口或索引建立新设备标识，解除旧控件绑定并使用安全默认参数。"),&dialog);
    intro->setWordWrap(true);theme::setRole(intro,"muted");layout->addWidget(intro);
    auto *form=new QFormLayout;layout->addLayout(form);
    auto *kind=new QLabel(d->kind==DeviceKind::Zlg200U?QStringLiteral("ZLG USBCANFD-200U"):d->kind==DeviceKind::Serial?QStringLiteral("串口"):QStringLiteral("Ethernet 规划占位"),&dialog);
    auto *name=new QLineEdit(d->label,&dialog);name->setObjectName("editDeviceProfileName");name->setMaxLength(128);
    auto *port=new QLineEdit(d->port,&dialog);port->setObjectName("editDevicePortName");
    auto *index=createCanDeviceIndex(&dialog,QStringLiteral("editDeviceIndex"),d->canIndex);
    form->addRow(QStringLiteral("设备类型"),kind);form->addRow(QStringLiteral("显示名称"),name);
    if(d->kind==DeviceKind::Zlg200U)form->addRow(QStringLiteral("设备索引"),index);
    else index->hide();
    if(d->kind==DeviceKind::Serial)form->addRow(QStringLiteral("串口名称"),port);
    else port->hide();
    const bool locked=workspaceDeviceBusy(*d)||hub_->recording()||hub_->replayMode();
    if(locked){index->setEnabled(false);port->setEnabled(false);intro->setText(QStringLiteral("当前设备或工作台会话正在运行，仅允许重命名；先断开设备并结束记录 / 回放后方可更改物理标识。"));}
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel,&dialog);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存配置"));buttons->button(QDialogButtonBox::Save)->setObjectName("confirmEditDevice");
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    QString nextId;
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QString e;
        if(editWorkspaceDevice(id,name->text(),d->kind==DeviceKind::Serial?port->text():QString(),index->value(),&nextId,&e))dialog.accept();
        else QMessageBox::warning(&dialog,QStringLiteral("无法修改"),warnText(e));
    });
    name->selectAll();
    if(dialog.exec()==QDialog::Accepted)showWorkspaceDevice(nextId);
}
bool MainWindow::renameWorkspaceView(const QString &id,const QString &label,QString *error) {
    if(!deviceFirst_||!workspaceViews_.contains(id)||!registry_.renameView(id,label,error))return false;
    const auto profile=registry_.view(id);const auto &m=workspaceViews_[id];
    if(m.dock)m.dock->setWindowTitle(profile->title);
    else if(m.pane&&tabs_->indexOf(m.pane)>=0)tabs_->setTabText(tabs_->indexOf(m.pane),profile->title);
    if(freeWorkspaceMode_&&freeCanvas_)freeCanvas_->renameControl(id,profile->title);
    updateWorkspaceTree();syncActivityRail();return true;
}
void MainWindow::renameWorkspaceTreeSelection() {
    const auto *item = explicitTreeSelection(tree_);
    if (!item)
        return;
    const auto key = item->data(0, Qt::UserRole).toString();
    const auto deviceId=workspaceTreeDeviceId();
    QString id,title;bool device=false;
    if(const auto profile=registry_.device(deviceId)){id=profile->id;title=profile->label;device=true;}
    else if(key.startsWith("view:"))if(const auto profile=registry_.view(key.mid(5))){id=profile->id;title=profile->title;}
    if(id.isEmpty())return;
    bool accepted=false;
    auto name=QInputDialog::getText(this,QStringLiteral("重命名"),QStringLiteral("显示名称（数据源标识不变）"),QLineEdit::Normal,title,&accepted);
    if(!accepted)return;
    QString e;
    if(!(device?renameWorkspaceDevice(id,name,&e):renameWorkspaceView(id,name,&e)))QMessageBox::warning(this,QStringLiteral("无法重命名"),warnText(e));
}
void MainWindow::removeWorkspaceTreeSelection() {
    const auto *item = explicitTreeSelection(tree_);
    if (!item)
        return;
    const auto key = item->data(0, Qt::UserRole).toString();
    if (key.startsWith("mark:")) {
        removeCurrentBookmark(key.mid(5).toULongLong());
        return;
    }
    const auto id=workspaceTreeDeviceId();
    if(const auto d=registry_.device(id)){
        int dependent=0;for(const auto &v:registry_.views())if(v.binding.startsWith(id+"/"))++dependent;
        if(QMessageBox::question(this,QStringLiteral("移除设备配置"),
            QStringLiteral("移除 %1 并解除 %2 个控件绑定？将保留控件本身，不操作硬件。").arg(d->label).arg(dependent),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        QString e;if(!removeWorkspaceDevice(id,&e))QMessageBox::information(this,QStringLiteral("不能移除"),warnText(e));
    }else if(key.startsWith("view:"))if(const auto p=registry_.view(key.mid(5))){
        if(QMessageBox::question(this,QStringLiteral("删除控件"),QStringLiteral("删除 %1 的显示配置？不会删除物理设备或原始记录。").arg(p->title),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes)removeWorkspaceView(p->id);
    }
}
void MainWindow::chooseWorkspaceView() {
    QDialog dialog(this);dialog.setObjectName("addWorkspaceViewDialog");dialog.setWindowTitle(QStringLiteral("添加独立控件"));dialog.setMinimumWidth(465);
    auto *layout=new QVBoxLayout(&dialog);
    auto *picker=new QComboBox(&dialog);picker->setObjectName("viewKindPicker");
    for(const auto &v:views)picker->addItem(theme::icon(QString::fromLatin1(v.icon)),title(v.kind),int(v.kind));
    auto *hint=new QLabel(&dialog);hint->setWordWrap(true);
    auto *name=new QLineEdit(&dialog);
    auto *form=new QFormLayout;
    form->addRow(QStringLiteral("控件类型"),picker);
    form->addRow(QStringLiteral("名称（可选）"),name);
    layout->addLayout(form);
    theme::setRole(hint,"muted");
    layout->addWidget(hint);
    const auto update=[&]{
        const auto kind=ViewKind(picker->currentData().toInt());
        hint->setText(QString::fromUtf8(info(kind).hint));
        name->setPlaceholderText(title(kind));
    };
    connect(picker,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,[&](int){update();});
    update();
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("添加控件"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName("confirmAddView");
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QString e;
        if(addWorkspaceView(ViewKind(picker->currentData().toInt()),{},name->text(),nullptr,&e))dialog.accept();
        else QMessageBox::warning(&dialog,QStringLiteral("无法添加"),warnText(e));
    });
    dialog.exec();
}
bool MainWindow::addWorkspaceDevice(DeviceKind k,const QString &label,const QString &port,int index,QString *id,QString *error) {
    if(!deviceFirst_||!registry_.addDevice(k,label,port,index,id,error))return false;
    if(workspaceFocus_)toggleWorkspaceFocus();
    syncWorkspaceDevices();
    if(k==DeviceKind::Zlg200U&&canDevicePanel_)canDevicePanel_->applyWorkspaceConfig({});
    refreshWorkspaceBindings();updateWorkspaceTree();syncWorkspaceCanvas();
    statusBar()->showMessage(QStringLiteral("设备已添加为离线配置；未尝试连接"),3500);return true;
}
bool MainWindow::removeWorkspaceDevice(const QString &id,QString *error) {
    const auto d=registry_.device(id);
    if(!deviceFirst_||!d)return false;
    if(workspaceDeviceBusy(*d)){if(error)*error=QStringLiteral("请先在设备配置中停止并断开此设备");return false;}
    if(hub_->recording()){if(error)*error=QStringLiteral("请先停止原始记录再移除设备配置");return false;}
    if(workspaceFocus_)toggleWorkspaceFocus();
    if(!registry_.removeDevice(id,error))return false;
    dormantDeviceSettings_.remove(id);
    if(workspaceSerialConfigId_==id){workspaceSerialConfigId_.clear();if(serialDock_)serialDock_->hide();}
    syncWorkspaceDevices();refreshWorkspaceBindings();updateWorkspaceTree();syncWorkspaceCanvas();return true;
}
void MainWindow::syncWorkspaceDevices() {
    int index=-1;QString profileId;QStringList serial;
    for(const auto &d:registry_.devices()){
        if(d.kind==DeviceKind::Zlg200U){index=d.canIndex;profileId=d.id;}
        if(d.kind==DeviceKind::Serial)serial<<"SERIAL:"+d.port;
    }
    if(canDevicePanel_)canDevicePanel_->setWorkspaceDevice(index,profileId);
#ifdef RADARDESK_HAVE_SERIALPORT
    if(serialPanel_)serialPanel_->setWorkspaceSources(serial);
#endif
    if(index<0&&canDeviceDock_)canDeviceDock_->hide();
    if(serial.isEmpty()&&serialDock_)serialDock_->hide();
}
QJsonObject MainWindow::workspaceDeviceSettings() const {
    QJsonObject settings;
    for(const auto &d:registry_.devices()){
        if(d.kind==DeviceKind::Zlg200U&&canDevicePanel_)settings[d.id]=canDevicePanel_->workspaceConfig();
        else if(d.kind==DeviceKind::Serial){
#ifdef RADARDESK_HAVE_SERIALPORT
            if(serialPanel_)settings[d.id]=serialPanel_->workspaceConfig("SERIAL:"+d.port);
            else
#endif
                if(dormantDeviceSettings_.contains(d.id))settings[d.id]=dormantDeviceSettings_.value(d.id);
        }
    }
    return settings;
}
void MainWindow::restoreWorkspaceDeviceSettings(const QJsonObject &settings) {
    dormantDeviceSettings_={};
    for(const auto &d:registry_.devices()){
        auto value=settings.value(d.id).toObject();QString error;
        if(d.kind==DeviceKind::Zlg200U&&canDevicePanel_){
            if(!canDevicePanel_->applyWorkspaceConfig(value,&error)){canDevicePanel_->applyWorkspaceConfig({});appendDiagnostic(error);}
        }else if(d.kind==DeviceKind::Serial){
#ifdef RADARDESK_HAVE_SERIALPORT
            if(serialPanel_){
                if(!serialPanel_->applyWorkspaceConfig("SERIAL:"+d.port,value,&error)){
                    serialPanel_->applyWorkspaceConfig("SERIAL:"+d.port,{});appendDiagnostic(error);
                }
                continue;
            }
#endif
            // Retain only safe serial format fields when built without QtSerialPort.
            // Use the same parser as the active form and project preflight; an
            // empty object still means no persisted dormant draft.
            WorkspaceSerialFormat v;
            if(!value.isEmpty()&&parseWorkspaceSerialFormat(value,&v))
                dormantDeviceSettings_[d.id]=QJsonObject{{"schema",1},{"baud",v.baud},{"dataBits",v.dataBits},
                    {"parity",QString(v.parity)},{"stopBits",v.stopBits}};
        }
    }
}
void MainWindow::tileWorkspaceControls() {
    if (!deviceFirst_ || !freeWorkspaceMode_ || !freeCanvas_)
        return;
    QStringList ordered{QString(), QString(), QString(), QString()};
    int visible = 0;
    bool diagnostic = true;
    for (const auto &view : registry_.views()) {
        if (!freeCanvas_->controlVisible(view.id))
            continue;
        ++visible;
        int slot = -1;
        switch (view.kind) {
        case ViewKind::Trace: slot = 0; break;
        case ViewKind::Console: slot = 1; break;
        case ViewKind::Log: slot = 2; break;
        case ViewKind::Uart: slot = 3; break;
        default: break;
        }
        if (slot < 0 || !ordered.at(slot).isEmpty()) {
            diagnostic = false;
            continue;
        }
        ordered[slot] = view.id;
    }
    if (diagnostic && visible == 4 && freeCanvas_->arrangeDiagnosticTiled(ordered)) {
        statusBar()->showMessage(QStringLiteral("四窗数据优先平铺 · 窄屏可滚动或聚焦 · 不改变数据、订阅与授权"), 3000);
        return;
    }
    freeCanvas_->arrangeTiled();
}
void MainWindow::toggleWorkspaceFocus(){
    if(!deviceFirst_)return;
    if(freeWorkspaceMode_){
        if(freeCanvas_)freeCanvas_->toggleFocused();
        return;
    }
    QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
    if(workspaceFocus_){
        workspaceFocus_=false;
        const auto previous=hiddenForTx_;
        if(!layoutBeforeTx_.isEmpty()&&restoreState(layoutBeforeTx_,2)) {
            // Restores the exact Qt dock split/group/visibility, not merely a
            // sequence of show() calls that can alter the active dock tab.
        } else for(auto *dock:previous)if(dock)dock->show();
        hiddenForTx_.clear();layoutBeforeTx_.clear();
        if(workspaceFocusAction_)workspaceFocusAction_->setText(QStringLiteral("聚焦当前主控件"));
    }else{
        if(!tabs_->currentWidget()||!tabs_->count()){statusBar()->showMessage(QStringLiteral("先显示一个主控件标签页"),3000);return;}
        layoutBeforeTx_=saveState(2);hiddenForTx_.clear();
        workspaceFocus_=true;
        for(auto *dock:findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly))
            if(!dock->isHidden()&&!dock->isFloating()){
                hiddenForTx_.append(dock);dock->hide();
            }
        if(workspaceFocusAction_)workspaceFocusAction_->setText(QStringLiteral("恢复控件布局"));
        statusBar()->showMessage(QStringLiteral("仅聚焦显示 · 采集、记录、授权和订阅不变 · Ctrl+Shift+M 恢复"),4000);
    }
    workspacePresentationChanging_=false;
    selectVisibleWorkspaceView({},true);updateWorkspaceTree();
}
void MainWindow::showWorkspaceDevice(const QString &id) {
    const auto d=registry_.device(id);if(!d)return;
    if(workspaceFocus_)toggleWorkspaceFocus();
    if(d->kind==DeviceKind::EthernetPlanned){
        statusBar()->showMessage(QStringLiteral("Ethernet 仅为项目规划配置；无采集/发送端点"),5000);
        return;
    }
    QDockWidget *dock=nullptr;
    if(d->kind==DeviceKind::Zlg200U&&canDevicePanel_){
        canDevicePanel_->setWorkspaceDevice(d->canIndex,d->id);dock=canDeviceDock_;
    }
#ifdef RADARDESK_HAVE_SERIALPORT
    if(d->kind==DeviceKind::Serial&&serialPanel_){
        if(!serialPanel_->selectWorkspaceSource("SERIAL:"+d->port))return;
        workspaceSerialConfigId_=id;dock=serialDock_;
    }
#endif
    if(!dock){statusBar()->showMessage(QStringLiteral("当前构建未包含此设备驱动；仍可保存离线配置"),5000);return;}
    dock->setWindowTitle(displayDevice(*d)+QStringLiteral(" · 设备配置"));
    dock->show();dock->raise();
    resizeDocks({dock},{qMin(460,qMax(350,width()/3))},Qt::Horizontal);
    syncActivityRail();
}
void MainWindow::openPhysicalEndpointTrace(const QString &endpointId) {
    const auto endpoint = registry_.endpoint(endpointId);
    if (!deviceFirst_ || hub_->replayMode() || !endpoint || endpoint->kind != DeviceKind::Zlg200U) {
        statusBar()->showMessage(QStringLiteral("该物理端点已不可用，或正在回放；未更改任何接收窗。"), 4000);
        return;
    }
    const auto views = registry_.views();
    QSet<QString> visible;
    for (const auto &v : views)
        if (v.kind == ViewKind::Trace && workspaceViewVisible(v.id, true))
            visible.insert(v.id);
    const auto match = readerForEndpoint(views, endpointId, workspaceCompactTarget(), visible);
    if (!match.isEmpty()) {
        showWorkspaceView(match);
        return;
    }
    QString id, err;
    if (!addWorkspaceView(ViewKind::Trace, {}, {}, &id, &err)) {
        statusBar()->showMessage(warnText(err), 4000);
        return;
    }
    // Preserve every existing blank/filtered/differently bound reader. Only the new view may be bound.
    if (hub_->replayMode() || !registry_.endpoint(endpointId) || !bindWorkspaceView(id, endpointId, &err)) {
        removeWorkspaceView(id);
        statusBar()->showMessage(warnText(err), 4000);
        return;
    }
    showWorkspaceView(id);
    statusBar()->showMessage(
        QStringLiteral("已打开 %1 接收窗。此操作不会连接设备或发送报文。").arg(endpoint->channel), 3000);
}
void MainWindow::ensureWorkspaceView(ViewKind kind) {
    for(const auto &v:registry_.views())if(v.kind==kind){showWorkspaceView(v.id);return;}
    QString e;if(!addWorkspaceView(kind,{}, {},nullptr,&e))statusBar()->showMessage(warnText(e),4000);
}
bool MainWindow::addWorkspaceView(ViewKind kind,const QString &requested,const QString &name,QString *created,QString *error) {
    if(!deviceFirst_)return false;
    if(workspaceFocus_)toggleWorkspaceFocus();
    if(!multiple(kind))for(const auto &v:registry_.views())if(v.kind==kind){
        // Shared project-level tools (and the centralized CAN send plan) are singletons.
        showWorkspaceView(v.id);if(created)*created=v.id;return true;
    }
    QString base=QString::fromLatin1(info(kind).id), id=requested;
    int number=1;if(id.isEmpty()){
        id=base;while(registry_.view(id)){id=base+QString::number(++number);}
    }
    const QString display=name.trimmed().isEmpty()?title(kind)+(number>1?QStringLiteral(" #%1").arg(number):QString()):name.trimmed();
    for(const auto &v:views)if(id==QString::fromLatin1(v.id)&&kind!=v.kind){
        if(error)*error=QStringLiteral("控件标识与保留类型冲突");
            return false;
    }
    if(!registry_.addView(kind,id,display,error))return false;
    if(!createWorkspaceViewUi(*registry_.view(id))){
        registry_.removeView(id);if(error)*error=QStringLiteral("控件创建失败");return false;
    }
    if(created)*created=id;
    refreshWorkspaceBindings();showWorkspaceView(id);
    if(!freeWorkspaceMode_&&(kind==ViewKind::Console||kind==ViewKind::Log||kind==ViewKind::Uart)){
        QList<QDockWidget*> docks;QList<int> widths;
        for(const auto &v:registry_.views())if(v.kind==ViewKind::Console||v.kind==ViewKind::Log||v.kind==ViewKind::Uart){
            const auto it=workspaceViews_.constFind(v.id);
            if(it!=workspaceViews_.cend()&&it->dock&&it->dock->isVisible()&&!it->dock->isFloating()){
                docks<<it->dock;widths<<300;
            }
        }
        if(docks.size()>1)resizeDocks(docks,widths,Qt::Horizontal);
        if(auto *dock=workspaceViews_[id].dock)
            resizeDocks({dock},{qBound(150,height()/3,285)},Qt::Vertical);
    }
    updateWorkspaceTree();syncWorkspaceCanvas();return true;
}
void MainWindow::resetWorkspaceViewBinding(ManagedView &m) {
    if(m.trace)m.trace->setWorkspaceBinding({},false);
    if(m.terminal)m.terminal->setWorkspaceBinding({},false);
    if(m.tx)m.tx->setWorkspaceBinding({},false);
    if(m.uartInput)m.uartInput->clear();
    m.appliedBinding.clear();
}
bool MainWindow::bindWorkspaceView(const QString &id,const QString &endpoint,QString *error) {
    const auto profile=registry_.view(id);if(!profile||!workspaceViews_.contains(id))return false;
    if(endpoint.startsWith("replay:")){
        const auto alias=endpoint.mid(7);
        const auto sources=hub_->replaySources();
        if(!hub_->replayMode() || !subscribesToReplay(profile->kind) ||
           !recordedAliases(sources,profile->kind).contains(alias)){
            if(error)*error=QStringLiteral("当前不可绑定回放通道");
            return false;
        }
        // Historical selector is transient. Keep the saved physical endpoint
        // identity for returning to the offline project after replay.
        replayViewBindings_[id]=alias;
    }else{
        if(!registry_.setBinding(id,endpoint,error))return false;
        replayViewBindings_.remove(id);
    }
    if(profile->binding!=endpoint||endpoint.startsWith("replay:")){
        resetWorkspaceViewBinding(workspaceViews_[id]);
        if(profile->kind==ViewKind::Tx||profile->kind==ViewKind::Console||profile->kind==ViewKind::Uart)stopTx();
    }
    refreshWorkspaceBindings();updateWorkspaceTree();return true;
}
bool MainWindow::createWorkspaceViewUi(const ViewProfile &p) {
    if(workspaceViews_.contains(p.id))return false;
    ManagedView m;
    QWidget *body=nullptr;
    QDockWidget *dock=nullptr;
    const auto base=QString::fromLatin1(info(p.kind).id);
    if(p.kind==ViewKind::Trace){
        if(p.id==base){m.trace=trace_;}
        else {
            auto *tr=new TracePanel(hub_,this);tr->setObjectName("trace_"+p.id);m.trace=tr;m.dynamicContent=true;
            connectTraceSignalLink(tr);
            connect(tr,&TracePanel::eventSelected,this,&MainWindow::chooseEvent);
            connect(tr,&TracePanel::eventMarked,this,[this,tr](quint64 seq){chooseEvent(seq);markFrom(tr);});
            for(const auto &ch:{QString("CAN0"),QString("CAN1")}) {
                QHash<quint64, QString> names;
                if(const auto *db=tx_->databaseForChannel(ch))
                    for(const auto &message:db->messages())names[quint64(message.id)|(message.extended?0x80000000ULL:0ULL)]=message.name;
                tr->setDbcNames(ch,names);
            }
        }
        body=m.trace;
    }else if(p.kind==ViewKind::Console||p.kind==ViewKind::Log||p.kind==ViewKind::Uart){
        if(p.id==base)dock=p.kind==ViewKind::Console?consoleDock_:p.kind==ViewKind::Log?logDock_:uartDock_;
        else {
            const QString kind=p.kind==ViewKind::Console?"console":p.kind==ViewKind::Log?"log":"uart";
            dock=addTerminal(kind,"workspaceView_"+p.id,p.title);m.dynamicContent=true;
        }
        m.terminal=terminalForDock(dock);body=m.terminal;
        if(p.kind==ViewKind::Uart) {
            auto *uart=new QWidget(dock);uart->setObjectName("workspaceUartBody");
            auto *vl=new QVBoxLayout(uart);vl->setContentsMargins(0,0,0,0);vl->setSpacing(3);
            vl->addWidget(m.terminal,1);
#ifdef RADARDESK_HAVE_SERIALPORT
            auto *sender=new QWidget(uart);sender->setObjectName("workspaceUartCommandRow");
            auto *row=new QHBoxLayout(sender);row->setContentsMargins(4,0,4,3);
            m.uartInput=new QLineEdit(uart);m.uartInput->setPlaceholderText(QStringLiteral("真实串口发送"));
            m.uartInput->setToolTip(QStringLiteral("连接串口后可手动发送"));m.uartInput->setMaxLength(8192);
            m.uartInput->setObjectName("workspaceUartInput");
            m.uartHex=new QCheckBox(QStringLiteral("HEX"),uart);
            m.uartSuffix=new QComboBox(uart);m.uartSuffix->addItems({QStringLiteral("无结尾"),"LF","CRLF"});
            m.uartSend=new QPushButton(QStringLiteral("发送"),uart);m.uartSend->setObjectName("workspaceUartSend");m.uartSend->setEnabled(false);
            row->addWidget(m.uartInput,1);row->addWidget(m.uartHex);row->addWidget(m.uartSuffix);row->addWidget(m.uartSend);vl->addWidget(sender);
            m.terminal->setWorkspaceUartCommandRow(sender,m.uartSend);
            connect(m.uartSend,&QPushButton::clicked,this,[this,id=p.id]{sendWorkspaceUart(id);});
            connect(m.uartInput,&QLineEdit::returnPressed,this,[this,id=p.id]{sendWorkspaceUart(id);});
#endif
            body=uart;
        }
    }else if(p.kind==ViewKind::Tx){m.tx=tx_;body=txPage_;}
    else if(p.kind==ViewKind::Scope)body=scope_;
    else if(p.kind==ViewKind::Dbc)body=dbcBrowser_;
    else if(p.kind==ViewKind::Statistics)body=stats_;
    else if(p.kind==ViewKind::Sessions)body=sessions_;
    else if(p.kind==ViewKind::Timeline) {
        workspaceViews_.insert(p.id,m);
        return true;
    } else {
        dock=p.kind==ViewKind::Watch?watchDock_:p.kind==ViewKind::Health?healthDock_:
             p.kind==ViewKind::FaultRules?triggerDock_:propertyDock_;
        body=dock?dock->widget():nullptr;
    }
    if(!body)return false;
    m.content=body;
    m.dock=dock;
    m.pane=new SourcePane(body,WorkspaceRegistry::requiresBinding(p.kind),dock?static_cast<QWidget *>(dock):tabs_);
    m.pane->setObjectName("workspacePane_"+p.id);
    connect(m.pane,&SourcePane::bindingRequested,this,[this,id=p.id](const QString &source){
        QString e;if(!bindWorkspaceView(id,source,&e)){statusBar()->showMessage(warnText(e),4000);refreshWorkspaceBindings();}
    });
    if(dock){
        setDockCompact(dock,false); // a reused built-in dock starts with its ordinary title
        dock->setWidget(m.pane);dock->setWindowTitle(p.title);
        dock->setMinimumHeight(104);
        // Central Qt docking supports dragging, split/tab/floating and geometry persistence.
        dock->setAllowedAreas(Qt::AllDockWidgetAreas);
        dock->setFeatures(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
        dock->hide();
    }
    if(m.trace){m.trace->setOuterBindingHeader(true);m.trace->resetWorkspaceConfiguration();}
    if(m.terminal){m.terminal->setOuterBindingHeader(true);m.terminal->resetWorkspaceConfiguration();}
    resetWorkspaceViewBinding(m);
    workspaceViews_.insert(p.id,m);
    if(dock)observeWorkspaceDock(dock);
    return true;
}
void MainWindow::showWorkspaceView(const QString &id) {
    const auto p=registry_.view(id);if(!p||!workspaceViews_.contains(id))return;
    auto &m=workspaceViews_[id];
    if(workspaceFocus_&&m.dock)toggleWorkspaceFocus();
    workspaceLastView_=id;
    if(freeWorkspaceMode_){
        if(freeCanvas_){
            {QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);
             workspacePages_->setCurrentWidget(freeCanvas_);
             attachWorkspaceCanvasControl(id,true);
             freeCanvas_->setControlVisible(id,true);freeCanvas_->activateControl(id);}
            if(p->kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(true);}
        }
        syncWorkspaceCanvas();selectVisibleWorkspaceView(id);updateWorkspaceTree();return;
    }
    if(p->kind==ViewKind::Timeline){
        if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(true);}
        if(auto *t=findChild<QWidget *>("unifiedTimeline"))t->show();
    }else if(m.dock){
        m.dock->show();m.dock->raise();

    }else if(m.pane){
        if(tabs_->indexOf(m.pane)<0)tabs_->addTab(m.pane,theme::icon(iconName(p->kind)),p->title);
        m.pane->show();
        tabs_->setCurrentWidget(m.pane);
    }
    syncWorkspaceCanvas();syncActivityRail();
}
bool MainWindow::removeWorkspaceView(const QString &id) {
    const auto p=registry_.view(id);if(!p||!workspaceViews_.contains(id))return false;
    if(workspaceFocus_)toggleWorkspaceFocus();
    {QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);if(freeWorkspaceMode_)detachWorkspaceCanvasControl(id);}
    forgetBookmarkView(id); // closing only hides; explicit deletion invalidates this instance
    auto m=workspaceViews_.take(id);
    registry_.removeView(id);replayViewBindings_.remove(id);
    forgetNamedWorkspaceView(id);
    // Remove historical free geometry for the deleted identity as well.
    auto cachedWindows=freeCanvasCache_.value("windows").toObject();cachedWindows.remove(id);
    freeCanvasCache_["windows"]=cachedWindows;QJsonArray cachedOrder;
    for(const auto &v:freeCanvasCache_.value("order").toArray())if(v.toString()!=id)cachedOrder.append(v);
    freeCanvasCache_["order"]=cachedOrder;if(freeCanvasCache_.value("active").toString()==id)freeCanvasCache_["active"]=QString();
    resetWorkspaceViewBinding(m);
    if(m.trace){m.trace->setOuterBindingHeader(false);m.trace->resetWorkspaceConfiguration();}
    if(m.terminal){m.terminal->setOuterBindingHeader(false);m.terminal->resetWorkspaceConfiguration();}
    if(m.tx)m.tx->clearWorkspaceDrafts();
    if(p->kind==ViewKind::Tx||p->kind==ViewKind::Console||p->kind==ViewKind::Uart)stopTx();
    if(p->kind==ViewKind::Timeline){
        if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(false);}
        if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->hide();
    }else if(m.pane) {
        if(tabs_->indexOf(m.pane)>=0)tabs_->removeTab(tabs_->indexOf(m.pane));
        if(m.dock){setDockCompact(m.dock,false);m.dock->hide();}
        // Keep the established primary widgets alive for cross-panel reference
        // and allow re-adding them. Dynamic instances are destroyed.
        if(m.dynamicContent){
            if(m.dock){removeDockWidget(m.dock);delete m.dock;}
            else delete m.pane;
        }else{
            QWidget *old=m.terminal?static_cast<QWidget*>(m.terminal):m.content;
            if(old){
                if(m.dock&&m.dock->objectName()!="workspacePrimary_"+id){old->setParent(m.dock);m.dock->setWidget(old);}
                else{old->setParent(tabs_);old->hide();}
            }
            m.pane->hide();
            if(m.dock&&m.dock->objectName()=="workspacePrimary_"+id){removeDockWidget(m.dock);delete m.dock;}
            else m.pane->deleteLater();
        }
    }
    if(workspaceLastView_==id)workspaceLastView_.clear();
    syncWorkspaceCanvas();selectVisibleWorkspaceView({});updateWorkspaceTree();return true;
}
void MainWindow::refreshWorkspaceBindings() {
    if(!workspaceReady_||workspaceRefreshing_)return;
    QScopedValueRollback<bool> busy(workspaceRefreshing_,true);
    const auto archive=hub_->replayArchive();
    if (!archive || workspaceReplayArchive_.lock()!=archive) {
        // Aliases are scoped to one validated archive, even if a second file
        // contains the same name. Never persist or auto-reapply this override.
        if (!replayViewBindings_.isEmpty() || archive || !workspaceReplayArchive_.expired())
            workspaceTreeSignature_.clear();
        replayViewBindings_.clear();
        workspaceReplayArchive_=archive;
    }
    const auto sources=hub_->replaySources();
    const auto endpoints=registry_.endpoints();
    for(const auto &p:registry_.views()){
        auto it=workspaceViews_.find(p.id);
        if(it==workspaceViews_.end()||!it->pane)continue;
        auto &m=it.value();
        if(!WorkspaceRegistry::requiresBinding(p.kind)){m.pane->setStatus(QStringLiteral("工程级控件 · 独立窗口"),"info");continue;}
        QList<QPair<QString,QString>> options;
        const bool replayReader=hub_->replayMode()&&subscribesToReplay(p.kind);
        const auto &aliases=recordedAliases(sources,p.kind);
        for(const auto &ep:endpoints)if(isCompatible(p.kind,ep.kind)){
            const auto d=registry_.device(ep.deviceId);
            const bool matched=replayReader&&ep.id==p.binding&&!replayViewBindings_.contains(p.id)&&aliases.contains(ep.channel);
            const auto prefix=matched?QStringLiteral("同名回放 · "):replayReader?QStringLiteral("工程设备 · "):QString();
            options.append({ep.id,prefix+(d?d->label:QString())+QStringLiteral(" / ")+endpointName(ep)});
        }
        if(replayReader)for(const auto &alias:aliases)
            options.append({"replay:"+alias,QStringLiteral("离线记录 / ")+alias});
        const auto ep=registry_.endpoint(p.binding);
        const QString replayAlias=replayViewBindings_.value(p.id);
        const QString selected=!replayAlias.isEmpty()?"replay:"+replayAlias:p.binding;
        const QString requested=!replayAlias.isEmpty()?replayAlias:(ep?ep->channel:QString());
        const bool useReplay=replayReader && aliases.contains(requested);
        const QString channel=replayReader&&!useReplay ? QString() : requested;
        bool online=false,armed=false;quint64 gen=0;
        if(ep&&!hub_->replayMode()){
            if(ep->kind==DeviceKind::Zlg200U&&canDevicePanel_){
                const auto d=registry_.device(ep->deviceId);
                online=d&&canDevicePanel_->isReceiving()&&canDevicePanel_->activeDeviceIndex()==d->canIndex&&hub_->externalCanChannels().contains(channel);
                gen=online?hub_->externalCanGeneration():0;
                armed=online&&hub_->txArmed()&&hub_->externalCanTxMode();
            }
#ifdef RADARDESK_HAVE_SERIALPORT
            if(ep->kind==DeviceKind::Serial&&serialPanel_){
                online=serialPanel_->activeSources().contains(channel);
                gen=online?serialPanel_->sourceGeneration(channel):0;
                armed=online&&gen&&serialPanel_->sourceTxStatus(channel).capable;
            }
#endif
        }
        if(m.appliedBinding!=selected){
            resetWorkspaceViewBinding(m);m.appliedBinding=selected;
        }
        if(m.trace)m.trace->setWorkspaceBinding(channel,online,gen,useReplay);
        if(m.terminal)m.terminal->setWorkspaceBinding(channel,online,gen,useReplay);
        if(m.tx)m.tx->setWorkspaceBinding(channel,online,gen);
        const QString emptyReplayHint=!replayReader||useReplay?QString():!archive?
            QStringLiteral("记录已失效。请重新打开并校验原始文件。"):
            QStringLiteral("从上方选择记录中已观察到的通道；回放不会连接物理设备。");
        m.pane->setSources(options,selected,replayReader?sourceNotes(sources,p.kind):QStringList{},emptyReplayHint);
        m.pane->setBound(!channel.isEmpty());
        QString status,tone="muted";
        if(channel.isEmpty())status=QStringLiteral("未绑定 · 尚无数据");
        else if(useReplay){status=QStringLiteral("离线回放 · 按记录通道 · 禁发");tone="info";}
        else if(ep && ep->kind==DeviceKind::Serial){
            status=!online?QStringLiteral("串口离线"):armed?QStringLiteral("串口 · 可发送"):QStringLiteral("串口 · 只收");
            if(online)tone=armed?"warning":"success";
        }else if(online){
            status=canDevicePanel_?canDevicePanel_->stateText():QStringLiteral("已连接");
            tone=canDevicePanel_&&canDevicePanel_->isActiveBench()?"warning":"success";
        }else status=QStringLiteral("设备离线");
        if(p.kind==ViewKind::Log)status=channel.isEmpty()?QStringLiteral("未绑定 · 只收"):useReplay?QStringLiteral("回放 · 只收"):online?QStringLiteral("已连接 · 只收"):QStringLiteral("离线 · 只收");
        if(replayReader&&!useReplay){
            status=!archive?QStringLiteral("回放失效 · 禁发"):
                requested.isEmpty()?QStringLiteral("回放 · 未绑定 · 禁发"):
                p.kind==ViewKind::Uart&&sources.uartLimited?QStringLiteral("未列入来源清单 · 禁发"):
                QStringLiteral("未观察到此来源数据 · 禁发");
        }
        if(replayReader&&p.kind==ViewKind::Uart&&sources.uartLimited)
            status+=QStringLiteral(" · 仅列前 %1 路").arg(ReplaySources::MaxUartAliases);
        m.pane->setStatus(status,tone);
        if(m.uartSend)m.uartSend->setEnabled(armed&&!hub_->replayMode());
        if(m.uartInput){
            if(!armed&&!m.uartInput->text().isEmpty())m.uartInput->clear();
            m.uartInput->setEnabled(armed&&!hub_->replayMode());
        }
    }
    syncWorkspaceCanvas();
    // The Inspector must describe the just-applied exact source, not the
    // previous binding until the next periodic state tick.
    if(txFocus_)updateInspector();
}
void MainWindow::sendWorkspaceUart(const QString &id) {
#ifdef RADARDESK_HAVE_SERIALPORT
    auto p=registry_.view(id);
    if(!p||p->kind!=ViewKind::Uart||hub_->replayMode()||!serialPanel_||!workspaceViews_.contains(id))return;
    auto ep=registry_.endpoint(p->binding);
    auto &m=workspaceViews_[id];
    if(!ep||!m.uartInput||!m.uartHex||!m.uartSuffix)return;
    QPointer<QLineEdit> originalInput=m.uartInput;
    QPointer<QCheckBox> originalHex=m.uartHex;
    QPointer<QComboBox> originalSuffix=m.uartSuffix;
    const auto source=ep->channel, binding=p->binding, input=m.uartInput->text();
    const auto generation=serialPanel_->sourceGeneration(source);
    if(!generation||!serialPanel_->sourceTxStatus(source).capable)return;
    const auto suffix=m.uartSuffix->currentIndex()==1?QByteArray("\n"):m.uartSuffix->currentIndex()==2?QByteArray("\r\n"):QByteArray();
    const bool hex=m.uartHex->isChecked();QByteArray bytes;QString error;
    if(!drivers::parseSerialPayload(input,hex,suffix,&bytes,&error)){statusBar()->showMessage(error,4000);return;}
    if(QMessageBox::question(this,QStringLiteral("确认真实 UART 单次发送"),
        QStringLiteral("端口 %1\n%2 字节\n%3\n确认仅此次发送？").arg(source).arg(bytes.size()).arg(QString::fromLatin1(bytes.left(64).toHex(' '))),
        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    const auto current=registry_.view(id);
    if(!current||current->binding!=binding||!workspaceViews_.contains(id)||hub_->replayMode()||
       serialPanel_->sourceGeneration(source)!=generation||!serialPanel_->sourceTxStatus(source).capable){
        statusBar()->showMessage(QStringLiteral("端口状态已变化，本次未发送"),4500);return;
    }
    auto &now=workspaceViews_[id];
    if(!originalInput||!originalHex||!originalSuffix||now.uartInput!=originalInput.data()||now.uartHex!=originalHex.data()||now.uartSuffix!=originalSuffix.data())return;
    if(now.uartInput->text()!=input||now.uartHex->isChecked()!=hex||
        (now.uartSuffix->currentIndex()==1?QByteArray("\n"):now.uartSuffix->currentIndex()==2?QByteArray("\r\n"):QByteArray())!=suffix)return;
    if(serialPanel_->sendWorkspaceBytes(source,generation,bytes,&error)){
        now.uartInput->clear();statusBar()->showMessage(QStringLiteral("已排队；驱动确认不代表线上成功"),3500);
    }else statusBar()->showMessage(warnText(error),4500);
#else
    Q_UNUSED(id);
#endif
}
void MainWindow::updateDeviceDockCorners() {
    if (!deviceFirst_) return;
    // In a narrow docked workspace, three terminal panes need the bottom strip
    // across the window. Keeping the Explorer's corner full-height clipped
    // complete timestamped rows and made its independent Settings hit area compete for space.
    const bool fullBottom = !freeWorkspaceMode_ && width() < 1100;
    const auto left = fullBottom ? Qt::BottomDockWidgetArea : Qt::LeftDockWidgetArea;
    const auto right = fullBottom ? Qt::BottomDockWidgetArea : Qt::RightDockWidgetArea;
    if (corner(Qt::BottomLeftCorner) != left) setCorner(Qt::BottomLeftCorner,left);
    if (corner(Qt::BottomRightCorner) != right) setCorner(Qt::BottomRightCorner,right);
}
void MainWindow::updateDeviceToolbarDensity() {
    if(!deviceFirst_)return;
    if(auto *bar=findChild<WorkspaceCommandBar *>("mainToolbar"))
        bar->adaptToWindow(size());
}
bool MainWindow::workspaceKindVisible(ViewKind kind) const {
    for(const auto &p:registry_.views())if(p.kind==kind&&workspaceViewVisible(p.id,true))return true;
    return false;
}
void MainWindow::updateCanvasActions() {
    if(!freeLayoutAction_)return;
    QSignalBlocker b(freeLayoutAction_);
    freeLayoutAction_->setChecked(freeWorkspaceMode_);
    freeLayoutAction_->setText(freeWorkspaceMode_?QStringLiteral("自由布局"):QStringLiteral("停靠布局"));
    if(auto *menu=findChild<QToolButton*>("workspaceLayoutMenu"))menu->setText(freeLayoutAction_->text());
    freeLayoutAction_->setToolTip(freeWorkspaceMode_?QStringLiteral("自由画布：拖动每个控件标题栏和边缘，独立调整位置和尺寸；点击切换停靠布局（Ctrl+Shift+L）"):
        QStringLiteral("停靠布局：分栏、页签及外部浮窗；点击切换自由画布（Ctrl+Shift+L）"));
    bool visible=false;if(freeCanvas_)for(const auto &id:freeCanvas_->controlIds())visible|=freeCanvas_->controlVisible(id);
    if(canvasTileAction_)canvasTileAction_->setEnabled(freeWorkspaceMode_&&visible);
    if(canvasCascadeAction_)canvasCascadeAction_->setEnabled(freeWorkspaceMode_&&visible);
    if(workspaceFocusAction_)workspaceFocusAction_->setText(freeWorkspaceMode_?QStringLiteral("最大化 / 恢复当前控件"):
        workspaceFocus_?QStringLiteral("恢复控件布局"):QStringLiteral("聚焦当前主控件"));
    updateWorkspaceCompactAction();
    updateDeviceToolbarDensity();
}
QStringList MainWindow::logicalDockTabs() const {
    QStringList ordered;
    const auto consider=[&](const QString &id){
        const auto p=registry_.view(id);const auto m=workspaceViews_.constFind(id);
        if(p&&m!=workspaceViews_.cend()&&p->kind!=ViewKind::Timeline&&!m->dock&&m->pane&&workspaceViewVisible(id,true)&&!ordered.contains(id))ordered.append(id);
    };
    if(freeWorkspaceMode_){for(const auto &id:dockTabsBeforeFree_)consider(id);}
    else for(int i=0;i<tabs_->count();++i)for(const auto &p:registry_.views()){
        const auto m=workspaceViews_.constFind(p.id);
        if(m!=workspaceViews_.cend()&&m->pane==tabs_->widget(i)&&!m->dock){consider(p.id);break;}
    }
    for(const auto &p:registry_.views())consider(p.id);
    return ordered;
}
QByteArray MainWindow::workspaceDockState() const {
    if(workspaceFocus_&&!layoutBeforeTx_.isEmpty())return layoutBeforeTx_;
    if(freeWorkspaceMode_&&!dockLayoutBeforeFree_.isEmpty()){
        QSet<QString> now;for(const auto &p:registry_.views())now.insert(p.id);
        if(now==dockViewsBeforeFree_)return dockLayoutBeforeFree_;
    }
    return saveState(2);
}
void MainWindow::attachWorkspaceCanvasControl(const QString &id,bool visible) {
    if(!freeCanvas_||freeCanvas_->window(id))return;
    const auto p=registry_.view(id);auto it=workspaceViews_.find(id);
    if(!p||it==workspaceViews_.end())return;
    QWidget *body=it->pane;
    if(p->kind==ViewKind::Timeline)body=findChild<QWidget*>("unifiedTimeline");
    if(!body)return;
    if(it->pane)it->pane->setCompactBodyScrolling(true);
    if(it->pane&&tabs_->indexOf(it->pane)>=0)tabs_->removeTab(tabs_->indexOf(it->pane));
    if(it->dock)it->dock->hide();
    body->hide();
    const QSize initialSize = p->kind==ViewKind::Tx ? QSize(940,550) : QSize();
    if(freeCanvas_->addControl(id,p->title,body,visible,iconName(p->kind),initialSize)&&it->compactTitle)
        freeCanvas_->setControlCompact(id,true);
}
void MainWindow::detachWorkspaceCanvasControl(const QString &id) {
    if(!freeCanvas_||!freeCanvas_->window(id))return;
    const auto p=registry_.view(id);auto it=workspaceViews_.find(id);
    if(!p||it==workspaceViews_.end())return;
    auto *body=freeCanvas_->takeControl(id);
    if(!body)return;
    if(it->pane)it->pane->setCompactBodyScrolling(false);
    if(p->kind==ViewKind::Timeline){body->setParent(centralWidget());centralWidget()->layout()->addWidget(body);body->hide();}
    else if(it->dock){it->dock->setWidget(body);it->dock->hide();}
    else{body->setParent(tabs_);body->hide();}
}
void MainWindow::setWorkspaceFreeLayout(bool enabled) {
    if(!deviceFirst_||!freeCanvas_||freeWorkspaceMode_==enabled){updateCanvasActions();return;}
    if(workspaceFocus_)toggleWorkspaceFocus();
    const auto selected=workspaceLastView_;
    const bool explorerVisible=projectDock_&&!projectDock_->isHidden();
    QHash<QString,bool> visibility;QSet<QString> ids;
    for(const auto &p:registry_.views()){visibility[p.id]=workspaceViewVisible(p.id);ids.insert(p.id);}
    {
        QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);
        if(enabled){
            dockLayoutBeforeFree_=saveState(2);dockTabsBeforeFree_=logicalDockTabs();dockViewsBeforeFree_=ids;
            freeWorkspaceMode_=true;
            if(std::any_of(visibility.cbegin(),visibility.cend(),[](bool v){return v;}))workspacePages_->setCurrentWidget(freeCanvas_);
            for(const auto &p:registry_.views())attachWorkspaceCanvasControl(p.id,visibility.value(p.id));
            if(freeCanvasCache_.value("schema").toInt()==1){
                // Remember geometry from the prior free view; real visibility is
                // taken from the current dock presentation, not a stale snapshot.
                auto saved=freeCanvasCache_;auto windows=saved.value("windows").toObject();
                for(const auto &id:windows.keys()){
                    if(!ids.contains(id)){windows.remove(id);continue;}
                    auto item=windows.value(id).toObject();item["visible"]=visibility.value(id);
                    item["compact"]=workspaceControlCompact(id);
                    if(!visibility.value(id))item["maximized"]=false;
                    windows[id]=item;
                }
                QJsonArray order;for(const auto &v:saved.value("order").toArray())if(windows.contains(v.toString()))order.append(v);
                saved["windows"]=windows;saved["order"]=order;
                if(!windows.contains(saved.value("active").toString())||!visibility.value(saved.value("active").toString()))saved["active"]=QString();
                freeCanvas_->applyPresentation(saved);
            }
        }else{
            freeCanvasCache_=freeCanvas_->presentation();
            auto order=logicalDockTabs();
            freeWorkspaceMode_=false;
            for(const auto &p:registry_.views())detachWorkspaceCanvasControl(p.id);
            if(ids==dockViewsBeforeFree_&&!dockLayoutBeforeFree_.isEmpty())restoreState(dockLayoutBeforeFree_,2);
            // Ensure Qt state cannot re-show a logically hidden/removed pane.
            for(const auto &p:registry_.views()){
                auto &m=workspaceViews_[p.id];const bool visible=visibility.value(p.id);
                if(p.kind==ViewKind::Timeline){if(auto *body=findChild<QWidget*>("unifiedTimeline"))body->setVisible(visible);}
                else if(m.dock){setDockCompact(m.dock,m.compactTitle);m.dock->setVisible(visible);}
                else if(m.pane&&visible&&tabs_->indexOf(m.pane)<0)tabs_->addTab(m.pane,theme::icon(iconName(p.kind)),p.title);
            }
            int target=0;for(const auto &id:order){auto it=workspaceViews_.constFind(id);if(it==workspaceViews_.cend()||!it->pane||it->dock)continue;
                const int i=tabs_->indexOf(it->pane);if(i>=0&&i!=target)tabs_->tabBar()->moveTab(i,target);if(i>=0)++target;
            }
            hideUnregisteredDocks();
            if(projectDock_)projectDock_->setVisible(explorerVisible);
        }
        for(const auto &p:registry_.views())if(p.kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(visibility.value(p.id));}
        syncWorkspaceCanvas();
    }
    updateDeviceDockCorners();
    selectVisibleWorkspaceView(selected,true);updateWorkspaceTree();
    if(!restoring_&&!workspacePresentationChanging_)statusBar()->showMessage(enabled?
        QStringLiteral("自由画布：可独立拖动标题、八方向调整大小，双击标题最大化；不改变数据源和授权"):
        QStringLiteral("停靠布局：分栏、标签组、外部浮窗；数据源和授权不变"),4000);
}

void MainWindow::syncWorkspaceCanvas() {
    if(!workspacePages_||!welcome_)return;
    welcome_->setCounts(int(registry_.devices().size()),int(registry_.views().size()));
    if(freeWorkspaceMode_&&freeCanvas_){
        bool hasVisible=false;for(const auto &id:freeCanvas_->controlIds())hasVisible|=freeCanvas_->controlVisible(id);
        workspacePages_->setCurrentWidget(hasVisible?static_cast<QWidget*>(freeCanvas_):static_cast<QWidget*>(welcome_));
    }else workspacePages_->setCurrentWidget(tabs_->count()?static_cast<QWidget*>(tabs_):static_cast<QWidget*>(welcome_));
    updateCanvasActions();
}
void MainWindow::updateWorkspaceTree() {
    if(!tree_)return;
    QString active;
    if(canDevicePanel_&&canDevicePanel_->isBusy())active+=QString::number(canDevicePanel_->activeDeviceIndex())+QString::number(canDevicePanel_->isReceiving())+hub_->externalCanChannels().join(",");
#ifdef RADARDESK_HAVE_SERIALPORT
    if(serialPanel_) active+=serialPanel_->activeSources().join(",");
#endif
    QString replayBindings;for(const auto &p:registry_.views())replayBindings+=replayViewBindings_.value(p.id)+"|"+(workspaceViewVisible(p.id,true)?"V":"H")+(workspaceControlCompact(p.id)?"C":"N");
    QJsonObject failedDbc, mappedDbc;
    for (const auto &channel : {QStringLiteral("CAN0"), QStringLiteral("CAN1")}) {
        const auto problem = tx_->dbcLoadError(channel);
        const auto mapped = tx_->dbcPathForChannel(channel);
        if (!mapped.isEmpty()) mappedDbc[channel] = mapped;
        if (!problem.isEmpty())
            failedDbc[channel] = QJsonObject{{"path", tx_->configuredDbcPath(channel)}, {"error", problem}};
    }
    const QString signature=QString::fromUtf8(QJsonDocument(registry_.toJson()).toJson(QJsonDocument::Compact))+
      QString::fromUtf8(QJsonDocument(failedDbc).toJson(QJsonDocument::Compact))+
      QString::fromUtf8(QJsonDocument(mappedDbc).toJson(QJsonDocument::Compact))+
      active+replayBindings+projectPath_+referencedRecordPath_+recordPath_+QString::number(hub_->recording())+QString::number(hub_->replayMode())+QString::number(bool(hub_->replayArchive()))+QString::number(markerLabels_.size())+namedLayouts_.keys().join("|")+
      projectSearch_->text()+QString::number(int(theme::currentAppearance()));
    if(signature==workspaceTreeSignature_)return;
    workspaceTreeSignature_=signature;
    const auto archive=hub_->replayArchive();
    const bool replay=hub_->replayMode();
    const auto restorableKey=[&](QTreeWidgetItem *item)->QString {
        if(!item)return {};
        const auto key=item->data(0,Qt::UserRole).toString();
        if(!key.startsWith("mark:"))return key;
        const auto *m=dynamic_cast<const ExplorerBookmarkItem*>(item);
        if(!m || m->replay!=replay || !m->seq || key!=QStringLiteral("mark:%1").arg(m->seq) ||
           m->ns<0 || markerTimes_.value(m->seq,-1)!=m->ns)return {};
        if(replay) return archive && m->archive.lock()==archive && !m->file.isEmpty() && m->file==markSession_ ? key : QString();
        return m->liveScene==sceneGeneration_ ? key : QString();
    };
    // Focus and selection are independent: refreshing must not reselect a Ctrl-deselected row.
    const auto current=restorableKey(tree_->currentItem());
    QSet<QString> selected;
    for(auto *item:tree_->selectedItems()) {
        const auto key=restorableKey(item);
        if(!key.isEmpty())selected.insert(key);
    }
    QSet<QString> collapsed;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->childCount() && !(*it)->isExpanded())
            collapsed.insert((*it)->data(0, Qt::UserRole).toString());
    QSignalBlocker block(tree_);tree_->clear();
    auto make=[&](QTreeWidgetItem *parent,const QString &label,const QString &key,const QString &glyph,theme::Tone tone=theme::Tone::Neutral){
        QTreeWidgetItem *item;
        if(key.startsWith("mark:")) {
            auto *m=new ExplorerBookmarkItem(parent,QStringList{label});
            m->seq=key.mid(5).toULongLong();m->ns=markerTimes_.value(m->seq,-1);
            m->replay=replay;m->archive=archive;m->file=markSession_;m->liveScene=sceneGeneration_;
            item=m;
        } else item=parent?new QTreeWidgetItem(parent,QStringList{label}):new QTreeWidgetItem(tree_,QStringList{label});
        item->setData(0,Qt::UserRole,key);item->setIcon(0,theme::icon(glyph,tone));item->setToolTip(0,label);
        if(key.startsWith("group:")){auto f=item->font(0);f.setBold(true);item->setFont(0,f);}
        if(key==current)tree_->setCurrentItem(item,0,QItemSelectionModel::NoUpdate);
        if(selected.contains(key))item->setSelected(true);
        return item;
    };
    auto *root = make(nullptr,
                      projectPath_.isEmpty() ? QStringLiteral("未命名工程")
                                             : QFileInfo(projectPath_).completeBaseName(),
                      "group:project", "project");
    auto *devices=make(root,QStringLiteral("物理设备  %1").arg(registry_.devices().size()),"group:devices","connect");
    for(const auto &d:registry_.devices()){
        bool online=false;
        if(d.kind==DeviceKind::Zlg200U)online=canDevicePanel_&&canDevicePanel_->activeDeviceIndex()==d.canIndex&&canDevicePanel_->isReceiving();
#ifdef RADARDESK_HAVE_SERIALPORT
        if(d.kind==DeviceKind::Serial)online=serialPanel_&&serialPanel_->activeSources().contains("SERIAL:"+d.port);
#endif
        const QString state=d.kind==DeviceKind::EthernetPlanned?QStringLiteral(" · 未实现"):online?QStringLiteral(" · RX"):QStringLiteral(" · 离线");
        const QString shortState=d.kind==DeviceKind::EthernetPlanned?QStringLiteral("规划"):online?QStringLiteral("RX"):QStringLiteral("离线");
        const auto deviceName = d.kind==DeviceKind::EthernetPlanned ? d.label : displayDevice(d);
        auto *node=make(devices,shortState+QStringLiteral(" · ")+deviceName,"device:"+d.id,d.kind==DeviceKind::Serial?"serial":"connect",
                        online?theme::Tone::Success:theme::Tone::Muted);
        node->setToolTip(0,displayDevice(d)+state);node->setData(0,Qt::AccessibleTextRole,displayDevice(d)+state);
        for(const auto &ep:registry_.endpoints())if(ep.deviceId==d.id){
            const bool up=online&&(d.kind==DeviceKind::Serial||hub_->externalCanChannels().contains(ep.channel));
            QString label=endpointName(ep)+(up?QStringLiteral(" · 已连接"):QStringLiteral(" · 未连接"));
            QString detail=label;
            if(ep.kind==DeviceKind::Zlg200U){
                const auto mapped=mappedDbc.value(ep.channel).toString();
                const bool failed=failedDbc.contains(ep.channel);
                if(failed)label+=QStringLiteral(" · DBC 待修复");
                else if(!mapped.isEmpty())label+=QStringLiteral(" · ")+QFileInfo(mapped).fileName();
                detail+=QStringLiteral("\n工程逻辑通道 %1 的 DBC：").arg(ep.channel)+
                        (failed?tx_->configuredDbcPath(ep.channel)+QStringLiteral("（映射加载失败）"):
                         mapped.isEmpty()?QStringLiteral("未映射"):mapped)+
                        QStringLiteral("\n右键可选择或更换 DBC；映射随工程保存，不绑定某台硬件。");
            }
            auto *item=make(node,label,"endpoint:"+ep.id,"connect",up?theme::Tone::Success:theme::Tone::Muted);
            item->setToolTip(0,QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped().replace('\n',QStringLiteral("<br>"))));
            item->setData(0,Qt::AccessibleTextRole,detail);
        }
    }
    make(devices,QStringLiteral("添加物理设备"),"add-device","add",theme::Tone::Primary);
    // Only an actual unresolved/invalid mapping adds an attention item. Keep
    // the ordinary device-first tree uncluttered and reuse the DBC dictionary.
    if (!failedDbc.isEmpty()) {
        auto *db = make(root, QStringLiteral("DBC 待修复 · %1").arg(failedDbc.size()), "group:dbc", "database");
        for (auto it = failedDbc.constBegin(); it != failedDbc.constEnd(); ++it) {
            const auto state = it.value().toObject();
            const auto configured = state.value("path").toString();
            const auto problem = state.value("error").toString();
            const auto label = it.key() + QStringLiteral(" · 映射加载失败") +
                               (configured.isEmpty() ? QString() : QStringLiteral(" · ") + QFileInfo(configured).fileName());
            const auto detail = label + QStringLiteral("\n") + configured + QStringLiteral("\n") + problem;
            auto *node = make(db, label, QStringLiteral("dbc:") + it.key(), "database", theme::Tone::Warning);
            node->setToolTip(0, QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped().replace('\n', QStringLiteral("<br>"))));
            node->setData(0, Qt::AccessibleTextRole, detail);
        }
    }
    auto *nodes=make(root,QStringLiteral("独立控件  %1").arg(registry_.views().size()),"group:views","grid");
    const auto sources=hub_->replaySources();
    for(const auto &v:registry_.views()){
        const auto ep=registry_.endpoint(v.binding);
        const bool hidden=!workspaceViewVisible(v.id,true);
        const QString shown=(v.title==title(v.kind)?shortTitle(v.kind):v.title);
        const bool reader=hub_->replayMode()&&subscribesToReplay(v.kind);
        const QString selected=replayViewBindings_.value(v.id);
        const QString requested=selected.isEmpty()?(ep?ep->channel:QString()):selected;
        const bool observed=reader&&recordedAliases(sources,v.kind).contains(requested);
        QString label, detail=v.title;
        if(observed){
            // Put the alias first: a renamed/hidden window must still be
            // identifiable in the narrow, right-elided Explorer.
            label=shortReplayAlias(requested,recordedAliases(sources,v.kind))+QStringLiteral(" 回放 · ")+shown;
            if(hidden)label+=QStringLiteral(" · 隐藏");
        } else {
            if(hidden)label+=QStringLiteral("隐藏 · ");
            if(reader&&!requested.isEmpty())label+=hub_->replayArchive()?QStringLiteral("无回放来源 · "):QStringLiteral("回放失效 · ");
            else if(WorkspaceRegistry::requiresBinding(v.kind)&&!ep)label+=QStringLiteral("未绑定 · ");
            label+=shown;
            if(ep&&!reader)label+=QStringLiteral(" · ")+endpointName(*ep);
        }
        if(WorkspaceRegistry::requiresBinding(v.kind)){
            auto device=ep?registry_.device(ep->deviceId):std::optional<DeviceProfile>{};
            detail+=QStringLiteral("\n工程物理绑定：")+(ep?(device?displayDevice(*device)+" / ":QString())+ep->channel:QStringLiteral("未绑定"));
        } else detail+=QStringLiteral("\n工程级控件");
        if(reader){
            detail+=QStringLiteral("\n实际回放来源：");
            if(observed)detail+=requested+(selected.isEmpty()?QStringLiteral("（匹配工程通道名，不代表同一硬件）"):QStringLiteral("（本次选择）"));
            else if(!hub_->replayArchive())detail+=QStringLiteral("记录失效");
            else if(requested.isEmpty())detail+=QStringLiteral("未选择");
            else detail+=v.kind==ViewKind::Uart&&sources.uartLimited?QStringLiteral("未列入有界来源清单"):QStringLiteral("记录中无匹配数据");
            detail+=QStringLiteral(" · 禁发");
        }
        if(hidden)detail+=QStringLiteral("\n隐藏");
        if(workspaceControlCompact(v.id))detail+=QStringLiteral("\n紧凑显示");
        auto *item=make(nodes,label,"view:"+v.id,iconName(v.kind),hidden?theme::Tone::Muted:(observed||ep)?theme::Tone::Primary:theme::Tone::Neutral);
        // Qt tooltips auto-detect rich text. Render file-supplied names literally.
        item->setToolTip(0,QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped().replace('\n',QStringLiteral("<br>"))));
        item->setData(0,Qt::AccessibleTextRole,detail);
    }
    make(nodes,QStringLiteral("添加控件"),"add-view","add",theme::Tone::Primary);
    if(!namedLayouts_.isEmpty()){
        auto *layouts=make(root,QStringLiteral("命名布局"),"group:layouts","layout");
        for(const auto &name:namedWorkspaces())make(layouts,name,"custom:"+name,"layout");
    }
    if(!referencedRecordPath_.isEmpty()){
        auto *records=make(root,QStringLiteral("关联原始记录"),"group:records","session");
        const bool invalid = hub_->replayMode() && !hub_->replayArchive();
        const auto status=hub_->recording()?QStringLiteral(" · 录制中"):
            invalid?QStringLiteral(" · 已失效"):hub_->replayMode()?QStringLiteral(" · 回放中"):QStringLiteral(" · 未打开");
        const auto fileName=QFileInfo(referencedRecordPath_).fileName();
        // Keep the invalid state visible even when a long filename is elided.
        const auto label=invalid?QStringLiteral("已失效 · ")+fileName:fileName+status;
        auto *linked=make(records,label,"record:linked","session",invalid?theme::Tone::Danger:theme::Tone::Neutral);
        const auto detail=referencedRecordPath_+status+
            (invalid?QStringLiteral("\n点击重新完整校验原始记录。"):QString{});
        linked->setToolTip(0,QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped().replace('\n',QStringLiteral("<br>"))));
        linked->setData(0,Qt::AccessibleTextRole,detail);
    }
    if (hasBookmarkSourceReview()) {
        auto *group = make(root, QStringLiteral("待核对的书签来源"), "group:pending-bookmarks", "bookmark");
        auto *action = make(group, QStringLiteral("核对来源，不自动定位…"), "review:bookmarks", "bookmark");
        action->setToolTip(
            0, QStringLiteral("旧版、内容不符或不同路径但内容相同的书签，在核对前不跳转、不删除。"));
    }
    if(!markers_.isEmpty()){
        auto *marks=make(root,QStringLiteral("当前书签"),"group:marks","bookmark");
        for(auto seq:markers_){
            auto *item=make(marks,QStringLiteral("#%1 · %2").arg(seq).arg(markerLabels_.value(seq)),"mark:"+QString::number(seq),"bookmark");
            item->setToolTip(0,QStringLiteral("<qt>%1<br/>单击定位 · 右键或 Delete 删除书签</qt>").arg(item->text(0).toHtmlEscaped()));
        }
    }
    for(QTreeWidgetItemIterator it(tree_);*it;++it)if((*it)->childCount())(*it)->setExpanded(!collapsed.contains((*it)->data(0,Qt::UserRole).toString()));
    if(projectSearch_) filterTree(projectSearch_->text());
    if(welcome_)welcome_->setCounts(int(registry_.devices().size()),int(registry_.views().size()));
}
void MainWindow::workspaceTreeMenu(const QPoint &pos) {
    auto *node=tree_->itemAt(pos);if(!node)return;
    const auto key=node->data(0,Qt::UserRole).toString();
    QMenu menu(tree_);
    if(key.startsWith("device:")||key.startsWith("endpoint:")){
        QString id=key.mid(7);
        if(key.startsWith("endpoint:")){auto ep=registry_.endpoint(key.mid(9));if(!ep)return;id=ep->deviceId;}
        if(!registry_.device(id))return;
        const auto endpoint = key.startsWith("endpoint:") ? registry_.endpoint(key.mid(9)) : std::optional<EndpointProfile>{};
        QAction *dbcAction = nullptr, *receiveAction = nullptr;
        if(endpoint && endpoint->kind == DeviceKind::Zlg200U &&
           (endpoint->channel == QStringLiteral("CAN0") || endpoint->channel == QStringLiteral("CAN1"))) {
            const auto ch = endpoint->channel;
            const auto op = !tx_->dbcLoadError(ch).isEmpty() ? QStringLiteral("重新关联 DBC…") :
                            tx_->configuredDbcPath(ch).isEmpty() ? QStringLiteral("导入 DBC…") : QStringLiteral("更换 DBC…");
            receiveAction = menu.addAction(theme::icon(iconName(ViewKind::Trace)),
                                           hub_->replayMode()
                                               ? QStringLiteral("在 %1 打开 CAN 接收（回放时不可用）").arg(ch)
                                               : QStringLiteral("在 %1 打开 CAN 接收").arg(ch));
            receiveAction->setObjectName("endpointOpenCanRx");
            receiveAction->setEnabled(!hub_->replayMode());
            dbcAction = menu.addAction(theme::icon("database"), ch + QStringLiteral(" · ") + op);
            dbcAction->setObjectName("endpointImportDbc");
            menu.addSeparator();
        }
        auto *cfg=menu.addAction(QStringLiteral("打开设备配置"));
        auto *edit=menu.addAction(QStringLiteral("编辑名称 / 物理标识…"));
        auto *remove=menu.addAction(QStringLiteral("移除设备配置（解除相关绑定）"));
        auto *selected=menu.exec(tree_->viewport()->mapToGlobal(pos));
        if(receiveAction && selected==receiveAction)openPhysicalEndpointTrace(endpoint->id);
        else if(dbcAction && selected==dbcAction) {
            if(registry_.endpoint(endpoint->id)) chooseDbcForChannel(endpoint->channel);
        }else if(selected==cfg)showWorkspaceDevice(id);
        else if(selected==edit)chooseEditWorkspaceDevice(id);
        else if(selected==remove){
            const auto d=registry_.device(id);
            if(!d)return;
            int dependent=0;for(const auto &v:registry_.views())if(v.binding.startsWith(id+"/"))++dependent;
            if(QMessageBox::question(this,QStringLiteral("移除设备配置"),QStringLiteral("移除 %1 并解除 %2 个控件绑定？保留原始记录和其他控件。").arg(d->label).arg(dependent),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            QString e;
            if(!removeWorkspaceDevice(id,&e))QMessageBox::information(this,QStringLiteral("不能移除"),warnText(e));
        }
    }else if(key.startsWith("view:")){
        const auto id=key.mid(5);auto p=registry_.view(id);if(!p)return;
        auto *show=menu.addAction(QStringLiteral("显示并聚焦"));
        auto *hide=menu.addAction(QStringLiteral("隐藏（不解除绑定）"));
        auto *compact=menu.addAction(QStringLiteral("隐藏标题栏（紧凑显示）"));
        compact->setObjectName("workspaceCompactTitleAction");
        compact->setCheckable(true);compact->setChecked(workspaceControlCompact(id));
        auto *rename=menu.addAction(QStringLiteral("重命名控件…"));
        auto *detach=!freeWorkspaceMode_&&workspaceViews_.contains(id)&&workspaceViews_[id].pane&&!workspaceViews_[id].dock
                    ?menu.addAction(QStringLiteral("移到可停靠窗口")):nullptr;
        auto *attach=!freeWorkspaceMode_&&workspaceViews_.contains(id)&&workspaceViews_[id].dock&&workspaceViews_[id].dock->objectName()=="workspacePrimary_"+id
                    ?menu.addAction(QStringLiteral("移回主标签页")):nullptr;
        auto *clear=WorkspaceRegistry::requiresBinding(p->kind)?menu.addAction(QStringLiteral("解除来源绑定")):nullptr;
        auto *remove=menu.addAction(QStringLiteral("删除控件"));
        auto *selected=menu.exec(tree_->viewport()->mapToGlobal(pos));
        if(selected==show)showWorkspaceView(id);
        else if(selected==compact)setWorkspaceControlCompact(id,!workspaceControlCompact(id));
        else if(selected==rename){
            bool ok=false;const auto name=QInputDialog::getText(this,QStringLiteral("重命名控件"),QStringLiteral("显示名称"),QLineEdit::Normal,p->title,&ok);
            QString e;if(ok&&!renameWorkspaceView(id,name,&e))QMessageBox::warning(this,QStringLiteral("无法重命名"),warnText(e));
        }
        else if(selected&&selected==detach)moveWorkspaceViewToDock(id);
        else if(selected&&selected==attach)moveWorkspaceViewToTabs(id);
        else if(selected&&selected==clear)bindWorkspaceView(id,{});
        else if(selected==remove)removeWorkspaceView(id);
        else if(selected==hide)hideWorkspaceView(id);
    }else if(key=="record:linked"&&!referencedRecordPath_.isEmpty()){
        auto *open=menu.addAction(QStringLiteral("打开只读回放"));
        auto *unlink=menu.addAction(QStringLiteral("清除工程记录引用（不删除原文件）"));
        unlink->setEnabled(!hub_->recording()&&!hub_->replayMode());
        const auto choice=menu.exec(tree_->viewport()->mapToGlobal(pos));
        if(choice==open){QString e;if(!openReplayWithView(referencedRecordPath_,&e,ReplayOpenView::PreserveWorkspace))QMessageBox::warning(this,QStringLiteral("无法打开记录"),warnText(e));}
        else if(choice==unlink&&!hub_->recording()&&!hub_->replayMode()){referencedRecordPath_.clear();recordPath_.clear();updateWorkspaceTree();}
    }else if(key=="add-device"||key=="group:devices"){
        if(menu.exec(tree_->viewport()->mapToGlobal(pos),menu.addAction(QStringLiteral("添加设备…"))))chooseWorkspaceDevice();
    }else if(key=="add-view"||key=="group:views"){
        if(menu.exec(tree_->viewport()->mapToGlobal(pos),menu.addAction(QStringLiteral("添加控件…"))))chooseWorkspaceView();
    }
}
bool MainWindow::workspaceViewVisible(const QString &id,bool logicalBeforeFocus) const {
    const auto p=registry_.view(id);
    const auto m=workspaceViews_.constFind(id);
    if(!p||m==workspaceViews_.cend())return false;
    if(freeWorkspaceMode_&&freeCanvas_)return freeCanvas_->controlVisible(id);
    if(p->kind==ViewKind::Timeline){
        auto *timeline=findChild<QWidget*>("unifiedTimeline");
        return timeline&&!timeline->isHidden();
    }
    if(m->dock)return !m->dock->isHidden()||(logicalBeforeFocus&&workspaceFocus_&&hiddenForTx_.contains(m->dock));
    return m->pane&&tabs_->indexOf(m->pane)>=0;
}
void MainWindow::observeWorkspaceDock(QDockWidget *dock) {
    if(!dock||dock->property("workspaceVisibilityObserved").toBool())return;
    dock->setProperty("workspaceVisibilityObserved",true);
    connect(dock,&QDockWidget::visibilityChanged,this,[this](bool){
        if(!workspaceReady_||workspacePresentationChanging_||restoring_)return;
        selectVisibleWorkspaceView({});updateWorkspaceTree();
    });
}
void MainWindow::selectVisibleWorkspaceView(const QString &preferred,bool preferCentral) {
    if(!deviceFirst_||!workspaceReady_||workspacePresentationChanging_)return;
    QString central;
    if(freeWorkspaceMode_&&freeCanvas_)central=freeCanvas_->activeControl();
    if(!freeWorkspaceMode_)if(auto *pane=tabs_->currentWidget())for(const auto &p:registry_.views()){
        const auto it=workspaceViews_.constFind(p.id);
        if(it!=workspaceViews_.cend()&&!it->dock&&it->pane==pane){central=p.id;break;}
    }
    QString chosen;
    if(!preferred.isEmpty()&&workspaceViewVisible(preferred))chosen=preferred;
    else if(preferCentral&&!central.isEmpty())chosen=central;
    else if(!workspaceLastView_.isEmpty()&&workspaceViewVisible(workspaceLastView_))chosen=workspaceLastView_;
    else if(!central.isEmpty())chosen=central;
    else for(const auto &p:registry_.views())if(workspaceViewVisible(p.id)){chosen=p.id;break;}
    if(!preferred.isEmpty()&&chosen==preferred){
        const auto it=workspaceViews_.constFind(chosen);
        if(it!=workspaceViews_.cend()){
            QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);
            if(freeWorkspaceMode_&&freeCanvas_)freeCanvas_->activateControl(chosen);
            else if(it->dock)it->dock->raise(); // already visible; never call show() during restore
            else if(it->pane&&tabs_->indexOf(it->pane)>=0)tabs_->setCurrentWidget(it->pane);
        }
    }
    workspaceLastView_=chosen;
    updateWorkspaceCompactAction();
    const auto current=registry_.view(chosen);
    txFocus_=current&&current->kind==ViewKind::Tx;
    if(txFocus_)updateInspector();
    syncActivityRail();
}
bool MainWindow::workspaceControlCompact(const QString &id) const {
    const auto it=workspaceViews_.constFind(id);
    return it!=workspaceViews_.cend()&&it->compactTitle;
}

QString MainWindow::workspaceCompactTarget() const {
    if(!deviceFirst_)return {};
    auto *focus=QApplication::focusWidget();
    if(focus&&tree_&&(focus==tree_||tree_->isAncestorOf(focus))&&tree_->currentItem()){
        const auto key=tree_->currentItem()->data(0,Qt::UserRole).toString();
        if(key.startsWith("view:")&&workspaceViews_.contains(key.mid(5)))return key.mid(5);
    }
    if(freeWorkspaceMode_&&freeCanvas_){
        auto id=freeCanvas_->activeControl();
        if(workspaceViews_.contains(id)&&workspaceViewVisible(id))return id;
    }
    if(focus)for(auto it=workspaceViews_.cbegin();it!=workspaceViews_.cend();++it)
        if(it->pane&&(focus==it->pane||it->pane->isAncestorOf(focus)))return it.key();
    if(workspaceViews_.contains(workspaceLastView_)&&workspaceViewVisible(workspaceLastView_))return workspaceLastView_;
    return {};
}

void MainWindow::updateWorkspaceCompactAction() {
    if(!workspaceCompactActiveAction_)return;
    const auto id=workspaceCompactTarget();
    const auto profile=registry_.view(id);
    workspaceCompactActiveAction_->setEnabled(bool(profile));
    workspaceCompactActiveAction_->setChecked(workspaceControlCompact(id));
    workspaceCompactActiveAction_->setToolTip(profile?QStringLiteral("%1 · 隐藏 / 恢复外层标题栏 · Ctrl+Alt+T").arg(profile->title):
        QStringLiteral("选择一个控件后隐藏 / 恢复其标题栏 · Ctrl+Alt+T"));
}

bool MainWindow::setWorkspaceControlCompact(const QString &id,bool compact) {
    auto it=workspaceViews_.find(id);
    if(!deviceFirst_||it==workspaceViews_.end()||!registry_.view(id))return false;
    {
        QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
        if(freeWorkspaceMode_&&freeCanvas_&&freeCanvas_->window(id)&&
           freeCanvas_->controlCompact(id)!=compact&&!freeCanvas_->setControlCompact(id,compact))
            return false;
        it->compactTitle=compact;
        if(it->dock)setDockCompact(it->dock,compact);
        // Keep the dormant canvas rectangle geometry unchanged; only the
        // chrome preference changes. Newly added windows get it on attach.
        auto windows=freeCanvasCache_.value("windows").toObject();
        if(windows.contains(id)){auto item=windows.value(id).toObject();item["compact"]=compact;windows[id]=item;freeCanvasCache_["windows"]=windows;}
    }
    updateWorkspaceCompactAction();
    if(!workspacePresentationChanging_&&!restoring_){updateWorkspaceTree();
        statusBar()->showMessage(compact?QStringLiteral("已隐藏外层标题栏，可在控件树右键或 Ctrl+Alt+T 恢复"):
            QStringLiteral("已恢复控件标题栏"),3500);}
    return true;
}

void MainWindow::restoreWorkspaceCompactPreferences(const QJsonObject &nodes) {
    for(const auto &p:registry_.views())if(nodes.contains(p.id))
        setWorkspaceControlCompact(p.id,nodes.value(p.id).toObject().value("compact").toBool(false));
}

bool MainWindow::hideWorkspaceView(const QString &id) {
    if(!registry_.view(id)||!workspaceViews_.contains(id))return false;
    if(workspaceFocus_)toggleWorkspaceFocus();
    {
        QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);
        auto &m=workspaceViews_[id];
        if(freeWorkspaceMode_&&freeCanvas_){
            freeCanvas_->setControlVisible(id,false);
            if(registry_.view(id)->kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(false);}
        }else if(m.dock)m.dock->hide();
        else if(m.pane&&tabs_->indexOf(m.pane)>=0){tabs_->removeTab(tabs_->indexOf(m.pane));m.pane->hide();}
        else if(registry_.view(id)->kind==ViewKind::Timeline){
            if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(false);}
            if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->hide();
        }
    }
    syncWorkspaceCanvas();selectVisibleWorkspaceView({},true);updateWorkspaceTree();return true;
}
void MainWindow::placeWorkspaceMainView(const QString &id,bool docked) {
    const auto profile=registry_.view(id);
    if(!profile||!primaryControl(profile->kind)||!workspaceViews_.contains(id))return;
    auto &m=workspaceViews_[id];if(!m.pane)return;
    const bool visible=workspaceViewVisible(id);
    QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
    if(docked&&!m.dock){
        if(tabs_->indexOf(m.pane)>=0)tabs_->removeTab(tabs_->indexOf(m.pane));
        auto *dock=new QDockWidget(profile->title,this);dock->setObjectName("workspacePrimary_"+id);
        dock->setAllowedAreas(Qt::AllDockWidgetAreas);
        dock->setFeatures(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
        dock->setWidget(m.pane);m.dock=dock;addDockWidget(Qt::RightDockWidgetArea,dock);
        observeWorkspaceDock(dock);setDockCompact(dock,m.compactTitle);dock->setVisible(visible);
    }else if(!docked&&m.dock&&m.dock->objectName()=="workspacePrimary_"+id){
        auto *dock=m.dock;
        QObject::disconnect(dock,nullptr,this,nullptr);
        // Reparent the live pane out of its obsolete dock before deleting
        // that dock; subscriptions, config and the pane's identity survive.
        m.pane->setParent(tabs_);m.dock=nullptr;
        removeDockWidget(dock);delete dock;
        if(visible)tabs_->addTab(m.pane,theme::icon(iconName(profile->kind)),profile->title);
        else m.pane->hide();
    }
}
void MainWindow::moveWorkspaceViewToDock(const QString &id) {
    if(freeWorkspaceMode_)setWorkspaceFreeLayout(false);
    if(workspaceFocus_)toggleWorkspaceFocus();
    placeWorkspaceMainView(id,true);
    showWorkspaceView(id);updateWorkspaceTree();
}
void MainWindow::moveWorkspaceViewToTabs(const QString &id) {
    if(freeWorkspaceMode_)setWorkspaceFreeLayout(false);
    if(workspaceFocus_)toggleWorkspaceFocus();
    placeWorkspaceMainView(id,false);
    showWorkspaceView(id);updateWorkspaceTree();
}
QJsonObject MainWindow::workspacePresentation() const {
    QJsonObject nodes;QJsonArray tabs;
    for(const auto &p:registry_.views()){
        const auto m=workspaceViews_.constFind(p.id);
        if(m==workspaceViews_.cend())continue;
        const QString placement=p.kind==ViewKind::Timeline?"timeline":m->dock?"dock":"tab";
        nodes[p.id]=QJsonObject{{"placement",placement},{"visible",workspaceViewVisible(p.id,true)},{"compact",m->compactTitle}};
    }
    for(const auto &id:logicalDockTabs())tabs.append(id);
    QString selected=workspaceViewVisible(workspaceLastView_,true)?workspaceLastView_:QString();
    if(selected.isEmpty()&&!tabs.isEmpty())selected=tabs.first().toString();
    if(selected.isEmpty())for(const auto &p:registry_.views())if(workspaceViewVisible(p.id,true)){selected=p.id;break;}
    QJsonObject canvas=freeWorkspaceMode_&&freeCanvas_?freeCanvas_->presentation():freeCanvasCache_;
    if(canvas.value("schema").toInt()!=1)canvas=QJsonObject{{"schema",1},{"windows",QJsonObject()},{"order",QJsonArray()},{"active",QString()}};
    // The per-view preference is authoritative even while the canvas cache is
    // inactive in dock mode. Keep its optional duplicate in each rectangle in sync.
    auto windows=canvas.value("windows").toObject();
    for(const auto &id:windows.keys())if(nodes.contains(id)){
        auto item=windows.value(id).toObject();item["compact"]=nodes.value(id).toObject().value("compact").toBool();windows[id]=item;
    }
    canvas["windows"]=windows;
    return QJsonObject{{"schema",2},{"views",nodes},{"tabs",tabs},{"selected",selected},
                       {"canvasMode",freeWorkspaceMode_},{"canvas",canvas},
                       {"explorer",projectDock_&&(!projectDock_->isHidden()||(workspaceFocus_&&hiddenForTx_.contains(projectDock_)))}};
}
bool MainWindow::validateWorkspacePresentation(const QJsonValue &value,const WorkspaceRegistry &registry,bool allowSubset,QString *error) const {
    const auto reject=[&](const QString &why){if(error)*error=why;return false;};
    const auto o=value.toObject();
    const int schema=o.value("schema").toInt();
    if(!value.isObject()||(schema!=1&&schema!=2)||!o.value("views").isObject()||!o.value("tabs").isArray()||
       !o.value("selected").isString()||!o.value("explorer").isBool())
        return reject(QStringLiteral("工程控件布局的版本或结构无效"));
    const auto nodes=o.value("views").toObject();
    if(nodes.size()>32||(!allowSubset&&nodes.size()!=registry.views().size()))
        return reject(QStringLiteral("工程控件布局与已登记控件不一致"));
    QSet<QString> visibleTabs,allVisible;
    for(auto it=nodes.begin();it!=nodes.end();++it){
        const auto p=registry.view(it.key());const auto n=it.value().toObject();
        if(!p||!it.value().isObject()||!n.value("placement").isString()||!n.value("visible").isBool())
            return reject(QStringLiteral("布局包含未知控件或非法可视状态"));
        if(n.contains("compact")&&!n.value("compact").isBool())return reject(QStringLiteral("控件紧凑显示状态无效"));
        const auto location=n.value("placement").toString();
        if(p->kind==ViewKind::Timeline?location!="timeline":primaryControl(p->kind)?(location!="tab"&&location!="dock"):location!="dock")
            return reject(QStringLiteral("控件停靠类型不匹配"));
        if(n.value("visible").toBool()){allVisible.insert(it.key());if(location=="tab")visibleTabs.insert(it.key());}
    }
    QSet<QString> ordered;
    for(const auto &v:o.value("tabs").toArray()){
        const auto id=v.toString();
        if(!v.isString()||!visibleTabs.contains(id)||ordered.contains(id))
            return reject(QStringLiteral("主标签顺序存在重复、隐藏或未知控件"));
        ordered.insert(id);
    }
    if(ordered!=visibleTabs)return reject(QStringLiteral("主标签布局缺少可见控件"));
    const auto selected=o.value("selected").toString();
    if(!selected.isEmpty()&&!allVisible.contains(selected))return reject(QStringLiteral("所选控件不在可视布局内"));
    if(schema==2){
        if(!o.value("canvasMode").isBool())return reject(QStringLiteral("自由画布布局模式无效"));
        QSet<QString> ids;for(auto it=nodes.begin();it!=nodes.end();++it)ids.insert(it.key());
        const bool useCanvas=o.value("canvasMode").toBool();
        if(!FreeWorkspaceCanvas::validatePresentation(o.value("canvas"),ids,!useCanvas,error))return false;
        const auto savedWindows=o.value("canvas").toObject().value("windows").toObject();
        for(auto it=savedWindows.begin();it!=savedWindows.end();++it){
            const auto rect=it.value().toObject(), node=nodes.value(it.key()).toObject();
            if(rect.contains("compact")&&node.contains("compact")&&rect.value("compact").toBool()!=node.value("compact").toBool())
                return reject(QStringLiteral("画布和控件紧凑显示状态不一致"));
        }
        if(useCanvas){
            const auto windows=savedWindows;
            for(auto it=windows.begin();it!=windows.end();++it)
                if(it.value().toObject().value("visible").toBool()!=allVisible.contains(it.key()))
                    return reject(QStringLiteral("自由画布与控件可视状态不一致"));
        }
    }
    return true;
}
void MainWindow::prepareWorkspacePresentation(const QJsonObject &o) {
    QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
    if(freeWorkspaceMode_)setWorkspaceFreeLayout(false);
    const auto nodes=o.value("views").toObject();
    for(const auto &p:registry_.views())if(nodes.contains(p.id)&&primaryControl(p.kind))
        placeWorkspaceMainView(p.id,nodes.value(p.id).toObject().value("placement").toString()=="dock");
    restoreWorkspaceCompactPreferences(nodes);
}
void MainWindow::applyWorkspacePresentation(const QJsonObject &o) {
    if(o.isEmpty())return;
    // With an already open free canvas, an older named layout may restore a
    // subset in place. Do not transfer unrelated live views through dock mode:
    // their current geometry/visibility and native content must remain intact.
    // Exact-topology named layouts and project opens prepare the dock state
    // before arriving here, so they still restore the compatible dock layout.
    if(freeWorkspaceMode_&&freeCanvas_&&o.value("schema").toInt()==2&&o.value("canvasMode").toBool()){
        {
            QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
            freeCanvas_->applyPresentation(o.value("canvas").toObject());
            restoreWorkspaceCompactPreferences(o.value("views").toObject());
            if(projectDock_&&o.value("explorer").isBool())projectDock_->setVisible(o.value("explorer").toBool());
            for(const auto &p:registry_.views())if(p.kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(freeCanvas_->controlVisible(p.id));}
            syncWorkspaceCanvas();
        }
        selectVisibleWorkspaceView(o.value("selected").toString(),true);updateWorkspaceTree();return;
    }
    {
        QScopedValueRollback<bool> change(workspacePresentationChanging_,true);
        prepareWorkspacePresentation(o);
        const auto nodes=o.value("views").toObject();
        for(const auto &p:registry_.views()){
            if(!nodes.contains(p.id)||!workspaceViews_.contains(p.id))continue;
            const bool visible=nodes.value(p.id).toObject().value("visible").toBool();
            auto &m=workspaceViews_[p.id];
            if(p.kind==ViewKind::Timeline){
                if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(visible);}
                if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->setVisible(visible);
            }else if(m.dock){
                // Do not re-show already logically visible tabified docks:
                // that can replace Qt's restored active dock tab.
                if(m.dock->isHidden()==visible)m.dock->setVisible(visible);
            }else if(m.pane){
                const int i=tabs_->indexOf(m.pane);
                if(visible&&i<0)tabs_->addTab(m.pane,theme::icon(iconName(p.kind)),p.title);
                else if(!visible&&i>=0){tabs_->removeTab(i);m.pane->hide();}
            }
        }
        int target=0;
        for(const auto &value:o.value("tabs").toArray()){
            auto m=workspaceViews_.constFind(value.toString());
            if(m==workspaceViews_.cend()||!m->pane||m->dock)continue;
            const int current=tabs_->indexOf(m->pane);
            if(current>=0){if(current!=target)tabs_->tabBar()->moveTab(current,target);++target;}
        }
        if(projectDock_&&o.value("explorer").isBool()&&projectDock_->isHidden()==o.value("explorer").toBool())
            projectDock_->setVisible(o.value("explorer").toBool());
        hideUnregisteredDocks();syncWorkspaceCanvas();
        const auto cached=o.value("canvas").toObject();
        if(!cached.isEmpty()){
            // An older named layout may cover only a subset of registered
            // controls. Preserve remembered geometry of later-added controls;
            // the saved subset remains authoritative for its own windows.
            auto merged=cached;
            auto windows=merged.value("windows").toObject();
            const auto previous=freeCanvasCache_.value("windows").toObject();
            auto order=merged.value("order").toArray();
            for(const auto &v:freeCanvasCache_.value("order").toArray()){
                const auto id=v.toString();
                if(registry_.view(id)&&!windows.contains(id)&&previous.contains(id)){
                    windows[id]=previous.value(id);order.append(id);
                }
            }
            merged["windows"]=windows;merged["order"]=order;
            freeCanvasCache_=merged;
        }
        if(o.value("schema").toInt()==2&&o.value("canvasMode").toBool()){
            setWorkspaceFreeLayout(true);
            freeCanvas_->applyPresentation(cached);
            restoreWorkspaceCompactPreferences(nodes);
            // Timeline's checked state follows the same saved logical visibility.
            for(const auto &p:registry_.views())if(p.kind==ViewKind::Timeline&&timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(freeCanvas_->controlVisible(p.id));}
            syncWorkspaceCanvas();
        }
    }
    selectVisibleWorkspaceView(o.value("selected").toString(),true);updateWorkspaceTree();
}
void MainWindow::forgetNamedWorkspaceView(const QString &id) {
    // Qt's opaque dock state can remember absent object names. Never restore
    // that geometry blindly after deleting a registered control; keep only
    // the still-existing identities' visibility/placement/tab order.
    for(const auto &name:namedLayouts_.keys()){
        auto entry=namedLayouts_.value(name).toObject();
        entry["topologyChanged"]=true;
        auto p=entry.value("presentation").toObject();
        if(!p.isEmpty()){
            auto nodes=p.value("views").toObject();nodes.remove(id);p["views"]=nodes;
            QJsonArray tabs;
            for(const auto &v:p.value("tabs").toArray())if(v.toString()!=id)tabs.append(v);
            p["tabs"]=tabs;
            if(p.value("selected").toString()==id)p["selected"]=QString();
            if(p.value("schema").toInt()==2){
                auto canvas=p.value("canvas").toObject();auto windows=canvas.value("windows").toObject();windows.remove(id);canvas["windows"]=windows;
                QJsonArray order;for(const auto &v:canvas.value("order").toArray())if(v.toString()!=id)order.append(v);canvas["order"]=order;
                if(canvas.value("active").toString()==id)canvas["active"]=QString();
                p["canvas"]=canvas;
            }
            entry["presentation"]=p;
        }
        if(entry.value("view").toString()==id)entry["view"]=QString();
        namedLayouts_[name]=entry;
    }
}
bool MainWindow::validateWorkspaceRegistry(const WorkspaceRegistry &registry,QString *error) const {
    QSet<int> singletons;
    for(const auto &profile:registry.views()){
        if(!multiple(profile.kind)&&singletons.contains(int(profile.kind))){
            if(error)*error=QStringLiteral("工程包含重复的单实例控件");
            return false;
        }
        singletons.insert(int(profile.kind));
        for(const auto &v:views)if(profile.id==QString::fromLatin1(v.id)&&profile.kind!=v.kind){
            if(error)*error=QStringLiteral("工程控件标识与保留类型冲突");
            return false;
        }
    }
    return true;
}
QMenu *MainWindow::createPopupMenu() {
    if(!deviceFirst_)return QMainWindow::createPopupMenu();
    auto *menu=new QMenu(this);
    if(projectDock_)menu->addAction(projectDock_->toggleViewAction());
    for(const auto &p:registry_.views()) {
        if(freeWorkspaceMode_){auto *a=menu->addAction(p.title);a->setCheckable(true);a->setChecked(workspaceViewVisible(p.id));
            connect(a,&QAction::toggled,this,[this,id=p.id](bool on){if(on)showWorkspaceView(id);else hideWorkspaceView(id);});}
        else{auto it=workspaceViews_.constFind(p.id);if(it!=workspaceViews_.cend()&&it->dock)menu->addAction(it->dock->toggleViewAction());}
    }
    menu->addSeparator();
    menu->addAction(QStringLiteral("添加控件…"),this,&MainWindow::chooseWorkspaceView);
    return menu;
}
void MainWindow::hideUnregisteredDocks() {
    QSet<QDockWidget*> registered;
    for(const auto &m:workspaceViews_)if(m.dock)registered.insert(m.dock);
    for(auto *dock:{propertyDock_,healthDock_,watchDock_,triggerDock_,consoleDock_,logDock_,uartDock_})
        if(dock&&(freeWorkspaceMode_||!registered.contains(dock)))dock->hide();
    if(freeWorkspaceMode_)for(auto *dock:registered)if(dock)dock->hide();
    // Physical configuration dialogs are not restored by project layouts.
    if(serialDock_)serialDock_->hide();
    if(canDeviceDock_)canDeviceDock_->hide();
    const bool timeline=std::any_of(registry_.views().cbegin(),registry_.views().cend(),[](const ViewProfile &p){return p.kind==ViewKind::Timeline;});
    if(!timeline){
        if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(false);}
        if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->hide();
    }
}
void MainWindow::replaceWorkspaceRegistry(const WorkspaceRegistry &incoming) {
    if(workspaceFocus_)toggleWorkspaceFocus();
    if(freeWorkspaceMode_)setWorkspaceFreeLayout(false);
    const auto previous=registry_.views();
    for(const auto &v:previous)removeWorkspaceView(v.id);
    registry_=incoming;replayViewBindings_.clear();workspaceTreeSignature_.clear();workspaceSerialConfigId_.clear();
    freeCanvasCache_={};dockLayoutBeforeFree_.clear();dockTabsBeforeFree_.clear();dockViewsBeforeFree_.clear();
    projectDock_->show();
    syncWorkspaceDevices();
    for(const auto &p:registry_.views())createWorkspaceViewUi(p);
    for(const auto &p:registry_.views())showWorkspaceView(p.id);
    hideUnregisteredDocks();refreshWorkspaceBindings();syncWorkspaceCanvas();
}
QJsonObject MainWindow::workspaceViewSettings() const {
    QJsonObject settings;
    for(const auto &p:registry_.views()){
        const auto it=workspaceViews_.constFind(p.id);if(it==workspaceViews_.cend())continue;
        QJsonObject v;
        if(it->trace){auto cfg=it->trace->config();if(hub_->replayMode())cfg.remove("channel");v["trace"]=cfg;}
        if(it->terminal){auto cfg=it->terminal->config();if(hub_->replayMode())cfg.remove("channel");v["terminal"]=cfg;}
        v["dockPrimary"]=it->dock&&it->dock->objectName()=="workspacePrimary_"+p.id;
        v["visible"]=workspaceViewVisible(p.id,true);
        settings[p.id]=v;
    }
    return settings;
}
void MainWindow::syncWorkspaceViewSettings(const QJsonObject &settings,bool applyPresentation) {
    for(const auto &p:registry_.views()){
        auto o=settings.value(p.id).toObject();auto it=workspaceViews_.find(p.id);
        if(it==workspaceViews_.end())continue;
        if(applyPresentation&&o.contains("dockPrimary")&&primaryControl(p.kind))placeWorkspaceMainView(p.id,o.value("dockPrimary").toBool());
        if(it->trace&&o.value("trace").isObject())it->trace->applyConfig(o.value("trace").toObject());
        if(it->terminal&&o.value("terminal").isObject())it->terminal->applyConfig(o.value("terminal").toObject());
        if(applyPresentation&&o.contains("visible")){
            const bool visible=o.value("visible").toBool();
            if(it->dock)it->dock->setVisible(visible);
            else if(it->pane){
                const int i=tabs_->indexOf(it->pane);
                if(visible&&i<0)tabs_->addTab(it->pane,theme::icon(iconName(p.kind)),p.title);
                else if(!visible&&i>=0){tabs_->removeTab(i);it->pane->hide();}
            }else if(p.kind==ViewKind::Timeline){
                if(timelineAction_){QSignalBlocker b(timelineAction_);timelineAction_->setChecked(visible);}
                if(auto *t=findChild<QWidget*>("unifiedTimeline"))t->setVisible(visible);
            }
        }
    }
    syncWorkspaceCanvas();
}
} // namespace rd
