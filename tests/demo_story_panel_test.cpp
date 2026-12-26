// SPDX-License-Identifier: MIT
#include "ui/demo_story_panel.h"
#include "ui/theme.h"
#include <QFileInfo>
#include <QByteArray>
#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QFontInfo>
#include <QRawFont>
#include <QScreen>
#include <cstdio>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QImage>
using namespace rd;
namespace {
int checks = 0, failures = 0;
void settleLayout(){
    // The real QWidget/QScrollArea layout and queued follow run in distinct
    // event turns on different Qt minor versions. No pixel/font assumptions
    // or wall-clock sleeps are needed.
    for(int i=0;i<6;++i){
        QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
        QCoreApplication::processEvents();
    }
}
bool verticallyVisible(const QWidget *widget,const QScrollArea *scroll){
    if(!widget||!scroll||!scroll->viewport()||!widget->isVisible()||scroll->viewport()->height()<=0)return false;
    const int top=widget->mapTo(scroll->viewport(),QPoint(0,0)).y();
    return top>=0&&top+widget->height()<=scroll->viewport()->height();
}
bool targetVisible(QWidget *card,QPushButton *action,QScrollArea *scroll){
    if(!card||!action||!scroll)return false;
    return card->height()<=scroll->viewport()->height()?verticallyVisible(card,scroll):verticallyVisible(action,scroll);
}
bool insidePanel(QWidget *widget,QWidget *panel){
    if(!widget||!widget->isVisible())return false;
    const QPoint pos=widget->mapTo(panel,QPoint(0,0));
    return pos.y()>=0&&pos.y()+widget->height()<=panel->height();
}

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        ++checks;                                                                                            \
        if (!(x)) {                                                                                          \
            ++failures;                                                                                      \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x);                                       \
            std::fflush(stderr);                                                                             \
        }                                                                                                    \
    } while (false)
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    DemoStoryPanel panel;
    panel.resize(288, 680);
    panel.show();
    app.processEvents();
    const QByteArray platform = app.platformName().toUtf8();
    std::fprintf(stderr, "demo story panel: Qt %s QPA %s DPR %.3f logical DPI %.2f\n",
                 qVersion(), platform.constData(), double(panel.devicePixelRatioF()),
                 panel.screen() ? double(panel.screen()->logicalDotsPerInch()) : 0.0);
    std::fflush(stderr);
    const auto action = [&](const QString &key) {
        return panel.findChild<QPushButton *>("storyAction_" + key);
    };
    const auto badge = [&](const QString &key) { return panel.findChild<QLabel *>("storyBadge_" + key); };
    const auto provenance = [&](const QString &key) {
        return panel.findChild<QLabel *>("storyProvenance_" + key);
    };
    auto *progress = panel.findChild<QProgressBar *>("storyProgress");
    auto *progressText = panel.findChild<QLabel *>("storyProgressText");
    auto *scroll = panel.findChild<QScrollArea *>("storyScroll");
    // The Windows offscreen plugin can start with no real fonts and render
    // fallback boxes. QRawFont alone may still look valid in that state;
    // require a genuinely resolved family as well as a usable Latin glyph.
    const QString fontFamily = QFontInfo(app.font()).family();
    const QRawFont font = QRawFont::fromFont(app.font());
    std::fprintf(stderr, "resolved UI font: %s\n", fontFamily.toUtf8().constData());
    std::fflush(stderr);
    CHECK(!fontFamily.isEmpty() && font.isValid() && font.supportsCharacter(QChar('A')));
    if (qEnvironmentVariableIntValue("RADARDESK_EXPECT_HIDPI") == 1)
        CHECK(panel.devicePixelRatioF() > 1.0);
    CHECK(progress && progressText && scroll);
    if (!progress || !progressText || !scroll) return 1;
    CHECK(panel.minimumWidth() == 250 && scroll->horizontalScrollBar()->maximum() == 0);
    panel.resize(250, 650);
    app.processEvents();
    CHECK(panel.width() == 250 && scroll->horizontalScrollBar()->maximum() == 0);
    panel.resize(268, 680);
    app.processEvents();
    CHECK(action("start")->isEnabled() && !action("uart")->isEnabled() && !action("stop")->isEnabled());
    CHECK(!action("folder")->isVisible() && progress->value() == 0);
    CHECK(badge("uart")->text() == QStringLiteral("待验证"));
    QStringList requested;
    QObject::connect(&panel, &DemoStoryPanel::actionRequested, [&](const QString &key) { requested << key; });
    action("uart")->click();
    CHECK(requested.isEmpty());
    action("start")->click();
    action("start")->click();
    CHECK(requested == QStringList{"start"} && !action("start")->isEnabled());
    CHECK(badge("start")->text() == QStringLiteral("待验证") && progress->value() == 0);
    DemoGuideSnapshot snapshot;
    snapshot.summary = "Synthetic fixture UI test; not a hardware result";
    snapshot.recordFile = "E:\\DWorkspace\\Test\\scenario.jsonl";
    snapshot.workspaceFile = "/tmp/private/workspace.rdproj";
    snapshot.folderEnabled = true;
    snapshot.steps = {{"start", DemoGuideStatus::Pass, "fixture initialized", false},
                      {"uart", DemoGuideStatus::Pass, "SERIAL:fixture RX WARN", true, 101},
                      {"can0", DemoGuideStatus::Pending, "await selected event", true},
                      {"stop", DemoGuideStatus::Pending, "explicit lock/stop", true}};
    panel.applySnapshot(snapshot);
    app.processEvents();
    CHECK(progress->value() == 1 && progress->maximum() == 9);
    CHECK(badge("uart")->text() == QStringLiteral("通过") && action("uart")->isEnabled());
    CHECK(provenance("uart")->text().contains("#101") && !provenance("uart")->text().contains("Δ"));
    CHECK(action("can0")->isEnabled() && action("stop")->isEnabled() && !action("can1")->isEnabled());
    const auto *record = panel.findChild<QLabel *>("storyRecordFile");
    const auto *workspace = panel.findChild<QLabel *>("storyWorkspaceFile");
    CHECK(record->text().contains("scenario.jsonl") && !record->text().contains("DWorkspace"));
    CHECK(workspace->text().contains("workspace.rdproj") && !workspace->text().contains("/tmp/"));
    CHECK(action("folder")->isVisible() && action("folder")->isEnabled());
    action("folder")->click();
    CHECK(requested.last() == "folder");
    action("can0")->click();
    CHECK(requested.last() == "can0" && badge("can0")->text() == QStringLiteral("待验证"));
    panel.setStepState({"can0", DemoGuideStatus::Pass, "same time neighborhood, no causation", true, 102,
                        qint64(-12500000)});
    CHECK(progress->value() == 2 && provenance("can0")->text().contains(QStringLiteral("−12.500 ms")));
    CHECK(provenance("can0")->text().contains(QStringLiteral("非因果")) &&
          provenance("can0")->toolTip().contains("-12500000 ns"));
    panel.setStepState({"can1", DemoGuideStatus::Running, "fixture is checking", true, 0});
    CHECK(!action("can1")->isEnabled() && progressText->text().contains(QStringLiteral("查验中")));
    panel.setStepState({"can1", DemoGuideStatus::Fail, "fixture rejected", false, 0});
    CHECK(badge("can1")->text() == QStringLiteral("失败") && progress->value() == 2 &&
          progressText->text().contains(QStringLiteral("失败")));
    panel.setStepState({"unknown", DemoGuideStatus::Pass, "ignored", true, 0});
    CHECK(progress->value() == 2);
    panel.setStepState({"log", DemoGuideStatus::Pass, "explicit zero host delta", true, 103, qint64(0)});
    CHECK(provenance("log")->text().contains("+0 ns") && progress->value() == 3);
    // Replacing a snapshot invalidates omitted evidence and artifact paths.
    DemoGuideSnapshot reset;
    reset.summary = "Reset";
    reset.steps = {{"start", DemoGuideStatus::Pending, {}, true}};
    panel.applySnapshot(reset);
    app.processEvents();
    CHECK(progress->value() == 0 && badge("can0")->text() == QStringLiteral("待验证") &&
          !action("can0")->isEnabled());
    CHECK(!action("folder")->isVisible() && !action("stop")->isEnabled() && action("start")->isEnabled());
    CHECK(!record->text().contains("scenario.jsonl") && !workspace->text().contains("workspace.rdproj"));
    // The rendered sample is explicitly a widget test, not the real acceptance result.
    snapshot.summary = QStringLiteral("界面布局测试数据 · 并非实际验收结果。");
    snapshot.steps = {
        {"start", DemoGuideStatus::Pass, QStringLiteral("测试夹具已创建"), false},
        {"uart", DemoGuideStatus::Pass, QStringLiteral("SERIAL:fixture · RX WARN"), true, 101},
        {"can0", DemoGuideStatus::Pass, QStringLiteral("CAN0 · 0x321"), true, 102, qint64(-12500000)},
        {"can1", DemoGuideStatus::Pass, QStringLiteral("CAN1 · 0x321 独立数据"), true, 103},
        {"log", DemoGuideStatus::Pass, QStringLiteral("只读 RX 分片"), true, 104},
        {"console", DemoGuideStatus::Pending, {}, true},
        {"scope", DemoGuideStatus::Pending, {}, false},
        {"dbc", DemoGuideStatus::Pending, {}, false},
        {"bookmark", DemoGuideStatus::Pending, {}, false},
        {"reopen", DemoGuideStatus::Pending, {}, false},
        {"stop", DemoGuideStatus::Pending, {}, true}};

    // Prove the fixture actually starts with the actionable card offscreen,
    // rather than assuming the same scrollbar coordinates on every Qt/font.
    auto beforeConsole=snapshot;
    for(auto &step:beforeConsole.steps)if(step.key=="console")step.enabled=false;
    panel.resize(268,540);
    panel.applySnapshot(beforeConsole);
    settleLayout();
    auto *bar=scroll->verticalScrollBar();
    auto *consoleCard=panel.findChild<QWidget*>("storyCard_console");
    bar->setValue(bar->minimum());
    settleLayout();
    const int consoleBefore=bar->value();
    CHECK(scroll->viewport()->height()>0&&bar->maximum()>bar->minimum());
    CHECK(consoleCard&&!verticallyVisible(action("console"),scroll));
    panel.applySnapshot(snapshot);
    settleLayout();
    CHECK(targetVisible(consoleCard,action("console"),scroll));
    CHECK(bar->value()!=consoleBefore); // proven offscreen -> one real move
    bar->setValue(bar->minimum());
    settleLayout();
    const int manual=bar->value();
    panel.applySnapshot(snapshot);
    settleLayout();
    CHECK(bar->value()==manual); // repeated snapshot preserves manual scroll

    // A different newly actionable step, and a size change before its queued
    // follow: actual geometry must be used after that resize as well.
    auto beforeReopen=snapshot;
    for(auto &step:beforeReopen.steps){
        if(step.key=="console"){step.status=DemoGuideStatus::Pass;step.enabled=false;step.detail=QStringLiteral("测试证据");}
        if(step.key=="reopen")step.enabled=false;
    }
    panel.applySnapshot(beforeReopen);settleLayout();bar->setValue(bar->minimum());settleLayout();
    auto *reopenCard=panel.findChild<QWidget*>("storyCard_reopen");
    CHECK(reopenCard&&!verticallyVisible(action("reopen"),scroll));
    auto afterReopen=beforeReopen;
    for(auto &step:afterReopen.steps)if(step.key=="reopen")step.enabled=true;
    const int reopenBefore=bar->value();
    panel.applySnapshot(afterReopen);
    panel.resize(268,600);
    settleLayout();
    CHECK(targetVisible(reopenCard,action("reopen"),scroll)&&bar->value()!=reopenBefore);
    bar->setValue(bar->minimum());settleLayout();panel.applySnapshot(afterReopen);settleLayout();
    CHECK(bar->value()==bar->minimum());
    CHECK(insidePanel(action("start"),&panel)&&insidePanel(action("stop"),&panel));

    // Larger viewport: a newly enabled card already in view must cause no
    // scroll change, even though the action key has changed.
    panel.resize(360,1050);
    auto beforeVisible=snapshot;
    for(auto &step:beforeVisible.steps){
        if(step.key=="console")step.enabled=false;
        if(step.key=="uart"){step.status=DemoGuideStatus::Pending;step.enabled=false;}
    }
    panel.applySnapshot(beforeVisible);settleLayout();bar->setValue(bar->minimum());settleLayout();
    auto *uartCard=panel.findChild<QWidget*>("storyCard_uart");
    CHECK(targetVisible(uartCard,action("uart"),scroll));
    const int visibleBefore=bar->value();
    auto afterVisible=beforeVisible;
    for(auto &step:afterVisible.steps)if(step.key=="uart")step.enabled=true;
    panel.applySnapshot(afterVisible);settleLayout();
    CHECK(targetVisible(uartCard,action("uart"),scroll)&&bar->value()==visibleBefore);

    // Restore original representative 268x680 screenshot and evidence state.
    panel.resize(268,680);
    panel.applySnapshot(snapshot);
    settleLayout();
    bar->setValue(bar->minimum());
    settleLayout();
    CHECK(progress->value() == 4);
    CHECK(scroll->verticalScrollBar()->maximum() > 0 && scroll->horizontalScrollBar()->maximum() == 0);
    CHECK(action("start")->isVisible() && action("stop")->isVisible());
    CHECK(insidePanel(action("stop"),&panel)&&insidePanel(action("start"),&panel));
    // QWidget dimensions are logical pixels; a grabbed QPixmap stores device
    // pixels. A 268x680 logical widget at 125% produces a 335x850 raster.
    // Verify both the requested layout size and the actual screenshot density,
    // allowing at most a single device pixel for fractional-scale rounding.
    CHECK(panel.size() == QSize(268, 680));
    const auto shot = panel.grab();
    CHECK(!shot.isNull() && shot.devicePixelRatio() > 0.0);
    const qreal dpr = shot.devicePixelRatio();
    CHECK(qAbs(dpr - panel.devicePixelRatioF()) < 0.001);
    CHECK(qAbs(shot.width() - panel.width() * dpr) <= 1.0 &&
          qAbs(shot.height() - panel.height() * dpr) <= 1.0);
    std::fprintf(stderr, "screenshot: logical %dx%d raster %dx%d DPR %.3f\n",
                 panel.width(), panel.height(), shot.width(), shot.height(), double(dpr));
    std::fflush(stderr);
    if (argc > 1)
        CHECK(shot.save(QString::fromLocal8Bit(argv[1])));
    const auto lightStyle = panel.styleSheet();
    theme::setAppearance(app, theme::Appearance::Dark);
    app.processEvents();
    CHECK(panel.styleSheet() != lightStyle && panel.styleSheet().contains(theme::tokens().surface.name()));
    CHECK(progress->value() == 4 && badge("uart")->text() == QStringLiteral("通过") &&
          action("console")->isEnabled());
    CHECK(scroll->horizontalScrollBar()->maximum() == 0);
    if (argc > 1) {
        const QFileInfo file(QString::fromLocal8Bit(argv[1]));
        CHECK(panel.grab().save(file.absolutePath() + "/" + file.completeBaseName() + "-dark.png"));
    }
    theme::setAppearance(app, theme::Appearance::Light);
    app.processEvents();
    CHECK(panel.styleSheet().contains(theme::tokens().surface.name()) && progress->value() == 4);
    scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
    app.processEvents();
    CHECK(action("stop")->isVisible() && action("stop")->isEnabled());
    action("stop")->click();
    CHECK(requested.last() == "stop" && badge("stop")->text() == QStringLiteral("待验证"));
    panel.setStepState({"stop", DemoGuideStatus::Pass, QStringLiteral("锁定经父流程确认"), false});
    CHECK(progressText->text().contains(QStringLiteral("已确认锁定")));
    std::fprintf(stderr, "demo story panel checks %d failures %d\n", checks, failures);
    std::fflush(stderr);
    return failures ? 1 : 0;
}
