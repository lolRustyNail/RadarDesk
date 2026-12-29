// SPDX-License-Identifier: MIT
#include "app/archive_find_audit.h"
#include "app/mainwindow.h"
#include "tests/archive_find_fixture.h"
#include "ui/device_workspace_widgets.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QTableWidget>
#include <QElapsedTimer>
#include <QStatusBar>
#include <QFile>
#include <QCryptographicHash>
#include <QMouseEvent>
#include <QMessageBox>
#include <QTreeWidgetItemIterator>
#include <QTreeWidget>
#include <functional>

namespace rd {
namespace fx = archive_find_fixture;
namespace {
void settle(int ms = 0) {
    if (ms > 0) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); }
    QApplication::processEvents();
}
void type(QLineEdit *edit, const QString &text) {
    edit->setFocus();
    edit->selectAll();
    for (const auto ch : text) {
        QKeyEvent key(QEvent::KeyPress, ch.toUpper().unicode(), Qt::NoModifier, QString(ch));
        QApplication::sendEvent(edit, &key);
    }
}
quint64 selected(QTableView *table) {
    return table && table->currentIndex().isValid() ? table->currentIndex().data(Qt::UserRole + 1).toULongLong() : 0;
}
QList<quint64> selection(QTableView *table) {
    QList<quint64> result;
    for (const auto &row : table->selectionModel()->selectedRows()) result.append(row.data(Qt::UserRole + 1).toULongLong());
    return result;
}
bool inside(QDialog &dialog, QWidget *widget) {
    return widget && widget->isVisible() && !widget->size().isEmpty() &&
           dialog.rect().contains(QRect(widget->mapTo(&dialog, QPoint()), widget->size()));
}
bool readableStatus(QDialog &dialog, QLabel *status) {
    settle(40); // inspect the actual post-update layout and full wrapped text
    const auto needed = status->heightForWidth(status->width());
    return inside(dialog, status) && status->height() >= qMax(needed, status->fontMetrics().lineSpacing()) &&
           dialog.size().width() <= 900 && dialog.size().height() <= 520 && status->toolTip() == status->text();
}
struct SearchControls {
    QComboBox *channel, *format, *origin;
    QLineEdit *id, *hex;
    QPushButton *previous, *next, *close;
    QLabel *status;
    QPlainTextEdit *preview;
    explicit SearchControls(QDialog &d)
        : channel(d.findChild<QComboBox *>("archiveSearchChannel")), format(d.findChild<QComboBox *>("archiveSearchFormat")),
          origin(d.findChild<QComboBox *>("archiveSearchOrigin")), id(d.findChild<QLineEdit *>("archiveSearchId")),
          hex(d.findChild<QLineEdit *>("archiveSearchHex")), previous(d.findChild<QPushButton *>("archiveSearchPrevious")),
          next(d.findChild<QPushButton *>("archiveSearchNext")), close(d.findChild<QPushButton *>("archiveSearchClose")),
          status(d.findChild<QLabel *>("archiveSearchStatus")), preview(d.findChild<QPlainTextEdit *>("archiveSearchPreview")) {}
    bool valid() const { return channel && format && origin && id && hex && previous && next && close && status && preview; }
    void query(int ch, int fmt, const QString &value, const QString &pattern) {
        channel->setCurrentIndex(ch); format->setCurrentIndex(fmt); origin->setCurrentIndex(1);
        type(id, value);
        if (pattern.isEmpty()) hex->clear(); else type(hex, pattern);
    }
    bool shows(int index, const QString &channelName, const QString &payload) const {
        const auto text = preview->toPlainText();
        return text.contains(QStringLiteral("档案第 %1 条 / #%2").arg(index + 1).arg(fx::seq(index))) &&
               text.contains(channelName) && text.contains(payload);
    }
};
}
int runArchiveFindAudit(MainWindow &w, const QString &screens) {
    int checks = 0;
    bool all = true;
    const auto check = [&](bool good, const QString &label) { ++checks; all &= good; qInfo().noquote() << (good ? "PASS" : "FAIL") << label; return good; };
    QTemporaryDir temp;
    QString why, device;
    auto *hub = w.hub();
    auto *action = w.findChild<QAction *>("archiveCanSearchAction");
    if (!check(temp.isValid() && w.deviceWorkspaceMode() && action && !action->isEnabled() &&
               w.findChildren<QAction *>("archiveCanSearchAction").size() == 1, "one session archive-search action; unavailable offline")) return 1;
    QMenu *menu = nullptr;
    for (auto *menuAction : w.menuBar()->actions())
        if (auto *candidate = menuAction->menu(); candidate && candidate->actions().contains(action)) { menu = candidate; break; }
    if (!check(menu && menu->title() == QStringLiteral("会话"), "archive search appears only in the actual Session menu")) return 1;
    const auto mixed = temp.filePath("long-mixed.jsonl"), uart = temp.filePath("uart.jsonl"), newer = temp.filePath("newer.jsonl"), corrupt = temp.filePath("corrupt.jsonl");
    if (!check(fx::writeMixed(mixed) && fx::writeLegacy(uart, true) && fx::writeLegacy(newer, false, "CAN1") &&
               fx::writeLegacy(corrupt, false), "create strictly synthetic long, UART-only, replacement and separate damaged fixtures")) return 1;
    const auto original = fx::hashFile(mixed);
    int tx = 0;
    QObject lifetime;
    QObject::connect(hub, &EventHub::physicalCanTxRequested, &lifetime, [&](quint64, const QString &, const CanPacket &) { ++tx; });
    w.setWorkspaceFreeLayout(false);
    if (!check(w.addWorkspaceDevice(DeviceKind::Zlg200U, "Offline CAN", {}, 0, &device, &why) &&
               w.addWorkspaceView(ViewKind::Trace, "trace", "Trace A", nullptr, &why) &&
               w.addWorkspaceView(ViewKind::Trace, "trace2", "Trace B", nullptr, &why) &&
               w.bindWorkspaceView("trace", device + "/can0", &why) && w.bindWorkspaceView("trace2", device + "/can1", &why),
               "configure two independent offline physical profile bindings only")) return 1;
    if (!check(w.openReplayAt(uart, &why) && hub->replaySources().can.isEmpty(), "open UART-only file with legacy declared CAN hint")) return 1;
    settle(550);
    check(!action->isEnabled(), "no CAN search when only UART is actually observed");
    hub->leaveReplay();
    if (!check(w.openReplayAt(mixed, &why) && w.bindWorkspaceView("trace", "replay:CAN0", &why) &&
               w.bindWorkspaceView("trace2", "replay:CAN1", &why), "bind two independent replay Traces, retaining physical profile configuration offline")) return 1;
    settle(550);
    check(action->isEnabled() && hub->replayArchiveEventCount() == fx::Count && hub->snapshot().first().seq > fx::seq(1),
          "paused valid long replay enables lookup of events outside retained history");
    // Verify playing is unavailable without advancing real hardware or waiting for playback.
    if (!check(w.seekReplayAt(0, &why), "seek once through ordinary time entry point before testing paused gate")) return 1;
    hub->playReplay();
    check(hub->replayPlaying() && !action->isEnabled(), "archive search disabled during replay playback");
    hub->pauseReplay();
    if (!check(w.seekReplayAt(hub->replayDurationNs(), &why), "restore EOF window before independent view state test")) return 1;
    auto *p1 = w.findChild<SourcePane *>("workspacePane_trace");
    auto *p2 = w.findChild<SourcePane *>("workspacePane_trace2");
    auto *t1 = p1 ? p1->findChild<TracePanel *>() : nullptr;
    auto *t2 = p2 ? p2->findChild<TracePanel *>() : nullptr;
    auto *table1 = t1 ? t1->findChild<QTableView *>("traceTable") : nullptr;
    auto *table2 = t2 ? t2->findChild<QTableView *>("traceTable") : nullptr;
    auto *freeze = t1 ? t1->findChild<QCheckBox *>("traceFreeze") : nullptr;
    auto *id1 = t1 ? t1->findChild<QLineEdit *>("traceIdFilter") : nullptr;
    if (!check(t1 && t2 && table1 && table2 && freeze && id1, "real independent Trace model/selection/filter controls exist")) return 1;
    w.showWorkspaceView("trace");
    type(id1, "0x32");
    settle(150);
    t1->showAggregate(true); t1->setFrozen(true);
    settle(50);
    if (!check(table1->model()->rowCount() > 0 && table2->model()->rowCount() > 0 && freeze->isChecked(),
               "frozen aggregate Trace intentionally filters away early target ID while second Trace retains rows")) return 1;
    const auto select = [](QTableView *table) {
        const auto index = table->model()->index(0, 0);
        table->setCurrentIndex(index); table->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    };
    select(table1); select(table2); settle(20);
    const auto config1 = t1->config(), config2 = t2->config(), registry = w.workspaceRegistry().toJson();
    const auto firstSeq = selected(table1), secondSeq = selected(table2), sharedSeq = w.selectedSeq();
    const auto sel1 = selection(table1), sel2 = selection(table2);
    const int scroll1 = table1->verticalScrollBar()->value(), scroll2 = table2->verticalScrollBar()->value();
    const auto archive = hub->replayArchive(); const auto cursor = hub->replayCursorIndex(); const auto position = hub->replayPositionNs();
    const auto snapshot = hub->snapshot();
    if (!check(firstSeq && secondSeq && sharedSeq && !sel1.isEmpty() && !sel2.isEmpty() && !snapshot.isEmpty(), "both actual Trace selections and shared cursor are populated")) return 1;
    int unchangedBatches = 0, unchangedResets = 0;
    const auto bc = QObject::connect(hub, &EventHub::eventBatch, &w, [&](const QVector<RawEvent> &) { ++unchangedBatches; });
    const auto rc = QObject::connect(hub, &EventHub::reset, &w, [&] { ++unchangedResets; });
    const auto unchanged = [&] {
        return hub->replayArchive() == archive && hub->replayCursorIndex() == cursor && hub->replayPositionNs() == position &&
               hub->snapshot().size() == snapshot.size() && hub->snapshot().first().seq == snapshot.first().seq &&
               hub->snapshot().last().seq == snapshot.last().seq && !unchangedBatches && !unchangedResets &&
               config1 == t1->config() && config2 == t2->config() && registry == w.workspaceRegistry().toJson() &&
               freeze->isChecked() && selected(table1) == firstSeq && selected(table2) == secondSeq && w.selectedSeq() == sharedSeq &&
               selection(table1) == sel1 && selection(table2) == sel2 && table1->verticalScrollBar()->value() == scroll1 &&
               table2->verticalScrollBar()->value() == scroll2 && !hub->txArmed() && !tx;
    };
    // Real keyboard path through the visible Session menu. Timer drives the
    // modal dialog only after its actual widgets are visible in the nested loop.
    const auto withDialog = [&](const std::function<void(QDialog &)> &exercise) {
        bool entered = false;
        QTimer timer, watchdog;
        timer.setInterval(10); watchdog.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &w, [&] {
            auto *d = w.findChild<QDialog *>("archiveCanSearchDialog");
            if (!d || !d->isVisible()) return;
            timer.stop(); entered = true; exercise(*d);
            if (d->isVisible()) d->reject();
        });
        QObject::connect(&watchdog, &QTimer::timeout, &w, [&] {
            if (!entered) if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) d->reject();
        });
        const auto menubar = w.menuBar();
        const auto rect = menubar->actionGeometry(menu->menuAction());
        menu->popup(menubar->mapToGlobal(rect.bottomLeft()));
        settle(20);
        const bool reachable = menu->isVisible() && action->isEnabled() && menu->actionGeometry(action).intersects(menu->rect());
        if (!reachable) { menu->close(); return false; }
        timer.start(); watchdog.start(5000);
        menu->setActiveAction(action);
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &key);
        // Some platforms dispatch QAction activation when processing queued menu events.
        if (!entered) settle(100);
        timer.stop(); watchdog.stop(); menu->close();
        return entered;
    };
    check(withDialog([&](QDialog &d) {
        SearchControls c(d);
        if (!check(c.valid(), "real archive preview dialog has query, directions, status and read-only result")) return;
        check(c.channel->count() == 2 && c.channel->itemText(0) == "CAN0" && c.channel->itemText(1) == "CAN1" &&
              c.preview->isReadOnly() && !c.previous->isEnabled() && !c.next->isEnabled(), "actual observed CAN choices; no blank-query search");
        c.query(0, 0, "0x321", "12 ?? 34");
        c.next->click();
        check(c.shows(1, "CAN0", "A0 12 AB 34 FF") && c.preview->toPlainText().contains("1000 ns") && c.status->text().contains(QStringLiteral("仅预览")),
              "early exact archived frame appears with ordinal, sparse sequence, exact timestamp and complete bytes beyond EOF history");
        check(readableStatus(d, c.status), "actual wrapped hit status is entirely visible and dialog fits 900x520");
        check(inside(d, c.channel) && inside(d, c.format) && inside(d, c.id) && inside(d, c.hex) && inside(d, c.origin) &&
              inside(d, c.previous) && inside(d, c.next) && inside(d, c.close) && inside(d, c.preview) && c.preview->viewport()->height() >= 50,
              "visible native controls and preview in the actual available dialog geometry");
        if (!screens.isEmpty()) { QDir().mkpath(screens); check(d.grab().save(QDir(screens).filePath("archive-find-preview.png")), "capture actual archive preview dialog"); }
        const auto classicTip=c.preview->toolTip();
        c.next->click();
        check(c.shows(511, "CAN0", "A0 12 AB 34 FF"), "next exact match uses ordinal rather than matching current view");
        c.next->click();
        check(c.shows(512, "CAN0", "FF 12 CD 34 01 02 03 04 05 06 07 08") &&
              c.preview->toPlainText().contains(QStringLiteral("TX（记录）")) && c.preview->toPlainText().contains("CAN FD"),
              "same timestamp across index block reveals different actual archived FD/TX record, not a send command");
        check(!classicTip.isEmpty() && !c.preview->toolTip().isEmpty() && c.preview->toolTip()!=classicTip,
              "new FD hit has its own tooltip, not the preceding classic frame provenance");
        c.previous->click(); c.previous->click();
        check(c.shows(1, "CAN0", "A0 12 AB 34 FF"), "previous matches in reverse and returns exact ordinal");
        c.previous->click();
        check(!c.previous->isEnabled() && c.shows(1, "CAN0", "A0 12 AB 34 FF") && c.status->text().contains(QStringLiteral("不循环")),
              "no earlier hit leaves prior preview labelled, never wraps");
        check(!c.preview->toolTip().isEmpty(),"actual hit supplies frame-specific provenance tooltip");
        type(c.id, "0x800");
        check(c.preview->toPlainText().isEmpty() && c.preview->toolTip().isEmpty() &&
              !c.next->isEnabled() && !c.previous->isEnabled(),
              "invalid new standard ID clears old text AND old frame provenance tooltip, cannot scan");
        c.query(0, 1, "0x321", "12 ?? 34"); c.next->click();
        check(c.shows(6, "CAN0", "12 AB 34") && c.preview->toPlainText().contains(QStringLiteral("扩展")), "changing identifier format finds only extended archive match");
        c.query(1, 0, "0x321", "12 ?? 34"); c.next->click();
        check(c.shows(0, "CAN1", "12 AB 34"), "explicit archive query channel, not a changed live Trace binding");
        c.query(0, 0, "0x7FE", {});
        check(c.preview->toPlainText().isEmpty() && c.preview->toolTip().isEmpty() && c.next->isEnabled(),
              "valid changed query starts from empty result and empty provenance");
        c.next->click();
        check(c.preview->toPlainText().isEmpty() && c.preview->toolTip().isEmpty() && !c.next->isEnabled(),
              "no hit in the edited query does not revive old tooltip");
        c.query(0, 0, "0x777", {}); c.next->click();
        const auto prior = c.preview->toPlainText();
        const auto priorTooltip = c.preview->toolTip();
        check(c.shows(777, "CAN0", QStringLiteral("零长度载荷")), "valid zero-DLC preview");
        bool clicked = false, blocked = false;
        QTimer cancel; cancel.setInterval(1);
        QObject::connect(&cancel, &QTimer::timeout, &d, [&] {
            auto *button = d.findChild<QPushButton *>("cancelIndexedReplay");
            if (!button || !button->isVisible() || !button->isEnabled()) return;
            cancel.stop(); clicked = true;
            QString problem;
            blocked = !w.openReplayAt(newer, &problem) && !w.seekReplayAt(0, &problem);
            button->click();
        });
        cancel.start(); c.next->click(); cancel.stop();
        check(clicked && blocked && c.status->text().contains(QStringLiteral("取消")) && c.preview->toPlainText() == prior && c.next->isEnabled(),
              "actual progress cancel retains last preview marked incomplete and rejects concurrent seek/open");
        check(!priorTooltip.isEmpty() && c.preview->toolTip()==priorTooltip,
              "cancel with deliberately retained last preview preserves exactly its previous provenance");
        check(readableStatus(d, c.status), "actual wrapped cancellation status is entirely visible");
        check(unchanged(), "through all real dialog actions frozen aggregate, both local selections, filters, scroll, bindings and shared cursor remain unchanged");
        c.close->click();
    }), "open and close archive lookup through the real Session menu keyboard path");
    check(unchanged() && fx::hashFile(mixed) == original, "closing lookup leaves original archive hash and complete workbench observation state unchanged");
    QObject::disconnect(bc); QObject::disconnect(rc);

    // A change during an asynchronous nested loop suppresses that old result.
    auto replacement = EventHub::prepareReplay(newer, &why);
    if (!check(bool(replacement), "prepare separate validated replacement archive")) return 1;
    check(withDialog([&](QDialog &d) {
        SearchControls c(d); if (!c.valid()) return;
        c.query(0, 0, "0x555", {});
        bool changed = false;
        QTimer edit; edit.setInterval(1);
        QObject::connect(&edit, &QTimer::timeout, &d, [&] {
            auto *button = d.findChild<QPushButton *>("cancelIndexedReplay");
            if (!button || !button->isVisible()) return;
            edit.stop(); changed = true; c.id->setText("0x321"); // injected nested edit, while normal controls disabled
        });
        edit.start(); c.next->click(); edit.stop();
        check(changed && c.preview->toPlainText().isEmpty() && c.preview->toolTip().isEmpty() && c.next->isEnabled() && hub->replayArchive() == archive,
              "changed query discards obsolete worker result without changing replay");
        c.next->click();
        check(c.shows(1, "CAN0", "A0 12 AB 34 FF"), "new query starts at its own anchor after superseded worker");
        c.query(0, 0, "0x555", {});
        bool switched = false;
        QTimer change; change.setInterval(1);
        QObject::connect(&change, &QTimer::timeout, &d, [&] {
            auto *button = d.findChild<QPushButton *>("cancelIndexedReplay");
            if (!button || !button->isVisible()) return;
            change.stop(); QString problem; switched = hub->installPreparedReplay(replacement, &problem);
        });
        change.start(); c.next->click(); change.stop();
        check(switched && hub->replayArchive() == replacement && c.preview->toPlainText().isEmpty() &&
              c.preview->toolTip().isEmpty() &&
              !c.previous->isEnabled() && !c.next->isEnabled() && c.status->text().contains(QStringLiteral("已切换")) && !hub->txArmed(),
              "new scene during nested read clears stale query/preview and cannot receive old result");
    }), "exercise actual asynchronous stale query/archive token in native dialog");
    QFile damagedFixture(corrupt);
    if (!check(damagedFixture.open(QIODevice::ReadOnly), "read separate artificial archive before test corruption")) return 1;
    const auto originalDamagedFixture = damagedFixture.readAll();
    damagedFixture.close();
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    const auto treeItem = [&](const QString &key)->QTreeWidgetItem * {
        if (!tree) return nullptr;
        for (QTreeWidgetItemIterator i(tree); *i; ++i)
            if ((*i)->data(0,Qt::UserRole).toString()==key) return *i;
        return nullptr;
    };
    // Leave the earlier deliberately frozen and filtered view intact.
    // A separately bound ordinary Trace makes the new source row visible.
    if (!check(w.openReplayAt(corrupt, &why) &&
                w.addWorkspaceView(ViewKind::Trace,"linkedtrace","Linked source",nullptr,&why) &&
                w.bindWorkspaceView("linkedtrace","replay:CAN0",&why),
               "strictly open artificial legacy record and bind a fresh ordinary Trace before mutation")) return 1;
    w.showWorkspaceView("linkedtrace");
    settle(80);
    const auto originalIdentity = EventHub::replayFileSha256(hub->replayArchive());
    auto *tracePane = w.findChild<QWidget *>("workspacePane_linkedtrace");
    auto *realTable = tracePane?tracePane->findChild<QTableView *>("traceTable"):nullptr;
    const auto firstRow=realTable?realTable->model()->index(0,0):QModelIndex{};
    const auto realRow=realTable?realTable->visualRect(firstRow).intersected(realTable->viewport()->rect()):QRect{};
    qInfo() << "linked source real row/digest" << (realTable?realTable->model()->rowCount():-1)
            << realRow << firstRow.data(Qt::UserRole+1).toULongLong() << originalIdentity.size();
    if (!check(realTable&&realTable->isVisible()&&realRow.isValid()&&firstRow.data(Qt::UserRole+1).toULongLong()==77 &&
               originalIdentity==QCryptographicHash::hash(originalDamagedFixture,QCryptographicHash::Sha256),
               "original real Trace row and verified legacy archive content identity")) return 1;
    for (auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,QPointF(realRow.center()),QPointF(realTable->viewport()->mapToGlobal(realRow.center())),
                          Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(realTable->viewport(),&event);
    }
    auto *mark=w.findChild<QAction *>("workspaceBookmarkAction");
    if (!check(mark&&w.selectedSeq()==77,"select exact native Trace row before old source bookmark")) return 1;
    mark->trigger();settle();
    if (!check(treeItem("mark:77")&&fx::corruptFirstBlock(corrupt),
               "create exact old bookmark before changing separate legacy bytes without changing size/mtime")) return 1;
    check(withDialog([&](QDialog &d) {
        SearchControls c(d); if (!c.valid()) return;
        c.query(0, 0, "0x321", {}); c.next->click();
        check(hub->replayMode() && !hub->replayArchive() && !hub->txArmed() && c.preview->toPlainText().isEmpty() &&
              c.preview->toolTip().isEmpty() &&
              !c.next->isEnabled() && c.status->text().contains(QStringLiteral("校验失败")),
              "actual verified-block read failure invalidates replay safely, never exposes speculative preview");
        check(readableStatus(d, c.status), "actual wrapped integrity failure and diagnostic are entirely visible");
    }), "damaged archive handled through actual Session menu/dialog");
    auto *playButton = w.findChild<QPushButton *>("replayPlayPause");
    auto *positionSlider = w.findChild<QSlider *>("replayPosition");
    auto *playCommand = w.findChild<QAction *>("playPauseReplayAction");
    check(playButton && positionSlider && playCommand && !playButton->isEnabled() &&
              !playCommand->isEnabled() && !positionSlider->isEnabled() &&
              playButton->text()==QStringLiteral("失效") && !hub->replayPlaying(),
          "after archive integrity failure both play routes and native slider are disabled with visible invalid state");
    check(!action->isEnabled() && !hub->externalCanActive() && !hub->isMockRunning() && !hub->health().txDepth && !tx &&
          fx::hashFile(mixed) == original, "no hardware/TX and original verified archive bytes remain unchanged across stale and damaged copies");
    // The resource tree must represent the same archive state as the search
    // result. Restore only this test-created fixture, simulating an operator
    // putting the verified original bytes back in place.
    const auto linked = [&] { return treeItem("record:linked"); };
    check(linked() && linked()->text(0).startsWith(QStringLiteral("已失效")) && !hub->replayArchive(),
          "linked recording visibly remains invalid, even when a long path is elided");
    if(!screens.isEmpty()) check(w.grab().save(QDir(screens).filePath("linked-record-invalid.png")),
                                 "capture genuine invalid linked-record workbench");
    auto *node=linked();
    if (!check(tree&&tree->isVisible()&&node,"actual project tree linked-record row available")) return 1;
    bool warning=false;
    const auto clickLinked = [&] {
        auto *node=linked();
        if (!node) return false;
        for (auto *parent=node->parent();parent;parent=parent->parent()) parent->setExpanded(true);
        tree->scrollToItem(node);
        settle(40);
        node=linked();
        const auto rect=node?tree->visualItemRect(node).intersected(tree->viewport()->rect()):QRect{};
        if (!rect.isValid() || tree->itemAt(rect.center())!=node) return false;
        warning=false;
        QTimer warningGuard;warningGuard.setInterval(20);
        QObject::connect(&warningGuard,&QTimer::timeout,&w,[&]{
            if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {warning=true;box->reject();}
        });
        warningGuard.start();
        for (auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent event(t,QPointF(rect.center()),QPointF(tree->viewport()->mapToGlobal(rect.center())),
                              Qt::LeftButton,t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(),&event);
        }
        settle(80);
        warningGuard.stop();
        return true;
    };
    // The first mutated legacy file is still valid syntax with the same raw
    // sequence and time. Explicitly verify it as new content; don't invent
    // the prior old bookmark identity or tree selection based on matching IDs.
    const auto changedIdentity = fx::hashFile(corrupt);
    check(changedIdentity!=originalIdentity && !hub->replayArchive(),"same-path changed bytes alone do not activate old archive");
    if (!check(clickLinked() && !warning && hub->replayArchive() && EventHub::replayFileSha256(hub->replayArchive())==changedIdentity &&
               !treeItem("mark:77") && treeItem("review:bookmarks") && linked() &&
               !linked()->text(0).contains(QStringLiteral("失效")) && !hub->txArmed() && !tx &&
               fx::hashFile(corrupt)==changedIdentity,
               "explicit read validates structurally legal changed content as new identity; old bookmark remains pending")) return 1;
    // The earlier mutation preserves legacy syntax and timestamps to test
    // cached index integrity. For a failed full re-open, make this disposable
    // fixture genuinely malformed; a structurally valid replacement could
    // legitimately validate as a different archive after explicit open.
    QFile malformed(corrupt);
    const QByteArray bad = "not a RadarDesk header\n";
    if (!check(malformed.open(QIODevice::WriteOnly|QIODevice::Truncate) && malformed.write(bad)==bad.size(),
               "make only the synthetic damaged fixture invalid for full reopening")) return 1;
    malformed.close();
    if (!check(withDialog([&](QDialog &d) {
        SearchControls c(d);
        if(!c.valid())return;
        c.query(0,0,"0x321",{});
        c.next->click();
        check(!hub->replayArchive() && c.preview->toPlainText().isEmpty(),
              "second actual indexed read detects malformed replacement and invalidates its own archive");
    }) && !hub->replayArchive(),
               "invalid replacement stays locked after full search dialog closes")) return 1;
    const auto corruptBytesHash = fx::hashFile(corrupt);
    check(clickLinked() && warning && !hub->replayArchive() && linked() &&
              linked()->text(0).contains(QStringLiteral("失效")) && fx::hashFile(corrupt)==corruptBytesHash && !tx,
          "while bytes remain damaged, explicit linked-record click reports failure and stays invalid without writing");
    QFile restore(corrupt);
    if (!check(restore.open(QIODevice::WriteOnly|QIODevice::Truncate) &&
                restore.write(originalDamagedFixture)==originalDamagedFixture.size(),
                "simulate restoring original bytes of the separate synthetic damaged file")) return 1;
    restore.close();
    settle(120);
    check(!hub->replayArchive(),"path and bytes alone never reactivate invalid archive");
    const bool revalidatedClick = clickLinked();
    QFile verified(corrupt);
    check(revalidatedClick && !warning && hub->replayMode() && hub->replayArchive() && !hub->replayPlaying() && !hub->txArmed() &&
          linked() && !linked()->text(0).contains(QStringLiteral("失效")) &&
          verified.open(QIODevice::ReadOnly) && verified.readAll()==originalDamagedFixture && !tx &&
          EventHub::replayFileSha256(hub->replayArchive())==originalIdentity && treeItem("mark:77") &&
          !treeItem("mark:77")->isSelected(),
          "explicit native linked-record click fully revalidates restored original, stays paused and does not rewrite bytes");
    const auto verifiedArchive = hub->replayArchive();
    const auto verifiedPosition = hub->replayPositionNs();
    const auto verifiedSelection = w.selectedSeq();
    int reloads = 0;
    const auto resetWatch = QObject::connect(hub,&EventHub::reset,&w,[&] { ++reloads; });
    check(verifiedArchive && clickLinked() && !warning && hub->replayArchive()==verifiedArchive &&
              hub->replayPositionNs()==verifiedPosition && w.selectedSeq()==verifiedSelection && !reloads &&
              fx::hashFile(corrupt)==QCryptographicHash::hash(originalDamagedFixture,QCryptographicHash::Sha256) &&
              !hub->replayPlaying() && !tx,
          "normal same-path click is idempotent and does not duplicate validation/reset or change selection");
    QObject::disconnect(resetWatch);
    qInfo().noquote() << "ARCHIVE FIND GUI checks" << checks << (all ? "ALL PASS" : "FAILED");
    return all ? 0 : 1;
}

