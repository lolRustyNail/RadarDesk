// SPDX-License-Identifier: MIT
#include "app/session_result_regression.h"
#include "app/mainwindow.h"
#include "tests/bookmark_identity_fixture.h"
#include "ui/session_manager.h"
#include "ui/fault_trigger_panel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>

namespace rd {
namespace {
void settle(int ms = 0) {
    if (ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    }
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
}
QByteArray json(const QJsonObject &obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}
bool writeFixture(const QString &path, int count) {
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const auto header = json({{"type", "radardesk"}, {"schema", 2}, {"source", "mixed"},
                              {"canMode", "mock"}, {"timebase", "monotonic_ns"},
                              {"createdUtc", "2026-12-25T01:00:00.000Z"},
                              {"config", QJsonObject{{"workspace", "Synthetic session evidence"}}}});
    if (out.write(header) != header.size())
        return false;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    for (int i = 1; i <= count; ++i) {
        const auto seq = QString::number(i), ns = QString::number(qint64(i) * 1000000);
        const auto event = json({{"type", "event"}, {"seq", seq}, {"monoNs", ns}, {"channel", "CAN0"},
                                 {"serial", false}, {"tx", false}, {"id", 0x100}, {"fd", true},
                                 {"extended", false}, {"brs", false}, {"data64", "AQI="},
                                 {"note", "synthetic evidence"}, {"sourceKey", "mock/CAN0/rx"},
                                 {"sourceSeq", seq}, {"deviceTimestampNs", "-1"}, {"captureMonoNs", ns},
                                 {"epoch", "1"}, {"txOwner", "0"}});
        if (out.write(event) != event.size())
            return false;
        digest.addData(event);
    }
    const auto footer = json({{"type", "footer"}, {"count", QString::number(count)}, {"dropped", "0"},
                              {"ingressDropped", "0"}, {"displayDropped", "0"},
                              {"sha256", QString::fromLatin1(digest.result().toHex())}});
    return out.write(footer) == footer.size() && out.flush();
}
QByteArray hash(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash digest(QCryptographicHash::Sha256);
    return digest.addData(&f) ? digest.result() : QByteArray();
}
bool editPayload(const QString &path, QByteArray oldData, QByteArray newData, bool preserveTime) {
    const auto time = QFileInfo(path).lastModified();
    QFile f(path);
    if (oldData.size() != newData.size() || !f.open(QIODevice::ReadWrite))
        return false;
    const auto offset = f.readAll().indexOf(oldData);
    if (offset < 0 || !f.seek(offset) || f.write(newData) != newData.size() || !f.flush())
        return false;
    const auto expected = preserveTime ? time : time.addSecs(4);
    if (!f.setFileTime(expected, QFileDevice::FileModificationTime))
        return false;
    f.close();
    return QFileInfo(path).lastModified() == expected;
}
bool quickSame(const SessionInfo &a, const SessionInfo &b) {
    return a.path == b.path && a.bytes == b.bytes && a.modifiedUtc == b.modifiedUtc &&
           a.schema == b.schema && a.checksum == b.checksum && b.canAttemptReplay();
}
bool click(QWidget *w) {
    if (!w || !w->isVisible() || !w->isEnabled())
        return false;
    const QPointF local(w->rect().center()), global(w->mapToGlobal(local));
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QApplication::sendEvent(w, &release);
    settle();
    return true;
}
bool locked(const MainWindow &w) {
    return !w.hub()->txArmed() && !w.hub()->externalCanActive() && !w.hub()->isMockRunning() &&
           !w.hub()->externalSerialEpoch("SERIAL:COM7") && w.hub()->health().txDepth == 0;
}
struct AttemptDialog {
    bool clickedCancel = false, sawWarning = false;
    QString warning;
};
AttemptDialog clickAndDismiss(QWidget *open, bool cancel) {
    AttemptDialog result;
    QTimer monitor, guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (auto *msg = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            msg->reject();
    });
    QObject::connect(&monitor, &QTimer::timeout, &monitor, [&] {
        auto *active = QApplication::activeModalWidget();
        if (!active)
            return;
        if (cancel && !result.clickedCancel && active->objectName() == "indexedReplayProgress") {
            result.clickedCancel = click(active->findChild<QPushButton *>("cancelIndexedReplay"));
        } else if (auto *msg = qobject_cast<QMessageBox *>(active)) {
            if (msg->windowTitle() == QStringLiteral("无法回放")) {
                result.warning = msg->text();
                result.sawWarning = click(msg->button(QMessageBox::Ok));
            }
        }
    });
    monitor.start(4);
    guard.start(5000);
    click(open);
    monitor.stop();
    guard.stop();
    return result;
}
}
int runSessionResultRegression(MainWindow &w, const QString &screens) {
    bool pass = true;
    int checks = 0;
    auto check = [&](bool yes, const QString &label) {
        ++checks;
        pass &= yes;
        qInfo().noquote() << (yes ? "PASS" : "FAIL") << label;
        return yes;
    };
    settle(100);
    check(w.deviceWorkspaceMode() && locked(w), "ordinary device-first cold workspace, no hardware");
    w.setWorkspaceFreeLayout(false);
    QTemporaryDir tmp;
    if (!check(tmp.isValid(), "temporary synthesized session fixture location"))
        return 1;
    const auto path = tmp.filePath("audit-mutable.jsonl");
    const auto larger = tmp.filePath("audit-cancellable.jsonl");
    if (!check(writeFixture(path, 8) && writeFixture(larger, 24000), "valid synthetic schema-2 archives with real checksums"))
        return 1;
    const auto originalHash = hash(path), largeHash = hash(larger);
    const auto initial = SessionCatalog::inspect(path);
    w.showSessions();
    settle(100);
    auto *page = w.findChild<SessionManager *>("sessionManagerPage");
    if (!check(page && page->isVisible() && page->setDirectory(tmp.path()), "actual native session center enumerates explicit directory"))
        return 1;
    auto *search = page->findChild<QLineEdit *>("sessionSearch");
    auto *status = page->findChild<QComboBox *>("sessionStatusFilter");
    auto *table = page->findChild<QTableView *>("sessionTable");
    auto *open = page->findChild<QPushButton *>("sessionOpen");
    auto *detail = page->findChild<QLabel *>("sessionDetail");
    if (!check(search && status && table && open && detail, "native session query, status, table and opening control"))
        return 1;
    auto select = [&](const QString &query, int filter) {
        w.showSessions();
        settle(80);
        search->setText(query);
        status->setCurrentIndex(status->findData(filter));
        settle();
        if (table->model()->rowCount() == 1)
            table->selectRow(0);
        settle();
        return table->model()->rowCount() == 1 && table->selectionModel()->hasSelection();
    };
    auto displayed = [&] {
        return table->model()->rowCount() == 1 ? table->model()->index(0, 1).data().toString() : QString();
    };
    QObject resetScope;
    int resets = 0;
    QObject::connect(table->model(), &QAbstractItemModel::modelReset, &resetScope, [&] { ++resets; });
    const bool selected = select("audit-mutable", -1);
    resets = 0;
    if (!check(selected && open->isEnabled() && click(open) &&
                   w.hub()->replayMode() && w.hub()->snapshot().size() == 8 && locked(w),
               "actual directory button performs successful full validation"))
        return 1;
    check(resets == 1, "successful open publishes one refreshed table, including the active replay");
    bool activeMatches = false;
    for (auto *label : page->findChildren<QLabel *>())
        activeMatches |= label->text().contains(QStringLiteral("当前会话：audit-mutable.jsonl")) &&
                         label->text().contains(QStringLiteral("已关联"));
    check(activeMatches, "same refresh publishes the actual active path");
    w.hub()->leaveReplay();
    check(select("audit-mutable", 100) && displayed().contains(QStringLiteral("曾成功回放")) &&
              detail->text().contains(QStringLiteral("不是全文重新校验")),
          "historical success explicitly means previous open and quick summary only");
    check(editPayload(path, "AQI=", "AQM=", true) && quickSame(initial, SessionCatalog::inspect(path)) &&
              hash(path) != originalHash, "same size, mtime, footer declaration; changed valid body byte");
    const auto changedHash = hash(path);
    check(select("audit-mutable", 100), "bounded summary still matches before explicit new verification");
    // Only passive RX observation is enabled; never arm a device or use TX.
    auto *rules = w.findChild<FaultTriggerPanel *>("faultTriggerPanel");
    auto *enableRules = w.findChild<QPushButton *>("faultTriggerArm");
    auto *hits = w.findChild<QTableWidget *>("faultHitsTable");
    const auto seedPassiveHit = [&] {
        if (!rules || !enableRules || !hits || rules->armed()) return false;
        if (!rules->setRules({TriggerRule{QStringLiteral("Synthetic"), QStringLiteral("NOTE"),
                                          TriggerRole::CanLog, {}, false, 100}})) return false;
        enableRules->click();
        TriggerObservation o;
        o.role = TriggerRole::CanLog;
        o.channel = QStringLiteral("CAN0");
        o.sourceKey = QStringLiteral("synthetic/rx");
        o.text = QStringLiteral("NOTE fixture");
        o.epoch = o.firstSeq = o.lastSeq = 1;
        o.firstMonoNs = o.lastMonoNs = 100;
        o.complete = true;
        rules->observe(o);
        return rules->armed() && hits->rowCount() == 1 && locked(w);
    };
    check(seedPassiveHit(), "passive observer and one synthetic hit in original scene");
    resets = 0;
    const auto failure = clickAndDismiss(open, false);
    check(resets == 1, "failed real open publishes its single refreshed result");
    check(rules && rules->armed() && hits && hits->rowCount() == 1,
          "failed replay open preserves current passive rule and hit");
    check(failure.sawWarning && failure.warning.contains("checksum", Qt::CaseInsensitive) &&
              !w.hub()->replayMode() && locked(w), "real full replay rejects same-summary body change");
    check(!select("audit-mutable", 100) && table->model()->rowCount() == 0,
          "failed strict open removes stale success filter immediately");
    check(select("audit-mutable", 102) && displayed().contains(QStringLiteral("上次回放失败")) &&
              detail->text().contains("checksum", Qt::CaseInsensitive) && open->isEnabled() &&
              hash(path) == changedHash, "failure evidence is searchable/retryable; original changed fixture not written by UI");
    if (!screens.isEmpty()) {
        QDir().mkpath(screens);
        check(w.grab().save(QDir(screens).filePath("session-result-native-failed.png")),
              "actual failure status and retry UI screenshot");
    }
    // Device/recording gate is not a failed file observation. Use only a
    // temporary empty recorder to enter its existing guard, no RX/TX device.
    QString why;
    if (check(w.hub()->startRecording(tmp.filePath("empty-gate.jsonl"), &why), "existing idle recorder gate test"))
        check(!w.openReplayAt(path, &why) && !w.hub()->replayMode(), "recording gate refuses opening before validation");
    w.hub()->stopRecording();
    check(select("audit-mutable", 102) && detail->text().contains("checksum", Qt::CaseInsensitive),
          "gate refusal does not overwrite prior actual failure evidence");
    check(editPayload(path, "AQM=", "AQI=", false) && hash(path) == originalHash,
          "explicit test restores body with changed quick summary");
    check(!select("audit-mutable", 102) && table->model()->rowCount() == 0 &&
              select("audit-mutable", -1) && displayed().contains(QStringLiteral("未校验")),
          "changed summary clears previous result instead of certifying replacement");
    check(click(open) && w.hub()->replayMode() && locked(w), "explicit repaired fixture reopens after strict validation");
    check(rules && !rules->armed() && hits && hits->rowCount() == 0,
          "successful replay scene switch disarms passive rules and clears old hits");
    w.hub()->leaveReplay();
    check(select("audit-mutable", 100) && displayed().contains(QStringLiteral("曾成功回放")),
          "new completed success restores historical-open result");
    // Genuine larger fixture gives the native Cancel button a bounded
    // progress-loop opportunity; a cancelled opening is not a file failure.
    if (!check(select("audit-cancellable", -1) && click(open) && w.hub()->replayMode(),
               "larger valid fixture has an earlier real success"))
        return 1;
    w.hub()->leaveReplay();
    check(select("audit-cancellable", 100), "larger fixture success visible before cancellation");
    check(seedPassiveHit(), "fresh passive observer and hit before cancelled attempt");
    resets = 0;
    const auto cancelled = clickAndDismiss(open, true);
    check(resets == 0, "cancelling a pending verification publishes no new catalog result");
    check(rules && rules->armed() && hits && hits->rowCount() == 1,
          "cancelled replay open preserves current passive rule and hit");
    check(cancelled.clickedCancel && cancelled.sawWarning && cancelled.warning.contains(QStringLiteral("已取消")) &&
              locked(w) && !w.hub()->replayMode(), "actual progress cancellation leaves replay unapplied");
    check(select("audit-cancellable", 100) && displayed().contains(QStringLiteral("曾成功回放")) &&
              !select("audit-cancellable", 102) && table->model()->rowCount() == 0,
          "cancellation does not invent a file failure or clear prior success");
    check(hash(path) == originalHash && hash(larger) == largeHash && locked(w),
          "only explicit fixture edits occurred; no device connection or TX authorization");
    // Demo/legacy and device-first projects share the same raw file format.
    // Use a private synthetic recording, never replace the user's input.
    {
        MainWindow demo(nullptr, false, true);
        const auto trace = tmp.filePath("demo-associated.jsonl");
        const auto project = tmp.filePath("demo-independent.rdproj");
        QString reason;
        if (check(writeFixture(trace, 2) && demo.openReplayAt(trace, &reason),
                  "demo workspace opens an isolated two-event replay: " + reason)) {
            const auto before = hash(trace);
            const bool rejected = !demo.saveProject(trace, &reason);
            check(rejected && !reason.isEmpty() && !before.isEmpty() && hash(trace) == before &&
                      demo.hub()->replayMode() && demo.hub()->totalCount() == 2,
                  "demo Save As refuses current replay and preserves every source byte");
            check(demo.saveProject(project, &reason) && hash(trace) == before,
                  "demo Save As still writes the independent project");
            demo.hub()->leaveReplay();
            auto *catalog = demo.findChild<SessionManager *>("sessionManagerPage");
            auto *rows = catalog ? catalog->findChild<QTableView *>("sessionTable") : nullptr;
            const auto recording = tmp.filePath("explicit-recording.jsonl");
            if (check(rows && catalog->setDirectory(tmp.path()), "synthetic recording catalog")) {
                QObject lifetime;
                int published = 0;
                QObject::connect(rows->model(), &QAbstractItemModel::modelReset, &lifetime,
                                 [&] { ++published; });
                check(demo.startRecordingAt(recording, &reason) && published == 1,
                      "start recording publishes once");
                published = 0;
                demo.stopRecording();
                const auto joined = SessionCatalog::inspect(recording);
                check(published == 1 && joined.status == SessionStatus::FooterPresent &&
                          !demo.hub()->recording() && !demo.hub()->txArmed(),
                      "stop recording publishes once, after final footer; TX remains locked");
            }
        }
    }
    // Normal recorder metadata is user-configurable. An operator's
    // "recovery" preference or workspace label cannot authenticate its origin.
    {
        namespace fx = bookmark_identity_fixture;
        QTemporaryDir data;
        const auto out = [&](const char *name) { return data.filePath(QString::fromLatin1(name) + ".jsonl"); };
        QString reason;
        auto ordinary = out("kind-ordinary");
        EventHub writer;
        const QJsonObject user{{"workspace","CAN diagnostics"},{"kind","recovery-prefix"},
            {"recovery",QJsonObject{{"retryLimit",3},{"enabled",true}}}};
        if (!check(data.isValid() && writer.startRecording(ordinary,user,&reason),
                   "real writer accepts ordinary user metadata with a recovery preference")) return 1;
        RawEvent row; row.channel="CAN0"; row.can.id=0x321; row.can.data=QByteArray::fromHex("AB");
        writer.injectMock(row); writer.stopRecording();
        const auto full = fx::bytes(ordinary);
        const auto split = full.indexOf('\n');
        const auto tail = full.mid(split+1);
        const auto base = QJsonDocument::fromJson(full.left(split)).object();
        const auto stamped = [&](const QString &path, QJsonObject h) {
            return fx::put(path,fx::line(h)+tail);
        };
        auto vendor=base; vendor["metadataKind"]="vendor-recovery-diagnostics";
        vendor["config"]=QJsonObject{{"kind","recoverable-power-plots"}};
        auto declared=base; declared["metadataKind"]="recovered-prefix";
        declared["config"]=QJsonObject{{"workspace","historical declared prefix"}};
        auto nested=base; nested.remove("metadataKind");
        nested["config"]=QJsonObject{{"kind","recovered-prefix"},
                                     {"recovery",QJsonObject{{"originalLossUnknown",true}}}};
        const auto incomplete=out("raw-interrupted");
        const auto truncated=full.left(full.lastIndexOf('\n',full.size()-2)+1);
        if (!check(stamped(out("kind-vendor"),vendor) && stamped(out("kind-declared"),declared) &&
                  stamped(out("kind-nested"),nested) && fx::put(incomplete,truncated) &&
                  EventHub::recoverPrefix(incomplete,out("kind-actual"),nullptr,&reason) &&
                  fx::bytes(incomplete)==truncated && page->setDirectory(data.path()),
                  "synthetic explicit historical tags plus an actual recovered prefix; original untouched")) return 1;
        auto *bar=w.findChild<QWidget *>("replayTransport");
        auto *banner=w.findChild<QLabel *>("simulationBanner");
        auto *health=w.findChild<QTextBrowser *>("pipelineHealth");
        auto *healthAction=w.findChild<QAction *>("workspaceViewAction_healthDock");
        if (!check(bar && banner && health && healthAction,"normal replay transport, top status and Health controls")) return 1;
        // The session audit starts with a tabbed layout and no Health instance.
        // Instantiate the actual user control before activating it by view ID.
        healthAction->trigger(); settle(100);
        for (const auto &entry : QList<QPair<QString,bool>>{
                 {"kind-ordinary",false},{"kind-vendor",false},{"kind-declared",true},
                 {"kind-nested",true},{"kind-actual",true}}) {
            const auto name=entry.first; const auto expected=entry.second;
            const auto file=data.filePath(name+".jsonl");
            const auto before=fx::sha(file);
            const bool appears=select(name,101);
            check(appears==expected,name+": recovered-only filter honors actual file declaration");
            const bool found=select(name,-1);
            if (!check(found,name+": select actual session row")) continue;
            check(displayed().contains(QStringLiteral("恢复前缀"))==expected,
                  name+": quick status distinguishes user metadata from a derived declaration");
            if (!check(click(open) && w.hub()->replayMode() && locked(w),name+": actual readonly open")) continue;
            w.showWorkspaceView("healthDock"); settle(600);
            const auto loss=w.hub()->replayDeclaredLosses();
            const bool hp=health->toPlainText().contains(QStringLiteral("恢复前缀"));
            const bool transport=bar->toolTip().contains(QStringLiteral("恢复前缀"));
            const bool statusText=banner->toolTip().contains(QStringLiteral("恢复前缀"));
            check(health->isVisible() && loss.archiveAvailable && loss.recoveredPrefix==expected && hp==expected &&
                      transport==expected && statusText==expected && fx::sha(file)==before && locked(w),
                  name+": strict reader, actual health/transport/banner agree; source bytes unchanged");
            qInfo().noquote()<<"RECOVERY_KIND_OBSERVED"<<name<<"filter"<<appears<<"reader"<<loss.recoveredPrefix
                             <<"health"<<hp<<"transport"<<transport<<"banner"<<statusText;
            if (!screens.isEmpty() && (name=="kind-ordinary" || name=="kind-actual")) {
                QDir().mkpath(screens);
                check(w.grab().save(QDir(screens).filePath(name+"-health.png")),
                      name+": capture actual source classification on the workbench");
            }
        }
    }
    qInfo() << (pass ? "RADARDESK SESSION RESULT PASS" : "RADARDESK SESSION RESULT FAIL") << checks;
    return pass ? 0 : 1;
}
} // namespace rd
