// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include "ui/device_workspace_widgets.h"
#include "ui/free_workspace_canvas.h"
#include "ui/elided_label.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include "ui/dbc_browser.h"
#include "ui/channel_stats.h"
#include "ui/fault_trigger_panel.h"
#include "drivers/can_device_panel.h"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QMenuBar>
#include <QWidget>
#include <QFileInfo>
#include <QPointer>

namespace rd {
namespace {
const QStringList ViewNames{QStringLiteral("报文 Trace"), QStringLiteral("发送计划"),
                            QStringLiteral("信号趋势"),   QStringLiteral("DBC 字典"),
                            QStringLiteral("测量统计"),   QStringLiteral("会话记录")};
const QStringList ViewKeys{"trace", "tx", "scope", "dbc", "stats", "sessions"};
const QStringList ViewIcons{"trace", "send", "scope", "database", "stats", "session"};
const QStringList ViewHelp{
    QStringLiteral("报文监视 / 原始事件 · Alt+1"), QStringLiteral("CAN TX 发送计划 · Alt+2（仅仿真）"),
    QStringLiteral("DBC 工程量趋势 · Alt+3"),      QStringLiteral("DBC 信号字典 · Alt+4"),
    QStringLiteral("测量统计 / 主机观测 · Alt+5"), QStringLiteral("会话记录及只读回放 · Alt+6")};
void railButton(QToolBar *rail, QAction *action) {
    auto *widget = qobject_cast<QToolButton *>(rail->widgetForAction(action));
    if (!widget)
        return;
    theme::setRole(widget, "railItem");
    widget->setToolButtonStyle(Qt::ToolButtonIconOnly);
    widget->setMinimumSize(40, 38);
    widget->setMaximumWidth(42);
    widget->setFocusPolicy(Qt::StrongFocus);
    widget->setAccessibleName(action->text());
}
QLabel *settingLabel(const QString &text, QWidget *p, const char *role) {
    auto *label = new QLabel(text, p);
    label->setWordWrap(true);
    theme::setRole(label, role);
    return label;
}
} // namespace
void MainWindow::buildActivityRail() {
    activityRail_ = new QToolBar(QStringLiteral("活动导航"), this);
    activityRail_->setObjectName("activityRail");
    theme::setRole(activityRail_, "rail");
    activityRail_->setMovable(false);
    activityRail_->setFloatable(false);
    activityRail_->setAllowedAreas(Qt::LeftToolBarArea);
    activityRail_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    activityRail_->setIconSize(QSize(21, 21));
    activityRail_->setMinimumWidth(43);
    activityRail_->setMaximumWidth(47);
    addToolBar(Qt::LeftToolBarArea, activityRail_);
    activityRail_->toggleViewAction()->setEnabled(false);

    activityExplorer_ = activityRail_->addAction(QStringLiteral("项目导航"));
    activityExplorer_->setObjectName("activityExplorer");
    activityExplorer_->setCheckable(true);
    activityExplorer_->setShortcut(QKeySequence("Ctrl+B"));
    theme::decorate(activityExplorer_, "project", QStringLiteral("展开/收起项目导航 · Ctrl+B"));
    connect(activityExplorer_, &QAction::triggered, this, &MainWindow::toggleExplorer);
    railButton(activityRail_, activityExplorer_);
    if (acceptanceOnly_) {
        auto *guide = activityRail_->addAction(QStringLiteral("验收路线"));
        guide->setObjectName("activityAcceptance");
        theme::decorate(guide, "check", QStringLiteral("显示五分钟合成验收路线"));
        connect(guide, &QAction::triggered, this, &MainWindow::showStoryGuide);
        railButton(activityRail_, guide);
    }
    activityRail_->addSeparator();
    auto *views = new QActionGroup(activityRail_);
    views->setExclusive(true);
    for (int i = 0; i < ViewKeys.size(); ++i) {
        auto *a = activityRail_->addAction(ViewNames.at(i));
        a->setObjectName("activityView_" + ViewKeys.at(i));
        a->setCheckable(true);
        a->setShortcut(QKeySequence(QStringLiteral("Alt+%1").arg(i + 1)));
        theme::decorate(a, ViewIcons.at(i), ViewHelp.at(i));
        views->addAction(a);
        activityViews_.append(a);
        connect(a, &QAction::triggered, this, [this, i] {
            if (deviceFirst_) {
                switch (i) {
                case 0: showTrace(); break; case 1: showTx(); break; case 2: showScope(); break;
                case 3: showDbcBrowser(); break; case 4: showStats(); break; case 5: showSessions(); break;
                }
            } else setPrimaryView(ViewKeys.at(i));
            syncActivityRail();
        });
        railButton(activityRail_, a);
    }
    activityRail_->addSeparator();
    activityInspector_ = activityRail_->addAction(QStringLiteral("右侧检查器"));
    activityInspector_->setObjectName("activityInspector");
    activityInspector_->setCheckable(true);
    activityInspector_->setShortcut(QKeySequence("Ctrl+Shift+I"));
    theme::decorate(activityInspector_, "inspector", QStringLiteral("展开/收起检查器侧栏 · Ctrl+Shift+I"));
    connect(activityInspector_, &QAction::triggered, this, &MainWindow::toggleInspectorSidebar);
    railButton(activityRail_, activityInspector_);
    auto *spacer = new QWidget(activityRail_);
    spacer->setObjectName("activitySpacer");
    spacer->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    spacer->setMinimumSize(1, 1);
    activityRail_->addWidget(spacer);
    activityTheme_ = activityRail_->addAction(QStringLiteral("切换浅色/深色主题"));
    activityTheme_->setObjectName("activityTheme");
    theme::decorate(activityTheme_, "theme", QStringLiteral("切换浅色 / 深色主题 · 不触及采集或授权"));
    connect(activityTheme_, &QAction::triggered, this, [this] {
        setWorkbenchAppearance(theme::currentAppearance() == theme::Appearance::Dark
                                   ? theme::Appearance::Light
                                   : theme::Appearance::Dark,
                               !acceptanceOnly_ && !qApp->property("radarTestMode").toBool());
    });
    railButton(activityRail_, activityTheme_);
    auto *preferences = activityRail_->addAction(QStringLiteral("工作台设置"));
    preferences->setObjectName("activitySettings");
    preferences->setShortcut(QKeySequence("Ctrl+,"));
    theme::decorate(preferences, "settings", QStringLiteral("工作台设置 · Ctrl+,"));
    connect(preferences, &QAction::triggered, this, &MainWindow::showPreferences);
    railButton(activityRail_, preferences);
    for (auto *dock : {projectDock_, storyDock_, propertyDock_, healthDock_, watchDock_, triggerDock_,
                       serialDock_, canDeviceDock_})
        if (dock)
            connect(dock, &QDockWidget::visibilityChanged, this, [this, dock](bool visible) {
                if (visible && dock == projectDock_)
                    explorerSelected_ = true;
                if (visible && dock == storyDock_)
                    explorerSelected_ = false;
                if (visible && !changingInspector_ &&
                    (dock == propertyDock_ || dock == healthDock_ || dock == watchDock_ ||
                     dock == triggerDock_ || dock == serialDock_ || dock == canDeviceDock_)) {
                    inspectorCollapsed_ = false;
                    lastRightDock_ = dock;
                }
                syncActivityRail();
            });
    if(deviceFirst_){
        // Keep every shortcut from the compact navigation toolbar live even
        // when the classic engineering workspace chooses to hide its chrome.
        for(auto *a:activityRail_->actions())if(!a->isSeparator()&&!a->shortcut().isEmpty())addAction(a);
        activityRail_->setVisible(classicRailVisible_);
    }
    syncActivityRail();
}
void MainWindow::ensureActivityRail() {
    if (!activityRail_)
        return;
    if (toolBarArea(activityRail_) != Qt::LeftToolBarArea)
        addToolBar(Qt::LeftToolBarArea, activityRail_);
    activityRail_->setVisible(!deviceFirst_||classicRailVisible_);
    if(deviceFirst_&&classicRailAction_){QSignalBlocker block(classicRailAction_);classicRailAction_->setChecked(classicRailVisible_);}
    if(deviceFirst_){
        // Restore old QMainWindow project states without accidentally hiding
        // global safety controls.
        if(auto *common=findChild<QToolBar*>("mainToolbar")) common->show();
    }
    syncActivityRail();
}
void MainWindow::syncActivityRail() {
    if (!activityRail_)
        return;
    QString key=currentPrimaryView();
    if(deviceFirst_)if(const auto p=registry_.view(key)){
        switch(p->kind){
        case ViewKind::Trace:key="trace";break;
        case ViewKind::Tx:key="tx";break;
        case ViewKind::Scope:key="scope";break;
        case ViewKind::Dbc:key="dbc";break;
        case ViewKind::Statistics:key="stats";break;
        case ViewKind::Sessions:key="sessions";break;
        default:break;
        }
    }
    const int index = ViewKeys.indexOf(key);
    for (int i = 0; i < activityViews_.size(); ++i) {
        QSignalBlocker b(activityViews_.at(i));
        activityViews_.at(i)->setChecked(i == index);
    }
    if (activityExplorer_) {
        QSignalBlocker b(activityExplorer_);
        activityExplorer_->setChecked(projectDock_ && projectDock_->isVisible() && explorerSelected_);
    }
    if (activityInspector_) {
        bool open = false;
        if(deviceFirst_)open=workspaceKindVisible(ViewKind::Inspector);
        else for (auto *d : {propertyDock_, healthDock_, watchDock_, triggerDock_, serialDock_, canDeviceDock_})
            open |= d && d->isVisible();
        QSignalBlocker b(activityInspector_);
        activityInspector_->setChecked(open);
    }
    updateWorkspaceHeader();
}
void MainWindow::toggleExplorer() {
    if (!projectDock_)
        return;
    if (projectDock_->isVisible() && (deviceFirst_ || explorerSelected_)) {
        projectDock_->hide();
        explorerSelected_ = false;
    } else {
        projectDock_->show();
        projectDock_->raise();
        explorerSelected_ = true;
    }
    syncActivityRail();
}
void MainWindow::toggleInspectorSidebar() {
    if (!propertyDock_)
        return;
    if(deviceFirst_){
        if(workspaceKindVisible(ViewKind::Inspector)){
            for(const auto &v:registry_.views())if(v.kind==ViewKind::Inspector){hideWorkspaceView(v.id);break;}
        }else ensureWorkspaceView(ViewKind::Inspector);
        syncActivityRail();return;
    }
    bool open = false;
    for (auto *d : {propertyDock_, healthDock_, watchDock_, triggerDock_, serialDock_, canDeviceDock_})
        open |= d && d->isVisible();
    changingInspector_ = true;
    if (open) {
        inspectorRestore_.clear();
        QDockWidget *active = nullptr;
        for (auto *d : {propertyDock_, healthDock_, watchDock_, triggerDock_, serialDock_, canDeviceDock_})
            if (d && !d->isHidden()) {
                if (d->isVisible())
                    active = d;
                inspectorRestore_.append(d);
            }
        // Restore the previously selected tab last, not the most recently
        // constructed dock. Never affect data subscriptions.
        if (lastRightDock_ && inspectorRestore_.contains(lastRightDock_))
            active = lastRightDock_;
        if (active) {
            inspectorRestore_.removeAll(active);
            inspectorRestore_.append(active);
        }
        for (auto *d : inspectorRestore_)
            d->hide();
        inspectorCollapsed_ = true;
    } else {
        inspectorCollapsed_ = false;
        if (inspectorRestore_.isEmpty())
            inspectorRestore_.append(propertyDock_);
        for (auto *d : inspectorRestore_)
            if (d)
                d->show();
        inspectorRestore_.last()->raise();
        inspectorRestore_.clear();
    }
    changingInspector_ = false;
    syncActivityRail();
}
void MainWindow::updateWorkspaceHeader() {
    if (!workspaceHeader_)
        return;
    const auto view = currentPrimaryView();
    const int index = ViewKeys.indexOf(view);
    const auto project = acceptanceOnly_          ? QStringLiteral("合成验收")
                         : projectPath_.isEmpty() ? (deviceFirst_ ? QStringLiteral("未命名工程") : QStringLiteral("RadarBench"))
                                                  : QFileInfo(projectPath_).completeBaseName();
    const auto profile=deviceFirst_?registry_.view(view):std::optional<ViewProfile>();
    const QString text = project + QStringLiteral("  /  ") +
        (profile ? profile->title : index >= 0 ? ViewNames.at(index) : QStringLiteral("工作台"));
    if(auto *elided=dynamic_cast<ElidedLabel*>(workspaceHeader_))elided->setFullText(text);
    else if(workspaceHeader_->text()!=text){workspaceHeader_->setText(text);workspaceHeader_->setToolTip(text);}
}
void MainWindow::refreshAppearance() {
    if (refreshingAppearance_)
        return;
    refreshingAppearance_ = true;
    if (deviceFirst_) {
        if (welcome_) welcome_->refreshTheme();
        if (freeCanvas_) freeCanvas_->refreshTheme();
        updateDeviceToolbarDensity();
        for (const auto &m : workspaceViews_) { if (m.pane) m.pane->refreshTheme(); if (m.trace) m.trace->refreshTheme(); }
    } else if (tabs_)
        for (int i = 0; i < qMin(int(ViewIcons.size()), tabs_->count()); ++i)
            tabs_->setTabIcon(i, theme::icon(ViewIcons.at(i)));
    if (trace_)
        trace_->refreshTheme();
    if (tx_)
        tx_->refreshTheme();
    if (scope_)
        scope_->refreshTheme();
    if (dbcBrowser_)
        dbcBrowser_->refreshTheme();
    if (storyPanel_)
        storyPanel_->refreshTheme();
    if (canDevicePanel_)
        canDevicePanel_->refreshTheme();
    for (auto *panel : findChildren<TerminalPanel *>())
        panel->refreshTheme();
    for (const auto &pair : {qMakePair(QString("quickPanelMenu"), QString("layout")),
                             qMakePair(QString("workspaceLayoutMenu"), QString("layout"))})
        if (auto *w = findChild<QToolButton *>(pair.first))
            w->setIcon(theme::icon(pair.second));
    for (const auto &pair : {qMakePair(QString("pinSignalWatch"), QString("pin")),
                             qMakePair(QString("inspectorCopyHex"), QString("copy")),
                             qMakePair(QString("inspectorMark"), QString("bookmark")),
                             qMakePair(QString("inspectorNearbyCan"), QString("search"))})
        if (auto *w = findChild<QPushButton *>(pair.first))
            w->setIcon(theme::icon(pair.second));
    if (projectSearch_ && !projectSearch_->actions().isEmpty())
        projectSearch_->actions().first()->setIcon(theme::icon("search", theme::Tone::Muted));
    if (startAction_) {
        const bool active = startAction_->text() == QStringLiteral("停止采集");
        startAction_->setIcon(
            theme::icon(active ? "stop" : deviceFirst_ ? "connect" : "play", active ? theme::Tone::Danger : theme::Tone::Success));
    }
    if (armAction_)
        armAction_->setIcon(theme::icon(hub_->txArmed() ? "unlock" : "lock",
                                        hub_->txArmed() ? theme::Tone::Warning : theme::Tone::Neutral));
    if (activityTheme_)
        activityTheme_->setToolTip(theme::currentAppearance() == theme::Appearance::Dark
                                       ? QStringLiteral("切换到浅色主题")
                                       : QStringLiteral("切换到深色主题"));
    lastInspectorHtml_.clear();
    lastHealthHtml_.clear();
    updateTree();
    refreshWorkspaceList();
    updateInspector();
    refreshHealth();
    refreshWatchTable();
    if (auto *t = findChild<QWidget *>("unifiedTimeline"))
        t->update();
    if (stats_)
        stats_->update();
    if (triggerPanel_)
        triggerPanel_->update();
    syncActivityRail();
    refreshingAppearance_ = false;
}
void MainWindow::setWorkbenchFontSize(int points, bool persist) {
    if (points < 9 || points > 11) return;
    const bool changed = qApp->font().pointSize() != points;
    if (changed) theme::setInterfacePointSize(*qApp, points);
    for (auto *top : QApplication::topLevelWidgets()) {
        auto *window = qobject_cast<MainWindow *>(top);
        if (!window) continue;
        if (auto *choice = window->findChild<QAction *>(QStringLiteral("workbenchFont%1").arg(points)))
            choice->setChecked(true);
        if (changed) window->refreshAppearance();
    }
    if (persist && !qApp->property("radarTestMode").toBool())
        QSettings().setValue("ui/fontPt", points);
}
void MainWindow::setWorkbenchAppearance(theme::Appearance appearance, bool persist) {
    if (theme::currentAppearance() != appearance) {
        theme::setAppearance(*qApp, appearance);
        for (auto *w : QApplication::topLevelWidgets())
            if (auto *m = qobject_cast<MainWindow *>(w))
                m->refreshAppearance();
    }
    if (persist && !qApp->property("radarTestMode").toBool())
        QSettings().setValue("ui/appearance", appearance == theme::Appearance::Dark ? "dark" : "light");
}
void MainWindow::showPreferences() {
    QDialog d(this);
    d.setObjectName("workbenchSettingsDialog");
    d.setWindowTitle(QStringLiteral("RadarDesk · 工作台设置"));
    auto *outer = new QVBoxLayout(&d);
    outer->setContentsMargins(22, 18, 22, 18);
    outer->setSpacing(10);
    // A workbench may be used on a small monitor at 150% DPI. Scroll only
    // settings content so the user can still apply or cancel, and retain
    // QLabel's native height-for-width when the safety notice wraps.
    auto *scroll = new QScrollArea(&d);
    scroll->setObjectName("workbenchSettingsScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto *content = new QWidget(scroll);
    auto *body = new QVBoxLayout(content);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(10);
    body->addWidget(settingLabel(QStringLiteral("工作台设置"), content, "title"));
    body->addWidget(
        settingLabel(QStringLiteral("界面偏好独立于工程文件，不保存任何设备连接或 TX 授权。"), content, "muted"));
    auto *separator = new QFrame(content);
    separator->setFrameShape(QFrame::HLine);
    body->addWidget(separator);
    body->addWidget(settingLabel(QStringLiteral("外观 · Appearance"), content, "section"));
    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto *mode = new QComboBox(content);
    mode->setObjectName("appearanceChoice");
    mode->addItem(QStringLiteral("深色 · Slate"), "dark");
    mode->addItem(QStringLiteral("浅色 · Studio"), "light");
    mode->setCurrentIndex(theme::currentAppearance() == theme::Appearance::Dark ? 0 : 1);
    form->addRow(QStringLiteral("色彩模式"), mode);
    auto *density = new QComboBox(content);
    density->setObjectName("fontDensityChoice");
    density->addItem(QStringLiteral("紧凑 · 9pt"), 9);
    density->addItem(QStringLiteral("标准 · 10pt"), 10);
    density->addItem(QStringLiteral("舒适 · 11pt"), 11);
    density->setCurrentIndex(qMax(0, density->findData(qApp->font().pointSize())));
    form->addRow(QStringLiteral("界面字体"), density);
    body->addLayout(form);
    body->addWidget(settingLabel(QStringLiteral("当前布局 · Workspace"), content, "section"));
    auto *project = new QCheckBox(QStringLiteral("显示项目导航"), content);
    project->setObjectName("settingsExplorer");
    project->setChecked(projectDock_->isVisible());
    auto *inspect = new QCheckBox(QStringLiteral("显示检查器侧栏"), content);
    inspect->setObjectName("settingsInspector");
    inspect->setChecked(activityInspector_->isChecked());
    body->addWidget(project);
    body->addWidget(inspect);
    body->addWidget(
        settingLabel(QStringLiteral("Alt+1…6 切换工具 · Ctrl+B 项目 · Ctrl+Shift+I 检查器"), content, "muted"));
    auto *boundary = settingLabel(
        QStringLiteral(
            "安全边界：真实 CAN 默认只听，隔离主动台架及 TX 须独立确认（条件构建）；主题、布局和显示密度不会开启设备或授权 TX。"),
        content, "pill");
    boundary->setObjectName("workbenchSafetyNotice");
    theme::setState(boundary, "warning");
    body->addWidget(boundary);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("应用"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName("applyWorkbenchSettings");
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Cancel)->setObjectName("cancelWorkbenchSettings");
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    outer->addWidget(buttons);
    // Fit the first display to its screen, allowing scrolling at smaller
    // heights instead of letting Qt squeeze a wrapped multi-line label.
    d.ensurePolished();
    content->ensurePolished();
    const auto available = screen()->availableGeometry().size();
    const int availableWidth = qMax(1, available.width() - 32);
    const int availableHeight = qMax(1, available.height() - 48);
    const int preferredWidth = qMin(availableWidth, 590);
    const int preferredBodyWidth = qMax(1, preferredWidth - outer->contentsMargins().left() -
                                            outer->contentsMargins().right());
    const int naturalHeight = qMax(body->heightForWidth(preferredBodyWidth), body->minimumSize().height());
    const int preferredHeight = naturalHeight + outer->contentsMargins().top() + outer->contentsMargins().bottom() +
                                outer->spacing() + buttons->sizeHint().height();
    d.setMinimumWidth(qMin(470, preferredWidth));
    d.resize(preferredWidth, qMin(availableHeight, preferredHeight));
    // Testing drives this actual dialog, never a separate simulated settings UI.
    if (d.exec() != QDialog::Accepted)
        return;
    const bool persist = !acceptanceOnly_ && !qApp->property("radarTestMode").toBool();
    setWorkbenchAppearance(mode->currentData().toString() == "light" ? theme::Appearance::Light
                                                                     : theme::Appearance::Dark,
                           persist);
    setWorkbenchFontSize(density->currentData().toInt(), persist);
    if (project->isChecked() != projectDock_->isVisible())
        toggleExplorer();
    if (inspect->isChecked() != activityInspector_->isChecked())
        toggleInspectorSidebar();
    statusBar()->showMessage(QStringLiteral("界面偏好已应用 · 不改变采集、记录、TX 授权"), 3500);
}
} // namespace rd