int runReplayInvalidationNoticeAudit(MainWindow &w, const QString &screens) {
    QTemporaryDir tmp;
    auto *hub=w.hub();
    bool all=true;
    int checks=0;
    const auto check=[&](bool condition,const QString &description) {
        all&=condition;
        ++checks;
        qInfo().noquote()<<(condition?"PASS":"FAIL")<<description;
        return condition;
    };
    const auto waitFor=[&](const std::function<bool()> &condition,int ms) {
        QElapsedTimer elapsed;elapsed.start();
        while(!condition()&&elapsed.elapsed()<ms)settle(20);
        return condition();
    };
    const auto fixture=[&](const QString &path,int count) {
        QFile file(path);
        if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return false;
        const auto header=fx::line({{"type","radardesk"},{"schema",2},{"source","mock"}});
        if(file.write(header)!=header.size())return false;
        QCryptographicHash checksum(QCryptographicHash::Sha256);
        for(int i=0;i<count;++i) {
            // One real decoded signal before later non-matching frames. The
            // sparse scope sample naturally survives the actual raw history cap.
            auto event=fx::event(i);
            const auto ns=QString::number(fx::StartNs+1000LL*i);
            event["monoNs"]=ns;event["captureMonoNs"]=ns;
            event["channel"]="CAN0";event["serial"]=false;event["tx"]=false;event["extended"]=false;
            event["id"]=i==0?0x321:0x322;event["fd"]=i==0;event["brs"]=false;
            event["data64"]=QString::fromLatin1(QByteArray(i==0?12:1,char(i==0?50:0)).toBase64());
            const auto row=fx::line(event);
            if(file.write(row)!=row.size())return false;
            checksum.addData(row);
        }
        const auto footer=fx::line({{"type","footer"},{"count",QString::number(count)},{"dropped","0"},
                                   {"sha256",QString::fromLatin1(checksum.result().toHex())}});
        return file.write(footer)==footer.size()&&file.flush();
    };
    const auto mouseClick=[&](QWidget *button) {
        if(!button||!button->isVisible()||!button->isEnabled())return false;
        const auto pt=button->rect().center();
        for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent event(t,QPointF(pt),QPointF(button->mapToGlobal(pt)),Qt::LeftButton,
                              t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(button,&event);
        }
        return true;
    };
    auto *action=w.findChild<QAction *>("archiveCanSearchAction");
    auto *slider=w.findChild<QSlider *>("replayPosition");
    auto *play=w.findChild<QPushButton *>("replayPlayPause");
    auto *log=w.findChild<QPlainTextEdit *>("diagnosticLog");
    if(!check(tmp.isValid()&&w.deviceWorkspaceMode()&&action&&slider&&play&&log,"actual replay and diagnostic controls"))return 1;
    QString rawNotice;
    int tx=0, invalidNotices=0;
    QObject life;
    QObject::connect(hub,&EventHub::notice,&life,[&](const QString &reason) {
        if(hub->replayMode()&&!hub->replayArchive()){rawNotice=reason;++invalidNotices;}
    });
    QObject::connect(hub,&EventHub::physicalCanTxRequested,&life,[&](quint64,const QString &,const CanPacket &){++tx;});
    const auto invalidState=[&]{return hub->replayMode()&&!hub->replayArchive()&&!hub->replayPlaying()&&!hub->txArmed();};
    const auto invalidNotice=[&](const QString &entry,const QString &path,const QByteArray &mutatedHash) {
        const auto visible=w.statusBar()->currentMessage();
        qInfo().noquote()<<entry<<"status:"<<visible<<"raw diagnostic:"<<rawNotice;
        check(invalidState()&&!rawNotice.isEmpty()&&log->toPlainText().contains(rawNotice)&&
                  visible.contains(QStringLiteral("失效"))&&visible.contains(QStringLiteral("重新打开"))&&visible!=rawNotice&&
                  fx::hashFile(path)==mutatedHash&&!tx&&!hub->externalCanActive(),
              entry+": user action hint is Chinese while the exact emitted technical reason remains in diagnostics");
    };
    const auto findPath=tmp.filePath("find-corruption.jsonl"), sliderPath=tmp.filePath("slider-corruption.jsonl"),
               scopePath=tmp.filePath("scope-corruption.jsonl"), dbcPath=tmp.filePath("sparse.dbc");
    QString why;
    if(!check(fixture(findPath,3)&&fixture(sliderPath,3)&&fixture(scopePath,25008),
               "three separate strict synthetic archives for real find, slider and sparse scope paths"))return 1;
    w.setWorkspaceFreeLayout(false);
    if(!check(w.openReplayAt(findPath,&why)&&fx::corruptFirstBlock(findPath),"verified short archive then mutate only its test copy"))return 1;
    const auto findMutation=fx::hashFile(findPath);
    QMenu *session=nullptr;
    for(auto *a:w.menuBar()->actions())if(auto *m=a->menu();m&&m->actions().contains(action)){session=m;break;}
    if(!check(session&&action->isEnabled(),"normal Session lookup command reachable"))return 1;
    bool ranFind=false;
    QTimer activateFind, watchdog;
    activateFind.setInterval(15);watchdog.setSingleShot(true);
    QObject::connect(&activateFind,&QTimer::timeout,&w,[&] {
        auto *d=w.findChild<QDialog *>("archiveCanSearchDialog");
        if(!d||!d->isVisible())return;
        activateFind.stop();ranFind=true;
        SearchControls c(*d);
        if(c.valid()){
            c.query(0,0,"0x321",{});c.next->click();
            check(c.status->text().contains(QStringLiteral("校验失败"))&&c.preview->toPlainText().isEmpty()&&
                  c.status->text().contains(rawNotice),"search dialog still contains full original technical read failure");
            c.close->click();
        }else d->reject();
    });
    QObject::connect(&watchdog,&QTimer::timeout,&w,[&] {if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget()))d->reject();});
    session->popup(w.menuBar()->mapToGlobal(w.menuBar()->actionGeometry(session->menuAction()).bottomLeft()));
    settle();activateFind.start();watchdog.start(5000);session->setActiveAction(action);
    QKeyEvent enterFind(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(session,&enterFind);
    activateFind.stop();watchdog.stop();session->hide();settle(40);
    if(!check(ranFind&&invalidNotices==1,"actual Session search invalidation emitted one real technical diagnostic"))return 1;
    invalidNotice("find",findPath,findMutation);
    if(!check(w.openReplayAt(sliderPath,&why)&&slider->isEnabled()&&
              !w.statusBar()->currentMessage().contains(QStringLiteral("回放记录已失效")),
              "new verified timed replay clears only its old invalid state hint before slider cancellation"))return 1;
    const auto home=[&] {
        slider->setFocus();
        for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}){QKeyEvent e(t,Qt::Key_Home,Qt::NoModifier);QApplication::sendEvent(slider,&e);}
    };
    class CancelSeek final : public QObject {
      public:
        bool used=false;
        bool eventFilter(QObject *obj,QEvent *event) override {
            auto *d=qobject_cast<QDialog *>(obj);
            if(!used&&event->type()==QEvent::Show&&d&&d->objectName()=="indexedReplayProgress")
                if(auto *b=d->findChild<QPushButton *>("cancelIndexedReplay")){used=true;b->click();}
            return false;
        }
    } cancel;
    const auto originalArchive=hub->replayArchive();
    const auto beforeCancel=hub->replayPositionNs();
    qApp->installEventFilter(&cancel);home();const bool canceled=waitFor([&]{return cancel.used&&play->isEnabled();},3500);
    qApp->removeEventFilter(&cancel);
    check(canceled&&hub->replayArchive()==originalArchive&&hub->replayPositionNs()==beforeCancel&&
              w.statusBar()->currentMessage().contains(QStringLiteral("取消"))&&invalidNotices==1,
          "actual slider cancellation remains cancellation, not archive failure");
    if(!check(fx::corruptFirstBlock(sliderPath),"change only synthetic slider archive after cancellation"))return 1;
    const auto sliderMutation=fx::hashFile(sliderPath);
    rawNotice.clear();home();
    if(!check(waitFor(invalidState,5000)&&invalidNotices==2,"native Home seek detects modified indexed archive"))return 1;
    invalidNotice("slider",sliderPath,sliderMutation);

    // Real playback of a sparse signal naturally retains the watched first
    // sample while more than the bounded raw history passes. Use the actual
    // Curve legend keyboard route, not a synthetic signal invocation.
    QFile dbc(dbcPath);
    const QByteArray dbcText="VERSION \"Synthetic sparse\"\nNS_ :\nBS_:\nBU_: DemoHost DemoNode\n"
        "BO_ 801 Demo_Status: 12 DemoHost\n SG_ DemoLevel : 0|8@1+ (0.5,0) [0|100] \"%\" DemoNode\n";
    if(!check(dbc.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&dbc.write(dbcText)==dbcText.size(),
              "local synthetic sparse signal DBC"))return 1;
    dbc.close();
    if(!check(w.openReplayAt(scopePath,&why)&&w.txPanel()->loadDbc("CAN0",dbcPath,&why)&&
              w.addWatch("CAN0",0x321,false,"DemoLevel"),"open verified sparse archive and bind real decoded watch"))return 1;
    w.showScope();settle(100);
    auto *scope=w.findChild<SignalScope *>("signalScopePage");
    auto *legend=scope?scope->findChild<QTableWidget *>("scopeLegend"):nullptr;
    if(!check(scope&&legend&&legend->isVisible()&&mouseClick(play),"actual curve view and Play button stream offline data from start"))return 1;
    if(!check(waitFor([&]{return !hub->replayPlaying()&&hub->replayCursorIndex()==25008;},18000)&&
              !hub->retainedEventTime(fx::seq(0)).has_value()&&scope->retainedSampleCount()==1&&legend->item(0,4)&&
              legend->item(0,4)->data(Qt::UserRole).toULongLong()==fx::seq(0),
              "sparse real decoded sample remains after natural raw event eviction"))return 1;
    if(!check(fx::corruptFirstBlock(scopePath),"mutate only indexed block containing the old exact scope sample"))return 1;
    const auto scopeMutation=fx::hashFile(scopePath);
    rawNotice.clear();
    legend->setCurrentCell(0,4);legend->setFocus(Qt::OtherFocusReason);
    QKeyEvent enterCurve(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
    QApplication::sendEvent(legend,&enterCurve);
    if(!check(waitFor(invalidState,5000)&&invalidNotices==3,
              "real curve legend Return seeks old exact sample and detects indexed read failure"))return 1;
    invalidNotice("curve",scopePath,scopeMutation);
    if(!screens.isEmpty()){QDir().mkpath(screens);check(w.grab().save(QDir(screens).filePath("replay-invalid-notice.png")),"actual workbench invalid notice screenshot");}
    qInfo().noquote()<<"REPLAY INVALID NOTICE GUI checks"<<checks<<(all?"ALL PASS":"FAILED");
    return all?0:1;
}
} // namespace rd
