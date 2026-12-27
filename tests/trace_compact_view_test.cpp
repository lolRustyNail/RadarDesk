// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include "ui/device_workspace_widgets.h"
#include "ui/free_workspace_canvas.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMdiSubWindow>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableView>
#include <QHeaderView>
#include <QLayout>
#include <QTemporaryDir>
#include <QTimer>

using namespace rd;
namespace {
int checks = 0;
bool okay = true;
bool check(bool pass, const QString &name) {
    ++checks;
    okay &= pass;
    qInfo().noquote() << (pass ? "PASS" : "FAIL") << name;
    return pass;
}
void wait(int ms = 100) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}
void inject(EventHub &hub, const QString &channel, quint32 id, const QByteArray &payload) {
    RawEvent event;
    event.channel = channel;
    event.can.id = id;
    event.can.data = QByteArray::fromHex(payload);
    event.data = event.can.data;
    event.note = "Synthetic compact Trace fixture";
    hub.injectMock(event);
}
QByteArray fileDigest(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256) : QByteArray();
}
QRect visibleCell(QTableView *table, const QModelIndex &index, QRect *cellOut = nullptr) {
    const auto cell = table->visualRect(index);
    if (cellOut) *cellOut = cell;
    QRect visible = cell.intersected(table->viewport()->rect());
    // A model with 4 rows isn't evidence of one visible row. Intersect the
    // actual cell, scaled logical viewport and *every* enclosing QWidget clip.
    for (auto *ancestor = table->viewport()->parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if (!ancestor->isVisible()) return {};
        const auto pos = table->viewport()->mapFromGlobal(ancestor->mapToGlobal(QPoint(0, 0)));
        visible = visible.intersected(QRect(pos, ancestor->size()));
    }
    return visible;
}
bool firstRowFullyVisible(QTableView *table, const QString &where) {
    if (!table->model() || table->model()->rowCount() < 1) return false;
    QRect cell;
    const auto visible = visibleCell(table, table->model()->index(0, 0), &cell);
    auto *panel = table->parentWidget();
    qInfo().noquote() << where << "cell" << cell << "visible" << visible << "tableViewport" << table->viewport()->size()
                      << "table" << table->geometry() << "min" << table->minimumHeight()
                      << "header" << table->horizontalHeader()->height() << "scrollbar" << table->horizontalScrollBar()->height()
                      << "panel" << panel->size() << "margins" << panel->layout()->contentsMargins()
                      << "spacing" << panel->layout()->spacing();
    for (auto *p = panel->parentWidget(); p; p = p->parentWidget())
        if (auto *scroll = qobject_cast<QScrollArea *>(p))
            qInfo() << "outer viewport" << scroll->objectName() << scroll->viewport()->size()
                    << "offset" << scroll->horizontalScrollBar()->value() << scroll->verticalScrollBar()->value();
    return cell.isValid() && visible == cell;
}
quint64 seqOf(const QModelIndex &index) {
    return index.data(Qt::UserRole + 1).toULongLong();
}
void screenshot(QMdiSubWindow *window, const QString &dir, const QString &name) {
    if (dir.isEmpty()) return;
    QDir().mkpath(dir);
    check(window->grab().save(QDir(dir).filePath(name + ".png")), "actual native screenshot " + name);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const bool hidpi = qEnvironmentVariableIntValue("RADARDESK_EXPECT_HIDPI") != 0;
    theme::apply(app, theme::Density::Compact, hidpi ? theme::Appearance::Dark : theme::Appearance::Light);
    if (hidpi) {
        auto font = app.font(); font.setPointSize(11); app.setFont(font);
    }
    const QString screens = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    QTemporaryDir temp;
    QString why;
    const auto file = temp.filePath("compact-trace.jsonl");
    EventHub record;
    if (!check(temp.isValid() && record.startRecording(file, &why), "new isolated synthetic capture")) return 1;
    inject(record, "CAN0", 0x100, "1234");
    inject(record, "CAN1", 0x100, "aabb");
    inject(record, "CAN0", 0x100, "1235");
    inject(record, "CAN0", 0x200, "5678");
    inject(record, "CAN0", 0x100, "1236");
    record.stopRecording();
    const auto hash = fileDigest(file);
    EventHub hub;
    hub.setMockAllowed(false);
    if (!check(!hash.isEmpty() && record.health().recorded == 5 && hub.loadReplay(file, &why) && hub.totalCount() == 5 &&
               !hub.txArmed() && !hub.externalCanActive(), "strict local replay, five exact RX events, TX locked")) return 1;
    FreeWorkspaceCanvas canvas;
    canvas.resize(1366, 768);
    auto *trace = new TracePanel(&hub);
    auto *source = new SourcePane(trace, true);
    trace->setOuterBindingHeader(true);
    trace->setWorkspaceBinding("CAN0", false, 0, true);
    source->setSources({{QStringLiteral("replay:CAN0"), QStringLiteral("CAN0 历史通道")}}, "replay:CAN0");
    source->setBound(true);
    source->setStatus(QStringLiteral("回放 · TX 锁定"));
    source->setCompactBodyScrolling(true);
    if (!check(canvas.addControl("traceA", "Trace A", source), "real source pane inside native free canvas")) return 1;
    canvas.show(); canvas.activateWindow();
    canvas.activateControl("traceA");
    auto *sub = canvas.window("traceA");
    sub->setGeometry(16, 16, 1150, 460);
    wait(180);
    auto *table = trace->findChild<QTableView *>("traceTable");
    auto *id = trace->findChild<QLineEdit *>("traceIdFilter");
    auto *channel = trace->findChild<QComboBox *>("traceChannel");
    auto *wide = trace->findChild<QWidget *>("traceWideFilterRow");
    auto *wideActions = trace->findChild<QWidget *>("traceWideActionRow");
    auto *compact = trace->findChild<QWidget *>("traceCompactRow");
    auto *tools = trace->findChild<QPushButton *>("traceCompactTools");
    auto *dialog = trace->findChild<QDialog *>("traceCompactToolsDialog");
    auto *follow = trace->findChild<QCheckBox *>("traceFollow");
    auto *freeze = trace->findChild<QCheckBox *>("traceFreeze");
    auto *hex = trace->findChild<QLineEdit *>("traceHexFilter");
    auto *search = trace->findChild<QLineEdit *>("traceSearch");
    auto *direction = trace->findChild<QComboBox *>("traceDirection");
    auto *view = trace->findChild<QComboBox *>("traceView");
    auto *changed = trace->findChild<QCheckBox *>("traceChangedOnly");
    auto *summary = trace->findChild<QLabel *>("traceCompactStatus");
    auto *fullStatus = trace->findChild<QLabel *>("traceCompactFullStatus");
    auto *status = trace->findChild<QLabel *>("traceStatus");
    auto *columns = trace->findChild<QPushButton *>("traceColumns");
    auto *advanced = trace->findChild<QPushButton *>("traceAdvancedFilters");
    auto *more = trace->findChild<QPushButton *>("traceMoreActions");
    if (!check(table && id && channel && wide && wideActions && compact && tools && dialog && follow && freeze && hex &&
               search && direction && view && changed && summary && fullStatus && status && columns && advanced && more,
               "all actual existing filter/action handles and new tools are present")) return 1;
    check(hidpi ? canvas.devicePixelRatioF() > 1.0 : canvas.devicePixelRatioF() >= 1.0,
          "native scaling mode as requested");
    auto *const model = table->model();
    check(model->rowCount() == 4 && wide->isVisible() && wideActions->isVisible() && !compact->isVisible() &&
          id->isVisible() && columns->isVisible() && !channel->isVisible() && channel->currentText() == "CAN0" &&
          !channel->isEnabled(), "wide two native rows, four CAN0 frames and no redundant locked selector");
    follow->setChecked(false);
    table->scrollToTop(); wait();
    check(firstRowFullyVisible(table, "wide"), "wide actual first data cell completely visible");
    id->setText("0x100"); wait(160);
    check(model->rowCount() == 3, "existing ID filter still matches exact raw frames");
    trace->setFrozen(true);
    trace->syncSharedCursor(seqOf(model->index(1, 0)));
    table->setCurrentIndex(model->index(0, 0));
    const auto selected = seqOf(table->currentIndex());
    const auto before = trace->config();
    id->setFocus(Qt::OtherFocusReason); id->setSelection(2, 2); wait();
    check(id->hasFocus() && id->selectedText() == "10", "ID editor genuinely focused with a selected substring");
    int selections = 0;
    QObject::connect(trace, &TracePanel::eventSelected, &canvas, [&](quint64) {++selections;});
    canvas.resize(960, 640);
    sub->setGeometry(16, 16, 272, 184);
    wait(220);
    check(sub->width() == 272 && sub->height() == 184 && compact->isVisible() && !wide->isVisible() &&
          !wideActions->isVisible() && id->isVisible() && tools->isVisible(), "narrow native MDI makes a single compact row, same window geometry");
    check(model == table->model() && model->rowCount() == 3 && trace->config() == before &&
          seqOf(table->currentIndex()) == selected && selections == 0, "compact transition keeps proxy, filter, frozen state, local selection and emits no new user selection");
    check(id->hasFocus() && id->selectedText() == "10" && id->cursorPosition() == 4,
          "ID editor focus, selection and cursor preserved across reparent");
    table->scrollToTop(); wait();
    check(firstRowFullyVisible(table, "272x184 compact"), "272x184 native first data cell fully visible, not merely model row count");
    check(summary->text().contains("筛选") && summary->text().contains("冻结") && summary->text().contains("准确同帧") &&
          tools->toolTip().contains("跟随"), "compact accessible semantic filter/freeze/exact-link status");
    screenshot(sub, screens, hidpi ? "trace-compact-after-125" : "trace-compact-after-light");
    sub->setGeometry(16, 16, 620, 164);
    wait(180); table->scrollToTop(); wait();
    check(compact->isVisible() && follow->isVisible() && freeze->isVisible() && !wide->isVisible() &&
          model == table->model() && trace->config() == before && firstRowFullyVisible(table, "620x164 compact with direct controls"),
          "short but wider tile keeps direct follow/freeze and one full data cell with same state");
    sub->setGeometry(16, 16, 252, 164);
    wait(200); table->scrollToTop(); wait();
    check(sub->width() == 252 && sub->height() == 164 && firstRowFullyVisible(table, "252x164 native minimum"),
          "minimum native tile still has an actual uncut first data cell");
    tools->click(); wait(180);
    check(dialog->isVisible() && direction->isVisible() && hex->isVisible() && changed->isVisible() &&
          view->isVisible() && follow->isVisible() && freeze->isVisible() && search->isVisible() &&
          columns->isVisible() && advanced->isVisible() && more->isVisible() && !channel->isVisible(),
          "real native tools dialog has original direction/HEX/changed/aggregate/follow/freeze/search/columns/advanced/export controls");
    check(fullStatus->isVisible() && fullStatus->text() == status->text(), "complete status available in tools, including exact shared cursor and bounded history");
    if (!screens.isEmpty()) check(dialog->grab().save(QDir(screens).filePath(hidpi ? "trace-compact-tools-125.png" : "trace-compact-tools-light.png")), "actual native compact tools screenshot");
    direction->setCurrentText("RX"); hex->setText("12 ??"); wait(160);
    check(model->rowCount() == 3 && trace->config()["hex"].toString() == "12 ??" && trace->config()["direction"].toString() == "RX",
          "actual tools filter controls update same proxy and persist full exact filter");
    changed->setChecked(true); wait();
    check(model->rowCount() == 2, "known changes filter retains both valid changed frames, not first unknown");
    changed->setChecked(false); wait();
    view->setCurrentIndex(1); wait();
    check(model->rowCount() == 1 && model->index(0, 9).data().toULongLong() == 3, "actual dialog aggregate count matches retained raw frames");
    view->setCurrentIndex(0); wait();
    check(model->rowCount() == 3 && trace->saveFilterPreset("compact fixture"), "chronological raw mode and filter preset remain usable");
    auto *presets = trace->findChild<QComboBox *>("tracePresets");
    check(presets && presets->findText("compact fixture") >= 0 && advanced->menu() && columns->menu() && more->menu(),
          "original advanced/preset, column and copy/export menus preserved");
    columns->menu()->popup(columns->mapToGlobal(QPoint(0, columns->height()))); wait();
    check(columns->menu()->isVisible() && !columns->menu()->actions().isEmpty(), "native column menu actually opens from compact tools");
    columns->menu()->hide(); wait();
    more->menu()->popup(more->mapToGlobal(QPoint(0, more->height()))); wait();
    auto *copy = trace->findChild<QPushButton *>("traceCopy");
    auto *csv = trace->findChild<QPushButton *>("traceExportCsv");
    check(more->menu()->isVisible() && copy->isVisible() && csv->isVisible(), "actual copy and export actions reachable via original menu");
    more->menu()->hide(); wait();
    const auto csvPath = temp.filePath("exact.csv");
    check(trace->exportVisibleCsv(csvPath, &why) && QFileInfo(csvPath).size() > 0, "exact raw CSV still works from matching filter");
    freeze->setChecked(false); wait();
    follow->setChecked(true); wait();
    check(!freeze->isChecked() && follow->isChecked() && model == table->model() && model->rowCount() == 3,
          "dialog uses original freeze/follow controls without replacing table model");
    follow->setChecked(false); wait();
    table->scrollToTop(); table->setCurrentIndex(model->index(0,0));
    const auto afterTools = trace->config();
    const auto selectAfterTools = seqOf(table->currentIndex());
    canvas.resize(1366,768); sub->setGeometry(16,16,1150,460); wait(180);
    check(dialog->isVisible() && hex->isVisible() && compact->isVisible(), "resize while user has open tools does not relocate editing controls");
    dialog->reject(); wait(200);
    check(wide->isVisible() && wideActions->isVisible() && !compact->isVisible() && !dialog->isVisible() &&
          model == table->model() && trace->config() == afterTools && seqOf(table->currentIndex()) == selectAfterTools &&
          !channel->isVisible() && hex->isVisible(), "return to wide retains exact filters, local selection, state and original widgets");
    // Offscreen plugins can leave a just-closed modal as the last active
    // top-level. Re-activate the native canvas/pane (as the user would by
    // clicking it) before actually placing focus into the low-frequency field.
    qInfo() << "post-modal native focus" << QApplication::activeWindow() << QApplication::focusWidget();
    canvas.activateWindow(); canvas.activateControl("traceA"); wait();
    auto *returnedFocus = QApplication::focusWidget();
    check(returnedFocus && trace->isAncestorOf(returnedFocus) && returnedFocus->isVisible(),
          "after modal closes and native pane reactivates, keyboard focus returns to the visible Trace");
    hex->setFocus(Qt::OtherFocusReason); hex->setSelection(0, 2); wait();
    qInfo() << "editing native focus" << QApplication::focusWidget() << "hex" << hex->hasFocus() << hex->selectedText();
    check(hex->hasFocus() && hex->selectedText() == "12", "low-frequency field focused with retained text selection");
    sub->setGeometry(16,16,272,184); wait(160);
    check(wide->isVisible() && hex->hasFocus() && hex->selectedText() == "12" && trace->config() == afterTools,
          "while editing a low-frequency filter, defer compact relocation rather than steal focus");
    id->setFocus(Qt::OtherFocusReason); wait(180);
    check(compact->isVisible() && id->hasFocus() && hex->text() == "12 ??" && trace->config() == afterTools,
          "after editing, pending compact reflow preserves both filter values");
    sub->setGeometry(16,16,1150,460); wait(180);
    check(wide->isVisible() && trace->config() == afterTools && seqOf(table->currentIndex()) == selectAfterTools,
          "repeated field-focus reflow does not replace local selection or config");
    // A second independent legacy Trace keeps its meaningful channel selector;
    // outer pinned binding is only a presentation claim on bound managed views.
    auto *legacy = new TracePanel(&hub);
    auto *legacySource = new SourcePane(legacy, false);
    legacySource->setCompactBodyScrolling(true);
    check(canvas.addControl("traceB", "Trace B", legacySource), "independent legacy Trace receives same hub without managed binding");
    auto *subB = canvas.window("traceB");
    subB->setGeometry(25, 30, 272, 184); canvas.activateControl("traceB"); wait(200);
    auto *legacyTools = legacy->findChild<QPushButton *>("traceCompactTools");
    auto *legacyDialog = legacy->findChild<QDialog *>("traceCompactToolsDialog");
    auto *legacyChannel = legacy->findChild<QComboBox *>("traceChannel");
    auto *legacyTable = legacy->findChild<QTableView *>("traceTable");
    if (legacyTools && legacyTools->isVisible()) {legacyTools->click(); wait(180);}
    check(legacyDialog->isVisible() && legacyChannel->isVisible() && legacyChannel->isEnabled(),
          "legacy compact selector is still accessible and effective");
    legacyChannel->setCurrentText("CAN1"); wait();
    check(legacyTable->model()->rowCount() == 1 && trace->config() == afterTools &&
          seqOf(table->currentIndex()) == selectAfterTools && model->rowCount() == 3,
          "independent legacy selection/filter never changes managed Trace or original primary state");
    legacyDialog->reject(); wait();
    check(fileDigest(file) == hash && !hub.txArmed() && !hub.externalCanActive() && hub.totalCount() == 5,
          "strict raw recording hash, event count and TX lock remain unchanged");
    qInfo() << "TRACE COMPACT" << (okay ? "PASS" : "FAIL") << checks << "checks";
    return okay ? 0 : 1;
}
