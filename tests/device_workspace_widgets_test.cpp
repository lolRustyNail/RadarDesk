// SPDX-License-Identifier: MIT
#include "ui/device_workspace_widgets.h"
#include "ui/theme.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QGroupBox>
#include <QDir>
#include <QFontMetrics>
#include <QStyleOptionComboBox>
#include <QKeyEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <cstdio>

using namespace rd;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what); std::fflush(stderr); }
}
void settle() {
    for (int i=0; i<4; ++i) QCoreApplication::processEvents();
}
QComboBox *selector(SourcePane &pane) { return pane.findChild<QComboBox *>("sourceBindingCombo"); }
void activate(QComboBox *combo, int row) {
    combo->setCurrentIndex(row);
    QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, row));
}
bool contained(QWidget *w, QWidget *parent) {
    return w && w->isVisible() && parent->rect().contains(QRect(w->mapTo(parent, QPoint()), w->size()));
}
using Sources = QList<QPair<QString, QString>>;
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    WorkspaceWelcome welcome;
    welcome.resize(900, 510);
    welcome.show();
    settle();
    auto *instructions=welcome.findChild<QGroupBox *>("welcomeInstructions");
    check(instructions && contained(instructions,&welcome) && instructions->width()<=520,
          "one compact native setup instruction group");
    check(welcome.findChildren<QGroupBox *>().size()==1,
          "welcome does not create multiple card-like setup groups");
    const auto *create = welcome.findChild<QPushButton *>("welcomeAddDevice");
    const auto *add = welcome.findChild<QPushButton *>("welcomeAddView");
    const auto *load = welcome.findChild<QPushButton *>("welcomeOpenProject");
    const auto *example = welcome.findChild<QPushButton *>("welcomeDemo");
    check(create && add && load && example &&
          create->x()==load->x() && add->x()==example->x() && create->y()==add->y() &&
          load->y()==example->y() && create->geometry().right()<add->x() && create->geometry().bottom()<load->y(),
          "welcome actions align in two non-overlapping rows");
    for(auto name:{"welcomeAddDevice","welcomeAddView","welcomeDemo","welcomeOpenProject"}) {
        auto *button=welcome.findChild<QPushButton *>(name);
        check(button && instructions && instructions->isAncestorOf(button) &&
              !button->toolTip().isEmpty() && button->toolTip()==button->accessibleDescription() && !button->icon().isNull(),
              "welcome commands keep accessible help and native icons");
    }
    if(argc>1) check(welcome.grab().save(QDir(QString::fromLocal8Bit(argv[1])).filePath("welcome-light.png")),"capture native classic welcome");
    int addDevice=0, addView=0, demo=0, open=0;
    QObject::connect(&welcome, &WorkspaceWelcome::addDeviceRequested, [&]{++addDevice;});
    QObject::connect(&welcome, &WorkspaceWelcome::addViewRequested, [&]{++addView;});
    QObject::connect(&welcome, &WorkspaceWelcome::demoRequested, [&]{++demo;});
    QObject::connect(&welcome, &WorkspaceWelcome::openProjectRequested, [&]{++open;});
    for (auto name : {"welcomeAddDevice", "welcomeAddView", "welcomeDemo", "welcomeOpenProject"}) {
        auto *button=welcome.findChild<QPushButton *>(name);
        check(button && contained(button, &welcome), "welcome action contained");
        if(button) button->click();
    }
    check(addDevice==1 && addView==1 && demo==1 && open==1, "four distinct actions emit exactly once");
    welcome.setCounts(2,3);
    check(welcome.findChild<QLabel *>("welcomeCounts")->text().contains(QStringLiteral("2 个设备")), "device count updated");
    welcome.resize(1090,610); settle();
    check(welcome.width()==1090 && contained(welcome.findChild<QPushButton *>("welcomeAddDevice"),&welcome) &&
          contained(welcome.findChild<QPushButton *>("welcomeDemo"),&welcome), "welcome actions remain visible in 1090x610 layout");
    check(welcome.findChild<QPushButton *>("welcomeAddDevice")->text()==QStringLiteral("添加设备") &&
          welcome.findChild<QPushButton *>("welcomeAddView")->text()==QStringLiteral("添加控件"), "explicit welcome action captions");
    welcome.setResourceTreeVisible(true);settle();
    check(!welcome.findChild<QPushButton*>("welcomeAddDevice")->isVisible() &&
          !welcome.findChild<QPushButton*>("welcomeAddView")->isVisible() &&
          !welcome.findChild<QLabel*>("welcomeCounts")->isVisible() &&
          contained(welcome.findChild<QPushButton*>("welcomeDemo"),&welcome),
          "visible resource tree replaces duplicate welcome creation buttons and counts");
    welcome.setResourceTreeVisible(false);settle();
    check(contained(welcome.findChild<QPushButton*>("welcomeAddView"),&welcome) &&
          welcome.findChild<QLabel*>("welcomeInstructionsText")->text().contains("Ctrl+B"),
          "collapsed tree enables keyboard-discoverable welcome fallback");
    check(workbenchTxSummary(false,false,true)==QStringLiteral("锁定") &&
          workbenchTxSummary(false,true,false)==QStringLiteral("UART 已授权") &&
          workbenchTxSummary(true,false,true)==QStringLiteral("CAN 已授权") &&
          workbenchTxSummary(true,true,true)==QStringLiteral("CAN 已授权 / UART 已授权") &&
          workbenchTxSummary(true,false,false)==QStringLiteral("仿真已许可"),
          "global status never says locked when either independent TX gate is armed");
    welcome.hide();

    auto *editor = new QLineEdit;
    editor->setMinimumWidth(580);
    SourcePane first(editor, true);
    SourcePane second(new QWidget, true);
    first.resize(300,260); first.show();
    second.resize(300,260); second.show();
    settle();
    auto *a=selector(first), *b=selector(second);
    auto *title=first.findChild<QLabel *>("sourceUnboundTitle");
    auto *hint=first.findChild<QLabel *>("sourceUnboundHint");
    auto *status=first.findChild<QLabel *>("sourceBindingStatus");
    check(a && b && title && hint && status, "binding controls present");
    check(first.width()==300 && !editor->isVisible() && !editor->isEnabled(), "unbound large editor hidden without imposing its width");
    check(title->text().contains(QStringLiteral("尚无兼容")) && hint->text().contains(QStringLiteral("添加兼容设备")), "no compatible source explains next action");
    Sources options{{"can-a",QStringLiteral("ZLG A / CAN0")},{"can-b",QStringLiteral("ZLG B / CAN0")},{"can-a", "duplicate"},{"", "invalid"}};
    int emittedA=0, emittedB=0;
    QString chosen;
    QObject::connect(&first,&SourcePane::bindingRequested,[&](const QString &id){++emittedA;chosen=id;});
    QObject::connect(&second,&SourcePane::bindingRequested,[&](const QString &){++emittedB;});
    first.setSources(options,"can-a"); second.setSources(options,"can-b");
    check(a->count()==3 && b->count()==3 && a->currentData()=="can-a" && b->currentData()=="can-b", "same-name channels keyed by stable ID, independent selectors");
    check(emittedA==0 && emittedB==0 && a->toolTip().contains("ZLG A / CAN0"), "programmatic refresh silent, full tooltip");
    activate(a,1); check(emittedA==0, "reselecting authoritative binding silent");
    activate(a,2); check(emittedA==1 && emittedB==0 && chosen=="can-b", "user selection emits one exact endpoint ID only");
    first.setSources(options,"can-b");
    first.setSources(options,"can-b");
    check(emittedA==1 && b->currentData()=="can-b", "unchanged registry update silent");

    // Exercise a real QComboBox popup rather than simply testing its model.
    a->showPopup(); settle();
    check(a->view()->isVisible(), "actual popup open for selection preservation");
    a->view()->setCurrentIndex(a->model()->index(1,0));
    first.setSources(options,"can-b");
    check(a->view()->isVisible() && a->view()->currentIndex().row()==1, "unchanged update preserves highlighted popup row");
    Sources newer{{"can-b","ZLG B renamed / CAN0"},{"can-c","ZLG C / CAN1"}};
    first.setSources(newer,"can-b");
    check(a->view()->isVisible() && a->itemData(1)=="can-a" && a->view()->currentIndex().row()==1, "structural update deferred without shifting active popup selection");
    activate(a,1);
    check(emittedA==1, "removed endpoint from pending registry cannot emit stale selection");
    a->hidePopup(); settle();
    check(a->count()==3 && a->currentData()=="can-b" && a->findData("can-a")==-1 && a->findData("can-c")>=0, "latest authoritative list applied after popup close");
    check(b->currentData()=="can-b" && b->findData("can-a")>=0, "other selector unaffected by source refresh");
    first.setSources(newer,"missing");
    auto *model=qobject_cast<QStandardItemModel *>(a->model());
    check(a->currentData()=="missing" && a->currentText().contains(QStringLiteral("不可用")), "removed selected source remains identifiable");
    check(model && !model->item(a->currentIndex())->isEnabled() && title->text().contains(QStringLiteral("不可用")), "missing source disabled and explicit placeholder");
    activate(a,0); check(emittedA==2 && chosen.isEmpty(), "explicit unbind emits empty ID once");
    first.setSources(newer,{});
    first.setStatus(QStringLiteral("离线回放 · 按记录通道 · 禁发"), "info");
    first.resize(300,260); settle();
    check(first.width()==300 && contained(a,&first) && contained(status,&first), "long status preserves real compact selector and chip geometry");
    check(status->accessibleName().contains(QStringLiteral("禁发")) && status->toolTip().contains(QStringLiteral("按记录通道")), "full safety status available in tooltip and accessibility");
    first.setSources(newer,"can-b");first.setBound(true);first.activateWindow();settle();
    editor->setFocus();settle();
    check(editor->isVisible() && editor->isEnabled() && editor->hasFocus(), "editor really visible and focused when bound");
    first.setBound(false);settle();
    check(!editor->isVisible() && !editor->isEnabled() && !editor->hasFocus() && a->hasFocus(), "unbind transfers keyboard focus away from hidden editor");
    first.resize(300,260);settle();
    theme::setAppearance(app, theme::Appearance::Dark);first.refreshTheme();second.refreshTheme();settle();
    check(first.width()==300 && contained(a,&first) && contained(status,&first), "dark theme compact geometry");
    if (qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        check(first.devicePixelRatioF()>1.0, "explicit high-DPI run really uses scaled viewport");
    // A very narrow canvas tile must retain its source / safety header while
    // a deliberately wide and tall editor scrolls independently.
    editor->setMinimumHeight(320);
    const QString longSource=QStringLiteral("项目长名称 · 车辆测试台架 · 独立雷达调试接口（设备编号 0123456789） / CAN0");
    first.setSources({{"long",longSource},{"alt","UART / COM7"}},"long");
    first.setCompactBodyScrolling(true);
    first.setBound(true);
    first.setStatus(QStringLiteral("离线回放 · 按记录通道 · 禁发"),"info");
    first.resize(252,164);settle();
    auto *inner=first.findChild<QScrollArea *>("sourceBodyScroll");
    auto *header=first.findChild<QWidget *>("sourcePaneHeader");
    check(first.width()==252 && first.height()==164 && contained(header,&first), "pinned header fits actual 252x164 compact bound tile");
    check(contained(a,&first) && contained(status,&first) && status->text().contains(QStringLiteral("禁发")), "source and explicit no-transmit status visible without horizontal scrolling");
    check(a->currentData()=="long" && a->currentText()==longSource && a->toolTip().contains(longSource), "long source display preserves complete model name, endpoint ID, tooltip");
    check(inner && inner->horizontalScrollBar()->maximum()>0 && inner->verticalScrollBar()->maximum()>0 && editor->isVisible(), "only editor body owns necessary horizontal and vertical scroll");
    const QPoint pinned=header->mapTo(&first,QPoint());
    if(inner){inner->horizontalScrollBar()->setValue(inner->horizontalScrollBar()->maximum());inner->verticalScrollBar()->setValue(inner->verticalScrollBar()->maximum());}
    settle();
    check(header->mapTo(&first,QPoint())==pinned && contained(a,&first) && contained(status,&first), "scrolling editor cannot displace source and status header");
    first.activateWindow();a->setFocus();settle();
    QKeyEvent openKey(QEvent::KeyPress,Qt::Key_F4,Qt::NoModifier);
    QApplication::sendEvent(a,&openKey);settle();
    check(a->view()->isVisible() && a->view()->width()>a->width(), "keyboard opens expanded popup for long source name");
    a->hidePopup();settle();
    check(a->currentData()=="long" && emittedA==2, "popup inspection never changes binding");
    theme::setAppearance(app,theme::Appearance::Light);first.refreshTheme();settle();
    first.setStatus(QStringLiteral("离线 · TX 锁定"),"muted");settle();
    check(first.width()==252 && contained(status,&first) && status->accessibleName().contains(QStringLiteral("TX 锁定")) && status->text().contains(QStringLiteral("锁定")), "compact Light retains visible TX lock and full accessibility");
    // Reproduce the actual 102 logical px, 11 pt selector visual at 125%.
    // The queried string is the same one used by the native paint path.
    const auto oldSourceFont=a->font();
    const int oldSourceMin=a->minimumWidth(), oldSourceMax=a->maximumWidth();
    auto narrowFont=oldSourceFont;narrowFont.setPointSize(11);a->setFont(narrowFont);
    a->setFixedWidth(102);settle();
    const QString longCom=QStringLiteral("通用汽车雷达台架串口设备长名称 / COM3");
    first.setSources({{"long",longSource},{"serial-long",longCom}},"long");settle();
    const auto canVisual=first.displayedSourceText();
    check(a->width()==102 && canVisual.endsWith("CAN0") && a->currentText()==longSource && a->currentData()=="long", "102px 11pt native label retains the whole CAN0 suffix and full model identity");
    first.setSources({{"long",longSource},{"serial-long",longCom}},"serial-long");settle();
    const auto comVisual=first.displayedSourceText();
    QStyleOptionComboBox comboStyle;comboStyle.initFrom(a);comboStyle.rect=a->rect();
    const QRect textRect=a->style()->subControlRect(QStyle::CC_ComboBox,&comboStyle,QStyle::SC_ComboBoxEditField,a);
    check(comVisual.endsWith("COM3") && QFontMetrics(a->font()).horizontalAdvance(comVisual)<=textRect.width() && a->currentText()==longCom && a->toolTip().contains(longCom), "102px 11pt native COM3 suffix fits the style edit field and full tooltip is retained");
    check(emittedA==2, "visual abbreviation and authoritative source refresh do not emit binding requests");
    // Restore the ordinary adaptive selector before the original compact-host lifecycle checks.
    a->setMinimumWidth(oldSourceMin);a->setMaximumWidth(oldSourceMax);a->setFont(oldSourceFont);
    first.setSources({{"long",longSource},{"alt","UART / COM7"}},"long");settle();
    first.setStatus(QStringLiteral("等待连接 · TX 锁定"),"muted");settle();
    check(!status->text().contains(QStringLiteral("在线")) && status->accessibleName().contains(QStringLiteral("等待连接")), "unknown intermediate status never inferred online");
    first.setCompactBodyScrolling(false);settle();
    check(!first.findChild<QScrollArea *>("sourceBodyScroll") && first.content()==editor && editor->isVisible() && editor->isEnabled(), "return to ordinary host preserves original editor and binding");
    first.setCompactBodyScrolling(true);first.resize(252,164);settle();
    check(first.width()==252 && first.content()==editor && first.findChild<QScrollArea *>("sourceBodyScroll"), "re-enter compact host safely restores body scroll");
    first.setBound(false);settle();
    check(!editor->isEnabled() && !editor->isVisible(), "compact unbound editor still hidden and disabled");
    auto *unboundBody=first.findChild<QScrollArea *>("sourceBodyScroll");
    if(unboundBody && (!contained(title,unboundBody->viewport()) || !contained(hint,unboundBody->viewport()))) {
        auto *stack=unboundBody->widget();
        const auto vp=unboundBody->viewport()->size();
        const auto tp=title->mapTo(unboundBody->viewport(),QPoint());
        const auto hp=hint->mapTo(unboundBody->viewport(),QPoint());
        std::fprintf(stderr,"unbound geometry viewport=%dx%d stack=%dx%d min=%dx%d hint=%dx%d hfw=%d title=%d,%d %dx%d hint=%d,%d %dx%d\n",vp.width(),vp.height(),stack->width(),stack->height(),stack->minimumWidth(),stack->minimumHeight(),stack->minimumSizeHint().width(),stack->minimumSizeHint().height(),stack->heightForWidth(vp.width()),tp.x(),tp.y(),title->width(),title->height(),hp.x(),hp.y(),hint->width(),hint->height());
    }
    check(unboundBody && contained(title,unboundBody->viewport()) && contained(hint,unboundBody->viewport()),
          "compact unbound instructions stay inside actual body viewport after bound editor transition");
    if(argc>1) check(first.grab().save(QDir(QString::fromLocal8Bit(argv[1])).filePath("source-light.png")),"capture compact source header");
    // Reproduce the actual replay UART source: canonical SERIAL:COM3 in
    // the model, long replay status, 11pt and adaptive (not forced) width.
    const auto oldAppFont=app.font();auto replayFont=oldAppFont;replayFont.setPointSize(11);app.setFont(replayFont);
    SourcePane replayUart(new QWidget,true);
    replayUart.setCompactBodyScrolling(true);
    const QString recordedAlias=QStringLiteral("离线记录 / SERIAL:COM3");
    replayUart.setSources({{"replay:SERIAL:COM3",recordedAlias}},"replay:SERIAL:COM3");
    replayUart.setBound(true);
    replayUart.setStatus(QStringLiteral("离线回放 · 按记录通道 · 禁发"),"info");
    replayUart.resize(252,164);replayUart.show();settle();
    auto *recordedCombo=selector(replayUart);
    auto *recordedStatus=replayUart.findChild<QLabel *>("sourceBindingStatus");
    check(replayUart.width()==252 && replayUart.height()==164 && contained(recordedCombo,&replayUart) && contained(recordedStatus,&replayUart), "adaptive replay source and status both fit actual 252x164 at 11pt");
    std::fprintf(stderr,"recorded replay combo width=%d font=%g display=%s full=%s id=%s tooltip=%s\n",recordedCombo->width(),double(recordedCombo->font().pointSizeF()),qPrintable(replayUart.displayedSourceText()),qPrintable(recordedCombo->currentText()),qPrintable(recordedCombo->currentData().toString()),qPrintable(recordedCombo->toolTip()));
    if(argc>1) replayUart.grab().save(QDir(QString::fromLocal8Bit(argv[1])).filePath("replay-source.png"));
    check(recordedCombo->font().pointSize()==11 && replayUart.displayedSourceText().endsWith("COM3") &&
          recordedCombo->currentText()==recordedAlias && recordedCombo->currentData()=="replay:SERIAL:COM3" &&
          recordedCombo->toolTip().contains(recordedAlias), "adaptive canonical replay alias preserves full visible COM3 and exact source identity");
    check(recordedStatus->text().contains(QStringLiteral("禁发")) && recordedStatus->accessibleName().contains(QStringLiteral("按记录通道")), "compact replay status still explicitly prohibits transmission and retains full explanation");
    const QString humanAlias=QStringLiteral("通用离线串口调试设备长名称，独立接口 / COM3");
    replayUart.setSources({{"physical-profile",humanAlias}},"physical-profile");settle();
    check(replayUart.width()==252 && contained(recordedCombo,&replayUart) && contained(recordedStatus,&replayUart) &&
          replayUart.displayedSourceText().endsWith("COM3") && recordedCombo->currentData()=="physical-profile" && recordedCombo->currentText()==humanAlias &&
          recordedStatus->text().contains(QStringLiteral("禁发")), "long human physical profile under replay status also preserves COM3 and exact binding");
    // The real 260x175 native MDI frame leaves a 252px instrument area.
    // Offline Trace has a wider lock status than replay UART, so independently
    // exercise the actual 11pt adaptive header with a deliberately wide body.
    auto *traceBody=new QWidget;traceBody->setMinimumSize(580,320);
    SourcePane offlineTrace(traceBody,true);
    offlineTrace.setCompactBodyScrolling(true);
    const QString traceSource=QStringLiteral("通用离线台架设备长名称测试 独立控制器及诊断通道 / CAN0");
    offlineTrace.setSources({{"offline-trace",traceSource}},"offline-trace");offlineTrace.setBound(true);
    offlineTrace.setStatus(QStringLiteral("离线 · TX 锁定"),"muted");
    offlineTrace.resize(252,151);offlineTrace.show();settle();
    auto *traceCombo=selector(offlineTrace);
    auto *traceStatus=offlineTrace.findChild<QLabel *>("sourceBindingStatus");
    auto *traceHeader=offlineTrace.findChild<QWidget *>("sourcePaneHeader");
    auto *traceScroll=offlineTrace.findChild<QScrollArea *>("sourceBodyScroll");
    check(offlineTrace.width()==252 && offlineTrace.height()==151 && traceCombo->font().pointSize()==11 &&
          contained(traceHeader,&offlineTrace) && contained(traceCombo,&offlineTrace) && contained(traceStatus,&offlineTrace) &&
          traceScroll && traceScroll->horizontalScrollBar()->maximum()>0,
          "260x175 native frame leaves a complete adaptive 252px 11pt Trace header, only editor scrolls");
    check(offlineTrace.displayedSourceText().endsWith("CAN0") && traceCombo->currentText()==traceSource && traceCombo->currentData()=="offline-trace" &&
          traceStatus->text().contains(QStringLiteral("锁定")) && traceStatus->accessibleName()==QStringLiteral("离线 · TX 锁定"),
          "offline Trace retains full channel identity and visible TX lock after compact width budgeting");
    offlineTrace.hide();
    replayUart.hide();app.setFont(oldAppFont);settle();
    SourcePane project(new QWidget,false);
    project.setBound(false);project.show();settle();
    check(project.content() && project.content()->isVisible() && project.content()->isEnabled() && !selector(project), "project-wide view not governed by endpoint selector");
    project.hide(); first.hide(); second.hide();

    // Reparent and delete in the same patterns used by MainWindow's fixed and
    // dynamic dock lifecycles. The pane must not delete or disable adopted body.
    for (int i=0; i<120; ++i) {
        QWidget newOwner;
        auto *body = new QLineEdit;
        QPointer<QWidget> bodyGuard(body);
        auto *pane = new SourcePane(body,true);
        QPointer<SourcePane> paneGuard(pane);
        pane->setSources(options,"can-a");pane->setBound(true);
        pane->setCompactBodyScrolling(true);
        if(i%2==0) { pane->setCompactBodyScrolling(false);pane->setCompactBodyScrolling(true); }
        if(i%3==0) {
            body->setParent(&newOwner);
            pane->setBound(false);
            const bool retainedEnabled = body->isEnabled();
            delete pane;
            check(!paneGuard && bodyGuard && bodyGuard->parent()==&newOwner && retainedEnabled, "adopted editor survives pane teardown without disable");
        } else if(i%3==1) {
            delete body;pane->setBound(true);delete pane;
            check(!paneGuard && !bodyGuard, "externally destroyed editor does not leave dangling pointer");
        } else {
            pane->setBound(false);delete pane;
            check(!paneGuard && !bodyGuard, "ordinary bound/unbound pane owns and destroys editor exactly once");
        }
        settle();
    }
    std::fprintf(stderr,"device workspace widgets: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
