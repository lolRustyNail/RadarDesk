// SPDX-License-Identifier: MIT
#include "app/replay_health_ui_audit.h"
#include "app/mainwindow.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QDir>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QMap>
#include <QPushButton>
#include <QTextBrowser>
#include <QScrollBar>
#include <QTextCursor>
#include <QTimer>
#include <QTemporaryDir>
#include <optional>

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
// Use the visible save control and verify the accepted path (including on Windows
// while the directory model is loading). No direct call to the exporter here.
bool saveFromWorkbench(MainWindow &w, QAction *action, const QString &path, bool cancel = false) {
    if (!action || !action->isEnabled()) return false;
    bool connected = false, accepted = false, rejected = false, warning = false;
    QTimer poll;
    QElapsedTimer elapsed, stable;
    elapsed.start();
    poll.setInterval(15);
    const auto same = [&](const QString &name) {
        return QFileInfo(name).absoluteFilePath() == QFileInfo(path).absoluteFilePath();
    };
    QObject::connect(&poll, &QTimer::timeout, &w, [&] {
        if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            warning = true; m->reject(); return;
        }
        auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!d) return;
        if (elapsed.elapsed() > 5000) { d->reject(); return; }
        if (!connected) {
            connected = true;
            QObject::connect(d, &QDialog::rejected, &poll, [&] { rejected = true; });
            QObject::connect(d, &QDialog::accepted, &poll, [&,d] {
                const auto files = d->selectedFiles();
                accepted = files.size() == 1 && same(files.first());
            });
        }
        auto *edit = d->findChild<QLineEdit *>("fileNameEdit");
        auto *box = d->findChild<QDialogButtonBox *>();
        auto *save = box ? box->button(cancel ? QDialogButtonBox::Cancel : QDialogButtonBox::Save) : nullptr;
        if (!edit || !save) return;
        const auto files = d->selectedFiles();
        if (files.size() != 1 || !same(files.first())) {
            stable.invalidate(); edit->setFocus(); edit->selectAll();
            QKeyEvent key(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier,QDir::toNativeSeparators(path));
            QApplication::sendEvent(edit, &key); return;
        }
        if (!stable.isValid()) { stable.start(); return; }
        if (stable.elapsed() >= 100 && save->isEnabled()) { stable.restart(); save->click(); }
    });
    poll.start();
    action->trigger();
    while (!QFileInfo::exists(path) && !warning && accepted && elapsed.elapsed() < 5000)
        settle(15);
    poll.stop();
    return cancel ? connected && rejected && !accepted && !warning && !QFileInfo::exists(path)
                  : accepted && !warning && QFileInfo(path).isFile();
}
using Count = std::optional<quint64>;
struct Case {
    QString name, path;
    int schema;
    Count ingress, display, record, zlg;
    bool physical = false, recovered = false;
};
struct Native {
    QByteArray incomplete, complete;
};
Native native(const Case &c) {
    const auto header = fx::line({{"type", "radardesk"},
                                  {"schema", 2},
                                  {"source", c.physical ? "mixed" : "mock"},
                                  {"canMode", c.physical ? "physical-rx" : "mock"}});
    QByteArray events;
    for (int i = 0; i < 3; ++i) {
        const QString seq = QString::number(i + 1), ns = QString::number(1000000000LL + i * 100000000LL);
        events += fx::line({{"type", "event"},
                            {"seq", seq},
                            {"monoNs", ns},
                            {"captureMonoNs", ns},
                            {"deviceTimestampNs", "-1"},
                            {"channel", "CAN0"},
                            {"sourceKey", c.physical ? "physical/CAN0/rx" : "synthetic/health/rx"},
                            {"sourceSeq", seq},
                            {"epoch", "1"},
                            {"txOwner", "0"},
                            {"serial", false},
                            {"tx", false},
                            {"data64", "ABEi"},
                            {"id", 0x321},
                            {"fd", false},
                            {"extended", false},
                            {"brs", false},
                            {"note", "OFFLINE SYNTHETIC HEALTH FIXTURE, no hardware"}});
    }
    QJsonObject footer{{"type", "footer"},
                       {"count", "3"},
                       {"dropped", QString::number(c.record.value_or(0))},
                       {"sha256", QString::fromLatin1(
                                      QCryptographicHash::hash(events, QCryptographicHash::Sha256).toHex())}};
    if (c.ingress)
        footer["ingressDropped"] = QString::number(*c.ingress);
    if (c.display)
        footer["displayDropped"] = QString::number(*c.display);
    if (c.zlg)
        footer["externalCanDropped"] = QString::number(*c.zlg);
    return {header + events, header + events + fx::line(footer)};
}
QString count(const Count &n) {
    return n ? QString::number(*n) : QStringLiteral("未知");
}
QString compact(const Case &c) {
    if (!c.ingress && !c.display && !c.record)
        return QStringLiteral("未知");
    const auto n = [](const Count &v) { return v ? QString::number(*v) : QStringLiteral("—"); };
    return QStringLiteral("%1 / %2 / %3").arg(n(c.ingress), n(c.display), n(c.record));
}
bool row(const QString &view, const QString &label, const Count &n) {
    return view.contains(label + "\n" + count(n) + "\n");
}
} // namespace
int runReplayHealthUiAudit(MainWindow &w, const QString &screens) {
    QTemporaryDir tmp;
    QString reason;
    int checks = 0, physicalRequests = 0, receipts = 0;
    bool all = true;
    const auto check = [&](bool pass, const QString &message) {
        qInfo().noquote() << (pass ? "PASS" : "FAIL") << ++checks << message << (pass ? QString() : reason);
        all &= pass;
        return pass;
    };
    auto *hub = w.hub();
    QObject guard;
    QObject::connect(hub, &EventHub::physicalCanTxRequested, &guard, [&] { ++physicalRequests; });
    QObject::connect(hub, &EventHub::physicalCanTxReceipt, &guard, [&] { ++receipts; });
    const auto locked = [&] {
        return !hub->externalCanActive() && !hub->txArmed() && !hub->recording() && !hub->isMockRunning() &&
               !hub->health().txDepth && !physicalRequests && !receipts;
    };
    if (!check(tmp.isValid() && w.deviceWorkspaceMode() && locked() && !hub->replayMode() &&
                   !hub->replayDeclaredLosses().archiveAvailable,
               "ordinary empty workbench, no hardware or declared archive fields"))
        return 1;
    const QVector<Case> cases{
        {"asc", tmp.filePath("source.asc"), 0, {}, {}, {}, {}, false, false},
        {"schema1", tmp.filePath("old.jsonl"), 1, {}, {}, {}, {}, false, false},
        {"partial-footer", tmp.filePath("partial.jsonl"), 2, {}, {}, quint64(3), {}, false, false},
        {"declared-zero",
         tmp.filePath("zero.jsonl"),
         2,
         quint64(0),
         quint64(0),
         quint64(0),
         {},
         false,
         false},
        {"declared-nonzero",
         tmp.filePath("nonzero.jsonl"),
         2,
         quint64(11),
         quint64(13),
         quint64(7),
         {},
         false,
         false},
        {"missing-zlg-field",
         tmp.filePath("physical-unknown.jsonl"),
         2,
         quint64(8),
         quint64(4),
         quint64(2),
         {},
         true,
         false},
        {"known-zlg-field", tmp.filePath("physical-declared.jsonl"), 2, quint64(8), quint64(4), quint64(2),
         quint64(3), true, false},
        {"recovered-prefix", tmp.filePath("derived.jsonl"), 2, {}, {}, quint64(0), {}, false, true}};
    if (!check(fx::put(cases[0].path, "base hex timestamps absolute\n123.123456789 1 321 Rx d 2 AA "
                                      "05\n123.223456789 1 321 Tx d 2 FF 07\n") &&
                   archive_find_fixture::writeLegacy(cases[1].path, false),
               "authored external ASC and legacy JSONL, no source footer declarations"))
        return 1;
    for (int i = 2; i < 7; ++i)
        if (!check(fx::put(cases[i].path, native(cases[i]).complete),
                   "valid independent synthetic schema2 declaration case: " + cases[i].name))
            return 1;
    const auto interrupted = tmp.filePath("interrupted-fixture.jsonl");
    const auto interruptedBytes = native(cases.last()).incomplete;
    if (!check(fx::put(interrupted, interruptedBytes) &&
                   EventHub::recoverPrefix(interrupted, cases.last().path, nullptr, &reason) &&
                   fx::bytes(interrupted) == interruptedBytes,
               "actual prefix recovery creates independent derived file; original absent loss metadata "
               "unchanged"))
        return 1;
    QMap<QString, QByteArray> originalHashes;
    for (const auto &c : cases)
        originalHashes[c.path] = fx::sha(c.path);
    auto *healthAction = w.findChild<QAction *>("workspaceViewAction_healthDock");
    auto *healthView = w.findChild<QTextBrowser *>("pipelineHealth");
    auto *bottom = w.findChild<QLabel *>("pipelineStatusText");
    auto *mockRow = w.findChild<QWidget *>("mockHealthRateRow");
    auto *apply = w.findChild<QPushButton *>("applyMockRate");
    if (!check(healthAction && healthView && bottom && mockRow && apply,
               "normal Health dock and pipeline status controls exist"))
        return 1;
    if (!screens.isEmpty())
        QDir().mkpath(screens);
    healthAction->trigger();
    settle(650);
    if (!check(!mockRow->isVisible() && !apply->isEnabled() &&
                   healthView->toPlainText().contains(QStringLiteral("当前无实时 CAN")),
               "normal idle project does not offer synthetic-rate controls"))
        return 1;
    for (const auto &c : cases) {
        if (!check(w.openReplayAt(c.path, &reason) && hub->replayArchiveSchema() == c.schema && locked(),
                   "open verified synthetic archive: " + c.name))
            return 1;
        auto loss = hub->replayDeclaredLosses();
        if (!check(loss.archiveAvailable && loss.recoveredPrefix == c.recovered &&
                       loss.ingress == c.ingress && loss.display == c.display && loss.record == c.record &&
                       loss.externalCan == c.zlg,
                   "read only actual footer declarations; missing never numeric zero"))
            return 1;
        const auto numeric = hub->health();
        if (!check(numeric.ingressDropped == c.ingress.value_or(0) &&
                       numeric.displayDropped == c.display.value_or(0) &&
                       numeric.recordDropped == c.record.value_or(0) &&
                       numeric.externalCanDropped == c.zlg.value_or(0),
                   "existing compatibility HealthStats values untouched"))
            return 1;
        w.showWorkspaceView("healthDock");
        settle(650);
        auto text = healthView->toPlainText();
        const auto status = bottom->toolTip();
        const auto origin = c.schema == 0   ? QStringLiteral("外部 ASC")
                            : c.schema == 1 ? QStringLiteral("旧 JSONL schema1")
                            : c.recovered   ? QStringLiteral("派生文件声明")
                                            : QStringLiteral("原档声明丢弃");
        if (!check(healthView->isVisible() && !mockRow->isVisible() && !apply->isEnabled() &&
                       text.contains(QStringLiteral("回放健康 · 只读")) && text.contains(origin) &&
                       !text.contains(QStringLiteral("Mock 目标")) &&
                       !text.contains(QStringLiteral("主机近期开收")) &&
                       text.contains(QStringLiteral("当前回放缓存（非源端采集）")) &&
                       text.contains(QStringLiteral("含定位重建")) &&
                       text.contains(QStringLiteral("禁止发送")) && locked(),
                   "actual Health UI separates declared archive origin from current replay cache, no Mock "
                   "claim"))
            return 1;
        if (!check(row(text, QStringLiteral("声明入口丢弃"), c.ingress) &&
                       row(text, QStringLiteral("声明显示丢弃"), c.display) &&
                       row(text, QStringLiteral("声明记录丢弃"), c.record) &&
                       (!c.physical ? !text.contains(QStringLiteral("声明 ZLG 软件丢弃"))
                                    : row(text, QStringLiteral("声明 ZLG 软件丢弃（入口子集）"), c.zlg)),
                   "Health displays optional counts exactly, including declared zero/nonzero, and "
                   "physical-source subset only when applicable")) {
            qInfo().noquote() << text;
            return 1;
        }
        if (!check(bottom->text().contains(QStringLiteral("回放前缀")) && status.contains(origin) &&
                       status.contains(QStringLiteral("入口丢弃 ") + count(c.ingress)) &&
                       status.contains(QStringLiteral("显示丢弃 ") + count(c.display)) &&
                       status.contains(QStringLiteral("记录丢弃 ") + count(c.record)) &&
                       status.contains(QStringLiteral("未知不是零")) &&
                       status.contains(QStringLiteral("当前回放历史裁剪")) &&
                       (!c.physical ||
                        status.contains(QStringLiteral("ZLG 软件丢弃（入口子集）") + count(c.zlg))),
                   "bottom tooltip uses same optional declarations, separate cache, no false source zero"))
            return 1;
        if (c.schema == 0 || c.recovered || c.name == "declared-nonzero") {
            auto *focus = w.findChild<QAction *>("workspaceFocusAction");
            bool enlarged = false;
            if (!screens.isEmpty() && focus && focus->isEnabled()) {
                focus->trigger();
                settle(60);
                enlarged = true;
            }
            if (!check(screens.isEmpty() ||
                           healthView->grab().save(QDir(screens).filePath(c.name + "-health.png")),
                       "native Health capture of actual visible fields"))
                return 1;
            if (!screens.isEmpty()) {
                const auto position = healthView->document()->find(QStringLiteral("声明入口丢弃"));
                if (!position.isNull()) {
                    auto cursor = position;
                    cursor.clearSelection();
                    healthView->setTextCursor(cursor);
                    healthView->ensureCursorVisible();
                    settle(40);
                    if (!check(healthView->grab().save(QDir(screens).filePath(c.name + "-declarations.png")),
                               "native source declaration rows reachable by scroll"))
                        return 1;
                    healthView->verticalScrollBar()->setValue(0);
                }
            }
            if (enlarged) {
                focus->trigger();
                settle(40);
            }
        }
        w.showStats();
        settle(650);
        auto *metric = w.findChild<QLabel *>("channelStatsLossValue");
        auto *detail = w.findChild<QLabel *>("channelStatsLossDetail");
        if (!check(metric && detail && metric->text() == compact(c) && detail->text().contains(origin) &&
                       detail->text().contains(QStringLiteral("未知不是零")) &&
                       detail->text().contains(QStringLiteral("当前回放历史裁剪")),
                   "actual measurement-statistics page agrees with Health on optional source losses"))
            return 1;
        const auto original = hub->replayDeclaredLosses();
        if (!check(w.seekReplayAt(0, &reason) && hub->replayDeclaredLosses().ingress == original.ingress &&
                       hub->replayDeclaredLosses().display == original.display &&
                       hub->replayDeclaredLosses().record == original.record && locked(),
                   "seeking changes current cache/position only, declarations remain invariant"))
            return 1;
        if (!check(fx::sha(c.path) == originalHashes[c.path],
                   "archive unchanged after real Health, stats and seek"))
            return 1;
    }
    QAction *exportAction = nullptr;
    for (auto *a : w.findChildren<QAction *>())
        if (a->shortcut() == QKeySequence("Ctrl+Shift+F")) { exportAction = a; break; }
    // Follow two generations through the actual UI: the new writer's zero must
    // never replace original loss, nor turn an old/recovered unknown into zero.
    for (const int ix : {1, 4, 6, 7}) {
        const auto &c = cases[ix];
        auto previous = c.path;
        for (int generation = 1; generation <= 2; ++generation) {
            const auto path = tmp.filePath(c.name + "-window-" + QString::number(generation) + ".jsonl");
            const auto before = fx::sha(previous);
            if (!check(w.openReplayAt(previous, &reason) && w.seekReplayAt(0, &reason) &&
                           saveFromWorkbench(w, exportAction, path) && w.openReplayAt(path, &reason),
                       c.name + ": normal export menu, verified picker and read-only reopen generation " +
                           QString::number(generation))) return 1;
            const auto source = hub->replaySourceSessionLosses();
            const auto record = c.recovered ? Count() : c.record;
            w.showWorkspaceView("healthDock"); settle(650);
            const auto health = healthView->toPlainText();
            if (!check(locked() && source.faultWindow && source.ingress == c.ingress &&
                           source.display == c.display && source.record == record && source.externalCan == c.zlg &&
                           hub->replayDeclaredLosses().record == Count(0) && fx::sha(previous) == before &&
                           fx::sha(c.path) == originalHashes[c.path] &&
                           hub->replayConfig()["sourceSha256"].toString() == QString::fromLatin1(before.toHex()) &&
                           health.contains(QStringLiteral("来源会话丢弃")) &&
                           row(health,QStringLiteral("声明记录丢弃"),record) &&
                           row(health,QStringLiteral("本次片段写入丢弃"),Count(0)) &&
                           bottom->toolTip().contains(QStringLiteral("来源会话丢弃")),
                       "derived writer zero kept separate from exact source / unknown on Health and status")) return 1;
            w.showStats(); settle(650);
            auto *metric = w.findChild<QLabel *>("channelStatsLossValue");
            auto copy = c; copy.record = record;
            if (!check(metric && metric->text() == compact(copy),
                       "measurement statistics match the same original source evidence")) return 1;
            if (ix == 4 && generation == 2 && !screens.isEmpty()) {
                w.showWorkspaceView("healthDock"); settle(80);
                if (!check(w.grab().save(QDir(screens).filePath("fault-window-two-generations.png")),
                           "real workbench capture of a twice-exported session")) return 1;
                auto cursor = healthView->document()->find(QStringLiteral("本次片段写入丢弃"));
                if (!cursor.isNull()) {
                    cursor.clearSelection(); healthView->setTextCursor(cursor);
                    healthView->ensureCursorVisible(); settle(45);
                }
                if (!check(!cursor.isNull() &&
                               healthView->grab().save(QDir(screens).filePath("fault-window-source-vs-writer.png")),
                           "capture the original record loss and derived writer loss together")) return 1;
            }
            previous = path;
        }
    }
    const auto abandoned = tmp.filePath("operator-cancelled-fault-window.jsonl");
    if (!check(w.openReplayAt(cases[4].path, &reason) && w.seekReplayAt(0, &reason) &&
                   saveFromWorkbench(w, exportAction, abandoned, true) && !QFileInfo::exists(abandoned) &&
                   QDir(tmp.path()).entryList({".radardesk-fault-*.part"}, QDir::Files | QDir::Hidden).isEmpty() &&
                   fx::sha(cases[4].path) == originalHashes[cases[4].path] && locked(),
               "actual menu and file-picker cancellation: no partial destination, residue or source change")) return 1;
    // Use the actual native writer as an independent control: real declarations
    // of zero must remain zero rather than being confused with absent fields.
    const auto written = tmp.filePath("actual-synthetic-writer.jsonl");
    EventHub writer;
    if (!check(writer.startRecording(written, &reason) && !writer.finishedRecordingSha256(written).size(),
               "actual synthetic writer starts, no hardware and no finalized archive identity"))
        return 1;
    for (int n = 0; n < 5; ++n) {
        RawEvent event;
        event.channel = "CAN0";
        event.can.id = 0x321;
        event.can.data = QByteArray(2, char(n));
        writer.injectMock(event);
    }
    writer.stopRecording();
    const auto writtenHash = fx::sha(written);
    if (!check(!writtenHash.isEmpty() && w.openReplayAt(written, &reason) &&
                   hub->replayDeclaredLosses().ingress == Count(0) &&
                   hub->replayDeclaredLosses().display == Count(0) &&
                   hub->replayDeclaredLosses().record == Count(0) &&
                   !hub->replayDeclaredLosses().externalCan && locked(),
               "actual writer's finalized optional zero declarations are present and exact on replay"))
        return 1;
    w.showWorkspaceView("healthDock");
    settle(650);
    if (!check(row(healthView->toPlainText(), QStringLiteral("声明入口丢弃"), Count(0)) &&
                   row(healthView->toPlainText(), QStringLiteral("声明显示丢弃"), Count(0)) &&
                   row(healthView->toPlainText(), QStringLiteral("声明记录丢弃"), Count(0)) &&
                   fx::sha(written) == writtenHash,
               "actual writer archive displays genuine declared zeros; unchanged original bytes"))
        return 1;
    // Source invalidation: don't display stale previous valid footer totals.
    const auto copy = tmp.filePath("mutable.jsonl");
    if (!check(QFile::copy(cases[4].path, copy) && w.openReplayAt(copy, &reason) &&
                   hub->replayDeclaredLosses().record == Count(7),
               "mutable synthetic fixture initially confirms actual declaration"))
        return 1;
    if (!check(QFile::rename(copy, copy + ".before") && fx::put(copy, native(cases[3]).complete + "\n") &&
                   !w.seekReplayAt(0, &reason) && hub->replayMode() && !hub->replayArchive() &&
                   !hub->replayDeclaredLosses().archiveAvailable && locked(),
               "changed source invalidates bound archive without live fallback"))
        return 1;
    w.showWorkspaceView("healthDock");
    settle(650);
    const auto invalid = healthView->toPlainText();
    if (!check(invalid.contains(QStringLiteral("回放源已失效")) &&
                   row(invalid, QStringLiteral("声明记录丢弃"), {}) &&
                   !row(invalid, QStringLiteral("声明记录丢弃"), Count(7)) &&
                   bottom->toolTip().contains(QStringLiteral("原档声明不可核验")) && locked()&&
                   bottom->text().contains(QStringLiteral("回放源失效"))&&
                   !bottom->text().contains(QStringLiteral("时标前缀未完整"))&&
                   !bottom->toolTip().contains(QStringLiteral("档案游标尚未确认到当前时标的完整边界"))&&
                   !invalid.contains(QStringLiteral("尚未确认当前时标的完整档案前缀")),
               "invalidated history never retains stale losses or presents an unavailable archive as an ordinary incomplete time prefix"))
        return 1;
    hub->leaveReplay();
    settle(650);
    w.showWorkspaceView("healthDock");
    settle(650);
    if (!check(!hub->replayDeclaredLosses().archiveAvailable && !hub->replayMode() &&
                   healthView->toPlainText().contains(QStringLiteral("当前无实时 CAN")) &&
                   !healthView->toPlainText().contains(QStringLiteral("回放健康 · 只读")) &&
                   bottom->toolTip().contains(QStringLiteral("本机软件丢弃")) && !mockRow->isVisible() &&
                   locked(),
               "exit replay restores normal offline context without stale archive counts or mock controls"))
        return 1;
    // A separate allowed synthetic workbench exercises the live Mock transition,
    // never the normal device-first hardware path.
    MainWindow demo(nullptr, true, false);
    demo.resize(w.size());
    demo.show();
    settle(80);
    auto *mock = demo.hub();
    QObject::connect(mock, &EventHub::physicalCanTxRequested, &guard, [&] { ++physicalRequests; });
    auto *dock = demo.findChild<QDockWidget *>("healthDock");
    auto *mo = demo.findChild<QWidget *>("mockHealthRateRow");
    auto *dv = demo.findChild<QTextBrowser *>("pipelineHealth");
    if (!check(dock && mo && dv && mock->mockAllowed(),
               "isolated synthetic workbench available without actual device"))
        return 1;
    dock->show();
    dock->raise();
    mock->startMock();
    settle(750);
    if (!check(mock->isMockRunning() && mo->isVisible() &&
                   dv->toPlainText().contains(QStringLiteral("Mock 目标")) && !mock->externalCanActive() &&
                   !mock->txArmed(),
               "only actually running synthetic Mock shows synthetic performance/controls"))
        return 1;
    mock->stopMock();
    if (!check(demo.openReplayAt(cases[0].path, &reason),
               "synthetic workbench opens the same valid historical file"))
        return 1;
    dock->show();
    dock->raise();
    settle(650);
    if (!check(!mo->isVisible() && !mock->isMockRunning() &&
                   dv->toPlainText().contains(QStringLiteral("回放健康 · 只读")) &&
                   dv->toPlainText().contains(QStringLiteral("外部 ASC 未提供源端丢弃计数")) &&
                   !mock->txArmed() && !mock->externalCanActive(),
               "even a synthetic workspace identifies ASC replay and hides live Mock controls"))
        return 1;
    mock->leaveReplay();
    mock->startMock();
    dock->show();
    dock->raise();
    settle(750);
    if (!check(mock->isMockRunning() && mo->isVisible() &&
                   dv->toPlainText().contains(QStringLiteral("Mock 目标")) &&
                   !dv->toPlainText().contains(QStringLiteral("回放健康 · 只读")) && !mock->txArmed() &&
                   !mock->externalCanActive() && !physicalRequests && !receipts,
               "return to actual synthetic observation; no real TX or receipt"))
        return 1;
    mock->stopMock();
    qInfo() << "Replay Health provenance" << checks << (all ? "PASS" : "FAIL");
    return all ? 0 : 1;
}
} // namespace rd
