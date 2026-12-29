// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include <QAction>
#include <QApplication>
#include <QFontDatabase>
#ifdef Q_OS_WIN
#include <QDir>
#include <QFileInfo>
#endif
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QStyle>
#include <QProxyStyle>
#include <QStyleOption>
#include <QDockWidget>
#include <QMdiSubWindow>
#include <QWidget>
#include <QPolygonF>
#include <QHash>
#include <QPointer>
#include <QVector>
#include <cmath>
namespace rd::theme {
namespace {
Appearance appearanceNow = Appearance::Light;
Density densityNow = Density::Compact;
struct DecoratedAction {
    QPointer<QAction> action;
    QString name;
    Tone tone = Tone::Neutral;
};
QVector<DecoratedAction> &decoratedActions() {
    static QVector<DecoratedAction> actions;
    return actions;
}
Tokens makeTokens(Appearance appearance) {
    const bool dark = appearance == Appearance::Dark;
    auto c = [dark](const char *light, const char *night) {
        return QColor(QLatin1String(dark ? night : light));
    };
    Tokens t;
    t.canvas = c("#dfe2e6", "#25282c");
    t.surface = c("#ffffff", "#222529");
    t.chrome = c("#f0f1f3", "#30343a");
    t.line = c("#c2c7ce", "#494f58");
    t.text = c("#20252a", "#e7eaed");
    t.secondary = c("#39434c", "#c0c7ce");
    t.muted = c("#505a65", "#aeb7bf");
    t.accent = c("#315f88", "#9bc5ef");
    t.accentWash = c("#e3ecf5", "#344b60");
    t.teal = c("#236b47", "#90d6af");
    t.warning = c("#795219", "#f0c981");
    t.danger = c("#9a322d", "#ffa39c");
    t.selection = c("#d5e5f4", "#3a526c");
    t.focus = c("#3877af", "#9bc5ef");
    t.surfaceAlt = c("#f5f6f8", "#292d32");
    t.hover = c("#e5e9ee", "#3a4048");
    t.chromeStrong = c("#d9dde2", "#363b42");
    t.foregroundOnAccent = c("#ffffff", "#112338");
    t.statusBar = c("#e4e7eb", "#2b2f34");
    t.statusBarText = c("#3d4852", "#c4ccd5");
    t.successFill = c("#eaf5f0", "#213d35");
    t.successText = c("#22664b", "#99dfc4");
    t.successLine = c("#c5dfd2", "#365e4f");
    t.warningFill = c("#fff3df", "#3b3020");
    t.warningText = c("#805010", "#f6cf93");
    t.warningLine = c("#ead6b2", "#655033");
    t.dangerFill = c("#fbecea", "#432a2c");
    t.dangerText = c("#953a32", "#ffaaa4");
    t.dangerLine = c("#e8c4bd", "#6a4244");
    t.infoFill = c("#eaf2fc", "#263b56");
    t.infoText = c("#245c8c", "#a9d0ff");
    t.infoLine = c("#ccdff3", "#3c5879");
    t.mutedFill = c("#edf0f3", "#2b323b");
    t.mutedText = c("#536373", "#b1bdca");
    t.mutedLine = c("#dbe1e7", "#414b57");
    t.disabledFill = c("#eef1f4", "#252a31");
    t.disabledText = c("#8793a0", "#788597");
    t.disabledLine = c("#e0e5ea", "#343c47");
    t.grid = c("#dce0e5", "#3b4148");
    t.editor = c("#ffffff", "#222529");
    t.placeholder = c("#647382", "#9daaba");
    t.focusWash = c("#edf4fa", "#35495d");
    t.selectionInactive = c("#e3e6e9", "#383e46");
    t.selectionText = c("#173f60", "#eef5ff");
    t.selectionInactiveText = c("#34485b", "#cdd9e9");
    t.softBorder = c("#d2d6db", "#41464e");
    t.controlHover = c("#849eb5", "#758da6");
    t.accentHover = c("#284f73", "#b1d4f5");
    t.accentPressed = c("#234665", "#83b3e3");
    t.tooltipFill = c("#27384a", "#11161d");
    t.tooltipText = c("#f4f7fb", "#e7edf6");
    t.tooltipLine = c("#465a6e", "#465465");
    t.scrollHandle = c("#a9b1bb", "#606a76");
    t.scrollHover = c("#909da9", "#758597");
    t.iconNeutral = c("#465b6c", "#c4cfda");
    return t;
}
const Tokens &paletteTokens(Appearance appearance) {
    static const Tokens light = makeTokens(Appearance::Light);
    static const Tokens dark = makeTokens(Appearance::Dark);
    return appearance == Appearance::Dark ? dark : light;
}
} // namespace
Appearance currentAppearance() {
    return appearanceNow;
}
Density currentDensity() {
    return densityNow;
}
const Tokens &tokens() {
    return paletteTokens(appearanceNow);
}
QColor color(Tone tone) {
    const auto &t = tokens();
    switch (tone) {
    case Tone::Primary:
        return t.accent;
    case Tone::Success:
        return t.teal;
    case Tone::Warning:
        return t.warning;
    case Tone::Danger:
        return t.danger;
    case Tone::Muted:
        return t.muted;
    case Tone::OnDark:
        return QColor("#e9f0f7");
    default:
        return t.iconNeutral;
    }
}
QColor seriesColor(int index) {
    static const QVector<QColor> light = {QColor("#1769b3"), QColor("#137f70"), QColor("#b46516"),
                                          QColor("#8a56b7"), QColor("#b54151"), QColor("#376e8c")};
    static const QVector<QColor> dark = {QColor("#80b8ff"), QColor("#78d8b6"), QColor("#f3bf7b"),
                                         QColor("#c2a3f3"), QColor("#ff8c9e"), QColor("#8acfe0")};
    const auto &p = appearanceNow == Appearance::Dark ? dark : light;
    return p[((index % p.size()) + p.size()) % p.size()];
}
QString styleSheet(Density density) {
    return styleSheet(density, appearanceNow);
}
QString styleSheet(Density density, Appearance appearance) {
    const bool compact = density == Density::Compact;
    const auto &t = paletteTokens(appearance);
    QString q = QStringLiteral(R"QSS(
/* RadarDesk workspace. Every surface and foreground is a palette token; dimensions are logical px. */
QMainWindow { background:@canvas@; }
QDialog,QMessageBox { background:@canvas@; color:@text@; }
QWidget { color:@text@; selection-background-color:@selection@; selection-color:@selectionText@; }
QWidget:disabled { color:@disabledText@; }
QToolTip { color:@tooltipText@; background:@tooltipFill@; border:1px solid @tooltipLine@; border-radius:0px; padding:5px 8px; }
QMenuBar { background:@chrome@; color:@text@; border-bottom:1px solid @line@; padding:2px 8px; }
QMenuBar#workspaceTitleMenu { padding:0; }
QMenuBar#workspaceTitleMenu QToolButton { padding:0; }
QToolButton#workspaceClose:hover { background:@danger@; }
QMenuBar QLabel#workbenchWordmark { color:@accent@; font-weight:600; }
QMenuBar::item { background:transparent; padding:3px 10px; color:@secondary@; border-radius:0px; }
QMenuBar::item:selected,QMenuBar::item:pressed { background:@hover@; color:@text@; }
QMenu { background:@surface@; border:1px solid @line@; border-radius:0px; padding:4px; }
QMenu::item { padding:4px 26px 4px 20px; margin:0px; color:@text@; border-radius:0px; }
QMenu::item:selected { background:@accentWash@; color:@accent@; }
QMenu::item:disabled { color:@disabledText@; }
QMenu::separator { height:1px; background:@line@; margin:4px 8px; }
QToolBar { background:@chrome@; border:none; border-bottom:1px solid @line@; spacing:3px; padding:@toolpad@; }
QToolBar::separator { background:@line@; width:1px; height:1px; margin:4px 6px; }
QToolBar::handle { background:@softBorder@; width:7px; height:7px; }
QToolButton { background:transparent; color:@secondary@; border:1px solid transparent; border-radius:0px; padding:@toolbutton@; }
QToolButton:hover { background:@hover@; color:@text@; }
QToolButton:pressed,QToolButton:checked { background:@accentWash@; color:@accent@; }
QToolButton:disabled { color:@disabledText@; background:transparent; }
QToolButton:focus { border-color:@focus@; background:@focusWash@; }
QToolButton[rdRole="tool"],QPushButton[rdRole="tool"] { background:transparent; color:@secondary@; border:1px solid transparent; border-radius:0px; }
QToolButton[rdRole="tool"]:hover,QPushButton[rdRole="tool"]:hover { background:@hover@; color:@text@; }
QToolButton[rdRole="tool"]:checked,QPushButton[rdRole="tool"]:checked { background:@accentWash@; color:@accent@; }
QToolButton[rdRole="tool"]:focus,QPushButton[rdRole="tool"]:focus { border-color:@focus@; }
QToolButton[rdRole="tool"]:disabled,QPushButton[rdRole="tool"]:disabled { background:transparent; color:@disabledText@; }
QToolButton[rdRole="primary"] { background:@accent@; color:@foregroundOnAccent@; border-color:@accent@; font-weight:600; }
QToolButton[rdRole="primary"]:hover { background:@accentHover@; border-color:@accentHover@; }
QToolButton[rdRole="primary"]:focus { background:@accentPressed@; border-color:@focus@; }
QToolButton[rdRole="danger"] { background:@dangerFill@; color:@dangerText@; border-color:@dangerLine@; }
QToolButton[rdRole="danger"]:hover { border-color:@danger@; }
QToolButton[rdRole="danger"]:focus { border-color:@focus@; }
QToolButton[rdRole="success"] { background:@successFill@; color:@successText@; border-color:@successLine@; }
QToolButton[rdRole="success"]:hover { border-color:@teal@; }
QToolButton[rdRole="success"]:focus { border-color:@focus@; }
QToolButton[rdRole="primary"]:disabled,QToolButton[rdRole="danger"]:disabled,QToolButton[rdRole="success"]:disabled { background:@disabledFill@; color:@disabledText@; border-color:@disabledLine@; }
/* Flat engineering ribbon and desktop selector. Background only on containers,
   never a descendant wildcard; focus/disabled remain explicit on clickable controls. */
QWidget[rdRole="ribbon"] { background:@chrome@; border:0; border-bottom:1px solid @line@; }
QWidget[rdRole="ribbonGroup"] { background:transparent; border:0; border-right:1px solid @line@; }
QLabel[rdRole="ribbonCaption"] { background:transparent; color:@muted@; border:0; padding:1px 3px; }
QToolButton[rdRole="ribbonTab"],QPushButton[rdRole="ribbonTab"] { background:@chrome@; color:@secondary@; border:1px solid transparent; border-bottom:1px solid @line@; padding:3px 8px; font-weight:500; }
QToolButton[rdRole="ribbonTab"]:hover,QPushButton[rdRole="ribbonTab"]:hover { background:@hover@; color:@text@; }
QToolButton[rdRole="ribbonTab"]:checked,QPushButton[rdRole="ribbonTab"]:checked { background:@surface@; color:@accent@; border:1px solid @line@; border-top:2px solid @accent@; border-bottom-color:@surface@; font-weight:600; }
QWidget[rdRole="desktopStrip"] { background:@chromeStrong@; border:0; border-bottom:1px solid @line@; }
QToolButton[rdRole="desktopTab"],QPushButton[rdRole="desktopTab"] { background:@chromeStrong@; color:@secondary@; border:1px solid @line@; padding:3px 8px; }
QToolButton[rdRole="desktopTab"]:hover,QPushButton[rdRole="desktopTab"]:hover { background:@hover@; color:@text@; }
QToolButton[rdRole="desktopTab"]:checked,QPushButton[rdRole="desktopTab"]:checked { background:@surface@; color:@accent@; border-top:2px solid @accent@; border-bottom-color:@surface@; font-weight:600; }
QToolButton[rdRole="ribbonTab"]:focus,QPushButton[rdRole="ribbonTab"]:focus,QToolButton[rdRole="desktopTab"]:focus,QPushButton[rdRole="desktopTab"]:focus { border-color:@focus@; }
QToolButton[rdRole="ribbonTab"]:disabled,QPushButton[rdRole="ribbonTab"]:disabled,QToolButton[rdRole="desktopTab"]:disabled,QPushButton[rdRole="desktopTab"]:disabled { color:@disabledText@; background:@disabledFill@; border-color:@disabledLine@; }
QToolBar#mainToolbar,QWidget#mainToolbar { background:@chrome@; border:0; border-bottom:1px solid @line@; padding:1px 3px; spacing:2px; }
QToolBar#mainToolbar QToolButton { padding:4px 7px; }
QToolBar#mainToolbar[commandGroups="true"] { background:@surface@; padding:1px 4px; spacing:1px; }
QToolBar#mainToolbar[commandGroups="true"] QToolButton { padding:1px 2px; }
/* Fusion can paint an opaque black slab behind the split bookmark arrow
   when its parent tool button is transparent. Keep Qt's real subcontrol. */
QToolBar#mainToolbar[commandGroups="true"] QToolButton::menu-button { background-color:@surface@; border:0; border-left:1px solid @softBorder@; width:12px; }
QToolBar#mainToolbar[commandGroups="true"] QToolButton::menu-button:hover { background-color:@hover@; }
QToolBar#mainToolbar[commandGroups="true"] QToolButton::menu-button:pressed { background-color:@accentWash@; }
QToolBar#mainToolbar[commandGroups="true"]::separator { margin:3px 3px; }
/* Workspace activity rail and custom toolbar containers. */
QWidget[rdRole="rail"] { background:@chromeStrong@; border:0; border-right:1px solid @line@; }
QWidget[rdRole="topbar"],QWidget[rdRole="toolbar"] { background:@chrome@; border:0; border-bottom:1px solid @line@; }
QToolButton[rdRole="railItem"],QPushButton[rdRole="railItem"] { background:transparent; border:0; border-left:2px solid transparent; border-radius:0px; color:@muted@; padding:6px 5px; }
QToolButton[rdRole="railItem"]:hover,QPushButton[rdRole="railItem"]:hover { background:@hover@; color:@text@; }
QToolButton[rdRole="railItem"]:checked,QPushButton[rdRole="railItem"]:checked { background:@accentWash@; color:@accent@; border-left-color:@accent@; }
QToolButton[rdRole="railItem"]:focus,QPushButton[rdRole="railItem"]:focus { border-left-color:@focus@; }
QDockWidget { color:@text@; font-weight:600; }
QDockWidget::title { background:@chrome@; border:0; border-bottom:1px solid @line@; text-align:left; padding:@dockpad@; }
QMainWindow::separator { background:@line@; width:3px; height:3px; }
QMainWindow::separator:hover,QSplitter::handle:hover { background:@focus@; }
QSplitter::handle { background:@line@; }
QTabWidget::pane { border:1px solid @line@; background:@surface@; top:0; }
QTabWidget::tab-bar { alignment:left; }
QTabBar { background:@chrome@; color:@muted@; }
QTabBar::tab { background:@chromeStrong@; border:1px solid @line@; border-right:0; color:@secondary@; padding:@tabpad@; min-width:44px; }
QTabBar::tab:hover { background:@hover@; color:@text@; }
QTabBar::tab:last { border-right:1px solid @line@; }
QTabBar::tab:selected { background:@surface@; color:@accent@; border-top:2px solid @accent@; font-weight:600; }
QTabBar::tab:top:selected { border-bottom-color:@surface@; }
QTabBar::tab:bottom:selected { border-top-color:@surface@; border-bottom:2px solid @accent@; }
QTabBar::tab:disabled { color:@disabledText@; }
QTabBar[rdRole="ribbonTab"]::tab { background:@chrome@; border:1px solid @line@; border-bottom:0; padding:4px 11px; min-width:32px; }
QTabBar[rdRole="ribbonTab"]::tab:selected { background:@surface@; color:@accent@; border-top:2px solid @accent@; border-bottom:1px solid @surface@; font-weight:600; }
QTabBar[rdRole="ribbonTab"]::tab:hover { background:@hover@; }
QTabBar[rdRole="desktopTab"]::tab { padding:3px 8px; }
QTabBar[rdRole="desktopTab"]::tab:selected { border-top:1px solid @surface@; border-bottom:2px solid @accent@; }

QTabBar::close-button:hover { background:@hover@; border-radius:0px; }
QTreeView,QListView,QTableView { background:@surface@; border:0; color:@text@; alternate-background-color:@surfaceAlt@; selection-background-color:@selection@; selection-color:@selectionText@; outline:0; }
QTreeView::item { padding:@treepad@; min-height:18px; }
QTreeView::item:hover,QListView::item:hover { background:@hover@; }
QTreeView:focus,QListView:focus,QTableView:focus { border:1px solid @focus@; }
)QSS") + QStringLiteral(R"QSS(QTreeView::item:selected,QListView::item:selected,QTableView::item:selected { background:@selection@; color:@selectionText@; }
QTreeView::item:selected:!active,QListView::item:selected:!active,QTableView::item:selected:!active { background:@selectionInactive@; color:@selectionInactiveText@; }
/* The selection and hover backgrounds are painted by the child viewport.
   Reserve the same frame space in every state; changing only its colour
   on focus keeps full-row fills strictly inside both sides of the tree. */
QTreeWidget#projectTree { border:1px solid @line@; }
QTreeWidget#projectTree:focus { border-color:@focus@; }
QTableView { gridline-color:@grid@; }
QWidget#traceWideFilterRow { background:@chrome@; }
QWidget#traceWideFilterRow QLineEdit, QWidget#traceWideFilterRow QComboBox, QWidget#traceWideFilterRow QPushButton { padding:1px 3px; min-height:0; }
QTableView#traceTable QHeaderView::section, QWidget#canTxPanel QHeaderView::section { padding:2px 4px; }
QWidget#canTxPanel QTableView { border:1px solid @line@; }
QWidget#canTxPanel QTableView:focus { border-color:@focus@; }
QTableView#txSignals QLineEdit, QTableView#txSignals QComboBox { padding:1px 3px; min-height:0; }
QTableView#txJobs::item, QTableView#traceTable::item { padding:0px 3px; }
QTableView::item { padding:1px 4px; }
QHeaderView { background:@chrome@; color:@secondary@; border:0; }
QHeaderView::section { background:@chrome@; color:@secondary@; font-weight:600; border:0; border-right:1px solid @line@; border-bottom:1px solid @line@; padding:@headerpad@; }
QHeaderView::section:hover { background:@hover@; color:@accent@; }
QTableCornerButton::section { background:@chrome@; border:0; border-bottom:1px solid @line@; }
QTextBrowser,QPlainTextEdit,QTextEdit { color:@text@; background:@editor@; border:1px solid @line@; border-radius:0px; padding:4px; selection-background-color:@selection@; }
QListWidget#terminalLines { background:@editor@; alternate-background-color:@surfaceAlt@; border:1px solid @softBorder@; border-radius:0px; }
QListWidget#terminalLines::item { padding:2px 3px; }
QLineEdit,QComboBox,QSpinBox,QDoubleSpinBox,QDateTimeEdit { background:@surface@; color:@text@; border:1px solid @line@; border-radius:0px; padding:@fieldpad@; }
QLineEdit:hover,QComboBox:hover,QSpinBox:hover,QDoubleSpinBox:hover { border-color:@controlHover@; }
QLineEdit:focus,QComboBox:focus,QSpinBox:focus,QDoubleSpinBox:focus,QDateTimeEdit:focus,QTextEdit:focus,QPlainTextEdit:focus { border-color:@focus@; background:@surface@; }
QLineEdit:disabled,QComboBox:disabled,QSpinBox:disabled,QDoubleSpinBox:disabled { background:@disabledFill@; border-color:@disabledLine@; color:@disabledText@; }
QLineEdit[readOnly="true"] { background:@chrome@; color:@secondary@; }
QComboBox QAbstractItemView { background:@surface@; border:1px solid @line@; selection-background-color:@selection@; selection-color:@selectionText@; padding:3px; outline:0; }
QPushButton { color:@secondary@; background:@chrome@; border:1px solid @line@; border-radius:0px; padding:@buttonpad@; }
QPushButton:hover { background:@hover@; border-color:@controlHover@; color:@text@; }
QPushButton:pressed,QPushButton:checked { background:@accentWash@; border-color:@controlHover@; color:@accent@; }
QPushButton:default { border-color:@accent@; color:@accent@; }
QPushButton:focus { border-color:@focus@; }
QPushButton:disabled { color:@disabledText@; background:@disabledFill@; border-color:@disabledLine@; }
QPushButton[rdRole="primary"] { background:@accent@; color:@foregroundOnAccent@; border-color:@accent@; font-weight:600; }
QPushButton[rdRole="primary"]:hover { background:@accentHover@; border-color:@accentHover@; }
QPushButton[rdRole="primary"]:focus { background:@accentPressed@; border-color:@focus@; }
QPushButton[rdRole="danger"] { color:@dangerText@; background:@dangerFill@; border-color:@dangerLine@; font-weight:600; }
QPushButton[rdRole="danger"]:hover { border-color:@danger@; }
QPushButton[rdRole="danger"]:focus { border-color:@focus@; }
QPushButton[rdRole="success"] { color:@successText@; background:@successFill@; border-color:@successLine@; font-weight:600; }
QPushButton[rdRole="success"]:hover { border-color:@teal@; }
QPushButton[rdRole="success"]:focus { border-color:@focus@; }
QPushButton[rdRole="primary"]:disabled,QPushButton[rdRole="danger"]:disabled,QPushButton[rdRole="success"]:disabled { color:@disabledText@; background:@disabledFill@; border-color:@disabledLine@; }
QCheckBox,QRadioButton { spacing:5px; padding:1px; color:@secondary@; }
QCheckBox:focus,QRadioButton:focus { color:@accent@; background:@focusWash@; border-radius:0px; }
QCheckBox:disabled,QRadioButton:disabled { color:@disabledText@; }
QGroupBox { color:@secondary@; border:1px solid @softBorder@; border-radius:0px; margin-top:13px; padding:5px; font-weight:600; background:@surface@; }
QGroupBox#welcomeInstructions { background:transparent; border:0; padding:0; margin:0; }
QGroupBox::title { subcontrol-origin:margin; subcontrol-position:top left; padding:0 5px; left:7px; background:@surface@; }
QStatusBar { background:@statusBar@; color:@statusBarText@; border-top:1px solid @line@; }
QStatusBar QLabel,QStatusBar QWidget { color:@statusBarText@; }
QStatusBar::item { border:0; }
QProgressBar { color:@secondary@; border:1px solid @line@; background:@chromeStrong@; border-radius:0px; text-align:center; }
QProgressBar::chunk { background:@accent@; border-radius:0px; }
QSlider::groove:horizontal { height:4px; background:@line@; border-radius:0px; }
QSlider::handle:horizontal { background:@accent@; width:12px; margin:-4px 0; border-radius:0px; }
QSlider::sub-page:horizontal { background:@focus@; border-radius:0px; }
QScrollBar:vertical { background:@chrome@; border:0; width:11px; margin:0; }
QScrollBar:horizontal { background:@chrome@; border:0; height:11px; margin:0; }
QScrollBar::handle:vertical { background:@scrollHandle@; min-height:24px; border:2px solid @chrome@; border-radius:0px; }
QScrollBar::handle:horizontal { background:@scrollHandle@; min-width:24px; border:2px solid @chrome@; border-radius:0px; }
QScrollBar::handle:hover { background:@scrollHover@; }
QScrollBar::add-line,QScrollBar::sub-line { width:0;height:0; }
QScrollBar::add-page,QScrollBar::sub-page { background:none; }
QLabel[rdRole="title"] { color:@text@; font-weight:600; font-size:11pt; }
QLabel[rdRole="section"] { color:@text@; font-weight:600; }
QLabel[rdRole="muted"] { color:@muted@; }
QLabel[rdRole="pill"] { background:@mutedFill@; color:@mutedText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QFrame[rdRole="card"],QWidget[rdRole="card"] { background:@surface@; border:1px solid @softBorder@; border-radius:0px; }
QFrame[rdRole="section"],QWidget[rdRole="section"] { background:@chrome@; border:0; border-radius:0px; }
QFrame[rdRole="evidence"],QWidget[rdRole="evidence"] { background:@surface@; border:1px solid @softBorder@; border-left:2px solid @accent@; border-radius:0px; }
QFrame[rdRole="evidence"][rdState="success"],QWidget[rdRole="evidence"][rdState="success"] { border-left-color:@teal@; }
QFrame[rdRole="evidence"][rdState="warning"],QWidget[rdRole="evidence"][rdState="warning"] { background:@warningFill@; border-left-color:@warning@; }
QFrame[rdRole="evidence"][rdState="danger"],QWidget[rdRole="evidence"][rdState="danger"],QFrame[rdRole="evidence"][rdState="error"],QWidget[rdRole="evidence"][rdState="error"] { background:@dangerFill@; border-left-color:@danger@; }
QFrame[rdRole="evidence"][rdState="muted"],QWidget[rdRole="evidence"][rdState="muted"],QWidget[rdRole="evidence"][rdState="neutral"] { background:@surfaceAlt@; border-left-color:@scrollHandle@; }
QFrame[rdRole="step"],QWidget[rdRole="step"] { background:@surfaceAlt@; border:1px solid @softBorder@; border-radius:0px; }
QLabel[rdRole="section"],QLabel[rdRole="evidence"] { background:transparent; border:0; color:@text@; font-weight:600; }
QLabel[rdRole="step"] { color:@infoText@; background:@infoFill@; border:0; border-radius:0px; padding:2px 6px; font-weight:600; }
QLabel[rdRole="success"] { background:@successFill@; color:@successText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLabel[rdRole="empty"] { background:@chrome@; color:@secondary@; border:1px solid @line@; border-radius:0px; padding:5px 7px; }
QLabel[rdRole="error"] { background:@dangerFill@; color:@dangerText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLineEdit[rdState="danger"],QLineEdit[rdState="error"],QComboBox[rdState="danger"],QComboBox[rdState="error"] { background:@dangerFill@; border-color:@danger@; color:@dangerText@; }
QLineEdit[rdState="danger"]:focus,QLineEdit[rdState="error"]:focus,QComboBox[rdState="danger"]:focus,QComboBox[rdState="error"]:focus { border-color:@focus@; }
QSpinBox[rdRole="deviceIndex"],QSpinBox[rdRole="deviceIndex"] QLineEdit { font-family:"Consolas","Cascadia Mono","DejaVu Sans Mono","Microsoft YaHei UI","Noto Sans Mono CJK SC","Noto Sans CJK SC",monospace; }
QSpinBox[rdRole="deviceIndex"]:disabled,QSpinBox[rdRole="deviceIndex"] QLineEdit:disabled { color:@text@; }
QLineEdit[rdRole="mono"],QLabel[rdRole="mono"],QPlainTextEdit[rdRole="mono"] { font-family:"Cascadia Mono","Consolas","DejaVu Sans Mono",monospace; }
QLabel[rdState="success"] { background:@successFill@; color:@successText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLabel[rdState="warning"] { background:@warningFill@; color:@warningText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLabel[rdState="danger"],QLabel[rdState="error"] { background:@dangerFill@; color:@dangerText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLabel[rdState="info"] { background:@infoFill@; color:@infoText@; border:0; border-radius:0px; padding:2px 5px; font-weight:600; }
QLabel[rdState="muted"],QLabel[rdState="neutral"] { background:@mutedFill@; color:@mutedText@; border:0; border-radius:0px; padding:2px 5px; }
QLabel#simulationBanner { background:@chrome@; color:@secondary@; border:0; border-radius:0px; padding:3px 8px; font-weight:500; }
QLabel#traceFilterStatus { color:@secondary@; }
QLabel#traceFilterStatus[rdState="danger"] { color:@dangerText@; background:@dangerFill@; border:0; }
QWidget#replayTransport { background:@chrome@; border:0; }
QLabel#replayTime { color:@accent@; font-weight:600; }
)QSS");
    const QHash<QString, QColor> colors{
#define RD_COLOR(name) {QStringLiteral(#name), t.name}
        RD_COLOR(canvas),
        RD_COLOR(surface),
        RD_COLOR(chrome),
        RD_COLOR(line),
        RD_COLOR(text),
        RD_COLOR(secondary),
        RD_COLOR(muted),
        RD_COLOR(accent),
        RD_COLOR(accentWash),
        RD_COLOR(teal),
        RD_COLOR(warning),
        RD_COLOR(danger),
        RD_COLOR(selection),
        RD_COLOR(focus),
        RD_COLOR(surfaceAlt),
        RD_COLOR(hover),
        RD_COLOR(chromeStrong),
        RD_COLOR(foregroundOnAccent),
        RD_COLOR(statusBar),
        RD_COLOR(statusBarText),
        RD_COLOR(successFill),
        RD_COLOR(successText),
        RD_COLOR(successLine),
        RD_COLOR(warningFill),
        RD_COLOR(warningText),
        RD_COLOR(warningLine),
        RD_COLOR(dangerFill),
        RD_COLOR(dangerText),
        RD_COLOR(dangerLine),
        RD_COLOR(infoFill),
        RD_COLOR(infoText),
        RD_COLOR(infoLine),
        RD_COLOR(mutedFill),
        RD_COLOR(mutedText),
        RD_COLOR(mutedLine),
        RD_COLOR(disabledFill),
        RD_COLOR(disabledText),
        RD_COLOR(disabledLine),
        RD_COLOR(grid),
        RD_COLOR(editor),
        RD_COLOR(placeholder),
        RD_COLOR(focusWash),
        RD_COLOR(selectionInactive),
        RD_COLOR(selectionText),
        RD_COLOR(selectionInactiveText),
        RD_COLOR(softBorder),
        RD_COLOR(controlHover),
        RD_COLOR(accentHover),
        RD_COLOR(accentPressed),
        RD_COLOR(tooltipFill),
        RD_COLOR(tooltipText),
        RD_COLOR(tooltipLine),
        RD_COLOR(scrollHandle),
        RD_COLOR(scrollHover),
        RD_COLOR(iconNeutral)
#undef RD_COLOR
    };
    for (auto it = colors.cbegin(); it != colors.cend(); ++it)
        q.replace(QLatin1Char('@') + it.key() + QLatin1Char('@'), it.value().name());
    q.replace("@toolpad@", compact ? "2px 5px" : "4px 7px");
    q.replace("@toolbutton@", compact ? "3px 6px" : "5px 9px");
    q.replace("@dockpad@", compact ? "4px 7px" : "6px 9px");
    q.replace("@tabpad@", compact ? "4px 10px" : "7px 13px");
    q.replace("@treepad@", compact ? "2px 4px" : "4px 5px");
    q.replace("@headerpad@", compact ? "3px 6px" : "5px 8px");
    q.replace("@fieldpad@", compact ? "3px 6px" : "5px 8px");
    q.replace("@buttonpad@", compact ? "4px 8px" : "6px 11px");
    return q;
}
namespace {
// Keep native hit targets, focus and docking behaviour. Fusion's stock tiny
// title buttons and red tab close pixmap do not follow our dark palette.
class WorkbenchStyle final : public QProxyStyle {
  public:
    WorkbenchStyle() : QProxyStyle(QStringLiteral("fusion")) {}
    QIcon standardIcon(StandardPixmap which, const QStyleOption *option,
                       const QWidget *widget) const override {
        if (which == SP_DockWidgetCloseButton) return icon("dock-close");
        if (qobject_cast<const QDockWidget *>(widget)) {
            if (which == SP_TitleBarCloseButton) return icon("dock-close");
            if (which == SP_TitleBarNormalButton) return icon("undock");
        }
        return QProxyStyle::standardIcon(which, option, widget);
    }
    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *returnData) const override {
        // A maximized canvas pane must retain its own native title controls;
        // Qt otherwise takes both QMainWindow menu corners for MDI buttons
        // and hides the application's system title controls. Only change
        // the workspace's own MDI windows, never the operating-system frame.
        if (hint == SH_Workspace_FillSpaceOnMaximize &&
            qobject_cast<const QMdiSubWindow *>(widget) &&
            widget->objectName().startsWith(QStringLiteral("freeWorkspaceWindow_")))
            return 1;
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override {
        if (metric == PM_DockWidgetTitleBarButtonMargin) return 4;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget) const override {
        if (element != PE_IndicatorTabClose) {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }
        if (option->state & State_MouseOver)
            painter->fillRect(option->rect, tokens().hover);
        icon("close").paint(painter, option->rect, Qt::AlignCenter,
                            option->state & State_Enabled ? QIcon::Normal : QIcon::Disabled);
    }
};
} // namespace
static void applyWithPoints(QApplication &app, Density density, Appearance appearance, qreal points) {
    appearanceNow = appearance;
    densityNow = density;
    // Reset the application stylesheet before palette retuning. Native arrow,
    // checkbox and radio primitives are kept, so Fusion inherits both modes.
    app.setStyleSheet(QString());
    if (!dynamic_cast<WorkbenchStyle *>(app.style()))
        app.setStyle(new WorkbenchStyle);
    const auto &t = tokens();
    QPalette p;
    p.setColor(QPalette::Window, t.canvas);
    p.setColor(QPalette::WindowText, t.text);
    p.setColor(QPalette::Base, t.surface);
    p.setColor(QPalette::AlternateBase, t.surfaceAlt);
    p.setColor(QPalette::Text, t.text);
    p.setColor(QPalette::Button, t.surface);
    p.setColor(QPalette::ButtonText, t.text);
    p.setColor(QPalette::Light, t.surfaceAlt);
    p.setColor(QPalette::Midlight, t.chromeStrong);
    p.setColor(QPalette::Mid, t.line);
    p.setColor(QPalette::Dark, t.scrollHandle);
    p.setColor(QPalette::Shadow, t.tooltipFill);
    p.setColor(QPalette::Highlight, t.selection);
    p.setColor(QPalette::HighlightedText, t.selectionText);
    p.setColor(QPalette::Link, t.accent);
    p.setColor(QPalette::LinkVisited, seriesColor(3));
    p.setColor(QPalette::ToolTipBase, t.tooltipFill);
    p.setColor(QPalette::ToolTipText, t.tooltipText);
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    p.setColor(QPalette::PlaceholderText, t.placeholder);
#endif
    p.setColor(QPalette::Disabled, QPalette::Text, t.disabledText);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, t.disabledText);
    p.setColor(QPalette::Disabled, QPalette::WindowText, t.disabledText);
    p.setColor(QPalette::Disabled, QPalette::Base, t.disabledFill);
    p.setColor(QPalette::Inactive, QPalette::Highlight, t.selectionInactive);
    p.setColor(QPalette::Inactive, QPalette::HighlightedText, t.selectionInactiveText);
    app.setPalette(p);
#ifdef Q_OS_WIN
    // Qt's offscreen FreeType plugin in 6.8 scans TTF/OTF but not TTC.
    // Only the explicitly opted-in headless test process registers these
    // installed system collections; do not change native rendering, install,
    // redistribute or download a font. Read only known system font names.
    if (app.platformName() == QStringLiteral("offscreen") && qEnvironmentVariableIntValue("RADARDESK_TEST_WINDOWS_CJK") == 1) {
        static const bool registered = [] {
            const auto root = qEnvironmentVariable("WINDIR");
            if (root.isEmpty() || !QDir::isAbsolutePath(root)) return false;
            const QDir fonts(QDir(root).filePath(QStringLiteral("Fonts")));
            bool any = false;
            for (const auto &name : {QStringLiteral("msyh.ttc"), QStringLiteral("msyhbd.ttc"), QStringLiteral("simsun.ttc")}) {
                const QString path = fonts.filePath(name);
                if (QFileInfo(path).isFile()) any |= QFontDatabase::addApplicationFont(path) >= 0;
            }
            return any;
        }();
        Q_UNUSED(registered);
    }
#endif
    const auto families = QFontDatabase::families();
    QString family;
    for (const auto &candidate : {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"),
                                  QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Noto Sans SC"),
                                  QStringLiteral("Source Han Sans SC"), QStringLiteral("PingFang SC"),
                                  QStringLiteral("WenQuanYi Micro Hei"),
                                  QStringLiteral("Segoe UI")})
        if (families.contains(candidate)) {
            family = candidate;
            break;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Monospace Latin faces do not contain most Han glyphs. On a non-Chinese
    // desktop the platform may silently choose Japanese forms, even though
    // the selected Simplified Chinese face is already installed. Prefer
    // that face for missing Han only; do not replace Latin digits or icons.
    if (!family.isEmpty() && family != QStringLiteral("Segoe UI")) {
        auto han=QFontDatabase::applicationFallbackFontFamilies(QChar::Script_Han);
        if (han.value(0)!=family) {
            han.removeAll(family); han.prepend(family);
            QFontDatabase::setApplicationFallbackFontFamilies(QChar::Script_Han,han);
        }
    }
#endif
    QFont font = app.font();
    if (!family.isEmpty())
        font.setFamily(family);
    font.setPointSizeF(points);
    font.setStyleStrategy(QFont::PreferAntialias);
    app.setFont(font);
    app.setStyleSheet(styleSheet(density, appearance));
    app.setWindowIcon(appIcon());
    refreshDecoratedActions();
}
void apply(QApplication &app, Density density, Appearance appearance) {
    applyWithPoints(app, density, appearance, density == Density::Compact ? 9.0 : 10.0);
}
void setAppearance(QApplication &app, Appearance appearance) {
    const int pt=app.font().pointSize();
    applyWithPoints(app, densityNow, appearance, pt>=9 && pt<=11 ? pt : (densityNow==Density::Compact ? 9 : 10));
}
void setInterfacePointSize(QApplication &app, int points) {
    if (points < 9 || points > 11 || app.font().pointSize() == points) return;
    // A bare QApplication::setFont after a stylesheet is already polished can
    // update app.font() while live child controls retain the old point size.
    // Decide the font before reapplying styles, just as at initial startup.
    applyWithPoints(app, densityNow, appearanceNow, points);
}
namespace {
void paintGlyph(QPainter &p, const QString &raw, const QColor &ink) {
    QString n = raw.toLower().trimmed();
    if (n == "project")
        n = "folder";
    else if (n == "stats")
        n = "bars";
    else if (n == "inspector")
        n = "detail";
    else if (n == "theme")
        n = currentAppearance() == Appearance::Dark ? "sun" : "moon";
    else if (n == "acceptance")
        n = "check";
    else if (n == "diagnostic")
        n = "health";
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(ink, 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto line = [&](qreal x, qreal y, qreal X, qreal Y) { p.drawLine(QPointF(x, y), QPointF(X, Y)); };
    auto rect = [&](qreal x, qreal y, qreal w, qreal h, qreal r = 1.5) {
        p.drawRoundedRect(QRectF(x, y, w, h), r, r);
    };
    auto ellipse = [&](qreal x, qreal y, qreal w, qreal h) { p.drawEllipse(QRectF(x, y, w, h)); };
    auto path = [&](std::initializer_list<QPointF> points) {
        QPolygonF poly;
        for (auto q : points)
            poly.append(q);
        p.drawPolyline(poly);
    };
    auto filled = [&](std::initializer_list<QPointF> points) {
        p.save();
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        QPolygonF poly;
        for (auto q : points)
            poly.append(q);
        p.drawPolygon(poly);
        p.restore();
    };
    if (n == "moveup" || n == "movedown") {
        if (n == "movedown") { p.translate(24,24); p.rotate(180); }
        line(12,4,12,20);
        path({{5,11},{12,4},{19,11}});
    } else if (n == "play" || n == "start") {
        filled({{8, 4}, {19, 12}, {8, 20}});
    } else if (n == "pause" || n == "freeze") {
        p.save();
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(6, 5, 4, 14), .8, .8);
        p.drawRoundedRect(QRectF(14, 5, 4, 14), .8, .8);
        p.restore();
    } else if (n == "stop") {
        p.save();
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(5, 5, 14, 14), 1.5, 1.5);
        p.restore();
    } else if (n == "record") {
        p.save();
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRectF(5, 5, 14, 14));
        p.restore();
    } else if (n == "new" || n == "add" || n == "plus") {
        line(12, 5, 12, 19);
        line(5, 12, 19, 12);
    } else if (n == "remove" || n == "minus") {
        line(5, 12, 19, 12);
    } else if (n == "open" || n == "folder") {
        path({{3, 19}, {3, 5}, {10, 5}, {13, 8}, {20, 8}, {20, 11}});
        path({{3, 19}, {6, 11}, {22, 11}, {19, 19}, {3, 19}});
    } else if (n == "save") {
        rect(4, 3.5, 16, 17);
        path({{7, 3.5}, {7, 10}, {17, 10}, {17, 3.5}});
        rect(8, 14, 8, 6, 0);
        line(14, 5, 14, 8);
    } else if (n == "export" || n == "download") {
        path({{5, 13}, {5, 20}, {19, 20}, {19, 13}});
        line(12, 3, 12, 15);
        path({{8, 11}, {12, 15}, {16, 11}});
    } else if (n == "import" || n == "upload") {
        path({{5, 13}, {5, 20}, {19, 20}, {19, 13}});
        line(12, 15, 12, 3);
        path({{8, 7}, {12, 3}, {16, 7}});
    } else if (n == "device") {
        rect(3, 5, 18, 14, 2);
        line(3, 12, 21, 12);
        for (int y : {8, 16}) {
            line(6, y, 7, y);
            line(11, y, 17, y);
        }
    } else if (n == "serial") {
        path({{2, 6}, {22, 6}, {19, 18}, {5, 18}, {2, 6}});
        for (int x : {7, 12, 17}) line(x, 10, x, 10.5);
        for (int x : {10, 14}) line(x, 14, x, 14.5);
    } else if (n == "connect" || n == "disconnect") {
        rect(7, 6, 10, 8, 1);
        line(9, 3, 9, 6);
        line(15, 3, 15, 6);
        path({{12, 14}, {12, 18}, {8, 21}});
        if (n == "disconnect") {
            p.save();
            p.setPen(QPen(ink, 2));
            line(4, 3, 20, 21);
            p.restore();
        }
    } else if (n == "trace" || n == "monitor") {
        rect(3, 4, 18, 15);
        path({{5, 14}, {9, 14}, {9, 8}, {13, 8}, {13, 15}, {18, 15}});
        line(9, 22, 15, 22);
        line(12, 19, 12, 22);
    } else if (n == "log") {
        rect(4, 3, 16, 18);
        for (int y : {8, 12, 16}) line(8, y, y == 16 ? 13 : 16, y);
    } else if (n == "timeline") {
        line(3, 12, 21, 12);
        line(6, 6, 6, 12);
        line(12, 12, 12, 18);
        line(18, 6, 18, 12);
        p.setBrush(ink);
        for (int x : {6, 12, 18}) ellipse(x - 2, 10, 4, 4);
    } else if (n == "terminal" || n == "console") {
        rect(3, 4, 18, 16);
        path({{7, 8}, {11, 12}, {7, 16}});
        line(14, 16, 18, 16);
    } else if (n == "send" || n == "tx") {
        path({{3, 11}, {21, 3}, {15, 21}, {11, 13}, {3, 11}});
        line(11, 13, 21, 3);
    } else if (n == "bars") {
        line(3, 20, 21, 20);
        p.fillRect(QRectF(4, 10, 4, 7), ink);
        p.fillRect(QRectF(10, 4, 4, 13), ink);
        p.fillRect(QRectF(16, 7, 4, 10), ink);
    } else if (n == "scope" || n == "wave" || n == "chart") {
        line(4, 4, 4, 20);
        line(4, 20, 21, 20);
        path({{6, 14}, {9, 14}, {11, 7}, {14, 17}, {17, 10}, {21, 10}});
    } else if (n == "database" || n == "dbc") {
        ellipse(5, 3, 14, 5);
        line(5, 5.5, 5, 18.5);
        line(19, 5.5, 19, 18.5);
        p.drawArc(QRectF(5, 9, 14, 5), 180 * 16, 180 * 16);
        p.drawArc(QRectF(5, 16, 14, 5), 180 * 16, 180 * 16);
    } else if (n == "session" || n == "history" || n == "replay") {
        ellipse(4, 4, 16, 16);
        path({{12, 7}, {12, 12}, {16, 14}});
        path({{3, 2}, {3, 7}, {8, 7}});
    } else if (n == "watch" || n == "eye") {
        QPainterPath q;
        q.moveTo(2.5, 12);
        q.cubicTo(7, 4, 17, 4, 21.5, 12);
        q.cubicTo(17, 20, 7, 20, 2.5, 12);
        p.drawPath(q);
        ellipse(9, 9, 6, 6);
    } else if (n == "health" || n == "pulse") {
        ellipse(3.5, 3.5, 17, 17);
        path({{5, 12}, {9, 12}, {11, 7}, {14, 16}, {16, 12}, {19, 12}});
    } else if (n == "trigger" || n == "bolt") {
        path({{13, 2}, {5, 14}, {11, 14}, {11, 22}, {19, 10}, {13, 10}, {13, 2}});
    } else if (n == "layout" || n == "workspace" || n == "split") {
        rect(3, 4, 18, 16);
        line(9, 4, 9, 20);
        line(9, 11, 21, 11);
    } else if (n == "grid") {
        rect(3, 3, 7, 7, 1);rect(14, 3, 7, 7, 1);rect(3, 14, 7, 7, 1);rect(14, 14, 7, 7, 1);
    } else if (n == "focusframe") {
        path({{3,10},{3,3},{10,3}});path({{14,3},{21,3},{21,10}});
        path({{3,14},{3,21},{10,21}});path({{14,21},{21,21},{21,14}});
    } else if (n == "filter") {
        path({{3, 4}, {21, 4}, {14, 12}, {14, 20}, {10, 18}, {10, 12}, {3, 4}});
    } else if (n == "search") {
        ellipse(4, 4, 11, 11);
        line(13.5, 13.5, 20, 20);
    } else if (n == "pin") {
        path({{6, 4}, {18, 4}, {15, 9}, {15, 14}, {18, 17}, {6, 17}, {9, 14}, {9, 9}, {6, 4}});
        line(12, 17, 12, 22);
    } else if (n == "bookmark" || n == "marker") {
        path({{6, 3}, {18, 3}, {18, 21}, {12, 16}, {6, 21}, {6, 3}});
    } else if (n == "reset" || n == "refresh") {
        p.drawArc(QRectF(4, 4, 16, 16), 35 * 16, 290 * 16);
        path({{18, 2}, {18, 7}, {22, 7}});
    } else if (n == "warning") {
        path({{12, 3}, {22, 20}, {2, 20}, {12, 3}});
        line(12, 8, 12, 14);
        ellipse(11.2, 16.4, 1.6, 1.6);
    } else if (n == "check" || n == "success") {
        ellipse(3, 3, 18, 18);
        path({{7, 12}, {10.5, 15.5}, {17, 8.5}});
    } else if (n == "lock" || n == "unlock") {
        rect(5, 10, 14, 11, 2);
        const int left = n == "lock" ? 8 : 14;
        p.drawArc(QRectF(left, 3, 8, 8), 0, 180 * 16);
        line(left, 7, left, 10);
        if (n == "lock") line(16, 7, 16, 10);
        line(12, 14, 12, 17);
    } else if (n == "arrow-left" || n == "back") {
        line(20, 12, 4, 12);
        path({{10, 6}, {4, 12}, {10, 18}});
    } else if (n == "arrow-right" || n == "next") {
        line(4, 12, 20, 12);
        path({{14, 6}, {20, 12}, {14, 18}});
    } else if (n == "settings" || n == "gear") {
        // Original six-tooth cog geometry (visually distinct from the sun).
        QPolygonF gear;
        for (int k = 0; k < 6; ++k) {
            for (int j = 0; j < 4; ++j) {
                const qreal angle = (k * 4 + j) * 2 * 3.141592653589793 / 24.0 - 3.141592653589793 / 2.0;
                const qreal radius = j == 0 || j == 3 ? 8.0 : 10.0;
                gear << QPointF(12 + std::cos(angle) * radius, 12 + std::sin(angle) * radius);
            }
        }
        p.drawPolygon(gear);
        ellipse(8.5, 8.5, 7, 7);
    } else if (n == "edit" || n == "pencil") {
        path({{4, 20}, {5, 14}, {16, 3}, {21, 8}, {10, 19}, {4, 20}});
        line(13, 6, 18, 11);
        line(5, 14, 10, 19);
    } else if (n == "copy") {
        rect(7, 7, 13, 13);
        path({{4, 16}, {4, 4}, {16, 4}});
    } else if (n == "clear" || n == "trash") {
        path({{6, 7}, {7, 20}, {17, 20}, {18, 7}});
        line(4, 7, 20, 7);
        path({{9, 7}, {9, 4}, {15, 4}, {15, 7}});
        line(10, 10, 10, 17);
        line(14, 10, 14, 17);
    } else if (n == "undock") {
        rect(2, 8, 14, 14, 1);
        path({{8, 8}, {8, 2}, {22, 2}, {22, 16}, {16, 16}});
    } else if (n == "dock-close") {
        line(4, 4, 20, 20);
        line(20, 4, 4, 20);
    } else if (n == "close") {
        line(6, 6, 18, 18);
        line(18, 6, 6, 18);
    } else if (n == "detail") {
        rect(3, 4, 18, 16);
        line(9, 4, 9, 20);
        line(12, 8, 18, 8);
        line(12, 12, 18, 12);
        line(12, 16, 17, 16);
    } else if (n == "sun") {
        ellipse(7.5, 7.5, 9, 9);
        for (int i = 0; i < 8; ++i) {
            qreal a = i * 3.141592653589793 / 4;
            line(12 + std::cos(a) * 7, 12 + std::sin(a) * 7, 12 + std::cos(a) * 10, 12 + std::sin(a) * 10);
        }
    } else if (n == "moon") {
        QPainterPath q;
        q.moveTo(19, 15);
        q.cubicTo(7, 18, 5, 8, 14, 3);
        q.cubicTo(4, 3, 1, 14, 8, 20);
        q.cubicTo(13, 23, 18, 20, 19, 15);
        p.drawPath(q);
    } else if (n == "help") {
        ellipse(3, 3, 18, 18);
        QPainterPath a;
        a.moveTo(9, 8);
        a.cubicTo(9, 5, 16, 5, 16, 9);
        a.cubicTo(16, 11, 12, 11, 12, 14);
        p.drawPath(a);
        ellipse(11.3, 16.2, 1.4, 1.4);
    } else if (n == "app") {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#233e54"));
        p.drawRoundedRect(QRectF(1, 1, 22, 22), 4, 4);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#76e0ce"), 1.25, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(5, 5, 14, 14), -15 * 16, 285 * 16);
        p.drawArc(QRectF(8.5, 8.5, 7, 7), -10 * 16, 260 * 16);
        line(12, 12, 18, 6);
        p.setBrush(QColor("#e0fff6"));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRectF(14, 8, 2.7, 2.7));
        p.restore();
    } else {
        path({{6, 3}, {14, 3}, {19, 8}, {19, 21}, {6, 21}, {6, 3}});
        path({{14, 3}, {14, 8}, {19, 8}});
        line(9, 12, 16, 12);
        line(9, 16, 16, 16);
    }
}
QIcon makeIcon(const QString &name, const QColor &ink) {
    QIcon out;
    // Physical dimensions scale with DPR; painter coordinates are always a 24-unit grid.
    for (int logical : {16, 18, 20, 24, 32, 48, 64})
        for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
            const int pixels = qRound(logical * dpr);
            QPixmap pix(pixels, pixels);
            pix.fill(Qt::transparent);
            {
                QPainter p(&pix);
                p.scale(qreal(logical * dpr) / 24.0, qreal(logical * dpr) / 24.0);
                paintGlyph(p, name, ink);
            }
            pix.setDevicePixelRatio(dpr);
            out.addPixmap(pix, QIcon::Normal, QIcon::Off);
            if (name.toLower() != QStringLiteral("app")) {
                QPixmap disabled(pixels, pixels);
                disabled.fill(Qt::transparent);
                {
                    QPainter p(&disabled);
                    p.scale(qreal(logical * dpr) / 24.0, qreal(logical * dpr) / 24.0);
                    paintGlyph(p, name, tokens().disabledText);
                }
                disabled.setDevicePixelRatio(dpr);
                out.addPixmap(disabled, QIcon::Disabled, QIcon::Off);
            }
        }
    return out;
}
void setProp(QWidget *widget, const char *key, const QString &value) {
    if (!widget || widget->property(key).toString() == value)
        return;
    widget->setProperty(key, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->updateGeometry();
    widget->update();
}
} // namespace
QIcon icon(const QString &name, const QColor &ink) {
    // GUI-thread cache. Same drawing assets are shared among toolbars and menus.
    static QHash<QString, QIcon> cache;
    QString key = QString::number(int(currentAppearance())) + QLatin1Char('|') + name.toLower().trimmed() +
                  QLatin1Char('|') + ink.name(QColor::HexArgb);
    auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return it.value();
    QIcon i = makeIcon(name, ink);
    if (cache.size() < 160)
        cache.insert(key, i);
    return i;
}
QIcon icon(const QString &name, Tone t) {
    return icon(name, color(t));
}
QIcon appIcon() {
    return icon(QStringLiteral("app"), Tone::Primary);
}
void setState(QWidget *widget, const QString &state) {
    setProp(widget, "rdState", state);
}
void setRole(QWidget *widget, const QString &role) {
    setProp(widget, "rdRole", role);
}
void decorate(QAction *action, const QString &iconName, const QString &tooltip, Tone tone) {
    if (!action)
        return;
    action->setIcon(icon(iconName, tone));
    if (!tooltip.isEmpty()) {
        action->setToolTip(tooltip);
        action->setStatusTip(tooltip);
    }
    auto &list = decoratedActions();
    for (auto it = list.begin(); it != list.end();) {
        if (it->action.isNull())
            it = list.erase(it);
        else if (it->action == action) {
            it->name = iconName;
            it->tone = tone;
            return;
        } else
            ++it;
    }
    list.append(DecoratedAction{QPointer<QAction>(action), iconName, tone});
}
void refreshDecoratedActions() {
    auto &list = decoratedActions();
    for (auto it = list.begin(); it != list.end();) {
        if (it->action.isNull())
            it = list.erase(it);
        else
            ++it;
    }
    // QAction::changed may synchronously alter a workspace. Iterate a value snapshot,
    // not the registry, so re-entrant registrations and deletions are safe.
    const auto snapshot = list;
    for (const auto &entry : snapshot)
        if (entry.action)
            entry.action->setIcon(icon(entry.name, entry.tone));
}

} // namespace rd::theme
