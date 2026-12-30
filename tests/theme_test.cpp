// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QFrame>
#include <QScreen>
#include <QWindow>
#include <QDockWidget>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QPushButton>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QLineEdit>
#include <QDebug>
#include <QDir>
#include <QPixmap>
#include <cmath>
namespace {
double linear(int x) {
    double c = x / 255.;
    return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
}
double lum(const QColor &c) {
    return .2126 * linear(c.red()) + .7152 * linear(c.green()) + .0722 * linear(c.blue());
}
double contrast(const QColor &a, const QColor &b) {
    double x = lum(a), y = lum(b);
    return (qMax(x, y) + .05) / (qMin(x, y) + .05);
}
bool markCount(const QPixmap &p) {
    if (p.isNull())
        return false;
    QImage img = p.toImage().convertToFormat(QImage::Format_ARGB32);
    int mark = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(img.pixel(x, y)) > 100)
                ++mark;
    return mark > 4 && mark < img.width() * img.height();
}
int failures = 0;
void check(bool success, const char *msg) {
    if (success)
        qInfo() << "PASS" << msg;
    else {
        qCritical() << "FAIL" << msg;
        ++failures;
    }
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    rd::theme::apply(app);
    check(!QPixmap(":/brand/CanDesk.png").isNull() && app.windowIcon().pixmap(256, 256).width() == 256,
          "embedded CanDesk application icon is available at desktop resolution");
    auto t = rd::theme::tokens();
    check(contrast(t.tooltipText, t.tooltipFill) >= 4.5 && contrast(t.tooltipFill, t.surface) < 1.5, "light tooltip blends with surface and stays readable");
    check(app.style()->styleHint(QStyle::SH_ToolTip_WakeUpDelay) == 900 &&
          app.style()->styleHint(QStyle::SH_ToolTip_FallAsleepDelay) == 250, "tooltip hover delays");
    check(contrast(t.text, t.surface) >= 4.5, "main text contrast on white");
    check(contrast(t.secondary,t.chrome)>=4.5,"secondary text contrast on chrome");
    check(contrast(t.muted,t.canvas)>=4.5,"muted text contrast on canvas");
    check(contrast(t.placeholder,t.surface)>=4.5,"placeholder contrast on surface");
    check(contrast(QColor("#53697b"),QColor("#f4f6f8"))>=4.5,"empty state body contrast");
    check(contrast(t.accent, t.accentWash) >= 4.5, "active blue contrast");
    check(contrast(t.foregroundOnAccent,t.accent)>=4.5,"primary accent foreground contrast");
    check(contrast(t.warningText,t.warningFill)>=4.5,"warning pill contrast");
    check(contrast(t.successText,t.successFill)>=4.5,"success pill contrast");
    check(contrast(t.dangerText,t.dangerFill)>=4.5,"danger pill contrast");
    check(!app.styleSheet().contains("@toolpad@") && app.palette().color(QPalette::Window) == t.canvas,
          "compact stylesheet substituted and palette applied");
    const QStringList names = {"app",      "play",       "pause",       "stop",     "record",     "open",
                               "save",     "new",        "export",      "connect",  "disconnect", "trace",
                               "terminal", "log", "timeline", "undock", "dock-close", "close", "send",       "scope",       "database", "session",    "watch",
                               "health",   "trigger",    "serial",      "layout",   "filter",     "search",
                               "pin",      "bookmark",   "reset",       "warning",  "check",      "lock",
                               "unlock",   "arrow-left", "arrow-right", "settings", "copy",       "trash", "project", "stats", "inspector", "theme", "edit", "acceptance", "diagnostic"};
    bool marks = true;
    for (const auto &name : names) {
        auto i = rd::theme::icon(name);
        marks = marks && markCount(i.pixmap(QSize(16, 16))) && markCount(i.pixmap(QSize(32, 32)));
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        for(qreal dpr:{1.0,1.25,1.5,2.0}){
            const QPixmap hd=i.pixmap(QSize(16,16),dpr);
            marks=marks&&markCount(hd)&&std::abs(hd.devicePixelRatio()-dpr)<0.05&&std::abs(hd.width()-16*dpr)<=1;
        }
#endif
    }
    check(marks, "all vector glyphs draw at small and larger resolutions");
    auto glyph = [](const char *name) { return rd::theme::icon(name).pixmap(16, 16).toImage(); };
    check(glyph("terminal") != glyph("log") && glyph("serial") != glyph("connect") &&
          glyph("scope") != glyph("timeline") && glyph("stats") != glyph("health") &&
          glyph("lock") != glyph("unlock"), "distinct controls have distinct glyphs at toolbar size");
    QLabel pill("Simulation");
    rd::theme::setState(&pill, "warning");
    check(pill.property("rdState").toString() == "warning", "semantic widget state property");
    rd::theme::setState(&pill, "success");
    check(pill.property("rdState").toString() == "success", "semantic state can update");
    QPushButton button("Action");
    rd::theme::setRole(&button, "primary");
    check(button.property("rdRole").toString() == "primary", "semantic action role");
    QAction action("Start");
    rd::theme::decorate(&action, "play", "Start simulation", rd::theme::Tone::Success);
    check(!action.icon().isNull() && action.toolTip() == "Start simulation", "action icon and tooltip");
    QMainWindow w;
    w.setWindowTitle("CanDesk / Theme QA");
    w.menuBar()->addMenu(QStringLiteral("项目"));
    auto *bar = w.addToolBar("Workbench");
    bar->setObjectName("mainToolbar");
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->setIconSize(QSize(18, 18));
    for (const auto &n :
         QStringList{"open", "save", "play", "pause", "stop", "record", "layout", "settings"}) {
        auto *a = bar->addAction(n);rd::theme::decorate(a,n,n);
    }
    auto *dock = new QDockWidget(QStringLiteral("工程资源"), &w);
    auto *tree = new QTreeWidget(dock);
    tree->setHeaderHidden(true);
    auto *top = new QTreeWidgetItem(tree, {QStringLiteral("Synthetic project")});
    new QTreeWidgetItem(top, {"CAN 0"});
    new QTreeWidgetItem(top, {"CAN 1"});
    tree->expandAll();
    dock->setWidget(tree);
    w.addDockWidget(Qt::LeftDockWidgetArea, dock);
    auto *activity=new QToolBar(QStringLiteral("Activity"),&w);w.addToolBar(Qt::LeftToolBarArea,activity);activity->setMovable(false);
    activity->setToolButtonStyle(Qt::ToolButtonIconOnly);activity->setIconSize(QSize(20,20));
    for(auto n:{QStringLiteral("project"),QStringLiteral("trace"),QStringLiteral("send"),QStringLiteral("scope"),QStringLiteral("database"),QStringLiteral("stats"),QStringLiteral("session"),QStringLiteral("settings")}){
        auto *act=activity->addAction(n);rd::theme::decorate(act,n,n);act->setCheckable(true);if(n=="trace")act->setChecked(true);
    }

    auto *main = new QWidget;
    auto *layout = new QVBoxLayout(main);
    // Exercise the real semantic ribbon/desktop controls rather than asserting
    // color strings alone. The application owns positioning and layout.
    auto *ribbon = new QWidget(main);
    rd::theme::setRole(ribbon, "ribbon");
    auto *ribbonLayout = new QHBoxLayout(ribbon);
    ribbonLayout->setContentsMargins(2, 2, 2, 2);
    auto *group = new QWidget(ribbon);
    rd::theme::setRole(group, "ribbonGroup");
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->setContentsMargins(2, 0, 5, 0);
    auto *ribbonRow = new QHBoxLayout;
    auto *ribbonTab = new QToolButton(group);
    ribbonTab->setText(QStringLiteral("测量"));
    ribbonTab->setCheckable(true);
    ribbonTab->setChecked(true);
    rd::theme::setRole(ribbonTab, "ribbonTab");
    ribbonRow->addWidget(ribbonTab);
    auto *ribbonDisabled = new QPushButton(QStringLiteral("设置"), group);
    rd::theme::setRole(ribbonDisabled, "ribbonTab");
    ribbonDisabled->setEnabled(false);
    ribbonRow->addWidget(ribbonDisabled);
    groupLayout->addLayout(ribbonRow);
    auto *caption = new QLabel(QStringLiteral("测量控制"), group);
    rd::theme::setRole(caption, "ribbonCaption");
    caption->setAlignment(Qt::AlignCenter);
    groupLayout->addWidget(caption);
    ribbonLayout->addWidget(group);
    ribbonLayout->addStretch();
    layout->addWidget(ribbon);
    auto *desktops = new QWidget(main);
    rd::theme::setRole(desktops, "desktopStrip");
    auto *desktopLayout = new QHBoxLayout(desktops);
    desktopLayout->setContentsMargins(2, 1, 2, 1);
    auto *desktopTab = new QPushButton(QStringLiteral("Trace"), desktops);
    desktopTab->setCheckable(true);
    rd::theme::setRole(desktopTab, "desktopTab");
    desktopTab->setChecked(true);
    desktopLayout->addWidget(desktopTab);
    auto *desktopOther = new QPushButton(QStringLiteral("Console"), desktops);
    desktopOther->setCheckable(true);
    rd::theme::setRole(desktopOther, "desktopTab");
    desktopLayout->addWidget(desktopOther);
    desktopLayout->addStretch();
    layout->addWidget(desktops);
    auto *header = new QLabel(QStringLiteral("联合调试工作台 / Trace"));
    rd::theme::setRole(header, "title");
    layout->addWidget(header);
    auto *strip = new QHBoxLayout;
    auto *a = new QLabel("MOCK · 未连接硬件");
    rd::theme::setState(a, "warning");
    strip->addWidget(a);
    auto *b = new QLabel(QStringLiteral("数据源就绪"));
    rd::theme::setState(b, "success");
    strip->addWidget(b);
    auto *c = new QLabel(QStringLiteral("TX 锁定"));
    rd::theme::setState(c, "muted");
    strip->addWidget(c);
    strip->addStretch();
    layout->addLayout(strip);
    auto *evidence=new QFrame;rd::theme::setRole(evidence,"evidence");rd::theme::setState(evidence,"success");
    auto *evidenceLayout=new QHBoxLayout(evidence);evidenceLayout->setContentsMargins(9,5,8,5);
    auto *number=new QLabel(QStringLiteral("01"));rd::theme::setRole(number,"step");evidenceLayout->addWidget(number);
    auto *evidenceTitle=new QLabel(QStringLiteral("证据链 · 模拟数据验证"));rd::theme::setRole(evidenceTitle,"evidence");evidenceLayout->addWidget(evidenceTitle);
    auto *detail=new QLabel(QStringLiteral("采集 → 事件 → 片段 → 复盘"));rd::theme::setRole(detail,"muted");evidenceLayout->addWidget(detail,1);
    auto *pass=new QLabel(QStringLiteral("通过"));rd::theme::setState(pass,"success");evidenceLayout->addWidget(pass);
    layout->addWidget(evidence);
    check(evidence->property("rdRole")=="evidence"&&evidence->property("rdState")=="success","diagnostic evidence semantic card");
    auto *empty=new QLabel(QStringLiteral("暂无证据 · 先运行模拟场景"));rd::theme::setRole(empty,"empty");empty->setWordWrap(true);layout->addWidget(empty);
    check(empty->property("rdRole")=="empty","explicit empty-state role");
    auto *bad=new QLabel(QStringLiteral("无效规则 · 请检查条件"));rd::theme::setRole(bad,"error");check(bad->property("rdRole")=="error","explicit error-state role");delete bad;
    auto *filters = new QHBoxLayout;
    auto *ch = new QComboBox;
    ch->addItems({"CAN0", "CAN1"});
    filters->addWidget(ch);
    auto *id = new QLineEdit("0x100-0x200");
    id->setPlaceholderText("CAN ID");
    filters->addWidget(id);
    auto *apply = new QPushButton(QStringLiteral("应用筛选"));
    rd::theme::setRole(apply, "primary");
    filters->addWidget(apply);auto *flat=new QPushButton(QStringLiteral("清除"));rd::theme::setRole(flat,"tool");filters->addWidget(flat);
    filters->addStretch();
    layout->addLayout(filters);
    auto *tabs = new QTabWidget;
    auto *table = new QTableWidget(12, 5);
    table->setHorizontalHeaderLabels({"PC time", "Channel", "ID", "Direction", "DATA HEX"});
    table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int r = 0; r < 12; ++r) {
        QStringList values{QString::number(r * .072, 'f', 3), "CAN0",
                           QString("0x%1").arg(0x100 + r, 3, 16, QChar('0')), "RX",
                           "12 34 56 78 9A BC DE F0"};
        for (int col = 0; col < values.size(); ++col)
            table->setItem(r, col, new QTableWidgetItem(values[col]));
    }
    table->selectRow(4);
    table->horizontalHeader()->setStretchLastSection(true);
    tabs->addTab(table, rd::theme::icon("trace"), "Trace");
    tabs->addTab(new QWidget, rd::theme::icon("terminal"), "Console");
    tabs->addTab(new QWidget, rd::theme::icon("scope"), "Scope");
    layout->addWidget(tabs, 1);
    w.setCentralWidget(main);
    w.statusBar()->showMessage("SIMULATION ONLY · no hardware connection");
    w.resize(1366, 768);
    w.show();app.processEvents();
    id->setFocus();app.processEvents();check(id->hasFocus(),"keyboard focus on filter input");
    check(ribbonTab->isVisible() && ribbonTab->isChecked() && !ribbonDisabled->isEnabled() &&
          desktopTab->isVisible() && desktopTab->isChecked() && !desktopOther->isChecked(),
          "ribbon and desktop compact semantic states");
    desktopOther->setFocus(); app.processEvents();
    check(desktopOther->hasFocus(), "desktop tab remains keyboard accessible");
    id->setFocus(); app.processEvents();
    check(rd::theme::tokens().line != rd::theme::tokens().chrome &&
          !app.styleSheet().contains("border-radius:4px"),
          "classic square controls and distinguishable chrome rules");
    auto screen=w.grab();qInfo()<<"Logical window"<<w.size()<<"render pixels"<<screen.size()<<"render DPR"<<screen.devicePixelRatio();
    check(std::abs(screen.width()-w.width()*screen.devicePixelRatio())<=1&&std::abs(screen.height()-w.height()*screen.devicePixelRatio())<=1,"render dimensions match native window DPR");
    check(w.width() <= 1366 && w.height() <= 768, "theme demo fits 1366x768");

    QString dir;if(argc>1){dir=QString::fromLocal8Bit(argv[1]);QDir().mkpath(dir);check(w.grab().save(dir+"/theme_light_1366.png"),"actual Qt light render at 1366x768");}
    const auto lightIcon=action.icon().cacheKey();
    rd::theme::setAppearance(app,rd::theme::Appearance::Dark);app.processEvents();
    auto dark=rd::theme::tokens();
    check(contrast(dark.tooltipText, dark.tooltipFill) >= 4.5 && contrast(dark.tooltipFill, dark.surface) < 1.5, "dark tooltip blends with surface and stays readable");
    check(rd::theme::currentAppearance()==rd::theme::Appearance::Dark&&app.palette().color(QPalette::Base)==dark.surface,"live dark switch updates native palette");
    check(contrast(dark.text,dark.surface)>=4.5&&contrast(dark.secondary,dark.chrome)>=4.5&&contrast(dark.muted,dark.canvas)>=4.5&&contrast(dark.placeholder,dark.surface)>=4.5,"dark main, secondary, muted and placeholder contrast");
    check(contrast(dark.accent,dark.accentWash)>=4.5&&contrast(dark.foregroundOnAccent,dark.accent)>=4.5&&contrast(dark.selectionText,dark.selection)>=4.5,"dark primary, selection and accent contrast");
    check(contrast(dark.warningText,dark.warningFill)>=4.5&&contrast(dark.successText,dark.successFill)>=4.5&&contrast(dark.dangerText,dark.dangerFill)>=4.5&&contrast(dark.infoText,dark.infoFill)>=4.5,"dark semantic status contrast");
    check(!app.styleSheet().contains('@'),"all stylesheet tokens resolve on dark");
    check(ribbonTab->isChecked() && !ribbonDisabled->isEnabled() && desktopTab->isChecked(),
          "appearance switch preserves ribbon and desktop states");
    check(action.icon().cacheKey()!=lightIcon,"decorated action icon recolors on switch");
    check(markCount(action.icon().pixmap(QSize(16,16))),"dark action vector glyph visible");
    tabs->setTabIcon(0,rd::theme::icon("trace"));tabs->setTabIcon(1,rd::theme::icon("terminal"));tabs->setTabIcon(2,rd::theme::icon("scope"));
    id->setFocus();app.processEvents();check(id->hasFocus(),"keyboard focus retained after dark switch");
    const QPixmap darkGrab=w.grab();qInfo()<<"Dark logical window"<<w.size()<<"render pixels"<<darkGrab.size()<<"render DPR"<<darkGrab.devicePixelRatio();
    check(w.width()<=1366&&w.height()<=768,"dark workspace fits compact 1366x768");
    if(!dir.isEmpty())check(darkGrab.save(dir+"/theme_dark_1366.png"),"actual Qt dark render at 1366x768");
    w.resize(1720,1000);app.processEvents();if(!dir.isEmpty())check(w.grab().save(dir+"/theme_dark_1720.png"),"actual Qt dark render at 1720x1000");
    rd::theme::setAppearance(app,rd::theme::Appearance::Light);app.processEvents();
    check(rd::theme::currentAppearance()==rd::theme::Appearance::Light&&app.palette().color(QPalette::Base)==rd::theme::tokens().surface,"dark-to-light runtime restore");
    if(!dir.isEmpty())check(w.grab().save(dir+"/theme_light_1720.png"),"actual Qt restored light render at 1720x1000");
    return failures?1:0;
}
