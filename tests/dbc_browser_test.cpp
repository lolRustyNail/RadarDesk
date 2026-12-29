// SPDX-License-Identifier: MIT
#include "ui/dbc_browser.h"
#include "ui/theme.h"
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QBrush>
#include <QDebug>
#include <QApplication>
#include <QTableView>
#include <QHeaderView>
#include <QScrollBar>
#include <QStyleOptionHeader>
#include <QStyle>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QHelpEvent>
#include <QToolTip>
#include <cstdio>
using namespace rd;
namespace {
int failures = 0;
void check(bool ok, const char *name) {
    std::fprintf(stderr, "%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
}
const QString source0 =
    QStringLiteral("VERSION \"Synthetic0\"\nBU_: Demo\n"
                   "BO_ 291 StandardDemo: 8 Demo\n SG_ Level : 0|8@1+ (0.5,-5) [-5|100] \"%\"\" Demo\n"
                   "BO_ 2147483939 ExtendedDemo: 8 Demo\n SG_ Selector M : 0|8@1+ (1,0) [0|2] \"\" Demo\n "
                   "SG_ BranchA m1 : 8|8@1+ (1,0) [0|200] \"u\" Demo\n"
                   "BO_ 293 DecodeOnlyDemo: 8 Demo\n SG_ CrcSynthetic : 0|8@1+ (1,0) [0|255] \"\" Demo\n"
                   "BO_ 294 InvalidDemo: 8 Demo\n SG_ Broken : 70|8@1+ (1,0) [0|255] \"\" Demo\n");
const QString source1 = QStringLiteral("VERSION \"Synthetic1\"\nBU_: Demo\nBO_ 700 OtherBusDemo: 8 Demo\n "
                                       "SG_ OtherField : 0|8@1+ (1,0) [0|255] \"\" Demo\n");
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    DbcBrowser browser;
    browser.resize(1200, 700);
    browser.show();
    auto *msgs = browser.findChild<QTableView *>("dbcMessages");
    auto *sigs = browser.findChild<QTableView *>("dbcSignals");
    auto *search = browser.findChild<QLineEdit *>("dbcMessageSearch");
    auto *fieldSearch = browser.findChild<QLineEdit *>("dbcSignalSearch");
    auto *state = browser.findChild<QComboBox *>("dbcStateFilter");
    auto *watch = browser.findChild<QPushButton *>("dbcWatch");
    auto *detail = browser.findChild<QLabel *>("dbcDetails");
    int emitted = 0;
    QString chan, name;
    quint32 id = 0;
    bool ext = false;
    QObject::connect(&browser, &DbcBrowser::watchRequested, &browser,
                     [&](const QString &c, quint32 i, bool e, const QString &n) {
                         ++emitted;
                         chan = c;
                         id = i;
                         ext = e;
                         name = n;
                     });
    check(msgs->model()->rowCount() == 0 && !watch->isEnabled(), "unmapped database empty and watch guarded");
    DbcDatabase a, b;
    QString err;
    auto s = source0;
    s.replace("\"%\"\"", "\"%\"");
    check(a.loadText(s, &err), "load synthetic CAN0");
    if (a.messages().isEmpty()) {
        std::fprintf(stderr, "%s\n", err.toUtf8().constData());
        return 2;
    }
    check(b.loadText(source1, &err), "load synthetic CAN1");
    browser.setDatabase("CAN0", &a, "synthetic A");
    browser.setDatabase("CAN1", &b, "synthetic B");
    check(msgs->model()->rowCount() == 4 && emitted == 0, "CAN0 rows mapped without implicit watch");
    browser.setChannel("CAN1");
    check(msgs->model()->rowCount() == 1 && msgs->model()->index(0, 1).data().toString() == "OtherBusDemo",
          "CAN1 independent mapping");
    browser.setChannel("CAN0");
    search->setText("0x123");
    check(msgs->model()->rowCount() == 2, "same numeric ID, STD and EXT distinct");
    search->setText("EXT ExtendedDemo");
    check(msgs->model()->rowCount() == 1 && msgs->model()->index(0, 0).data().toString().contains("EXT"),
          "format and name search");
    msgs->setCurrentIndex(msgs->model()->index(0, 0));
    check(sigs->model()->rowCount() == 2 && !watch->isEnabled(),
          "valid mux fields shown, explicit signal selection needed");
    fieldSearch->setText("BranchA");
    check(sigs->model()->rowCount() == 1, "signal filter");
    sigs->setCurrentIndex(sigs->model()->index(0, 0));
    check(watch->isEnabled() && emitted == 0, "select field no implicit watch");
    watch->click();
    check(emitted == 1 && chan == "CAN0" && id == 291 && ext && name == "BranchA",
          "explicit watch selects exact extended frame and signal");
    check(detail->text().contains("分支 m1"), "mux information in detail");
    // Trigger the real tooltip route after changing buses, not just a slot.
    // The previous definition must be absent from both the details widget
    // and what hovering actually displays when the new bus has no selection.
    const auto noStaleDetails = [&] {
        app.processEvents();
        const QPoint local = detail->rect().center();
        QHelpEvent hover(QEvent::ToolTip, local, detail->mapToGlobal(local));
        QApplication::sendEvent(detail, &hover);
        app.processEvents();
        return detail->toolTip().isEmpty() && !QToolTip::text().contains("BranchA") &&
               !watch->isEnabled() && watch->toolTip().contains("需选择") && emitted == 1;
    };
    check(detail->toolTip().contains("BranchA"), "selected field exposes its own complete hover properties");
    browser.setChannel("CAN1");
    check(noStaleDetails(), "switching channels drops previous signal hover and enabled-watch hint");
    browser.setChannel("CAN0");
    msgs->setCurrentIndex(msgs->model()->index(0, 0));
    sigs->setCurrentIndex(sigs->model()->index(0, 0));
    search->setText("NoMatchingSyntheticMessage");
    check(noStaleDetails(), "filtering away selected message never hovers stale signal properties");
    search->setText("EXT ExtendedDemo");
    msgs->setCurrentIndex(msgs->model()->index(0, 0));
    sigs->setCurrentIndex(sigs->model()->index(0, 0));
    check(watch->isEnabled() && detail->toolTip().contains("BranchA") && emitted == 1,
          "explicit reselection restores the current field hint without adding another watch");
    auto *columns = browser.findChild<QToolButton *>("dbcFieldsColumns");
    check(columns && columns->menu() && sigs->isColumnHidden(3) && msgs->isColumnHidden(3),
          "compact fields keep important columns and full details");
    columns->menu()->actions().at(1)->trigger();
    check(!sigs->isColumnHidden(3) && !sigs->isColumnHidden(7) && !msgs->isColumnHidden(3),
          "full fields action reveals scale, branch and count");
    columns->menu()->actions().at(0)->trigger();
    check(sigs->isColumnHidden(3) && detail->text().contains("分支 m1"),
          "compact view retains selected exact detail");
    browser.resize(qFuzzyCompare(browser.devicePixelRatioF(), 1.0) ? 895 : 790,
                   qFuzzyCompare(browser.devicePixelRatioF(), 1.0) ? 475 : 440);
    app.processEvents();
    check(browser.minimumSizeHint().width() <= 750, "dictionary compact minimum width");
    qInfo() << "DBC minimum logical / DPR" << browser.minimumSizeHint() << browser.devicePixelRatioF();
    if (argc > 1)
        check(browser.grab().save(QString::fromLocal8Bit(argv[1])), "native light dictionary screenshot");
    const auto lightColor = sigs->model()->index(0, 8).data(Qt::ForegroundRole).value<QBrush>().color();
    theme::setAppearance(app, theme::Appearance::Dark);
    browser.refreshTheme();
    app.processEvents();
    const auto darkColor = sigs->model()->index(0, 8).data(Qt::ForegroundRole).value<QBrush>().color();
    check(lightColor != darkColor && darkColor == theme::tokens().successText,
          "dictionary semantic state recolors on runtime switch");
    check(watch->isEnabled() && detail->text().contains("分支 m1") && emitted == 1,
          "theme switch preserves selected field and emits no watch");
    if (argc > 2)
        check(browser.grab().save(QString::fromLocal8Bit(argv[2])), "native dark dictionary screenshot");
    // Make each actual table as narrow as an embedded workbench pane. The
    // sort arrow and full Chinese name must fit even when its stretch column
    // has no free width, and remaining columns must still be scrollable.
    const auto sortedWidth = [](QTableView *table, int column) {
        auto *header = table->horizontalHeader();
        QStyleOptionHeader option;
        option.initFrom(header);
        option.section = column;
        option.orientation = Qt::Horizontal;
        option.text = table->model()->headerData(column, Qt::Horizontal).toString();
        option.sortIndicator = QStyleOptionHeader::SortDown;
        return header->style()->sizeFromContents(QStyle::CT_HeaderSection, &option, {}, header).width();
    };
    check(sigs->horizontalHeader()->sectionSize(1) >= sortedWidth(sigs, 1),
          "default narrow sorted header also fits at the initial 9pt preference");
    const int originalPoints = app.font().pointSize();
    theme::setInterfacePointSize(app, 11);
    browser.refreshTheme();
    const QPair<QTableView *, int> sortedHeaders[] = {{msgs, 1}, {sigs, 0}};
    for (const auto &pair : sortedHeaders) {
        auto *table = pair.first;
        auto *header = table->horizontalHeader();
        const int oldMax = table->maximumWidth();
        table->setMaximumWidth(190);
        app.processEvents();

        QStyleOptionHeader option;
        option.initFrom(header);
        option.section = pair.second;
        option.orientation = Qt::Horizontal;
        option.text = table->model()->headerData(pair.second, Qt::Horizontal).toString();
        option.sortIndicator = QStyleOptionHeader::SortDown;
        const int need = header->style()->sizeFromContents(QStyle::CT_HeaderSection, &option, {}, header).width();
        // Even if the current splitter leaves spare space, a subsequent resize
        // must not be allowed to contract the native section below its caption.
        check(header->minimumSectionSize() >= need && header->sectionSize(pair.second) >= need &&
                  table->horizontalScrollBar()->maximum() > 0,
              "narrow DBC column fits its complete styled heading and sorting arrow; overflow scrolls");
        table->setMaximumWidth(oldMax);
    }
    // The default sorted signal header is 起始/位宽, longer than the
    // stretched 2-character name header. On high-DPI 11pt it previously
    // clipped its final Han character before the native sort arrow.
    auto *signalHeader = sigs->horizontalHeader();
    sigs->sortByColumn(1, Qt::AscendingOrder);
    app.processEvents();
    const int startNeed = sortedWidth(sigs, 1);
    check(signalHeader->sortIndicatorSection() == 1 && signalHeader->sectionSize(1) >= startNeed,
          "default sorted start/length heading fits every glyph plus arrow");
    if (sigs->model()->rowCount() > 0) sigs->setCurrentIndex(sigs->model()->index(0, 0));
    const auto selected = sigs->currentIndex().data().toString();
    const int manualWidth = signalHeader->minimumSectionSize();
    signalHeader->resizeSection(1, manualWidth);
    app.processEvents();
    theme::setAppearance(app, theme::Appearance::Light);
    browser.refreshTheme();
    check(signalHeader->sectionSize(1) == manualWidth && sigs->currentIndex().data().toString() == selected,
          "manual sorted-column width remains interactive across same-font theme refresh");

    // Showing and sorting another real column gives it its own one-time fit;
    // the user remains free to resize it, and sorting back restores the
    // original heading's readable initial width.
    columns->menu()->actions().at(1)->trigger();
    sigs->sortByColumn(2, Qt::DescendingOrder);
    app.processEvents();
    check(!sigs->isColumnHidden(2) && signalHeader->sortIndicatorSection() == 2 &&
              signalHeader->sortIndicatorOrder() == Qt::DescendingOrder &&
              signalHeader->sectionSize(2) >= sortedWidth(sigs, 2),
          "newly shown sorted physical-range heading fits without disabling native sorting");
    columns->menu()->actions().at(0)->trigger();
    sigs->sortByColumn(1, Qt::AscendingOrder);
    app.processEvents();
    check(signalHeader->sectionSize(1) >= startNeed &&
              sigs->currentIndex().data().toString() == selected,
          "sorting back fits the longer caption and preserves the exact selected signal");
    theme::setInterfacePointSize(app, originalPoints);
    theme::setAppearance(app, theme::Appearance::Light);
    browser.refreshTheme();
    search->setText("Level");
    check(msgs->model()->rowCount() == 1, "message search by signal");
    search->clear();
    fieldSearch->clear();
    state->setCurrentIndex(2);
    check(msgs->model()->rowCount() == 1, "decode-only filter");
    msgs->setCurrentIndex(msgs->model()->index(0, 0));
    sigs->setCurrentIndex(sigs->model()->index(0, 0));
    check(watch->isEnabled() && detail->text().contains("protocol-owned"),
          "decode-only diagnosis and watch allowed");
    state->setCurrentIndex(3);
    check(msgs->model()->rowCount() == 1, "invalid filter");
    msgs->setCurrentIndex(msgs->model()->index(0, 0));
    sigs->setCurrentIndex(sigs->model()->index(0, 0));
    check(!watch->isEnabled() && detail->text().contains("诊断"),
          "invalid message watch blocked, diagnosis visible");
    state->setCurrentIndex(0);
    a = DbcDatabase();
    check(msgs->model()->rowCount() == 4, "snapshot owns input copy");
    browser.setDatabase("CAN0", nullptr);
    check(msgs->model()->rowCount() == 0 && sigs->model()->rowCount() == 0 && !watch->isEnabled(),
          "unmap clears rows and selection");
    browser.setDatabase("CAN0", &a, "empty mapped");
    check(msgs->model()->rowCount() == 0 &&
              browser.findChild<QLabel *>("dbcMappingStatus")->text().contains("empty mapped"),
          "empty mapped distinguished from unmap");
    browser.setChannel("CAN1");
    check(msgs->model()->rowCount() == 1, "remapping CAN0 does not alter CAN1");
    check(emitted == 1, "only explicit click emits watch");
    return failures ? 1 : 0;
}
