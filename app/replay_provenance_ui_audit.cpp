// SPDX-License-Identifier: MIT
#include "app/replay_provenance_ui_audit.h"
#include "app/mainwindow.h"
#include "ui/trace_terminal.h"
#include "ui/signal_scope.h"
#include "ui/tx_panel.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTableWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>

namespace rd {
namespace {
namespace fx = bookmark_identity_fixture;
void settle(int ms = 0) {
    if (ms) {
        QEventLoop l;
        QTimer::singleShot(ms, &l, &QEventLoop::quit);
        l.exec();
    }
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void key(QWidget *w, int k) {
    QKeyEvent down(QEvent::KeyPress, k, Qt::NoModifier), up(QEvent::KeyRelease, k, Qt::NoModifier);
    QApplication::sendEvent(w, &down);
    QApplication::sendEvent(w, &up);
    settle();
}
bool clickRow(MainWindow &w, QTableView *table, quint64 seq) {
    w.showWorkspaceView("trace");
    settle(45);
    if (!table->isVisible())
        return false;
    for (int n = 0; n < table->model()->rowCount(); ++n) {
        auto ix = table->model()->index(n, 0);
        if (ix.data(Qt::UserRole + 1).toULongLong() != seq)
            continue;
        table->scrollTo(ix);
        settle();
        const auto r = table->visualRect(ix).intersected(table->viewport()->rect());
        if (!r.isValid())
            return false;
        const auto p = r.center();
        for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(type, QPointF(p), QPointF(table->viewport()->mapToGlobal(p)), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(table->viewport(), &e);
        }
        settle();
        return w.selectedSeq() == seq;
    }
    return false;
}
QByteArray native() {
    const auto head = fx::line({{"type", "radardesk"}, {"schema", 2}, {"source", "mock"}});
    QByteArray events;
    const qint64 stamps[] = {123123456789LL, 123133456789LL, 123143456799LL, 123153456799LL};
    const char *hex[] = {"aa05", "7f99", "aa06", "bb09"};
    for (int i = 0; i < 4; ++i) {
        const QString n = QString::number(i + 1), t = QString::number(stamps[i]),
                      ch = i == 3 ? "CAN1" : "CAN0";
        const bool tx = i == 1;
        events += fx::line({{"type", "event"},
                            {"seq", n},
                            {"monoNs", t},
                            {"captureMonoNs", QString::number(stamps[i] - 1)},
                            {"deviceTimestampNs", "-1"},
                            {"channel", ch},
                            {"sourceKey", "synthetic/" + ch + (tx ? "/tx" : "/rx")},
                            {"sourceSeq", i == 2 ? "2" : "1"},
                            {"epoch", "1"},
                            {"serial", false},
                            {"tx", tx},
                            {"txOwner", "0"},
                            {"data64", QString::fromLatin1(QByteArray::fromHex(hex[i]).toBase64())},
                            {"note", "SYNTHETIC historical direction only"},
                            {"id", 0x321},
                            {"fd", false},
                            {"extended", false},
                            {"brs", false}});
    }
    return head + events +
           fx::line({{"type", "footer"},
                     {"count", "4"},
                     {"dropped", "0"},
                     {"sha256", QString::fromLatin1(
                                    QCryptographicHash::hash(events, QCryptographicHash::Sha256).toHex())}});
}
struct MenuResult {
    QString title, candidate;
    bool activated{}, shot{};
};
MenuResult nearby(QPushButton *button, const QString &shot) {
    MenuResult r;
    QTimer poll, guard;
    poll.setInterval(15);
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
            m->hide();
    });
    QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
        auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!m || m->actions().isEmpty())
            return;
        r.title = m->actions().first()->text();
        for (auto *a : m->actions())
            if (a->data().toString() == "2") {
                r.candidate = a->text();
                r.shot = shot.isEmpty() || m->grab().save(shot);
                poll.stop();
                m->setActiveAction(a);
                key(m, Qt::Key_Return);
                r.activated = true;
                break;
            }
    });
    poll.start();
    guard.start(2500);
    button->click();
    settle(60);
    poll.stop();
    guard.stop();
    return r;
}
struct SearchResult {
    QString first, second, tip;
    bool shot{}, shortFrameVisible{};
};
SearchResult findArchive(MainWindow &w, QAction *action, const QString &shot) {
    SearchResult out;
    if (!action || !action->isEnabled())
        return out;
    QTimer poll, guard;
    poll.setInterval(15);
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &guard, [&] {
        if (auto *d = w.findChild<QDialog *>("archiveCanSearchDialog"))
            d->reject();
    });
    QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
        auto *d = w.findChild<QDialog *>("archiveCanSearchDialog");
        if (!d || !d->isVisible())
            return;
        poll.stop();
        auto *channel = d->findChild<QComboBox *>("archiveSearchChannel"),
             *origin = d->findChild<QComboBox *>("archiveSearchOrigin");
        auto *id = d->findChild<QLineEdit *>("archiveSearchId");
        auto *next = d->findChild<QPushButton *>("archiveSearchNext");
        auto *preview = d->findChild<QPlainTextEdit *>("archiveSearchPreview");
        auto *close = d->findChild<QPushButton *>("archiveSearchClose");
        if (!channel || !origin || !id || !next || !preview || !close) {
            d->reject();
            return;
        }
        channel->setCurrentText("CAN0");
        origin->setCurrentIndex(origin->findData(QVariant::fromValue(quint64(0))));
        id->setText("0x321");
        settle();
        next->click();
        settle();
        out.first = preview->toPlainText();
        next->click();
        settle();
        out.second = preview->toPlainText();
        out.tip = preview->toolTip();
        out.shortFrameVisible = preview->verticalScrollBar()->maximum() == 0;
        out.shot = shot.isEmpty() || d->grab().save(shot);
        close->click();
    });
    poll.start();
    guard.start(5000);
    action->trigger();
    settle();
    poll.stop();
    guard.stop();
    return out;
}

} // namespace
int runReplayProvenanceUiAudit(MainWindow &w, const QString &screens) {
    QTemporaryDir dir;
    QString reason;
    int checks = 0, physical = 0, receipts = 0;
    bool all = true;
    const auto check = [&](bool ok, const QString &label) {
        ++checks;
        all &= ok;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << checks << label << (ok ? QString{} : reason);
        return ok;
    };
    QObject guard;
    auto *hub = w.hub();
    QObject::connect(hub, &EventHub::physicalCanTxRequested, &guard, [&] { ++physical; });
    QObject::connect(hub, &EventHub::physicalCanTxReceipt, &guard, [&] { ++receipts; });
    const auto locked = [&] {
        return !hub->externalCanActive() && !hub->txArmed() && !hub->recording() && !hub->isMockRunning() &&
               !hub->health().txDepth && !physical && !receipts;
    };
    if (!check(dir.isValid() && w.deviceWorkspaceMode() && locked() && !hub->replayMode() &&
                   hub->replayArchiveSchema() == -1,
               "ordinary idle workspace; no adapters, TX or receipts"))
        return 1;
    const auto ascPath = dir.filePath("capture.asc"), jsonPath = dir.filePath("capture.jsonl"),
               oldPath = dir.filePath("legacy.jsonl"), dbc = dir.filePath("Bench.dbc");
    const QByteArray
        asc = "base hex timestamps absolute\n123.123456789 1 321 Rx d 2 AA 05\n123.133456789 1 321 Tx d 2 7F "
              "99\n123.143456799 1 321 Rx d 2 AA 06\n123.153456799 2 321 Rx d 2 BB 09\n",
        json = native();
    if (!check(
            fx::put(ascPath, asc) && fx::put(jsonPath, json) &&
                archive_find_fixture::writeLegacy(oldPath, false) &&
                fx::put(dbc, "BO_ 801 BenchFrame: 2 Bench\n SG_ Sample : 8|8@1+ (2,1) [0|511] \"u\" Bench\n"),
            "independent valid offline ASC, schema2, schema1 and synthetic DBC"))
        return 1;
    const auto oldBytes = fx::bytes(oldPath);
    if (!screens.isEmpty())
        QDir().mkpath(screens);
    const auto capture = [&](QWidget *widget, const QString &name) {
        return screens.isEmpty() || widget->grab().save(QDir(screens).filePath(name + ".png"));
    };
    auto *trace = w.findChild<QAction *>("workspaceViewAction_trace");
    auto *watchCommand = w.findChild<QAction *>("workspaceViewAction_watchDock");
    auto *inspectCommand = w.findChild<QAction *>("workspaceViewAction_propertyDock");
    if (!check(trace && watchCommand && inspectCommand, "normal user actions available"))
        return 1;
    trace->trigger();
    settle(30);
    auto *pane = w.findChild<QWidget *>("workspacePane_trace");
    if (!pane)
        return 1;
    auto *table = pane->findChild<QTableView *>("traceTable");
    auto *rx = pane->findChild<TracePanel *>();
    if (!table || !rx)
        return 1;
    if (!check(w.txPanel()->loadDbc("CAN0", dbc, &reason), "explicit synthetic channel DBC"))
        return 1;
    for (const bool external : {true, false, true}) {
        const auto path = external ? ascPath : jsonPath;
        const auto label = external ? QStringLiteral("ASC 文件时间") : QStringLiteral("原档主机单调时标");
        const auto tag = external ? QStringLiteral("asc") : QStringLiteral("json");
        const auto timeColumn = external ? QByteArray("asc_time_ns") : QByteArray("mono_ns");
        const auto viewTime = external ? QByteArray("asc_time_ns") : QByteArray("pc_mono_ns");
        const auto scopeTime = external ? QByteArray("asc_time_ns") : QByteArray("host_mono_ns");
        if (!check(w.openReplayAt(path, &reason) && hub->replayArchiveSchema() == (external ? 0 : 2) &&
                       w.bindWorkspaceView("trace", "replay:CAN0", &reason) && hub->snapshot().size() == 4 &&
                       hub->replayStartNs() == 123123456789LL && hub->replayDurationNs() == 30000010LL &&
                       locked(),
                   "open exact historical archive without hardware; preserve offset and delta: " + tag))
            return 1;
        w.showWorkspaceView("trace");
        settle(50);
        if (!check(table->model()->rowCount() == 3 &&
                       table->model()
                           ->headerData(0, Qt::Horizontal)
                           .toString()
                           .contains(external ? "ASC" : QStringLiteral("原档")) &&
                       table->model()->index(0, 0).data().toString() ==
                           (external ? "123.123456789" : "123.123457"),
                   "Trace source time header and original values (ASC preserves exact displayed ns)")) {
            qWarning() << table->model()->rowCount() << table->model()->headerData(0, Qt::Horizontal)
                       << table->model()->index(0, 0).data();
            return 1;
        }
        const auto historicalTip = table->model()->index(1, 2).data(Qt::ToolTipRole).toString();
        if (!check(historicalTip.contains(label) && historicalTip.contains(QStringLiteral("历史 TX")) &&
                       historicalTip.contains(QStringLiteral("不是当前发送")) &&
                       historicalTip.contains("123133456789") && !historicalTip.contains("PC host ns") &&
                       locked(),
                   "Trace historical direction and correct time domain; no SDK success claim"))
            return 1;
        if (!check(clickRow(w, table, 1), "real original row #1 selected"))
            return 1;
        key(table, Qt::Key_Return);
        auto *dialog = w.findChild<QDialog *>("traceSignalDialog");
        auto *ack = dialog ? dialog->findChild<QCheckBox *>("traceSignalCurrentDefinition") : nullptr;
        auto *plot = dialog ? dialog->findChild<QPushButton *>("traceSignalPlot") : nullptr;
        auto *src = dialog ? dialog->findChild<QLabel *>("traceSignalSource") : nullptr;
        if (!check(ack && plot && src && src->toolTip().contains(label + " 123123456789 ns") &&
                       !plot->isEnabled(),
                   "DBC preview carries exact historical timestamp and explicit definition confirmation"))
            return 1;
        ack->setChecked(true);
        settle();
        if (!check(plot->isEnabled(), "explicit operator choice enables RX sample association"))
            return 1;
        plot->click();
        settle(70);
        auto *scope = w.findChild<SignalScope *>();
        auto *legend = w.findChild<QTableWidget *>("scopeLegend");
        auto *cursor = w.findChild<QLabel *>("scopeCursorSummary");
        if (!check(scope && legend && legend->rowCount() == 1 && legend->item(0, 4) &&
                       legend->item(0, 4)->toolTip().contains(label + " 123123456789 ns") &&
                       legend->item(0, 4)->toolTip().contains(QStringLiteral("历史 RX")) &&
                       !legend->item(0, 4)->toolTip().contains("PC host ns") && cursor &&
                       cursor->toolTip().contains("123123456789") &&
                       cursor->toolTip().contains(external ? QStringLiteral("原文件起点")
                                                           : QStringLiteral("原档记录")),
                   "real scope legend and shared cursor report archive time, not current PC"))
            return 1;
        watchCommand->trigger();
        settle(65);
        auto *watch = w.findChild<QTableWidget *>("signalWatchTable");
        const auto hint = watch && watch->item(0, 1) ? watch->item(0, 1)->toolTip() : QString();
        if (!check(watch && watch->isVisible() && watch->item(0, 1) && watch->item(0, 1)->text() == "13 u" &&
                       hint.contains(label + " 123143456799 ns") &&
                       hint.contains(QStringLiteral("历史 RX")) &&
                       hint.contains(QStringLiteral("非曲线游标")) &&
                       !hint.contains(QStringLiteral("PC host ns")),
                   "latest Watch remains RX #3 despite shared cursor #1; correct archived source/time"))
            return 1;
        inspectCommand->trigger();
        settle();
        if (!check(clickRow(w, table, 1), "actual anchor row selected"))
            return 1;
        w.showWorkspaceView("propertyDock");
        settle(50);
        auto *near = w.findChild<QPushButton *>("inspectorNearbyCan");
        auto *inspect = w.findChild<QTextBrowser *>("eventInspector");
        if (!check(near && near->isVisible() && inspect && inspect->toPlainText().contains(label) &&
                       inspect->toPlainText().contains("123123456789 ns"),
                   "Inspector shows exact raw timestamp despite seconds summary"))
            return 1;
        const auto m =
            nearby(near, screens.isEmpty() ? QString() : QDir(screens).filePath(tag + "-nearby.png"));
        if (!check(m.activated && m.shot && m.title.startsWith(label) &&
                       m.candidate.contains(QStringLiteral("历史 TX")) && w.selectedSeq() == 2 &&
                       inspect->toPlainText().contains(QStringLiteral("历史 TX")) &&
                       inspect->toPlainText().contains(label + QStringLiteral(" Δ +10.000 ms")) &&
                       inspect->toPlainText().contains("10000000 ns") &&
                       inspect->toPlainText().contains(QStringLiteral("不是当前发送")) && locked(),
                   "true nearby menu and selected TX inspector distinguish historical ±time from current SDK "
                   "TX"))
            return 1;
        if (!check(capture(inspect, tag + "-historical-tx-inspector"), "actual inspector capture"))
            return 1;
        if (!check(clickRow(w, table, 2), "select imported historical TX row for read-only DBC preview"))
            return 1;
        key(table, Qt::Key_Return);
        dialog = w.findChild<QDialog *>("traceSignalDialog");
        ack = dialog ? dialog->findChild<QCheckBox *>("traceSignalCurrentDefinition") : nullptr;
        plot = dialog ? dialog->findChild<QPushButton *>("traceSignalPlot") : nullptr;
        auto *head = dialog ? dialog->findChild<QLabel *>("traceSignalIdentity") : nullptr;
        if (ack)
            ack->setChecked(true);
        settle();
        if (!check(dialog && head && head->text().contains(QStringLiteral("历史 TX")) && plot &&
                       !plot->isEnabled() && locked(),
                   "TX preview is passive and cannot become RX curve even after definition confirmation"))
            return 1;
        dialog->reject();
        settle();
        w.showStats();
        settle(350);
        auto *coverage = w.findChild<QLabel *>("channelStatsCoverage");
        if (!check(coverage && coverage->toolTip().contains(label) &&
                       coverage->toolTip().contains(QStringLiteral("仅原档 RX/TX 方向")) &&
                       coverage->toolTip().contains(QStringLiteral("载荷速率不等于物理总线负载")),
                   "statistics explicitly use archived time and recorded directions, not physical line load"))
            return 1;
        const auto ordinal = hub->replayCursorIndex(), selected = w.selectedSeq();
        const auto find =
            findArchive(w, w.findChild<QAction *>("archiveCanSearchAction"),
                        screens.isEmpty() ? QString() : QDir(screens).filePath(tag + "-archive-find.png"));
        if (!check(find.shot && find.shortFrameVisible && find.first.contains(QStringLiteral("相对档案首帧：0 ns")) &&
                       find.first.contains(label + QStringLiteral("：123123456789 ns")) &&
                       find.first.contains(QStringLiteral("历史 RX")) &&
                       find.second.contains(QStringLiteral("相对档案首帧：10000000 ns")) &&
                       find.second.contains(label + QStringLiteral("：123133456789 ns")) &&
                       find.second.contains(QStringLiteral("历史 TX")) &&
                       find.tip.contains(QStringLiteral("不是当前发送")) &&
                       hub->replayCursorIndex() == ordinal && w.selectedSeq() == selected && locked(),
                   "actual whole-archive search distinguishes relative seek offset from source timestamp and "
                   "historical TX, without seeking"))
            return 1;
        auto *logCommand = w.findChild<QAction *>("workspaceViewAction_logDock");
        if (!check(logCommand, "real CAN Log action"))
            return 1;
        logCommand->trigger();
        settle(30);
        if (!check(w.bindWorkspaceView("logDock", "replay:CAN0", &reason),
                   "independent historical CAN Log bound to CAN0"))
            return 1;
        w.showWorkspaceView("logDock");
        settle(35);
        auto *logPane = w.findChild<QWidget *>("workspacePane_logDock");
        auto *rxId = logPane ? logPane->findChild<QLineEdit *>("terminalRxId") : nullptr;
        auto *hexBox = logPane ? logPane->findChild<QCheckBox *>("terminalHex") : nullptr;
        auto *lines = logPane ? logPane->findChild<QListWidget *>("terminalLines") : nullptr;
        if (!check(rxId && hexBox && lines, "native terminal controls present"))
            return 1;
        rxId->setText("0x321");
        key(rxId, Qt::Key_Return);
        hexBox->setChecked(true);
        settle(70);
        if (!check(lines->count() == 2 &&
                       lines->item(0)->toolTip().contains(label + " 123123456789–123123456789 ns") &&
                       lines->item(1)->toolTip().contains(label + " 123143456799–123143456799 ns") &&
                       lines->item(0)->toolTip().contains(QStringLiteral("历史 RX")) && locked(),
                   "CAN Log raw fragment tooltip uses true recorded time and RX-only source; historic TX not "
                   "attributed to Log"))
            return 1;
        w.showWorkspaceView("trace");
        settle(30);
        const auto a = dir.filePath(QStringLiteral("all-%1.csv").arg(checks)),
                   v = dir.filePath(QStringLiteral("view-%1.csv").arg(checks)),
                   q = dir.filePath(QStringLiteral("scope-%1.csv").arg(checks));
        if (!check(hub->exportCsv(a, &reason) && rx->exportVisibleCsv(v, &reason) &&
                       scope->exportCsv(q, &reason),
                   "all three CSV paths succeed into new local files only"))
            return 1;
        const auto ab = fx::bytes(a), vb = fx::bytes(v), qb = fx::bytes(q);
        const auto clocks =
            external ? QByteArray("123123456789,-1,-1,") : QByteArray("123123456789,123123456788,-1,");
        if (!check(ab.startsWith("seq," + timeColumn + ",") && ab.contains(clocks) && ab.contains("\"TX\"") &&
                       ab.contains("\"CAN1\"") && ab.count('\n') == 5 &&
                       vb.startsWith("seq," + viewTime + ",") && vb.contains(clocks) && vb.count('\n') == 4 &&
                       !vb.contains("\"CAN1\"") && qb.contains("seq," + scopeTime + ",epoch") &&
                       qb.count('\n') == 3 && qb.contains("123123456789,") && qb.contains("123143456799,") &&
                       !qb.contains(",TX,") && locked(),
                   "unchanged CSV semantics: exact times, unknown clocks, full vs filtered stream, RX-only "
                   "curve"))
            return 1;
    }
    hub->leaveReplay();
    settle(50);
    if (!check(w.openReplayAt(oldPath, &reason) && hub->replayArchiveSchema() == 1 &&
                   w.bindWorkspaceView("trace", "replay:CAN0", &reason) && clickRow(w, table, 77),
               "actual schema1 legacy archive remains readable; sparse original event 77"))
        return 1;
    w.showWorkspaceView("propertyDock");
    settle(50);
    auto *inspect = w.findChild<QTextBrowser *>("eventInspector");
    const auto i = inspect ? inspect->toPlainText() : QString();
    if (!check(i.contains(QStringLiteral("旧 JSONL schema1")) && i.contains(QStringLiteral("原档未提供")) &&
                   i.contains(QStringLiteral("兼容 CSV 的 capture_ns 借用记录时标 5 ns")) &&
                   i.contains(QStringLiteral("epoch=0 为占位")) &&
                   i.contains(QStringLiteral("设备原始时标")) && i.contains(QStringLiteral("未提供")) &&
                   capture(inspect, "legacy-unknown-time"),
               "legacy provenance migration disclosed: no invented measured capture or hardware-origin "
               "timestamps"))
        return 1;
    const auto oldCsv = dir.filePath("legacy.csv");
    if (!check(hub->exportCsv(oldCsv, &reason) && fx::bytes(oldCsv).contains("77,5,5,-1,\"CAN0\",77,0,") &&
                   table->model()
                       ->index(0, 0)
                       .data(Qt::ToolTipRole)
                       .toString()
                       .contains(QStringLiteral("旧 JSONL schema1")),
               "legacy CSV compatibility field preserved while actual UI identifies derived values"))
        return 1;
    hub->leaveReplay();
    settle(60);
    if (!check(hub->replayArchiveSchema() == -1 && locked() && !hub->replayMode() &&
                   fx::bytes(ascPath) == asc && fx::bytes(jsonPath) == json && fx::bytes(oldPath) == oldBytes,
               "all originals unchanged; no transport/receipt, archive identity cleared on exit"))
        return 1;
    qInfo() << "Replay observation semantics" << checks << (all ? "PASS" : "FAIL");
    return all ? 0 : 1;
}
} // namespace rd
