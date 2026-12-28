// SPDX-License-Identifier: MIT
#include "app/asc_import_audit.h"
#include "app/mainwindow.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include <QCheckBox>
#include <QKeyEvent>
#include <QTableWidget>
#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
namespace rd {
namespace {
void settle(int ms = 40) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
bool put(const QString &path, const QByteArray &v) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(v) == v.size();
}
QByteArray bytes(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
struct NativeOpen {
    QString path, shots;
    bool cancel = false, wantFailure = false, picker = false, filter = false, confirmed = false,
         mapped = false, warn = false, bad = false, shot = false;
    bool run(QAction *action) {
        QElapsedTimer clock;
        clock.start();
        QTimer poll;
        poll.setInterval(20);
        QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (clock.elapsed() > 7000) {
                bad = true;
                if (dialog)
                    dialog->reject();
                return;
            }
            if (auto *p = qobject_cast<QFileDialog *>(dialog)) {
                if (picker)
                    return;
                picker = true;
                filter = p->nameFilters().join(" ").contains("*.asc");
                auto *file = p->findChild<QLineEdit *>("fileNameEdit");
                auto *box = p->findChild<QDialogButtonBox *>();
                auto *open = box ? box->button(QDialogButtonBox::Open) : nullptr;
                if (!file || !open) {
                    bad = true;
                    p->reject();
                    return;
                }
                p->selectFile(path);
                file->setText(path);
                QTimer::singleShot(65, p, [&, open, p] {
                    if (open->isEnabled())
                        open->click();
                    else {
                        bad = true;
                        p->reject();
                    }
                });
                return;
            }
            if (auto *m = qobject_cast<QMessageBox *>(dialog)) {
                if (m->objectName() == "ascOpenConfirm") {
                    if (confirmed)
                        return;
                    confirmed = true;
                    const auto notice = m->text() + m->informativeText();
                    mapped = notice.contains(QStringLiteral("1 → CAN0")) &&
                             notice.contains(QStringLiteral("2 → CAN1")) &&
                             notice.contains(QStringLiteral("不是墙钟")) &&
                             notice.contains(QStringLiteral("绝不向总线发送"));
                    if (!shots.isEmpty())
                        shot = m->grab().save(QDir(shots).filePath("asc-open-confirmation.png"));
                    if (cancel)
                        m->reject();
                    else if (auto *button = m->findChild<QPushButton *>("ascConfirmOpen"))
                        button->click();
                    else {
                        bad = true;
                        m->reject();
                    }
                    return;
                }
                if (wantFailure && m->text().contains(QStringLiteral("第 3 行"))) {
                    warn = true;
                    m->accept();
                    return;
                }
                bad = true;
                m->reject();
            }
        });
        poll.start();
        action->trigger();
        poll.stop();
        return !bad && picker && filter && confirmed && mapped && wantFailure == warn &&
               (!shots.size() || shot);
    }
};
} // namespace
int runAscImportAudit(MainWindow &w, const QString &shots) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    QTemporaryDir dir;
    QString err;
    int n = 0;
    bool all = true;
    auto check = [&](bool v, const QString &name) {
        ++n;
        all &= v;
        qInfo().noquote() << (v ? "PASS" : "FAIL") << name;
        return v;
    };
    auto *h = w.hub();
    int tx = 0;
    QObject lifetime;
    QObject::connect(h, &EventHub::physicalCanTxRequested, &lifetime, [&] { ++tx; });
    const auto locked = [&] {
        return !h->isMockRunning() && !h->mockAllowed() && !h->txArmed() && !h->externalCanActive() &&
               !h->recording() && !h->health().txDepth && !tx;
    };
    auto *replay = w.findChild<QAction *>("workspaceReplayAction");
    const auto path = dir.filePath("synthetic.asc"), bad = dir.filePath("unsupported.asc");
    const QByteArray head = "base hex timestamps absolute\n";
    const QByteArray input = head + "123.123456789 1 123 Rx d 2 01 02\n123.123456789 2 123x Tx d 1 FF\n"
                                    "123.123456799 CANFD 1 Rx 321 1 0 2 2 AA BB 0 0 3000 0 0 0 0 0\n";
    if (!check(dir.isValid() && put(path, input) &&
                   put(bad, head + "0.0 1 123 Rx d 1 00\n0.1 3 123 Rx d 0\n") &&
                   (shots.isEmpty() || QDir().mkpath(shots)) && replay && replay->isEnabled() && locked() &&
                   !h->replayMode(),
               "actual idle workspace and synthetic temporary ASC files"))
        return 1;
    NativeOpen cancel;
    cancel.path = path;
    cancel.cancel = true;
    if (!check(cancel.run(replay) && !h->replayMode() && h->snapshot().isEmpty() && locked(),
               "actual file chooser lists ASC; cancelling mapped-channel notice leaves empty safe scene"))
        return 1;
    NativeOpen invalid;
    invalid.path = bad;
    invalid.wantFailure = true;
    if (!check(invalid.run(replay) && !h->replayMode() && h->snapshot().isEmpty() && locked(),
               "unsupported channel displays original line 3 and no partial history"))
        return 1;
    NativeOpen accepted;
    accepted.path = path;
    accepted.shots = shots;
    if (!check(accepted.run(replay) && h->replayMode() && h->replayCanMode() == "imported-asc" &&
                   h->snapshot().size() == 3 && locked(),
               "confirmed native opening enters ASC-only immutable replay"))
        return 1;
    auto *banner = w.findChild<QLabel *>("simulationBanner");
    check(banner && (banner->text() + banner->toolTip()).contains(QStringLiteral("文件时标")) &&
              (banner->text() + banner->toolTip()).contains(QStringLiteral("1→CAN0")) &&
              h->replayDurationNs() == 10 && h->replayStartNs() == 123123456789LL,
          "workbench identifies original channels, external time, and exact 10ns interval");
    const auto dbg = h->snapshot();
    check(dbg[1].tx && dbg[1].sourceKey == "asc/ch2/tx" && dbg[1].can.extended &&
              dbg[0].captureMonoNs == -1 && dbg[2].deviceTimestampNs == -1,
          "historical TX remains passive; device and capture clocks unknown");
    if (!check(w.bindWorkspaceView("trace", "replay:CAN0", &err),
               "real CAN receive tab bound to imported CAN0"))
        return 1;
    w.showWorkspaceView("trace");
    auto *pane = w.findChild<QWidget *>("workspacePane_trace");
    auto *table = pane ? pane->findChild<QTableView *>("traceTable") : nullptr;
    settle(100);
    if (!check(table && table->model()->rowCount() == 2 &&
                   table->model()->index(0, 0).data().toString() == "123.123456789" &&
                   table->model()->index(1, 0).data().toString() == "123.123456799" &&
                   table->model()->headerData(15, Qt::Horizontal).toString().startsWith("ASC") &&
                   table->model()->headerData(0, Qt::Horizontal).toString().contains("ASC") &&
                   table->model()
                       ->index(0, 0)
                       .data(Qt::ToolTipRole)
                       .toString()
                       .contains(QStringLiteral("原通道 1")) &&
                   !table->model()
                        ->index(0, 0)
                        .data(Qt::ToolTipRole)
                        .toString()
                        .contains(QStringLiteral("PC 到达时间")),
               "bound reader shows actual logged frames and labels ASC, not PC time"))
        return 1;
    auto *rx = pane->findChild<TracePanel *>();
    const auto csv = dir.filePath("visible.csv");
    check(rx && rx->exportVisibleCsv(csv, &err) && bytes(csv).startsWith("seq,asc_time_ns,") &&
              bytes(csv).contains("123123456789,-1,-1,") && !bytes(csv).contains("asc/ch2/tx"),
          "reader CSV preserves exact file time and unknown raw clocks without leaking the other source");
    const auto project = dir.filePath("asc.rdp");
    check(w.saveProject(project, &err) && bytes(project).contains("synthetic.asc") && bytes(path) == input,
          "saving project preserves original referenced ASC and exact bytes");
    if (!shots.isEmpty()) {
        auto *focus = w.findChild<QAction *>("workspaceFocusAction");
        if (focus && focus->isEnabled())
            focus->trigger();
        settle(100);
        check(w.grab().save(QDir(shots).filePath("asc-readonly-workbench.png")),
              "capture native read-only ASC workspace with true imported samples");
    }
    const auto dbc = dir.filePath("synthetic.dbc");
    if (!check(put(dbc, "BO_ 291 FileFrame: 2 Bench\n SG_ Example : 0|8@1+ (2,1) [0|511] \"u\" Bench\n") &&
                   w.txPanel()->loadDbc("CAN0", dbc, &err),
               "load a known synthetic DBC only on the imported CAN0 channel"))
        return 1;
    const auto first = table->model()->index(0, 0);
    table->setCurrentIndex(first);
    table->setFocus();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(table, &enter);
    settle();
    auto *dialog = w.findChild<QDialog *>("traceSignalDialog");
    if (!check(dialog && dialog->isVisible(), "real row keyboard opens ASC frame's DBC preview"))
        return 1;
    auto *fields = dialog->findChild<QTableWidget *>("traceSignalFields");
    auto *ack = dialog->findChild<QCheckBox *>("traceSignalCurrentDefinition");
    auto *plot = dialog->findChild<QPushButton *>("traceSignalPlot");
    auto *src = dialog->findChild<QLabel *>("traceSignalSource");
    if (!check(fields && fields->rowCount() == 1 && fields->item(0, 1)->text() == "3" && src &&
                   src->toolTip().contains(QStringLiteral("ASC 文件时间 123123456789 ns")) && ack &&
                   ack->isVisible() && plot && !plot->isEnabled(),
               "ASC row decodes exact original bytes/time; external starting DBC unknown until confirmed"))
        return 1;
    ack->setChecked(true);
    plot->click();
    settle();
    auto *scope = w.findChild<SignalScope *>();
    const auto plotted = dir.filePath("scope.csv");
    check(scope && scope->seriesCount() == 1 && w.workspaceViewVisible("scope") && w.selectedSeq() == 1 &&
              scope->exportCsv(plotted, &err) && bytes(plotted).contains("seq,asc_time_ns,epoch") &&
              bytes(plotted).contains("123123456789,0,\"asc/ch1/rx\"") && locked(),
          "existing scope retains exact ASC provenance and externally labelled time in CSV with TX still "
          "locked");
    if (!check(w.seekReplayAt(0, &err) && h->snapshot().size() == 2 && h->replayPositionNs() == 0 &&
                   h->snapshot().last().seq == 2 && locked(),
               "seeking to zero preserves both equal-time records and a historical TX without transmission"))
        return 1;
    replay->trigger();
    settle();
    check(!h->replayMode() && locked() && bytes(path) == input && w.openProject(project, &err) &&
              !h->replayMode() && locked(),
          "reopening saved project registers reference only; no automatic playback, device or TX");
    qInfo() << "ASC IMPORT GUI" << n << (all ? "ALL PASS" : "FAIL");
    return all ? 0 : 1;
}
} // namespace rd
