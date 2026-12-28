// SPDX-License-Identifier: MIT
#include "app/rx_flag_provenance_audit.h"
#include "app/mainwindow.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "tests/rx_flag_fixture.h"
#include <QApplication>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTableView>
#include <QTextBrowser>
#include <QTemporaryDir>
#include <QTimer>

namespace rd {
namespace {
namespace fx = bookmark_identity_fixture;
namespace fields = rx_flag_fixture;
void settle(int ms = 0) {
    if (ms) {
        QEventLoop l;
        QTimer::singleShot(ms, &l, &QEventLoop::quit);
        l.exec();
    }
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void key(QWidget *w, int k) {
    QKeyEvent d(QEvent::KeyPress, k, Qt::NoModifier), u(QEvent::KeyRelease, k, Qt::NoModifier);
    QApplication::sendEvent(w, &d);
    QApplication::sendEvent(w, &u);
    settle();
}
bool clickRow(MainWindow &w, QTableView *t, int row) {
    w.showWorkspaceView("trace");
    settle(30);
    if (!t->isVisible())
        return false;
    auto ix = t->model()->index(row, 0);
    if (!ix.isValid())
        return false;
    t->scrollTo(ix);
    settle();
    const auto r = t->visualRect(ix).intersected(t->viewport()->rect());
    if (!r.isValid())
        return false;
    const auto p = r.center();
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, QPointF(p), QPointF(t->viewport()->mapToGlobal(p)), Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(t->viewport(), &e);
    }
    settle();
    return w.selectedSeq() == ix.data(Qt::UserRole + 1).toULongLong();
}
struct Found {
    QString text, tip;
    bool captured{};
};
QVector<Found> searchActual(MainWindow &w, QAction *action, const QString &screens, const QString &stem) {
    QVector<Found> out;
    if (!action || !action->isEnabled())
        return out;
    QTimer poll, guard;
    poll.setInterval(16);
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
        auto *channel = d->findChild<QComboBox *>("archiveSearchChannel");
        auto *origin = d->findChild<QComboBox *>("archiveSearchOrigin");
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
        for (int i = 0; i < 5 && next->isEnabled(); ++i) {
            next->click();
            settle(20);
            const bool want = i == 1 || i == 3;
            out.push_back(
                {preview->toPlainText(), preview->toolTip(),
                 !want || screens.isEmpty() ||
                     d->grab().save(QDir(screens).filePath(stem + QString::number(i) + "-frame.png"))});
        }
        close->click();
    });
    poll.start();
    guard.start(7000);
    action->trigger();
    settle();
    poll.stop();
    guard.stop();
    return out;
}
QString declaredEsi(bool asc, const fields::Frame &f) {
    if (!f.fd)
        return QStringLiteral("—");
    if (!asc && f.esi < 0)
        return QStringLiteral("未声明（兼容0）");
    return f.esi > 0 ? QStringLiteral("1") : QStringLiteral("0");
}
} // namespace
int runRxFlagProvenanceAudit(MainWindow &w, const QString &screens) {
    QTemporaryDir tmp;
    QString reason;
    int checks = 0, tx = 0, receipts = 0;
    bool good = true;
    auto *hub = w.hub();
    QObject guard;
    QObject::connect(hub, &EventHub::physicalCanTxRequested, &guard, [&] { ++tx; });
    QObject::connect(hub, &EventHub::physicalCanTxReceipt, &guard, [&] { ++receipts; });
    const auto locked = [&] {
        return !hub->externalCanActive() && !hub->txArmed() && !hub->recording() && !hub->health().txDepth &&
               !hub->isMockRunning() && !tx && !receipts;
    };
    const auto check = [&](bool ok, const QString &message) {
        ++checks;
        good &= ok;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << checks << message << (ok ? QString() : reason);
        return ok;
    };
    if (!check(tmp.isValid() && w.deviceWorkspaceMode() && locked(),
               "native empty offline workbench; no transport"))
        return 1;
    const auto ascPath = tmp.filePath("flags.asc"), nativePath = tmp.filePath("flags.jsonl"),
               legacy = tmp.filePath("legacy.jsonl"), dbc = tmp.filePath("flags.dbc");
    if (!check(fx::put(ascPath, fields::asc()) && fx::put(nativePath, fields::native(false)) &&
                   fx::put(legacy, fields::native(true)) && fx::put(dbc, fields::dbc()),
               "valid independent fixtures: ESI omitted/explicit false/true, STD/EXT same number, 0/8/12/64 "
               "byte payloads"))
        return 1;
    auto *trace = w.findChild<QAction *>("workspaceViewAction_trace");
    auto *inspectCommand = w.findChild<QAction *>("workspaceViewAction_propertyDock");
    if (!check(trace && inspectCommand && w.txPanel()->loadDbc("CAN0", dbc, &reason),
               "native trace and inspector commands, valid two-format DBC"))
        return 1;
    trace->trigger();
    settle(30);
    auto *pane = w.findChild<QWidget *>("workspacePane_trace");
    auto *table = pane ? pane->findChild<QTableView *>("traceTable") : nullptr;
    auto *mode = pane ? pane->findChild<QComboBox *>("traceView") : nullptr;
    auto *rx = pane ? pane->findChild<TracePanel *>() : nullptr;
    if (!table || !mode || !rx)
        return 1;
    if (!screens.isEmpty())
        QDir().mkpath(screens);
    int fixture = 0;
    for (const auto &path : {ascPath, nativePath, legacy, ascPath}) {
        const bool external = path == ascPath;
        const auto original = fx::bytes(path);
        const auto stem = QString::number(++fixture);
        if (!check(w.openReplayAt(path, &reason) && w.bindWorkspaceView("trace", "replay:CAN0", &reason) &&
                       hub->snapshot().size() == fields::Count && locked(),
                   "open only authorized synthetic archived frames"))
            return 1;
        w.showWorkspaceView("trace");
        settle(50);
        mode->setCurrentIndex(0);
        settle();
        if (!check(table->model()->rowCount() == fields::Count &&
                       table->model()
                           ->headerData(6, Qt::Horizontal, Qt::ToolTipRole)
                           .toString()
                           .contains(QStringLiteral("按保留的字节长度规范换算")) &&
                       table->model()
                           ->headerData(7, Qt::Horizontal, Qt::ToolTipRole)
                           .toString()
                           .contains(QStringLiteral("实际保留的载荷字节数")),
                   "DLC tooltip is a derived code; not claimed measured raw nibble or payload bytes"))
            return 1;
        const auto rows = hub->snapshot();
        for (int i = 0; i < fields::Count; ++i) {
            const auto &f = fields::Frames[i];
            const auto &e = rows[i];
            const auto rowTip = table->model()->index(i, 5).data(Qt::ToolTipRole).toString();
            const auto esi = declaredEsi(external, f);
            if (!check(e.archivedEsiDeclared == (f.fd && (external || f.esi >= 0)) &&
                           e.can.esi == (f.esi > 0) && e.can.brs == f.brs && e.can.extended == f.extended &&
                           e.can.fd == f.fd && e.can.data == fields::payload(f),
                       "read-only presence separate from existing raw numeric flags and bytes"))
                return 1;
            if (!check(
                    table->model()->index(i, 3).data().toString() == "0x321" &&
                        table->model()->index(i, 4).data().toString() ==
                            QStringLiteral("%1 / %2").arg(f.fd ? "FD" : "CAN", f.extended ? "EXT" : "STD") &&
                        table->model()->index(i, 5).data().toString() ==
                            (f.fd ? (f.brs ? QStringLiteral("ON") : QStringLiteral("OFF"))
                                  : QStringLiteral("—")) &&
                        table->model()->index(i, 6).data().toInt() == dlcForLen(f.length) &&
                        table->model()->index(i, 7).data().toInt() == f.length &&
                        (f.fd ? rowTip.contains("ESI=" + esi)
                              : rowTip.contains(QStringLiteral("BRS/ESI 不适用"))),
                    "actual row ID, format, BRS, code/bytes and explicit vs absent ESI"))
                return 1;
            if (!check(clickRow(w, table, i), "select exact original row via Trace"))
                return 1;
            inspectCommand->trigger();
            settle();
            w.showWorkspaceView("propertyDock");
            settle(50);
            auto *ins = w.findChild<QTextBrowser *>("eventInspector");
            const auto it = ins ? ins->toPlainText() : QString();
            if (!check(it.contains(QStringLiteral("字节长度 / DLC 代码（换算） / BRS / ESI")) &&
                           it.contains(QStringLiteral("%1 B / %2 / %3 / %4")
                                           .arg(f.length)
                                           .arg(dlcForLen(f.length))
                                           .arg(f.fd ? (f.brs ? "ON" : "OFF") : QStringLiteral("—"), esi)) &&
                           locked(),
                       "actual Inspector retains numeric code/bytes, labels nonapplicable/unknown instead of "
                       "false")) {
                qInfo().noquote() << it;
                return 1;
            }
            if (i < 4) {
                if (!clickRow(w, table, i))
                    return 1;
                key(table, Qt::Key_Return);
                auto *d = w.findChild<QDialog *>("traceSignalDialog");
                auto *bytes = d ? d->findChild<QLabel *>("traceSignalBytes") : nullptr;
                auto *df = d ? d->findChild<QTableWidget *>("traceSignalFields") : nullptr;
                if (!check(d && bytes &&
                               bytes->toolTip().contains(
                                   QStringLiteral("DLC 代码 %1（由长度换算）").arg(dlcForLen(f.length))) &&
                               bytes->toolTip().contains(QStringLiteral("ESI ") + esi),
                           "native DBC exact-frame dialog exposes the same original flag evidence in raw "
                           "tooltip"))
                    return 1;
                if (i < 2 &&
                    !check(df && df->rowCount() == 1 && df->item(0, 1)->text() == (i == 0 ? "1" : "30"),
                           "distinct STD/EXT DBC definitions on same numeric ID remain correct"))
                    return 1;
                d->reject();
                settle(50);
            }
        }
        // The latest FD STD frame omits ESI in JSONL; explicit low/high history
        // must keep the same group count rather than becoming extra groups.
        w.showWorkspaceView("trace");
        settle();
        mode->setCurrentIndex(1);
        settle();
        bool groupOk = false;
        for (int i = 0; i < table->model()->rowCount(); ++i) {
            if (table->model()->index(i, 4).data().toString() != "FD / STD")
                continue;
            groupOk = table->model()->index(i, 9).data().toULongLong() == 4 &&
                      table->model()->index(i, 10).data().toULongLong() == 7 &&
                      table->model()->index(i, 6).data().toInt() == 8 &&
                      table->model()
                          ->index(i, 5)
                          .data(Qt::ToolTipRole)
                          .toString()
                          .contains("ESI=" + declaredEsi(external, fields::Frames[6])) &&
                      table->model()
                          ->index(i, 5)
                          .data(Qt::ToolTipRole)
                          .toString()
                          .contains(QStringLiteral("最近代表帧"));
        }
        if (!check(table->model()->rowCount() == 4 && groupOk,
                   "fixed ID separates Classic/FD and STD/EXT, not unknown vs explicit ESI; flags are latest "
                   "representative"))
            return 1;
        // Re-read from the bounded index, then restore end position.
        if (!check(w.seekReplayAt(3000000LL, &reason) && hub->snapshot().last().seq == 4 &&
                       hub->snapshot().last().archivedEsiDeclared &&
                       hub->snapshot().last().can.esi == false && w.seekReplayAt(2000000LL, &reason) &&
                       hub->snapshot().last().seq == 3 &&
                       hub->snapshot().last().archivedEsiDeclared == external &&
                       w.seekReplayAt(hub->replayDurationNs(), &reason) && locked(),
                   "seek and block re-read preserve actual false vs missing ESI presence"))
            return 1;
        mode->setCurrentIndex(0);
        settle();
        const auto cursor = hub->replayCursorIndex(), seq = w.selectedSeq();
        const auto found = searchActual(w, w.findChild<QAction *>("archiveCanSearchAction"), screens, stem);
        if (!check(found.size() == 5 && found[0].tip.contains(QStringLiteral("BRS/ESI 不适用")) &&
                       found[1].text.contains(QStringLiteral("ESI ") +
                                              (external ? QStringLiteral("0") : QStringLiteral("未声明"))) &&
                       found[2].text.contains("ESI 0") && found[3].text.contains("ESI 1") &&
                       found[4].text.contains(QStringLiteral("ESI ") +
                                              (external ? QStringLiteral("0") : QStringLiteral("未声明"))) &&
                       found[1].captured && found[3].captured && hub->replayCursorIndex() == cursor &&
                       w.selectedSeq() == seq && locked(),
                   "actual whole-archive previews distinguish absent/false/true, no seek or TX"))
            return 1;
        const auto v = tmp.filePath(stem + "-view.csv"), a = tmp.filePath(stem + "-all.csv");
        if (!check(rx->exportVisibleCsv(v, &reason) && hub->exportCsv(a, &reason),
                   "original CSV output contracts still available"))
            return 1;
        const auto view = fx::bytes(v).split('\n'), all = fx::bytes(a).split('\n');
        if (!check(view.size() == fields::Count + 2 && all.size() == fields::Count + 2 &&
                       view.first().contains("brs,dlc,len,hex,note,dbc_name,esi") &&
                       all.first().contains("brs,len,hex,note,tx_owner,esi") &&
                       view[3].trimmed().endsWith(",0") && view[4].trimmed().endsWith(",0") &&
                       view[5].trimmed().endsWith(",1") && all[3].trimmed().endsWith(",0,0") &&
                       all[4].trimmed().endsWith(",0,0") && all[5].trimmed().endsWith(",0,1") &&
                       fx::bytes(path) == original,
                   "CSV unchanged compatible numerical ESI columns, no source mutation; absence is UI "
                   "evidence only"))
            return 1;
    }
    hub->leaveReplay();
    settle();
    if (!check(locked() && !hub->replayMode(), "all synthetic archived tests, no actual send or receipt"))
        return 1;
    qInfo() << "RX flag provenance" << checks << (good ? "PASS" : "FAIL");
    return good ? 0 : 1;
}
} // namespace rd
