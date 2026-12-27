// SPDX-License-Identifier: MIT
#include "ui/workspace_desktop_strip.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTabBar>
#include <QToolButton>
#include <QWheelEvent>
#include <cstdio>

using namespace rd;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what); std::fflush(stderr); }
}
void settle() { for (int i = 0; i < 5; ++i) QCoreApplication::processEvents(); }
void click(QWidget *target, const QPoint &point) {
    const QPoint global = target->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(point), QPointF(global),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(point), QPointF(global),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
    settle();
}
void arrow(QWidget *target, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
    settle();
}
void wheel(QWidget *target, int delta) {
    const QPoint point = target->rect().center();
    QWheelEvent event(QPointF(point), QPointF(target->mapToGlobal(point)),
                      QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(target, &event);
    settle();
}
bool hasScrollButton(QTabBar *tabs) {
    for (auto *b : tabs->findChildren<QToolButton *>())
        if (b->isVisible()) return true;
    return false;
}
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);

    WorkspaceDesktopStrip strip;
    auto *tabs = strip.findChild<QTabBar *>("workspaceDesktopTabs");
    auto *save = strip.findChild<QToolButton *>("workspaceDesktopSave");
    check(tabs && save, "native workspace strip controls");
    if (!tabs || !save) return 1;
    strip.resize(330, strip.sizeHint().height());
    strip.show(); strip.activateWindow(); settle();
    check(tabs->count() == 1 && tabs->currentIndex() == 0 && tabs->tabData(0).toString().isEmpty(),
          "fresh strip has only the live workspace");
    check(tabs->tabText(0) == QStringLiteral("当前工作区") && !tabs->tabToolTip(0).isEmpty(),
          "live entry is explicit and descriptive");
    check(strip.property("rdRole") == "desktopStrip" && tabs->property("rdRole") == "desktopTab" &&
          save->property("rdRole") == "tool", "workbench theme roles");
    check(tabs->shape() == QTabBar::RoundedSouth && tabs->usesScrollButtons() &&
          tabs->elideMode() == Qt::ElideRight && !tabs->isMovable(), "native desktop tab shape and elision");

    QStringList requested;
    int lives = 0, saves = 0;
    QObject::connect(&strip, &WorkspaceDesktopStrip::layoutRequested, [&](const QString &name) { requested.append(name); });
    QObject::connect(&strip, &WorkspaceDesktopStrip::currentRequested, [&] { ++lives; });
    QObject::connect(&strip, &WorkspaceDesktopStrip::saveRequested, [&] { ++saves; });
    const QStringList names{
        QStringLiteral("双路 CAN 联调"), QStringLiteral("串口与 CAN0 原始监控超长工作区名称用于验证省略显示"),
        QStringLiteral("总线 & 串口"), QStringLiteral("回放"), QStringLiteral("DBC 与信号"),
        QStringLiteral("日志视图"), QStringLiteral("采集诊断"), QStringLiteral("项目检查")};
    strip.setLayouts(names, QString()); settle();
    check(tabs->count() == 9 && tabs->currentIndex() == 0 && requested.isEmpty() && lives == 0 && saves == 0,
          "building eight ordered layouts emits no navigation");
    bool ordered = true, tooltips = true;
    for (int i = 0; i < names.size(); ++i) {
        ordered &= tabs->tabData(i + 1) == names.at(i);
        tooltips &= tabs->tabToolTip(i + 1) == names.at(i);
    }
    check(ordered && tooltips, "exact named layout order, stable keys and full tooltips");
    check(tabs->tabText(3).contains("&&") && tabs->tabData(3).toString() == names.at(2),
          "literal ampersand display does not mutate saved layout key");
#if QT_CONFIG(accessibility)
    check(tabs->accessibleTabName(2).contains(names.at(1)) && !save->accessibleName().isEmpty(),
          "long name remains fully accessible and save control is labeled");
#endif
    check(strip.width() == 330 && save->isVisible() && strip.rect().contains(save->geometry()),
          "narrow strip keeps plus control reachable");
    check(tabs->tabRect(2).width() <= 170 && QFontMetrics(tabs->font()).horizontalAdvance(names.at(1)) > 170 &&
          hasScrollButton(tabs), "native long-name elision and overflow scroll arrows");
    const QPoint namedPoint = tabs->tabRect(1).center();
    check(tabs->rect().contains(namedPoint), "first saved layout reachable in narrow viewport");
    click(tabs, namedPoint);
    check(tabs->currentIndex() == 1 && requested == QStringList{names.at(0)} && lives == 0,
          "native mouse selects one exact saved layout once");
    click(tabs, tabs->tabRect(1).center());
    check(requested.size() == 1 && lives == 0, "same named tab click deliberately does not restore");
    tabs->setFocus(); arrow(tabs, Qt::Key_Right);
    check(tabs->currentIndex() == 2 && requested == QStringList({names.at(0), names.at(1)}),
          "native keyboard selects next saved layout once");
    arrow(tabs, Qt::Key_Left); arrow(tabs, Qt::Key_Left);
    check(tabs->currentIndex() == 0 && requested.size() == 3 && requested.last() == names.at(0) && lives == 1,
          "native keyboard returns to live work only");
    click(tabs, tabs->tabRect(0).center());
    check(lives == 1 && requested.size() == 3, "same live tab click is benign");
    wheel(tabs, -120);
    check(tabs->currentIndex() == 1 && requested.size() == 4 && requested.last() == names.at(0),
          "native wheel navigates to next saved layout once");
    wheel(tabs, 120);
    check(tabs->currentIndex() == 0 && lives == 2, "native wheel returns to live entry");
    click(save, save->rect().center());
    check(saves == 1 && requested.size() == 4 && lives == 2, "native plus opens save command separately");

    strip.setLayouts(names, names.at(7)); settle();
    check(tabs->currentIndex() == 8 && requested.size() == 4 && lives == 2 && saves == 1,
          "authoritative programmatic active layout never restores");
    strip.setLayouts(names, names.at(7)); settle();
    check(tabs->count() == 9 && tabs->currentIndex() == 8 && requested.size() == 4,
          "unchanged refresh preserves tab state without signals");
    QStringList renamed = names; renamed[0] = QStringLiteral("已重命名");
    renamed.insert(2, QString()); renamed.append(renamed.first());
    strip.setLayouts(renamed, QStringLiteral("不再存在的布局")); settle();
    check(tabs->count() == 9 && tabs->currentIndex() == 0 &&
          tabs->tabData(1).toString() == renamed.first() && requested.size() == 4 && lives == 2,
          "unknown current and duplicate/empty keys handled silently");
    theme::setAppearance(app, theme::Appearance::Dark); settle();
    check(tabs->count() == 9 && tabs->currentIndex() == 0 && save->isVisible() &&
          !save->icon().isNull() && requested.size() == 4 && lives == 2 && saves == 1,
          "dark theme refresh preserves exact layout selection and icon");
    click(tabs, tabs->tabRect(1).center());
    check(requested.last() == renamed.first() && requested.size() == 5,
          "actual user navigation after authoritative rename uses new key");
    if (qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        check(strip.devicePixelRatioF() > 1.0, "actual fractional scaling");

    std::fprintf(stderr, "workspace desktop strip: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
