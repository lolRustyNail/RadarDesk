// SPDX-License-Identifier: MIT
#include "app/bookmark_identity_audit.h"
#include "app/mainwindow.h"
#include "app/fault_window_async_audit.h"
#include "drivers/can_device_panel.h"
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
#include "app/update_dialog.h"
#endif
#include "tests/bookmark_identity_fixture.h"
#include "tests/dense_replay_fixture.h"
#include "ui/free_workspace_canvas.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include <QMdiSubWindow>
#include <functional>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QHelpEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTableView>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QWindow>
#include <QStatusBar>
#include <QSettings>
#include <QToolTip>
#include <QSlider>
#include <QScrollBar>
#include <QStyleOptionSlider>
#include <QStyle>
#include <QWheelEvent>

namespace rd {
namespace {
namespace fx = bookmark_identity_fixture;
void pump(int ms = 0) {
    if (ms) {
        QEventLoop l;
        QTimer::singleShot(ms, &l, &QEventLoop::quit);
        l.exec();
    }
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
bool hit(QWidget *w, const QPoint &p) {
    if (!w || !w->isVisible() || !w->isEnabled() || !w->rect().contains(p))
        return false;
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, QPointF(p), QPointF(w->mapToGlobal(p)), Qt::LeftButton,
                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(w, &e);
    }
    pump();
    return true;
}
QTreeWidgetItem *item(QTreeWidget *tree, const QString &id) {
    for (QTreeWidgetItemIterator i(tree); *i; ++i)
        if ((*i)->data(0, Qt::UserRole).toString() == id)
            return *i;
    return nullptr;
}
bool treeHit(QTreeWidget *tree, const QString &id) {
    auto *it = item(tree, id);
    if (!it)
        return false;
    for (auto *p = it->parent(); p; p = p->parent())
        p->setExpanded(true);
    tree->scrollToItem(it);
    pump();
    it = item(tree, id);
    if (!it)
        return false;
    const auto p = tree->visualItemRect(it).intersected(tree->viewport()->rect());
    return p.isValid() && tree->itemAt(p.center()) == it && hit(tree->viewport(), p.center());
}
void del(QTreeWidget *tree) {
    for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent e(type, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(tree, &e);
    }
    pump();
}
bool traceRow(MainWindow &w, quint64 seq) {
    w.showWorkspaceView("trace");
    pump(50);
    auto *pane = w.findChild<QWidget *>("workspacePane_trace");
    auto *table = pane ? pane->findChild<QTableView *>("traceTable") : nullptr;
    if (!table || !table->isVisible())
        return false;
    for (int i = 0; i < table->model()->rowCount(); ++i) {
        const auto index = table->model()->index(i, 0);
        if (index.data(Qt::UserRole + 1).toULongLong() == seq) {
            table->scrollTo(index);
            pump();
            const auto r = table->visualRect(index).intersected(table->viewport()->rect());
            return r.isValid() && hit(table->viewport(), r.center()) && w.selectedSeq() == seq;
        }
    }
    return false;
}
bool active(MainWindow &w) {
    return !w.hub()->externalCanActive() && !w.hub()->txArmed() && !w.hub()->isMockRunning() &&
           !w.hub()->health().txDepth && !w.hub()->replayPlaying() && !w.hub()->recording();
}
QJsonObject project(const QString &p) {
    return QJsonDocument::fromJson(fx::bytes(p)).object();
}
QJsonArray marks(const QString &p) {
    return project(p).value("bookmarksV3").toArray();
}
bool editMark(const QString &out, const QJsonObject &source, const QJsonObject &mark) {
    auto p = source;
    p["bookmarksV3"] = QJsonArray{mark};
    return fx::put(out, QJsonDocument(p).toJson());
}
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
// The Windows build links the real update dialog; no network, real installer,
// executable bytes, pendingInstall assignment or application close is needed.
class BookmarkUpdateTransport final : public updates::Transport {
  public:
    QByteArray payload = "synthetic bookmark save/update audit only; not executable";
    updates::Release release;
    QByteArray manifestBytes;
    int downloads = 0;
    QString stagedPath;
    BookmarkUpdateTransport() {
        using namespace updates;
        const auto digest = [](const QByteArray &value) {
            return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
        };
        const auto v = *version("99.0.0-preview");
        const Asset installer{setupName(v), assetUrl(v, setupName(v)), payload.size(), digest(payload)};
        manifestBytes = QJsonDocument(QJsonObject{{"schema",1},{"productVersion",v.text},{"tag","v"+v.text},
            {"platform","windows"},{"architecture","x64"},{"asset",installer.name},
            {"size",double(installer.size)},{"sha256",installer.hash}}).toJson(QJsonDocument::Compact);
        release = {v, "v"+v.text, "Offline synthetic fixture", installer,
                    {manifestName(v),assetUrl(v,manifestName(v)),manifestBytes.size(),digest(manifestBytes)}};
    }
    bool busy() const override { return false; }
    void metadata(const QString &, Checked cb) override { cb({true,release,{},{}}); }
    void manifest(const updates::Release &, Done cb) override { cb(true,manifestBytes,{}); }
    void installer(const updates::Release &r,const QString &path,Done cb,Progress progress={}) override {
        ++downloads;stagedPath=path;
        QFile file(path);
        if(!updates::bytesMatch(payload,r.installer)||!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)||
           file.write(payload)!=payload.size()||!file.flush()){cb(false,{},"fixture write failed");return;}
        file.close();if(progress)progress(payload.size(),payload.size());cb(true,{},{});
    }
    void cancel(const QString &) override {}
};
bool updateSaveAgainstBookmark(MainWindow &w, const QString &protectedSource,
                               const QString &projectDestination, const QByteArray &sourceBytes,
                               const QByteArray &expectedBookmarkHash) {
    auto transport=std::make_unique<BookmarkUpdateTransport>();
    auto *f=transport.get();
    QString target=protectedSource, saveError;
    int saves=0;
    updates::UpdateDialog dialog(&w,[&]{return active(w)&&!w.hub()->replayMode();},
        [&](QWidget *){++saves;return w.saveProject(target,&saveError);},std::move(transport),false);
    dialog.show();pump(30);
    auto *query=dialog.findChild<QPushButton *>("updateCheck");
    auto *download=dialog.findChild<QPushButton *>("updateDownload");
    auto *install=dialog.findChild<QPushButton *>("updateInstall");
    auto *status=dialog.findChild<QLabel *>("updateStatus");
    if(!query||!download||!install||!status||updates::pendingInstall)return false;
    query->click();download->click();pump();
    if(!install->isEnabled()||f->downloads!=1||fx::bytes(f->stagedPath)!=f->payload)return false;
    const auto confirmSave=[&]{
        bool chosen=false;
        QTimer poll;poll.setInterval(25);
        QObject::connect(&poll,&QTimer::timeout,&dialog,[&]{
            for(auto *widget:QApplication::topLevelWidgets())
                if(auto *box=qobject_cast<QMessageBox *>(widget);box&&box->isVisible()&&box->parentWidget()==&dialog)
                    if(auto *yes=box->button(QMessageBox::Save)){chosen=true;poll.stop();yes->click();return;}
        });
        QTimer safety;safety.setSingleShot(true);
        QObject::connect(&safety,&QTimer::timeout,&dialog,[]{if(auto *modal=QApplication::activeModalWidget())
            if(auto *box=qobject_cast<QMessageBox *>(modal))box->reject();});
        poll.start();safety.start(1500);install->click();poll.stop();safety.stop();pump(20);return chosen;
    };
    if(!confirmSave()||saves!=1||!dialog.isVisible()||dialog.result()==QDialog::Accepted||
       !status->text().contains(QStringLiteral("工程未保存"))||!saveError.contains(QStringLiteral("不得覆盖"))||
       !install->isEnabled()||f->downloads!=1||fx::bytes(protectedSource)!=sourceBytes||
       fx::bytes(f->stagedPath)!=f->payload||updates::pendingInstall||dialog.take())return false;
    target=projectDestination;
    if(!confirmSave()||saves!=2||dialog.result()!=QDialog::Accepted||updates::pendingInstall||
       f->downloads!=1||fx::bytes(protectedSource)!=sourceBytes)return false;
    auto handoff=dialog.take();
    const auto persisted=marks(projectDestination);
    return handoff&&handoff->folder&&handoff->folder->isValid()&&!dialog.take()&&!updates::pendingInstall&&
           persisted.size()==1&&persisted.first().toObject()["recordSha256"].toString().toLatin1()==expectedBookmarkHash.toHex()&&
           active(w)&&!w.hub()->replayMode(); // never launch or close the workbench
}
#endif
struct Review {
    QPointer<QDialog> d;
    QTableWidget *rows{};
    QPushButton *preview{}, *commit{};
    QCheckBox *ack{};
    QPlainTextEdit *details{};
    QLabel *status{};
    bool load(MainWindow &w, QTreeWidget *tree, bool viaToolbar = false, bool viaKeyboard = false) {
        if (viaToolbar) {
            auto *bar = w.findChild<QToolBar *>("mainToolbar");
            auto *a = w.findChild<QAction *>("workspaceBookmarkAction");
            auto *btn = (bar && a) ? qobject_cast<QToolButton *>(bar->widgetForAction(a)) : nullptr;
            if (!btn || !btn->isVisible() || !btn->menu())
                return false;
            auto *menu = btn->menu();
            menu->popup(btn->mapToGlobal(QPoint(0, btn->height())));
            pump();
            auto *review = menu->findChild<QAction *>("reviewBookmarkSources");
            if (!review || !review->isEnabled()) {
                menu->hide();
                return false;
            }
            menu->setActiveAction(review);
            QKeyEvent down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &down);
            pump();
        } else if (viaKeyboard) {
            auto *entry = item(tree, "review:bookmarks");
            if (!entry)
                return false;
            for (auto *p = entry->parent(); p; p = p->parent())
                p->setExpanded(true);
            tree->setCurrentItem(entry);
            tree->scrollToItem(entry);
            tree->setFocus(Qt::OtherFocusReason);
            pump();
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(tree, &enter);
            pump();
        } else if (!treeHit(tree, "review:bookmarks"))
            return false;
        d = w.findChild<QDialog *>("bookmarkSourceReview");
        if (!d || !d->isVisible())
            return false;
        rows = d->findChild<QTableWidget *>("bookmarkSourceTable");
        preview = d->findChild<QPushButton *>("bookmarkSourcePreview");
        commit = d->findChild<QPushButton *>("bookmarkSourceCommit");
        ack = d->findChild<QCheckBox *>("bookmarkSourceAcknowledge");
        details = d->findChild<QPlainTextEdit *>("bookmarkSourceDetails");
        status = d->findChild<QLabel *>("bookmarkSourceStatus");
        return rows && preview && commit && ack && details && status;
    }
    bool select(int index = 0) {
        if (rows->rowCount() <= index)
            return false;
        const auto r = rows->visualItemRect(rows->item(index, 0)).intersected(rows->viewport()->rect());
        return r.isValid() && hit(rows->viewport(), r.center());
    }
    bool showEvent() {
        if (!preview || !preview->isEnabled())
            return false;
        preview->click();
        pump();
        return ack->isEnabled() && !ack->isChecked() && !commit->isEnabled();
    }
    bool approve() {
        if (!ack || !ack->isEnabled())
            return false;
        ack->click();
        pump();
        if (!commit->isEnabled())
            return false;
        commit->click();
        pump(25);
        return !d || !d->isVisible();
    }
    void cancel() {
        if (d) {
            auto *b = d->findChild<QDialogButtonBox *>();
            if (b && b->button(QDialogButtonBox::Cancel))
                b->button(QDialogButtonBox::Cancel)->click();
            else
                d->reject();
            pump(25);
        }
    }
};
} // namespace
int runBookmarkIdentityAudit(MainWindow &w, const QString &screens) {
    QTemporaryDir tmp;
    int n = 0;
    QString error;
    const auto ok = [&](bool pass, const QString &message) {
        qInfo().noquote() << (pass ? "PASS" : "FAIL") << ++n << message << (pass ? QString{} : error);
        return pass;
    };
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    auto *trace = w.findChild<QAction *>("workspaceViewAction_trace");
    auto *add = w.findChild<QAction *>("workspaceBookmarkAction");
    if (!ok(tmp.isValid() && tree && trace && add && active(w),
            "normal blank, true workbench actions, no device or TX"))
        return 1;
    trace->trigger();
    pump(50);
    const auto blank = tmp.filePath("blank.rdp");
    if (!ok(w.saveProject(blank, &error), "save isolated blank project baseline"))
        return 1;
    const auto open = [&](const QString &p) {
        if (!w.openReplayAt(p, &error) || !w.bindWorkspaceView("trace", "replay:CAN0", &error))
            return false;
        w.showWorkspaceView("trace");
        pump(70);
        return w.hub()->snapshot().size() == 3 && active(w);
    };
    const auto off = [&] {
        if (w.hub()->replayMode())
            w.hub()->leaveReplay();
        pump(50);
    };
    const auto add2 = [&] {
        if (!traceRow(w, 2))
            return false;
        add->trigger();
        pump(30);
        return item(tree, "mark:2") != nullptr;
    };
    const auto raw2 = [&](quint32 id) {
        for (const auto &r : w.hub()->snapshot())
            if (r.seq == 2)
                return r.monoNs == 1000000 && r.can.id == id;
        return false;
    };
    const auto shot = [&](QWidget *v, const QString &name) {
        return screens.isEmpty() ||
               (v && QDir().mkpath(screens) && v->grab().save(QDir(screens).filePath(name + ".png")));
    };
    for (const bool asc : {false, true}) {
        off();
        if (!ok(w.openProject(blank, &error), "explicit project reset, no implicit replay"))
            return 1;
        const auto prefix = asc ? "asc" : "native";
        const QString root = tmp.filePath(prefix);
        QDir().mkpath(root + "/old");
        QDir().mkpath(root + "/new");
        const auto ext = asc ? ".asc" : ".jsonl";
        const QString path = root + "/old/capture" + ext, moved = root + "/new/renamed" + ext,
                      projectPath = root + "/project.rdp", exported = root + "/checked.rdp",
                      ambiguous = root + "/ambiguous.rdp", legacy = root + "/legacy.rdp",
                      invalid = root + "/invalid.rdp", wrongTime = root + "/missing.rdp",
                      v2 = root + "/v2.rdp";
        const auto a = fx::sample(asc, false), b = fx::sample(asc, true);
        const auto ha = QCryptographicHash::hash(a, QCryptographicHash::Sha256),
                   hb = QCryptographicHash::hash(b, QCryptographicHash::Sha256);
        if (!ok(fx::put(path, a) && open(path) && raw2(0x311) && add2() && w.saveProject(projectPath, &error),
                prefix + QString(" real CAN RX click and toolbar add/save original #2")))
            return 1;
        const auto originalProject = fx::bytes(projectPath);
        const auto sourceProject = project(projectPath);
        const auto stored = marks(projectPath);
        if (!ok(stored.size() == 1 &&
                    stored.first().toObject().value("recordSha256").toString().toLatin1() == ha.toHex() &&
                    stored.first().toObject()["file"].toString() == "old/capture" + QString(ext),
                "explicit save writes exact SHA-256 plus portable relative file reference"))
            return 1;
        off();
        if (!ok(QFile::rename(path, moved) && fx::put(path, b) && w.openProject(projectPath, &error) &&
                    !w.hub()->replayMode() && open(path) && raw2(0x711) && !item(tree, "mark:2") &&
                    item(tree, "review:bookmarks"),
                "same path, same seq/ns but changed source bytes: never activate A's bookmark on B"))
            return 1;
        del(tree);
        Review mismatch;
        if (!ok(mismatch.load(w, tree, false, true) && mismatch.select() && !mismatch.preview->isEnabled() &&
                    !mismatch.commit->isEnabled() && !mismatch.ack->isEnabled() &&
                    mismatch.status->text().contains(QStringLiteral("内容不符")) &&
                    mismatch.details->toPlainText().contains(QString::fromLatin1(ha.toHex())) &&
                    mismatch.details->toPlainText().contains(QString::fromLatin1(hb.toHex())) &&
                    shot(mismatch.d, prefix + QString("-replaced")),
                "different archive is blocked, original and actual fingerprints visible, Delete did not "
                "alter any bookmark"))
            return 1;
        mismatch.cancel();
        if (!ok(add2() && w.saveProject(ambiguous, &error) && marks(ambiguous).size() == 2,
                "independent new bookmark B#2 can coexist with A#2 with same path, seq and ns"))
            return 1;
        w.activateWindow();
        tree->setFocus(Qt::MouseFocusReason);
        pump(40);
        if (!ok(treeHit(tree, "mark:2") && item(tree, "mark:2")->isSelected(),
                "select only current archive B bookmark"))
            return 1;
        del(tree);
        if (!ok(!item(tree, "mark:2") && w.saveProject(ambiguous, &error) && marks(ambiguous).size() == 1 &&
                    marks(ambiguous)[0].toObject()["recordSha256"].toString().toLatin1() == ha.toHex(),
                "Delete removed explicit B bookmark only; replaced A remains"))
            return 1;
        off();
        auto inactiveOnly=project(ambiguous);
        inactiveOnly["recordPath"]=QString{}; // only the persisted inactive bookmark references the source
        const auto noSessionProject=root+"/bookmark-only.rdp";
        if(!ok(fx::put(noSessionProject,QJsonDocument(inactiveOnly).toJson())&&w.openProject(noSessionProject,&error)&&
                   !w.hub()->replayMode()&&active(w),
               "open an idle project whose old archive path is referenced only by its persistent bookmark"))
            return 1;
        if (!ok(!w.saveProject(path,&error) && error.contains(QStringLiteral("不得覆盖")) &&
                    fx::bytes(path)==b && fx::bytes(moved)==a && !w.hub()->replayMode() && active(w),
                "idle project save still refuses the protected replaced raw file referenced by an inactive bookmark"))
            return 1;
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
        if (!ok(updateSaveAgainstBookmark(w,path,root+"/update-save.rdp",b,ha),
                "actual update Save dialog with real project writer: protected source refuses exit, verified package survives, retry preserves original bookmark digest and creates one isolated pending handoff only"))
            return 1;
#endif
        if (!ok(open(moved) && !item(tree, "mark:2") && item(tree, "review:bookmarks") && raw2(0x311),
                "matching bytes at changed path are not automatically merged or rebound"))
            return 1;
        Review copy;
        const auto cursor = w.hub()->replayCursorIndex(), chosen = w.selectedSeq();
        if (!ok(copy.load(w, tree) && copy.select() && copy.showEvent() &&
                    copy.details->toPlainText().contains("0x311") &&
                    copy.details->toPlainText().contains("11") && w.hub()->replayCursorIndex() == cursor &&
                    w.selectedSeq() == chosen && shot(copy.d, prefix + QString("-review")),
                "read-only preview shows true raw event, defaults off, cursor and selection unchanged"))
            return 1;
        copy.cancel();
        if (!ok(!item(tree, "mark:2") && fx::bytes(projectPath) == originalProject && fx::bytes(moved) == a &&
                    fx::bytes(path) == b,
                "cancel leaves both raw files and saved project byte-for-byte unchanged"))
            return 1;
        const auto tempCopy = root + "/new/preflight-copy" + ext;
        if (!ok(QFile::copy(moved, tempCopy) && open(tempCopy),
                "independent copy for change-between-preview-and-confirm check"))
            return 1;
        Review altered;
        if (!ok(altered.load(w, tree) && altered.select() && altered.showEvent() &&
                    QFile::rename(tempCopy, tempCopy + ".preserved") && fx::put(tempCopy, b) &&
                    !altered.approve() && altered.status->text().contains(QStringLiteral("已失效")) &&
                    !item(tree, "mark:2") && fx::bytes(projectPath) == originalProject,
                "file changed after preview: bounded recheck refuses commit without altering project"))
            return 1;
        altered.cancel();
        if (!ok(open(moved) && fx::bytes(tempCopy + ".preserved") == a && fx::bytes(tempCopy) == b,
                "explicitly reopen intact original; preflight fixtures unchanged by reader"))
            return 1;
        if (!ok(add2(), "operator explicitly creates an independently identical copy bookmark"))
            return 1;
        Review duplicate;
        if (!ok(duplicate.load(w, tree) && duplicate.select() && duplicate.showEvent() &&
                    !duplicate.approve() && duplicate.status->text().contains(QStringLiteral("未覆盖")) &&
                    duplicate.d->isVisible(),
                "explicit relink refuses to overwrite an existing destination marker"))
            return 1;
        duplicate.cancel();
        off();
        if (!ok(w.openProject(projectPath, &error) && open(moved),
                "reload original only after deliberate cancellation"))
            return 1;
        Review stale;
        if (!ok(stale.load(w, tree) && stale.select() && stale.showEvent(),
                "preview prepared on stable archive snapshot"))
            return 1;
        if (!ok(open(path) && !stale.commit->isEnabled() && !stale.ack->isEnabled() &&
                    stale.status->text().contains(QStringLiteral("已经切换")),
                "stale review disabled after archive change"))
            return 1;
        stale.cancel();
        if (!ok(open(moved), "reopen approved candidate independently"))
            return 1;
        Review move;
        if (!ok(move.load(w, tree) && move.select() && move.showEvent() && move.approve() &&
                    item(tree, "mark:2") && !item(tree, "review:bookmarks") &&
                    fx::bytes(projectPath) == originalProject,
                "explicit confirmation rebinds selected mark in memory only"))
            return 1;
        if (!ok(w.saveProject(exported, &error) && marks(exported).size() == 1 &&
                    marks(exported)[0].toObject()["file"].toString() == "new/renamed" + QString(ext) &&
                    marks(exported)[0].toObject()["recordSha256"].toString().toLatin1() == ha.toHex(),
                "explicit separate Save persists only selected relative rename and matching fingerprint"))
            return 1;
        off();
        if (!ok(w.openProject(exported, &error) && !w.hub()->replayMode() && open(moved) &&
                    item(tree, "mark:2") && treeHit(tree, "mark:2") && w.selectedSeq() == 2 && raw2(0x311),
                "reopened renamed project still locates exact event through true tree"))
            return 1;
        auto old = stored[0].toObject();
        old.remove("recordSha256");
        auto bad = old;
        bad["recordSha256"] = "abc";
        auto noTime = old;
        noTime["monoNs"] = "1000001";
        if (!ok(editMark(legacy, sourceProject, old) && editMark(invalid, sourceProject, bad) &&
                    editMark(wrongTime, sourceProject, noTime),
                "construct old and malformed projects from actual saved schema"))
            return 1;
        off();
        if (!ok(!w.openProject(invalid, &error) && error.contains("SHA-256") && open(moved) &&
                    item(tree, "mark:2"),
                "malformed provided fingerprint rejected before it can erase current selection/project or "
                "downgrade to legacy"))
            return 1;
        off();
        if (!ok(w.openProject(wrongTime, &error) && open(path) && !item(tree, "mark:2"),
                "unverified legacy mark with missing original timestamp remains unresolved"))
            return 1;
        Review absent;
        if (!ok(absent.load(w, tree) && absent.select() && !absent.showEvent() &&
                    !absent.commit->isEnabled() && absent.status->text().contains(QStringLiteral("无法核验")),
                "do not choose nearby raw event when stored timestamp differs"))
            return 1;
        absent.cancel();
        off();
        const auto legacyBefore = fx::bytes(legacy);
        if (!ok(w.openProject(legacy, &error) && open(path) && !item(tree, "mark:2") &&
                    item(tree, "review:bookmarks"),
                "legacy missing identity is readable but cannot automatically point at B"))
            return 1;
        if (!ok(open(moved) && !item(tree, "mark:2") && !item(tree, "review:bookmarks"),
                "other-path legacy mark is not suggested as a verified move"))
            return 1;
        Review elsewhere;
        if (!ok(elsewhere.load(w, tree, true) && !elsewhere.rows->rowCount(),
                "actual bookmark dropdown opens review; unrelated legacy paths hidden by default"))
            return 1;
        auto *showOthers = elsewhere.d->findChild<QCheckBox *>("bookmarkOtherLegacy");
        if (!showOthers)
            return 1;
        showOthers->click();
        pump();
        if (!ok(elsewhere.select() && elsewhere.showEvent() &&
                    elsewhere.details->toPlainText().contains("0x311") && !elsewhere.commit->isEnabled(),
                "explicit opt-in previews other-path legacy candidate; still no automatic association"))
            return 1;
        elsewhere.cancel();
        if (!ok(open(path) && !item(tree, "mark:2") && fx::bytes(legacy) == legacyBefore,
                "different-path review cancellation leaves original project and A/B unchanged"))
            return 1;
        Review legacyReview;
        if (!ok(legacyReview.load(w, tree) && legacyReview.select() &&
                    legacyReview.status->text().contains(QStringLiteral("不能证明")) &&
                    legacyReview.showEvent() && legacyReview.details->toPlainText().contains("0x711") &&
                    legacyReview.approve() && item(tree, "mark:2") && fx::bytes(legacy) == legacyBefore,
                "legacy relink exposes actual B raw values and needs explicit operator opt-in; old project "
                "not rewritten"))
            return 1;
        if (!ok(w.saveProject(ambiguous, &error) && marks(ambiguous).size() == 1 &&
                    marks(ambiguous)[0].toObject()["recordSha256"].toString().toLatin1() == hb.toHex(),
                "separate explicit migration saves verified target bytes, not an assumed A"))
            return 1;
        auto older = sourceProject;
        older["version"] = 2;
        older.remove("bookmarksV3");
        older["markSession"] = old["file"];
        older["bookmarks"] = QJsonArray{"2"};
        older["markerTimes"] = QJsonObject{{"2", "1000000"}};
        off();
        if (!ok(fx::put(v2, QJsonDocument(older).toJson()) && w.openProject(v2, &error) && open(path) &&
                    !item(tree, "mark:2") && item(tree, "review:bookmarks"),
                "historical v2 session/sequence bookmarks stay accessible only as unverified entries"))
            return 1;
        if (!ok(fx::bytes(moved) == a && fx::bytes(path) == b && fx::bytes(projectPath) == originalProject &&
                    active(w),
                "both originals unchanged, no device / recording / physical TX"))
            return 1;
    }
    // Exact, colliding sequence/time across formats; focus restoration after
    // the real application-modal indexed seek must not alter persistent identity.
    off();
    const auto focusNative = tmp.filePath("focus-native.jsonl"), focusAsc = tmp.filePath("focus-asc.asc"),
               focusProject = tmp.filePath("focus.rdp");
    const auto nativeBytes = fx::sample(false, false), ascBytes = fx::sample(true, true);
    if (!ok(fx::put(focusNative, nativeBytes) && fx::put(focusAsc, ascBytes) &&
                w.openProject(blank, &error) && open(focusNative) && add2() && open(focusAsc) &&
                !item(tree, "mark:2") && add2() && w.saveProject(focusProject, &error) &&
                marks(focusProject).size() == 2 && open(focusNative),
            "native / ASC same sequence and time have independent persisted bookmarks"))
        return 1;
    const auto focusTree = [&] {
        w.activateWindow();
        tree->setFocus(Qt::OtherFocusReason);
        pump(50);
        return tree->hasFocus();
    };
    const auto outside = [&] {
        if (!w.seekReplayAt(0, &error))
            return false;
        return !raw2(0x311) && item(tree, "mark:2");
    };
    const auto restoredFocus = [&] {
        QElapsedTimer wait;
        wait.start();
        while (!tree->hasFocus() && wait.elapsed() < 250)
            pump(5);
        return tree->hasFocus();
    };
    // Same real tree mouse activation path, without an extra test click or
    // manual re-focus after the modal seek. Delete must be tree-scoped again.
    if (!ok(outside() && focusTree() && treeHit(tree, "mark:2"), "actual mouse click on out-of-cache bookmark"))
        return 1;
    if (!ok(restoredFocus() && item(tree, "mark:2") && item(tree, "mark:2")->isSelected() &&
                w.selectedSeq() == 2 && raw2(0x311),
            "successful indexed seek restores project-tree keyboard focus and exact original event"))
        return 1;
    del(tree);
    if (!ok(!item(tree, "mark:2") && w.saveProject(focusProject, &error) && marks(focusProject).size() == 1 &&
                marks(focusProject)[0].toObject()["recordSha256"].toString().toLatin1() ==
                    fx::sha(focusAsc).toHex(),
            "immediate tree Delete removes only explicit native bookmark, not colliding ASC mark"))
        return 1;
    if (!ok(add2() && outside() && focusTree(), "fresh exact bookmark for native keyboard activation"))
        return 1;
    {
        // Select the current tree item without invoking the mouse route; the
        // real Return key then activates the out-of-cache marker.
        auto *it = item(tree, "mark:2");
        tree->setCurrentItem(it, 0, QItemSelectionModel::ClearAndSelect);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier),
            release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(tree, &press);
        QApplication::sendEvent(tree, &release);
        if (!ok(restoredFocus() && item(tree, "mark:2") && item(tree, "mark:2")->isSelected() &&
                    w.selectedSeq() == 2 && raw2(0x311),
                "native keyboard activation follows the same successful seek focus rule"))
            return 1;
    }
    // A real click can also enter the indexed progress dialog and be
    // canceled. Drive its actual Cancel button as soon as that dialog appears,
    // before the worker starts, to avoid racing a short synthetic archive.
    if (!ok(outside() && traceRow(w, 1) && w.selectedSeq() == 1 && focusTree(),
            "select another original event before canceling an out-of-cache bookmark seek"))
        return 1;
    class CancelIndexedSeek final : public QObject {
      public:
        bool clicked = false;
        bool eventFilter(QObject *object, QEvent *event) override {
            auto *dialog = qobject_cast<QDialog *>(object);
            if (!clicked && event->type() == QEvent::Show && dialog &&
                dialog->objectName() == "indexedReplayProgress") {
                if (auto *button = dialog->findChild<QPushButton *>("cancelIndexedReplay")) {
                    clicked = true;
                    button->click();
                }
            }
            return false;
        }
    } cancelSeek;
    const auto cancelArchive = w.hub()->replayArchive();
    const auto cancelPosition = w.hub()->replayPositionNs();
    qApp->installEventFilter(&cancelSeek);
    const bool clicked = treeHit(tree, "mark:2");
    qApp->removeEventFilter(&cancelSeek);
    pump(320);
    const QString cancelNotice = w.statusBar()->currentMessage();
    if (!ok(shot(&w, "canceled-bookmark-keeps-row"), "actual workbench screenshot after canceled bookmark navigation"))
        return 1;
    auto *cancelPane = w.findChild<QWidget *>("workspacePane_trace");
    auto *cancelTable = cancelPane ? cancelPane->findChild<QTableView *>("traceTable") : nullptr;
    const auto selectedRows = cancelTable ? cancelTable->selectionModel()->selectedRows() : QModelIndexList{};
    const bool priorRowStillSelected = std::any_of(selectedRows.cbegin(), selectedRows.cend(),
        [](const QModelIndex &idx) { return idx.data(Qt::UserRole + 1).toULongLong() == 1; });
    if (!ok(clicked && cancelSeek.clicked && !raw2(0x311) && item(tree, "mark:2") &&
                w.saveProject(focusProject, &error) && marks(focusProject).size() == 2,
            "canceled real indexed seek does not pretend the raw event was located or alter bookmarks"))
        return 1;
    if (!ok(w.selectedSeq() == 1 && priorRowStillSelected && w.hub()->replayArchive() == cancelArchive &&
                w.hub()->replayPositionNs() == cancelPosition && !raw2(0x311) && active(w) &&
                fx::bytes(focusNative) == nativeBytes && fx::bytes(focusAsc) == ascBytes,
            "canceling bookmark navigation preserves prior selected Trace row, exact event, original bytes and replay position"))
        return 1;
    if (!ok(cancelNotice.contains(QStringLiteral("已取消")) && !cancelNotice.contains(QStringLiteral("匹配的原始记录")),
            "cancel is reported as cancel, not a missing or mismatched archive"))
        return 1;
    // New user input must invalidate the pending short native-focus retry.
    // Send the two real mouse events on the bookmark, then the next mouse
    // click after native activation but within the bounded restoration period.
    // Do not invoke a shortcut globally or redirect Delete from a text editor.
    if (!ok(outside() && focusTree(), "second out-of-cache seek for focus interruption"))
        return 1;
    auto *search = w.findChild<QLineEdit *>("projectSearch");
    {
        auto *it = item(tree, "mark:2");
        for (auto *p = it->parent(); p; p = p->parent()) p->setExpanded(true);
        tree->scrollToItem(it);
        pump();
        it = item(tree, "mark:2");
        const auto rect = tree->visualItemRect(it).intersected(tree->viewport()->rect());
        if (!ok(search && search->isVisible() && rect.isValid(), "valid independent Explorer text editor target"))
            return 1;
        const auto sendClick = [](QWidget *target, const QPoint &pos) {
            for (auto t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(t, QPointF(pos), QPointF(target->mapToGlobal(pos)), Qt::LeftButton,
                              t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(target, &e);
            }
        };
        sendClick(tree->viewport(), rect.center()); // actual modal navigation
        // A physical second click can arrive only after the native window
        // has reactivated. Keep it inside the short focus restoration period.
        w.activateWindow();
        pump(30);
        if (!ok(QApplication::activeWindow() == &w, "workbench active before subsequent real click"))
            return 1;
        const QPoint global = search->mapToGlobal(search->rect().center());
        const QPoint local = w.windowHandle()->mapFromGlobal(global);
        for (auto t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(t, QPointF(local), QPointF(global), Qt::LeftButton,
                          t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(w.windowHandle(), &e); // native widget-window input routing
        }
        if (!ok(search->hasFocus(), "subsequent native mouse click actually acquires text editor focus"))
            return 1;
        pump(380);
        if (!ok(search->hasFocus() && w.selectedSeq() == 2 && raw2(0x311),
                "later real click in text editor cancels all pending tree focus restoration"))
            return 1;
        for (auto t : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent e(t, Qt::Key_Delete, Qt::NoModifier);
            QApplication::sendEvent(search, &e);
        }
        pump(30);
        if (!ok(w.saveProject(focusProject, &error) && marks(focusProject).size() == 2,
                "Delete in the subsequent text editor is not intercepted and cannot remove any bookmark"))
            return 1;
    }
    // Opening another record changes the scene and archive owner; the old
    // focus retry cannot reselect a colliding marker in that other record.
    if (!ok(outside() && focusTree() && treeHit(tree, "mark:2") && open(focusAsc),
            "switch to different archive during the bounded restoration interval"))
        return 1;
    pump(320);
    if (!ok(item(tree, "mark:2") && tree->selectedItems().isEmpty() && raw2(0x711) &&
                focusTree(),
            "colliding ASC bookmark does not inherit native tree selection"))
        return 1;
    del(tree);
    if (!ok(w.saveProject(focusProject, &error) && marks(focusProject).size() == 2 &&
                fx::bytes(focusNative) == nativeBytes && fx::bytes(focusAsc) == ascBytes && active(w),
            "no selected marker means Delete is harmless; both original archives remain byte-for-byte intact"))
        return 1;
    // Bookmark stepping uses the selected original row even when that row
    // itself is unmarked. Drive the real ribbon menu, not markerStep directly.
    off();
    if (!ok(w.openProject(blank, &error) && open(focusNative), "isolated real workbench for directional bookmark navigation"))
        return 1;
    const auto addAt = [&](quint64 seq) {
        if (!traceRow(w, seq)) return false;
        add->trigger();
        pump();
        return item(tree, QStringLiteral("mark:%1").arg(seq)) != nullptr;
    };
    const auto bookmarkMenu = [&]() -> QMenu * {
        auto *bar = w.findChild<QToolBar *>("mainToolbar");
        auto *btn = bar ? qobject_cast<QToolButton *>(bar->widgetForAction(add)) : nullptr;
        if (!btn || !btn->isVisible() || !btn->menu()) return nullptr;
        auto *menu = btn->menu();
        menu->popup(btn->mapToGlobal(QPoint(0, btn->height())));
        pump();
        return menu->isVisible() ? menu : nullptr;
    };
    const auto menuAction = [](QMenu *menu, bool next) -> QAction * {
        if (!menu) return nullptr;
        const auto title = next ? QStringLiteral("下一个书签") : QStringLiteral("上一个书签");
        for (auto *action : menu->actions()) if (action->text() == title) return action;
        return nullptr;
    };
    const auto chooseDirection = [&](bool next, bool available = true) {
        auto *menu = bookmarkMenu();
        auto *action = menuAction(menu, next);
        if (!action || action->isEnabled() != available) { if (menu) menu->hide(); return false; }
        if (available) {
            menu->setActiveAction(action);
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &press);
        } else menu->hide();
        pump();
        return true;
    };
    if (!ok(addAt(1) && addAt(3) && traceRow(w,2) && !item(tree,"mark:2"), "choose original unmarked middle Trace row between two bookmarks"))
        return 1;
    // Native keyboard scrubbing is debounced; a newer actual tree click
    // is an explicit navigation request and must not be overwritten later.
    auto *positionSlider = w.findChild<QSlider *>("replayPosition");
    if (!ok(positionSlider && positionSlider->isVisible() && positionSlider->value() == positionSlider->maximum(),
            "seek starts at confirmed archive end with visible native position slider")) return 1;
    auto *lastMark = item(tree,"mark:3");
    for (auto *parent = lastMark->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
    tree->scrollToItem(lastMark);
    pump(30);
    lastMark = item(tree,"mark:3");
    const auto markRect = lastMark ? tree->visualItemRect(lastMark).intersected(tree->viewport()->rect()) : QRect{};
    positionSlider->setFocus();
    const auto replayPosition = w.hub()->replayPositionNs();
    for (auto type : {QEvent::KeyPress,QEvent::KeyRelease}) {
        QKeyEvent event(type,Qt::Key_Home,Qt::NoModifier);
        QApplication::sendEvent(positionSlider,&event);
    }
    if (!ok(markRect.isValid() && positionSlider->value()==0 && w.hub()->replayPositionNs()==replayPosition,
            "native Home queues a seek without applying it yet")) return 1;
    for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,QPointF(markRect.center()),QPointF(tree->viewport()->mapToGlobal(markRect.center())),
                          Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(),&event);
    }
    if (!ok(w.selectedSeq()==3 && w.hub()->replayPositionNs()==replayPosition,
            "newer actual bookmark mouse click locates the already-cached event")) return 1;
    pump(260);
    if (!ok(w.selectedSeq()==3 && w.hub()->replayPositionNs()==replayPosition &&
                positionSlider->value()==positionSlider->maximum() && active(w),
            "obsolete pending slider seek cannot undo the newer exact bookmark navigation")) return 1;
    // Reverse the order: a genuinely later slider request must still run.
    positionSlider->setFocus();
    for (auto type : {QEvent::KeyPress,QEvent::KeyRelease}) {
        QKeyEvent event(type,Qt::Key_Home,Qt::NoModifier);
        QApplication::sendEvent(positionSlider,&event);
    }
    pump(260);
    if (!ok(w.hub()->replayPositionNs()==0 && positionSlider->value()==0 && !raw2(0x311) && active(w),
            "new slider keyboard gesture after bookmark navigation still seeks the exact requested start")) return 1;
    if (!ok(w.seekReplayAt(w.hub()->replayDurationNs(), &error) && traceRow(w,2),
            "restore original middle row for directional checks")) return 1;
    if (!ok(chooseDirection(true) && w.selectedSeq() == 3 && chooseDirection(true,false),
            "ribbon Next from an unmarked middle row moves forward, never backward past the end"))
        return 1;
    if (!ok(traceRow(w,2) && chooseDirection(false) && w.selectedSeq() == 1 && chooseDirection(false,false),
            "ribbon Previous from an unmarked middle row moves backward, never forward past the start"))
        return 1;
    const auto wheelDown = [&] {
        const auto middle = positionSlider->rect().center();
        positionSlider->setFocus();
        QWheelEvent event(QPointF(middle),QPointF(positionSlider->mapToGlobal(middle)), QPoint(),QPoint(0,-120),
                          Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(positionSlider,&event);
        return positionSlider->value() < positionSlider->maximum() && w.hub()->replayPositionNs()==replayPosition;
    };
    if (!ok(wheelDown(), "native wheel creates another pending seek at the archive end")) return 1;
    if (!ok(chooseDirection(true) && w.selectedSeq()==3, "new toolbar navigation supersedes wheel seek")) return 1;
    pump(260);
    auto *tracePane = w.findChild<QWidget *>("workspacePane_trace");
    auto *exactTable = tracePane ? tracePane->findChild<QTableView *>("traceTable") : nullptr;
    const auto exactRows = exactTable ? exactTable->selectionModel()->selectedRows() : QModelIndexList{};
    if (!ok(w.selectedSeq()==3 && w.hub()->replayPositionNs()==replayPosition &&
                positionSlider->value()==positionSlider->maximum() &&
                std::any_of(exactRows.cbegin(),exactRows.cend(),[](const QModelIndex &idx) {
                    return idx.data(Qt::UserRole + 1).toULongLong()==3;
                }) && active(w),
            "wheel-then-menu keeps that exact original row, archive time and native slider consistent")) return 1;
    // A second recording reuses the same sequence IDs, but owns none of
    // these marks. It must not inherit or open either navigation target.
    if (!ok(wheelDown() && open(focusAsc) && traceRow(w,2),
            "new archive opens while an old wheel seek was pending")) return 1;
    pump(260);
    if (!ok(w.hub()->replayPositionNs()==replayPosition && raw2(0x711) && w.selectedSeq()==2 &&
                chooseDirection(false,false) && chooseDirection(true,false) &&
                w.selectedSeq() == 2 && raw2(0x711) && fx::bytes(focusNative) == nativeBytes &&
                fx::bytes(focusAsc) == ascBytes && active(w),
            "different archive with colliding raw sequences cannot navigate the first archive's bookmarks"))
        return 1;
    if (!ok(addAt(2) && traceRow(w,1) && chooseDirection(false,false) && chooseDirection(true) &&
                w.selectedSeq() == 2 && traceRow(w,3) && chooseDirection(true,false) && chooseDirection(false) &&
                w.selectedSeq() == 2, "unmarked rows outside the range reach only the single valid neighbor"))
        return 1;
    // Keep an actual old action, switch to a different archive with identical
    // row IDs and a matching neighbor, then deliver a queued activation.
    if (!ok(addAt(3) && open(focusNative) && traceRow(w,2), "prepare original native archive menu before switching source"))
        return 1;
    auto *oldMenu = bookmarkMenu();
    QPointer<QAction> staleNext = menuAction(oldMenu, true);
    if (!ok(oldMenu && staleNext && staleNext->isEnabled(), "actual enabled Next action from the old archive"))
        return 1;
    oldMenu->hide();
    QPointer<QAction> staleCompactNext;
    auto *more = w.findChild<QToolButton *>("replayMore");
    if (more && more->isVisible()) {
        auto *menu = more->menu();
        menu->popup(more->mapToGlobal(QPoint(0, more->height())));
        pump();
        staleCompactNext = menu->findChild<QAction *>("replayNextMarkerMenu");
        if (!ok(menu->isVisible() && staleCompactNext && staleCompactNext->isEnabled(),
                "actual compact replay popup exposes the same old forward bookmark")) return 1;
        menu->hide();
    }
    if (!ok(open(focusAsc) && traceRow(w,2) && staleNext && item(tree,"mark:3"), "different record has the same selected sequence and same forward bookmark ID"))
        return 1;
    staleNext->trigger();
    pump();
    if (!ok(w.selectedSeq() == 2 && raw2(0x711), "stale popup action cannot navigate a new archive"))
        return 1;
    if (staleCompactNext) {
        staleCompactNext->trigger();
        pump();
        if (!ok(w.selectedSeq() == 2 && raw2(0x711), "old compact replay menu action cannot navigate a new archive")) return 1;
    }
    const auto equalFile = tmp.filePath("equal-times.asc");
    const auto equalBytes = QByteArray(ascBytes).replace("0.001000000", "0.000000000")
                                                .replace("0.002000000", "0.000000000");
    if (!ok(fx::put(equalFile, equalBytes) && open(equalFile) && addAt(1) && addAt(3) && traceRow(w,2) &&
                chooseDirection(true) && w.selectedSeq() == 3 && traceRow(w,2) && chooseDirection(false) &&
                w.selectedSeq() == 1 && fx::bytes(equalFile) == equalBytes && active(w),
            "equal original timestamps use sequence as a stable tie-breaker, not frame contents or nearby archive"))
        return 1;
    if (!ok(traceRow(w,2) && w.hub()->replayDurationNs()==0,
            "legitimate archived frames at a single timestamp leave the middle real row selected")) return 1;
    auto *playButton = w.findChild<QPushButton *>("replayPlayPause");
    if (!ok(playButton && playButton->isVisible(), "native transport remains visible for a static archive")) return 1;
    const auto singleTimeArchive = w.hub()->replayArchive();
    const auto singleTimePosition = w.hub()->replayPositionNs();
    int unexpectedResets = 0;
    const auto resetWatch = QObject::connect(w.hub(),&EventHub::reset,&w,[&] { ++unexpectedResets; });
    const auto playPoint=playButton->rect().center();
    for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,QPointF(playPoint),QPointF(playButton->mapToGlobal(playPoint)),Qt::LeftButton,
                          type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(playButton,&event);
    }
    pump(60);
    w.hub()->playReplay(); // independent lower layer must guard even non-UI callers
    pump(60);
    QObject::disconnect(resetWatch);
    if (!ok(w.selectedSeq()==2 && unexpectedResets==0 && w.hub()->replayArchive()==singleTimeArchive &&
                w.hub()->replayPositionNs()==singleTimePosition && active(w) && fx::bytes(equalFile)==equalBytes,
            "clicking the transport on zero-duration archive cannot rebuild scene or replace selected exact frame")) return 1;
    auto *action = w.findChild<QAction *>("playPauseReplayAction");
    if (!ok(playButton && action && !playButton->isEnabled() && !positionSlider->isEnabled() &&
                !action->isEnabled() && playButton->text()==QStringLiteral("静态") &&
                playButton->toolTip().contains(QStringLiteral("时标")) &&
                shot(&w,"static-archive-exact-row") && chooseDirection(true) && w.selectedSeq()==3,
            "no time to advance: play/slider/menu disabled with honest explanation, bookmarks still usable")) return 1;
    // Opt-in combined .25 gate: a genuine local Normal draft must coexist
    // with read-only replay and the exact far-window bookmark. This is an
    // isolated unique profile and test-owned project; never invoke Connect.
    const bool joinedBookmarkMode=qEnvironmentVariableIntValue("RADARDESK_AUDIT_BOOKMARK_MODE_REVEAL")==1;
    QString modeProfile, modePreference, modeProjectPath;
    QByteArray modeProjectBytes;
    QPointer<drivers::CanDevicePanel> modeCan;
    QPointer<QComboBox> modeCombo;
    EventHub::ReplayArchivePtr modeArchive;
    struct BookmarkModePreferenceCleanup {
        QString key;
        ~BookmarkModePreferenceCleanup(){if(!key.isEmpty()){QSettings s;s.remove(key);s.sync();}}
    } modeCleanup;
    int bookmarkPhysicalTx=0;QObject modeLifetime;
    if(joinedBookmarkMode)QObject::connect(w.hub(),&EventHub::physicalCanTxRequested,&modeLifetime,
        [&](quint64,const QString &,const CanPacket &){++bookmarkPhysicalTx;});
    const int passiveMode=int(drivers::CanBusMode::ListenOnly), normalMode=int(drivers::CanBusMode::ActiveBench);
    const auto refreshModeControls=[&]{
        modeCan=w.findChild<drivers::CanDevicePanel *>();
        modeCombo=modeCan?modeCan->findChild<QComboBox *>("canBusMode"):nullptr;
    };
    const auto modeDraftPersisted=[&]{return !modePreference.isEmpty()&&QSettings().value(modePreference).toString()=="activeBench";};
    // The integrated opt-in runs in a second actual workbench. An offline
    // draft there must *not* enable installation for two top-level windows;
    // the standalone one-window manual check must regain its ordinary idle state.
    const int modeWindowCount=[&]{int n=0;for(auto *top:QApplication::topLevelWidgets())if(qobject_cast<MainWindow*>(top))++n;return n;}();
    const auto offlineNormalDraft=[&]{
        return modeCan&&modeCombo&&modeCombo->currentData().toInt()==normalMode&&modeCombo->isEnabled()&&
            modeDraftPersisted()&&!modeCan->isBusy()&&!modeCan->physicalTxReady()&&
            !w.hub()->replayMode()&&active(w)&&!bookmarkPhysicalTx&&modeWindowCount>=1&&w.updateInstallIdle()==(modeWindowCount==1);
    };
    const auto bookmarkModeLocked=[&]{
        return !joinedBookmarkMode||(modeCan&&modeCombo&&modeCombo->currentData().toInt()==passiveMode&&
            !modeCombo->isEnabled()&&modeDraftPersisted()&&!modeCan->isBusy()&&!modeCan->physicalTxReady()&&
            w.hub()->replayMode()&&w.hub()->replayArchive()==modeArchive&&
            EventHub::replayFileSha256(modeArchive)==fx::sha(equalFile)&&w.workspaceRegistry().device(modeProfile).has_value()&&
            fx::bytes(modeProjectPath)==modeProjectBytes&&active(w)&&!bookmarkPhysicalTx&&!w.updateInstallIdle());
    };
    if(joinedBookmarkMode){
        auto *leaveModeReplay=w.findChild<QAction *>("workspaceReplayAction");
        if(!ok(leaveModeReplay&&leaveModeReplay->isEnabled()&&w.hub()->replayMode(),
               "combined mode/bookmark explicit replay exit before offline configuration"))return 1;
        leaveModeReplay->trigger();pump(80);
        if(!ok(!w.hub()->replayMode()&&active(w)&&
                w.addWorkspaceDevice(DeviceKind::Zlg200U,QStringLiteral("书签组合离线CAN"),{},0,&modeProfile,&error)&&
                !modeProfile.isEmpty(),"combined mode/bookmark creates only unique offline ZLG profile"))return 1;
        modePreference=QStringLiteral("devices/zlg200u/mode/%1/0").arg(modeProfile);modeCleanup.key=modePreference;
        w.showCanDevice();pump(80);refreshModeControls();
        if(!ok(modeCan&&modeCombo&&modeCan->workspaceDeviceIndex()==0&&modeCombo->isVisible()&&modeCombo->isEnabled()&&
                modeCombo->currentData().toInt()==passiveMode&&!QSettings().contains(modePreference)&&active(w),
                "combined real unique device starts ListenOnly and no shared preference"))return 1;
        modeCombo->setFocus(Qt::OtherFocusReason);
        for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}){
            QKeyEvent e(t,Qt::Key_Down,Qt::NoModifier);QApplication::sendEvent(modeCombo,&e);
        }
        pump(80);
        modeProjectPath=tmp.filePath("offscreen-normal-draft.rdp");
        if(!ok(offlineNormalDraft()&&w.saveProject(modeProjectPath,&error),
                "actual Normal keyboard choice persisted as offline draft; no connect or TX"))return 1;
        modeProjectBytes=fx::bytes(modeProjectPath);
        const auto savedDevice=project(modeProjectPath).value("deviceSettings").toObject().value(modeProfile).toObject();
        const auto savedMarks=marks(modeProjectPath);
        const auto originalMark=std::any_of(savedMarks.cbegin(),savedMarks.cend(),[&](const QJsonValue &value){
            const auto m=value.toObject();return m.value("seq").toString()==QStringLiteral("3")&&
                m.value("recordSha256").toString().toLatin1()==fx::sha(equalFile).toHex()&&m.value("sourceView").toString()==QStringLiteral("trace");
        });
        if(!ok(!modeProjectBytes.isEmpty()&&savedDevice.value("schema").toInt()==1&&savedDevice.value("channels").isArray()&&
                !savedDevice.contains("mode")&&!savedDevice.contains("armed")&&originalMark&&w.openProject(modeProjectPath,&error),
                "actual saved same UUID project includes exact original bookmark and device draft config, not permissions"))return 1;
        w.showCanDevice();pump(70);refreshModeControls();
        if(!ok(w.workspaceRegistry().device(modeProfile).has_value()&&offlineNormalDraft()&&
                fx::bytes(modeProjectPath)==modeProjectBytes,"explicit same project reopen preserves local Normal preference without activating hardware"))return 1;
        if(!ok(w.openReplayAt(equalFile,&error)&&w.bindWorkspaceView("trace","replay:CAN0",&error)&&traceRow(w,3)&&
                item(tree,"mark:3"),"explicit strict same ASC reopen and real original #3 row prior to far viewport"))return 1;
        modeArchive=w.hub()->replayArchive();refreshModeControls();
        if(!ok(modeArchive&&bookmarkModeLocked(),"actual replay overrides selectable UI to disabled ListenOnly, retains Normal draft, original project and TX interlock"))return 1;
    }
    // The original bookmark source can be legitimately located outside the
    // current scrolled free canvas. Use the existing three-event static ASC,
    // two real Trace windows and exact saved geometry; no new dense fixture.
    w.setWorkspaceFreeLayout(true);pump(70);
    if(!ok(w.addWorkspaceView(ViewKind::Trace,"peertrace","Peer Trace",nullptr,&error)&&
            w.bindWorkspaceView("peertrace","replay:CAN0",&error)&&w.workspaceFreeCanvas(),
            "two native independent Trace source windows in free canvas"))return 1;
    w.showWorkspaceView("trace");w.showWorkspaceView("peertrace");pump(60);
    auto *offscreenCanvas=w.workspaceFreeCanvas();
    QPointer<QMdiSubWindow> bookmarkWindow=offscreenCanvas->window("trace");
    QPointer<QWidget> bookmarkPane=w.findChild<QWidget *>("workspacePane_trace");
    auto *peerWindow=offscreenCanvas->window("peertrace");
    if(!ok(bookmarkWindow&&bookmarkPane&&peerWindow&&item(tree,"mark:3"),
            "existing exact bookmark and original native source instance"))return 1;
    const QSize vp=offscreenCanvas->viewport()->size();
    const QRect wanted(vp.width()+180,vp.height()+180,qMax(320,qMin(500,vp.width()-24)),
                       qMax(200,qMin(280,vp.height()-24)));
    const QRect peerWanted(8,8,qMax(260,qMin(360,vp.width()-24)),qMax(180,qMin(220,vp.height()-24)));
    const auto setFixtureRect=[](QJsonObject p,const QRect &r) {
        p["x"]=r.x();p["y"]=r.y();p["w"]=r.width();p["h"]=r.height();
        p["visible"]=true;p["maximized"]=false;p["compact"]=false;return p;
    };
    auto arrangement=offscreenCanvas->presentation();auto windows=arrangement["windows"].toObject();
    windows["trace"]=setFixtureRect(windows.value("trace").toObject(),wanted);
    windows["peertrace"]=setFixtureRect(windows.value("peertrace").toObject(),peerWanted);
    arrangement["windows"]=windows;arrangement["active"]="peertrace";
    const auto logicalRect=[&](const QString &id) {
        const auto o=offscreenCanvas->presentation().value("windows").toObject().value(id).toObject();
        return QRect(o.value("x").toInt(),o.value("y").toInt(),o.value("w").toInt(),o.value("h").toInt());
    };
    if(!ok(offscreenCanvas->applyPresentation(arrangement),"valid ordinary free-canvas persisted far source geometry"))return 1;
    pump(80);
    if(!ok(logicalRect("trace")==wanted&&logicalRect("peertrace")==peerWanted&&
            offscreenCanvas->horizontalScrollBar()->maximum()>0&&offscreenCanvas->verticalScrollBar()->maximum()>0,
            "native canvas is genuinely scrollable to the far original source; peer geometry independent"))return 1;
    offscreenCanvas->horizontalScrollBar()->setValue(offscreenCanvas->horizontalScrollBar()->maximum());
    offscreenCanvas->verticalScrollBar()->setValue(offscreenCanvas->verticalScrollBar()->maximum());
    pump(60);
    if(!ok(bookmarkWindow->isVisible()&&offscreenCanvas->viewport()->rect().intersects(bookmarkWindow->geometry()),
            "original source really scrolls into the current viewport before close"))return 1;
    bookmarkWindow->close();pump(70); // actual native close event, not delete or replace
    offscreenCanvas->horizontalScrollBar()->setValue(offscreenCanvas->horizontalScrollBar()->minimum());
    offscreenCanvas->verticalScrollBar()->setValue(offscreenCanvas->verticalScrollBar()->minimum());pump(70);
    const auto logicalViewport=[&] {
        return QRect(QPoint(offscreenCanvas->horizontalScrollBar()->value(),offscreenCanvas->verticalScrollBar()->value()),
                     offscreenCanvas->viewport()->size());
    };
    const auto otherWindowOrder=[&] {
        QStringList ids;
        for(const auto &v:offscreenCanvas->presentation().value("order").toArray())
            if(v.toString()!=QStringLiteral("trace"))ids.append(v.toString());
        return ids;
    };
    const auto peerOrderBefore=otherWindowOrder();
    const auto beforeOffscreenProject=fx::bytes(focusProject);
    if(!ok(!w.workspaceViewVisible("trace")&&w.workspaceViewVisible("peertrace")&&logicalRect("trace")==wanted&&
            logicalRect("peertrace")==peerWanted&&!logicalViewport().intersects(wanted)&&bookmarkModeLocked(),
            "source hidden outside current visible canvas, saved logical geometry and peer unchanged"))return 1;
    if(!ok(shot(&w,"far-bookmark-source-before"),"actual viewport before restoring the hidden far original"))return 1;
    // The actual Explorer double-click sequence at one displayed row,
    // rather than invoking a private handler or moving the source window.
    auto *farMarker=item(tree,"mark:3");
    for(auto *parent=farMarker?farMarker->parent():nullptr;parent;parent=parent->parent())parent->setExpanded(true);
    if(farMarker)tree->scrollToItem(farMarker);
    pump(40);
    farMarker=item(tree,"mark:3");
    const auto clickRect=farMarker?tree->visualItemRect(farMarker).intersected(tree->viewport()->rect()):QRect{};
    const bool clickedOffscreen=farMarker&&clickRect.isValid()&&tree->itemAt(clickRect.center())==farMarker;
    const auto rowAtFarPoint=[&] {
        const auto *at=tree->itemAt(clickRect.center());
        return at?at->data(0,Qt::UserRole).toString():QStringLiteral("<none>");
    };
    qInfo()<<"OFFSCREEN MARKER pre rect/viewport/scroll/row/selected"<<clickRect<<tree->viewport()->rect()
           <<tree->verticalScrollBar()->value()<<rowAtFarPoint()<<w.selectedSeq();
    bool sameDoubleClickRow=clickedOffscreen;
    if(clickedOffscreen)for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease,
                                   QEvent::MouseButtonDblClick,QEvent::MouseButtonRelease}){
        const auto point=clickRect.center();
        const auto before=rowAtFarPoint();const auto scrollBefore=tree->verticalScrollBar()->value();
        QMouseEvent e(t,QPointF(point),QPointF(tree->viewport()->mapToGlobal(point)),Qt::LeftButton,
                      t==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(),&e);
        sameDoubleClickRow&=before==QStringLiteral("mark:3")&&rowAtFarPoint()==QStringLiteral("mark:3");
        qInfo()<<"OFFSCREEN NATIVE CLICK event/before/after/scroll before/after/selected"<<t<<before<<rowAtFarPoint()
               <<scrollBefore<<tree->verticalScrollBar()->value()<<w.selectedSeq();
    }
    pump(120);
    const auto visibleTitle=[&] {
        if(!bookmarkWindow)return false;
        const int h=qMax(16,bookmarkWindow->style()->pixelMetric(QStyle::PM_TitleBarHeight,nullptr,bookmarkWindow));
        const QRect title(bookmarkWindow->geometry().topLeft(),QSize(bookmarkWindow->width(),h));
        const auto visible=title.intersected(offscreenCanvas->viewport()->rect());
        return visible.height()>=qMin(h,16)&&visible.width()>=qMin(bookmarkWindow->width(),120);
    };
    qInfo().noquote()<<"OFFSCREEN BOOKMARK actual logical wanted/viewport/physical window/visible title/active"
                     <<wanted<<logicalViewport()<<(bookmarkWindow?bookmarkWindow->geometry():QRect())<<visibleTitle()<<offscreenCanvas->activeControl();
    qInfo()<<"OFFSCREEN IDENTITY actual same window/pane/visible/native/peer/order/selected/raw/project/idle"
           <<(bookmarkWindow==offscreenCanvas->window("trace"))<<(bookmarkPane==w.findChild<QWidget *>("workspacePane_trace"))
           <<w.workspaceViewVisible("trace")<<(offscreenCanvas->activeSubWindow()==bookmarkWindow)
           <<logicalRect("peertrace")<<peerWanted<<(otherWindowOrder()==peerOrderBefore)<<w.selectedSeq()
           <<(fx::bytes(equalFile)==equalBytes)<<(fx::bytes(focusProject)==beforeOffscreenProject)<<active(w);
    if(!ok(shot(&w,"far-bookmark-source-actual"),"actual native screenshot of far bookmark activation result"))return 1;
    if(!ok(clickedOffscreen&&sameDoubleClickRow&&bookmarkWindow==offscreenCanvas->window("trace")&&
            bookmarkPane==w.findChild<QWidget *>("workspacePane_trace")&&w.workspaceViewVisible("trace")&&
            offscreenCanvas->activeControl()=="trace"&&offscreenCanvas->activeSubWindow()==bookmarkWindow&&
            visibleTitle()&&logicalRect("trace")==wanted&&
            logicalRect("peertrace")==peerWanted&&otherWindowOrder()==peerOrderBefore&&
            w.workspaceViewVisible("peertrace")&&w.selectedSeq()==3&&
            fx::bytes(equalFile)==equalBytes&&fx::bytes(focusProject)==beforeOffscreenProject&&active(w)&&bookmarkModeLocked(),
            "actual bookmark double-click reveals the same far source title; no auto-reposition, other-window change, or file mutation"))return 1;
    const auto visibleViewport=logicalViewport();
    if(!ok(treeHit(tree,"mark:3")&&visibleTitle()&&logicalViewport()==visibleViewport&&
            logicalRect("trace")==wanted&&logicalRect("peertrace")==peerWanted&&otherWindowOrder()==peerOrderBefore&&bookmarkModeLocked(),
            "repeated explicit bookmark when title already reachable does not scroll or alter another window"))return 1;
    // A source can also be logically visible but scrolled away while the
    // user is operating a peer. Return on the bookmark must re-reveal it.
    offscreenCanvas->horizontalScrollBar()->setValue(offscreenCanvas->horizontalScrollBar()->minimum());
    offscreenCanvas->verticalScrollBar()->setValue(offscreenCanvas->verticalScrollBar()->minimum());pump(60);
    if(!ok(w.workspaceViewVisible("trace")&&!logicalViewport().intersects(wanted)&&logicalRect("trace")==wanted,
            "same original visible source genuinely scrolled away without altering logical layout"))return 1;
    auto *returnMarker=item(tree,"mark:3");
    if(!ok(returnMarker,"same exact bookmark remains available for actual keyboard activation"))return 1;
    tree->setCurrentItem(returnMarker,0,QItemSelectionModel::ClearAndSelect);tree->setFocus(Qt::OtherFocusReason);
    for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}){
        QKeyEvent e(t,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(tree,&e);
    }
    pump(120);
    if(!ok(bookmarkWindow==offscreenCanvas->window("trace")&&offscreenCanvas->activeSubWindow()==bookmarkWindow&&
            visibleTitle()&&logicalRect("trace")==wanted&&logicalRect("peertrace")==peerWanted&&
            otherWindowOrder()==peerOrderBefore&&w.selectedSeq()==3&&active(w)&&fx::bytes(equalFile)==equalBytes&&
            fx::bytes(focusProject)==beforeOffscreenProject&&bookmarkModeLocked(),
            "actual Return re-reveals the same already-visible far source, preserving peer, original identity and layout"))return 1;
    if(joinedBookmarkMode){
        // Same actual Trace source, same selected original event, and actual
        // ID-cell tooltip. No programmatic substitute for the hovered row.
        auto *grid=bookmarkPane?bookmarkPane->findChild<QTableView *>("traceTable"):nullptr;
        const auto raw=w.hub()->snapshot();const auto actual=std::find_if(raw.cbegin(),raw.cend(),[](const RawEvent &e){return e.seq==3;});
        QModelIndex idCell;
        if(grid)for(int r=0;r<grid->model()->rowCount();++r)
            if(grid->model()->index(r,0).data(Qt::UserRole+1).toULongLong()==3){idCell=grid->model()->index(r,3);break;}
        if(!ok(grid&&grid->isVisible()&&idCell.isValid()&&actual!=raw.cend()&&!actual->sourceKey.isEmpty(),
                "combined actual visible original Trace ID cell carries real selected #3 source"))return 1;
        grid->scrollTo(idCell,QAbstractItemView::EnsureVisible);pump(60);
        const QRect cellRect=grid->visualRect(idCell).intersected(grid->viewport()->rect());
        if(!ok(cellRect.isValid()&&grid->indexAt(cellRect.center())==idCell&&bookmarkModeLocked(),
                "combined actual #3 ID hover target is reachable while replay remains ListenOnly"))return 1;
        const auto hoverViewport=logicalViewport();const QPoint point=cellRect.center();QToolTip::hideText();
        QHelpEvent hover(QEvent::ToolTip,point,grid->viewport()->mapToGlobal(point));
        QApplication::sendEvent(grid->viewport(),&hover);pump(40);
        const auto actualTip=QToolTip::text();QToolTip::hideText();
        if(!ok(!actualTip.isEmpty()&&actualTip==idCell.data(Qt::ToolTipRole).toString()&&
                actualTip.contains(QStringLiteral("原始事件 #3"))&&actualTip.contains(actual->sourceKey)&&
                w.selectedSeq()==3&&bookmarkWindow==offscreenCanvas->window("trace")&&visibleTitle()&&
                logicalViewport()==hoverViewport&&logicalRect("trace")==wanted&&logicalRect("peertrace")==peerWanted&&
                otherWindowOrder()==peerOrderBefore&&bookmarkModeLocked()&&shot(&w,"combined-normal-far-bookmark"),
                "actual ID tooltip/Return remains the exact original #3 view, same archive/project, Normal draft retained and all TX locked"))return 1;
        auto *leaveModeReplay=w.findChild<QAction *>("workspaceReplayAction");
        if(!ok(leaveModeReplay&&leaveModeReplay->isEnabled(),"actual replay exit still available after bookmark and hover"))return 1;
        leaveModeReplay->trigger();pump(70);w.showCanDevice();pump(70);refreshModeControls();
        if(!ok(offlineNormalDraft()&&fx::bytes(modeProjectPath)==modeProjectBytes&&fx::bytes(equalFile)==equalBytes&&
                fx::bytes(focusProject)==beforeOffscreenProject&&w.workspaceRegistry().device(modeProfile).has_value(),
                "actual replay exit restores same UUID offline Normal draft, no authorization, project or original-byte mutation"))return 1;
        qInfo()<<"COMBINED NORMAL DRAFT + FAR BOOKMARK + TRACE HOVER passed"<<n;
        return 0; // dedicated cross gate; ordinary full bookmark tests continue below
    }
    // Separate isolated synthetic acceptance workbench. Normal device-first gates are never bypassed.
    MainWindow synthetic(nullptr, true, false);
    synthetic.show();
    pump(80);
    synthetic.hub()->stopMock();
    const auto live = tmp.filePath("synthetic-recording.jsonl"), during = tmp.filePath("live-before.rdp"),
               after = tmp.filePath("live-after.rdp");
    if (!ok(synthetic.startRecordingAt(live, &error),
            "synthetic-only real recording starts with no physical device"))
        return 1;
    for (int i = 0; i < 3; ++i) {
        RawEvent r;
        r.channel = "CAN0";
        r.can.id = 0x120 + i;
        r.can.data = QByteArray(2, char(i));
        synthetic.hub()->injectMock(r);
    }
    pump(120);
    const auto events = synthetic.hub()->snapshot();
    if (!ok(!events.isEmpty() && QMetaObject::invokeMethod(&synthetic, "chooseEvent", Qt::DirectConnection,
                                                           Q_ARG(quint64, events.last().seq)),
            "choose actual in-progress synthetic raw event"))
        return 1;
    synthetic.mark();
    if (!ok(synthetic.saveProject(during, &error) && marks(during).size() == 1 &&
                !marks(during).first().toObject().contains("recordSha256"),
            "incomplete recorder has no invented stable file identity"))
        return 1;
    const auto before = fx::bytes(during);
    synthetic.stopRecording();
    pump(100);
    if (!ok(synthetic.saveProject(after, &error) && marks(after).size() == 1 &&
                marks(after).first().toObject()["recordSha256"].toString().toLatin1() ==
                    fx::sha(live).toHex() &&
                fx::bytes(during) == before,
            "after footer flush one-time digest joins pre-existing live bookmark without rewriting its older "
            "project"))
        return 1;
    if (!ok(synthetic.openProject(after, &error) && synthetic.openReplayAt(live, &error) &&
                !synthetic.hub()->externalCanActive() && !synthetic.hub()->txArmed(),
            "finalized synthetic file/project reopens without hardware or sending"))
        return 1;
    qInfo() << "Bookmark source GUI passed" << n;
    return 0;
}

int runDenseBookmarkBoundaryProbe(MainWindow &w,const QString &screens) {
    namespace dense=dense_replay_fixture;
    QTemporaryDir tmp;
    QString why;
    int checks=0;
    const auto check=[&](bool value,const QString &message){
        qInfo().noquote()<<(value?"PASS":"FAIL")<<++checks<<message<<(value?QString{}:why);
        return value;
    };
    const int Count=dense::Count;
    const qint64 clusterTime=dense::ClusterNs;
    const auto mode=w.width()<=900?dense::Timeline::FinalCluster:dense::Timeline::TrailingTime;
    const auto path=tmp.filePath("equal-time-dense.jsonl"), projectPath=tmp.filePath("dense-mark.rdp"),
               replacementPath=tmp.filePath("colliding-replacement.jsonl");
    if(!check(tmp.isValid()&&dense::write(path,mode),"independent dense synthetic fixture"))return 1;
    const auto identity=fx::sha(path);
    const quint64 target=dense::seq(1);
    const auto markerKey=QStringLiteral("mark:%1").arg(target);
    auto *tree=w.findChild<QTreeWidget *>("projectTree");
    auto *add=w.findChild<QAction *>("workspaceBookmarkAction");
    auto *play=w.findChild<QPushButton *>("replayPlayPause");
    auto *slider=w.findChild<QSlider *>("replayPosition");
    const auto waitFor=[&](const std::function<bool()> &condition,int ms) {
        QElapsedTimer elapsed;elapsed.start();
        while(!condition()&&elapsed.elapsed()<ms)pump(20);
        return condition();
    };
    int physicalTx=0;QObject lifetime;
    QObject::connect(w.hub(),&EventHub::physicalCanTxRequested,&lifetime,[&](quint64,const QString &,const CanPacket &){++physicalTx;});
    w.setWorkspaceFreeLayout(true);
    if(!check(tree&&add&&play&&slider&&w.openReplayAt(path,&why)&&w.bindWorkspaceView("trace","replay:CAN0",&why)&&
              EventHub::replayFileSha256(w.hub()->replayArchive())==identity&&w.hub()->replayArchiveEventCount()==Count&&
              !w.hub()->retainedEventTime(target).has_value()&&active(w),
              "strict validated 30000 records at identical legal time, early exact raw frame beyond EOF cache"))return 1;
    w.showWorkspaceView("trace");pump(40);
    slider->setFocus();
    for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}){
        QKeyEvent e(t,Qt::Key_Home,Qt::NoModifier);QApplication::sendEvent(slider,&e);
    }
    if(!check(waitFor([&]{return w.hub()->replayPositionNs()==0&&play->isEnabled();},5000)&&
              w.hub()->replayCursorIndex()==1&&!w.hub()->retainedEventTime(target).has_value(),
              "native slider starts before dense same-time cluster"))return 1;
    bool haltedForMark=false;
    const auto earlyPause=QObject::connect(w.hub(),&EventHub::eventBatch,&lifetime,[&](const QVector<RawEvent> &batch) {
        if(haltedForMark||!w.hub()->replayPlaying())return;
        if(std::none_of(batch.cbegin(),batch.cend(),[&](const RawEvent &r){return r.seq==target&&r.monoNs==clusterTime;}))return;
        const auto pt=play->rect().center();
        for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent e(t,QPointF(pt),QPointF(play->mapToGlobal(pt)),Qt::LeftButton,
                          t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(play,&e);
        }
        haltedForMark=!w.hub()->replayPlaying();
    });
    if(!check(hit(play,play->rect().center())&&waitFor([&]{return haltedForMark;},5000)&&
              w.hub()->replayCursorIndex()<Count&&w.hub()->retainedEventTime(target)==clusterTime&&
              (mode!=dense::Timeline::FinalCluster || w.hub()->replayPositionNs()==w.hub()->replayDurationNs()),
              "actual Play then actual Pause during first containing batch retains early dense frame"))return 1;
    QObject::disconnect(earlyPause);
    if(!check(traceRow(w,target),"actual visible Trace row click selects early frame #10, never guessed by time"))return 1;
    add->trigger();pump();
    const QPointer<QWidget> originPane=w.findChild<QWidget *>("workspacePane_trace");
    if(!check(item(tree,markerKey)&&originPane&&w.addWorkspaceView(ViewKind::Trace,"denseother","Other Trace",nullptr,&why)&&
                w.bindWorkspaceView("denseother","replay:CAN0",&why),
              "exact bookmark plus independent same-channel second Trace"))return 1;
    w.showWorkspaceView("denseother");pump(40);
    const auto filterFor=[&]() -> QLineEdit* {
        auto *pane=w.findChild<QWidget *>("workspacePane_denseother");
        return pane?pane->findChild<QLineEdit *>("traceIdFilter"):nullptr;
    };
    auto *otherFilter=filterFor();
    if(!check(otherFilter,"other actual Trace filter"))return 1;
    otherFilter->setText("0x400");pump(150);
    if(!check(w.saveProject(projectPath,&why)&&marks(projectPath).size()==1,
              "explicit save retains source instance, independent filter and exact archive bookmark"))return 1;
    const auto persisted=marks(projectPath).at(0).toObject();
    const auto projectBytes=fx::bytes(projectPath);
    if(!check(persisted.value("seq").toString().toULongLong()==target&&persisted.value("monoNs").toString().toLongLong()==clusterTime&&
              persisted.value("recordSha256").toString().toLatin1()==identity.toHex()&&persisted.value("sourceView").toString()=="trace",
              "persisted exact sparse sequence, original source timestamp and complete verified file SHA"))return 1;

    auto *originWindow=w.workspaceFreeCanvas()?w.workspaceFreeCanvas()->window("trace"):nullptr;
    if(!check(originWindow,"original native free-window instance"))return 1;
    originWindow->close();pump(40);
    if(!check(!w.workspaceViewVisible("trace")&&w.workspaceViewVisible("denseother"),"close only original Trace; keep other filtered view"))return 1;
    if(!check(hit(play,play->rect().center())&&waitFor([&]{return !w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()==Count;},20000)&&
              !w.hub()->retainedEventTime(target).has_value()&&item(tree,markerKey)&&active(w),
              "resume naturally evicts only raw cache entry; exact bookmark remains in current archive"))return 1;
    const auto archive=w.hub()->replayArchive();
    RawEvent verified;
    if(!check(EventHub::inspectReplayEvent(archive,target,clusterTime,&verified,&why)&&verified.seq==target&&
              verified.monoNs==clusterTime&&verified.can.id==0x456&&verified.can.data==QByteArray(1,char(0x5A)),
              "independent indexed SHA-verified read proves early original event still exists with its exact bytes"))return 1;
    if(!check(treeHit(tree,markerKey),"actual Explorer mouse click of the persisted earlier bookmark"))return 1;
    pump(320);
    const auto notice=w.statusBar()->currentMessage();
    auto *pane=w.findChild<QWidget *>("workspacePane_trace");
    auto *table=pane?pane->findChild<QTableView *>("traceTable"):nullptr;
    const auto rows=table?table->selectionModel()->selectedRows():QModelIndexList{};
    const bool selectedReal=std::any_of(rows.cbegin(),rows.cend(),[&](const QModelIndex &idx){
        return idx.data(Qt::UserRole+1).toULongLong()==target;
    });
    qInfo().noquote()<<"DENSE BOOKMARK actual cursor/retained/selected/table/notice"
                     <<w.hub()->replayCursorIndex()<<w.hub()->retainedEventTime(target).has_value()<<w.selectedSeq()<<selectedReal<<notice;
    RawEvent after;
    if(!check(w.hub()->replayArchive()==archive&&fx::sha(path)==identity&&fx::bytes(projectPath)==projectBytes&&
              item(tree,markerKey)&&EventHub::inspectReplayEvent(archive,target,clusterTime,&after,&why)&&
              after.seq==verified.seq&&after.monoNs==verified.monoNs&&after.can.id==verified.can.id&&after.can.data==verified.can.data&&
              active(w)&&!physicalTx,
              "navigation did not rewrite archived or project bytes, change archive identity or send traffic"))return 1;
    if(!screens.isEmpty()){QDir().mkpath(screens);w.grab().save(QDir(screens).filePath("dense-bookmark-probe.png"));}
    const auto otherHasTarget=[&] {
        auto *otherPane=w.findChild<QWidget *>("workspacePane_denseother");
        auto *other=otherPane?otherPane->findChild<QTableView *>("traceTable"):nullptr;
        if(!other)return true;
        const auto rows=other->selectionModel()->selectedRows();
        return std::any_of(rows.cbegin(),rows.cend(),[&](const QModelIndex &idx){return idx.data(Qt::UserRole+1).toULongLong()==target;});
    };
    const bool located=w.hub()->retainedEventTime(target)==clusterTime&&w.selectedSeq()==target&&selectedReal;
    if(!check(located&&w.hub()->replayCursorIndex()==2&&w.hub()->replayPositionNs()==clusterTime-dense::FirstNs&&
              !w.hub()->replayCursorIndexConfirmed()&&w.hub()->snapshot().size()==2,
              "exact earlier same-time bookmark locates original frame at exclusive ordinal, no substitute or fabricated time"))return 1;
    if(!check(!w.updateInstallIdle()&&active(w)&&physicalTx==0,
              "exact ordinal replay remains an offline read-only scene and blocks actual update handoff"))return 1;
    // Opt in only for the combined audit: preserve every original dense/
    // Return/Play timing scenario unmodified in the existing CTest runs.
    if (qEnvironmentVariableIntValue("RADARDESK_AUDIT_DENSE_FAULT_WINDOW")==1) {
        const auto exactEarly=[&]{
            auto *p=w.findChild<QWidget *>("workspacePane_trace");
            auto *t=p?p->findChild<QTableView *>("traceTable"):nullptr;
            const auto activeRows=t?t->selectionModel()->selectedRows():QModelIndexList{};
            const bool exact=std::any_of(activeRows.cbegin(),activeRows.cend(),[&](const QModelIndex &idx){
                return idx.data(Qt::UserRole+1).toULongLong()==target;
            });
            return exact && w.hub()->replayCursorIndex()==2 && !w.hub()->replayCursorIndexConfirmed() &&
                w.hub()->retainedEventTime(target)==clusterTime && w.hub()->snapshot().size()==2 &&
                w.selectedSeq()==target && fx::bytes(projectPath)==projectBytes && active(w) && !physicalTx;
        };
        if (!check(auditFaultSliceOnCurrentCursor(w,path,tmp.filePath("exact-ordinal-fault.jsonl"),clusterTime,
                   exactEarly,&why) && exactEarly() && fx::sha(path)==identity,
                   "actual fault save streams requested rows while exact early dense bookmark stays at ordinal 2; no time seek or rewrite"))
            return 1;
        qInfo()<<"COMBINED EARLY BOOKMARK FAULT passed"<<checks;
        return 0; // separate opt-in case; original dense timing/Return/Play tests continue unchanged when unset
    }
    // The exact ordinal boundary, not a rounded timestamp, must be used by
    // the archive-only search. This is the production verified reader on the
    // same actual MainWindow archive, not the retained Trace model or a mock.
    using MatchDirection=EventHub::ReplayMatchDirection;
    using MatchStatus=EventHub::ReplayMatchStatus;
    EventHub::ReplayCanQuery nextQuery,previousQuery;
    if(!check(EventHub::parseReplayCanQuery("CAN0","0x402",false,"",&nextQuery,&why)&&
              EventHub::parseReplayCanQuery("CAN0","0x456",false,"",&previousQuery,&why),
              "parse actual next and previous archive identities around exact ordinal"))return 1;
    const auto exactArchive=w.hub()->replayArchive();
    const auto exactCursor=w.hub()->replayCursorIndex();
    const auto exactPosition=w.hub()->replayPositionNs();
    int searchResets=0;
    const auto monitorSearch=QObject::connect(w.hub(),&EventHub::reset,&lifetime,[&]{++searchResets;});
    const auto nextMatch=EventHub::findReplayCan(exactArchive,nextQuery,exactCursor,Count,MatchDirection::Next);
    const auto prevMatch=EventHub::findReplayCan(exactArchive,previousQuery,0,exactCursor,MatchDirection::Previous);
    QObject::disconnect(monitorSearch);
    const auto exactMatch=[&](const EventHub::ReplayCanSearchResultPtr &r,int ordinal){
        return r && r->archive==exactArchive && r->status==MatchStatus::Found && r->examined==1 &&
               r->match.index==quint64(ordinal) && r->match.seq==dense::seq(ordinal) &&
               r->match.relativeNs==clusterTime-dense::FirstNs &&
               r->match.channel==QStringLiteral("CAN0")&&!r->match.tx&&
               r->match.can.id==dense::id(ordinal)&&r->match.can.data==dense::data(ordinal);
    };
    if(!check(exactMatch(nextMatch,2)&&exactMatch(prevMatch,1)&&!searchResets&&
              w.hub()->replayArchive()==exactArchive&&w.hub()->replayCursorIndex()==exactCursor&&
              w.hub()->replayPositionNs()==exactPosition&&!w.hub()->replayCursorIndexConfirmed()&&
              w.selectedSeq()==target&&w.hub()->retainedEventTime(target)==clusterTime&&
              w.hub()->snapshot().size()==2&&fx::sha(path)==identity&&fx::bytes(projectPath)==projectBytes&&
              !w.updateInstallIdle()&&active(w)&&physicalTx==0,
              "actual same-time archive Next and Previous use the exact ordinal boundary, inspect one frame each, and leave selection, scene and original bytes intact"))return 1;
    if(!check(originPane==pane&&w.workspaceViewVisible("trace")&&filterFor()&&filterFor()->text()=="0x400"&&!otherHasTarget(),
              "same original Trace instance reopens; other Trace filter and local selection remain independent"))return 1;
    // At an ordinal-specific prefix, the rounded time thumb can already be
    // at Home (trailing-time fixture) or End (final-time fixture). Explicit
    // ordinary time navigation still means the original inclusive boundary.
    const bool atEnd=mode==dense::Timeline::FinalCluster;
    const int endpoint=atEnd?slider->maximum():slider->minimum();
    const quint64 expectedPrefix=atEnd?quint64(Count):quint64(1);
    const auto endpointTime=atEnd?w.hub()->replayDurationNs():qint64(0);
    const int endpointKey=atEnd?Qt::Key_End:Qt::Key_Home;
    const auto keyEndpoint=[&] {
        slider->setFocus();
        for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}) {
            QKeyEvent e(t,endpointKey,Qt::NoModifier);QApplication::sendEvent(slider,&e);
        }
    };
    const auto mouseEndpoint=[&] {
        QStyleOptionSlider opt;opt.initFrom(slider);opt.orientation=slider->orientation();
        opt.minimum=slider->minimum();opt.maximum=slider->maximum();
        opt.sliderValue=slider->value();opt.sliderPosition=slider->sliderPosition();
        const auto pos=slider->style()->subControlRect(QStyle::CC_Slider,&opt,QStyle::SC_SliderHandle,slider).center();
        QMouseEvent press(QEvent::MouseButtonPress,QPointF(pos),QPointF(slider->mapToGlobal(pos)),
                          Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(slider,&press);
        const bool down=slider->isSliderDown();
        QMouseEvent release(QEvent::MouseButtonRelease,QPointF(pos),QPointF(slider->mapToGlobal(pos)),
                            Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(slider,&release);
        return down&&!slider->isSliderDown();
    };
    const auto ordinaryEndpoint=[&] {return w.hub()->replayCursorIndexConfirmed()&&
        w.hub()->replayCursorIndex()==expectedPrefix&&w.hub()->replayPositionNs()==endpointTime&&
        !w.hub()->retainedEventTime(target).has_value()&&item(tree,markerKey);};
    const auto partialTarget=[&] {return w.hub()->replayCursorIndex()==2&&!w.hub()->replayCursorIndexConfirmed()&&
        w.hub()->retainedEventTime(target)==clusterTime&&slider->value()==endpoint;};
    class ProgressCount final:public QObject {
      public:
        int shown=0;
        bool eventFilter(QObject *obj,QEvent *e) override {
            if(e->type()==QEvent::Show&&obj->objectName()=="indexedReplayProgress"&&qobject_cast<QDialog *>(obj))
                ++shown;
            return false;
        }
    } progressCount;
    qApp->installEventFilter(&progressCount);
    if(!check(partialTarget(),"exact partial ordinal shares an unchanged rounded time slider endpoint"))return 1;
    // The exact selected #10 is already verified, while complete time-prefix
    // coverage is not. Inspect both actual UI presentations of that distinction.
    auto *healthAction=w.findChild<QAction *>("workspaceViewAction_healthDock");
    auto *bottom=w.findChild<QLabel *>("pipelineStatusText");
    auto *healthView=w.findChild<QTextBrowser *>("pipelineHealth");
    const QString shortPrefix=QStringLiteral("时标前缀未完整");
    const QString detailPrefix=QStringLiteral("尚未确认当前时标的完整档案前缀");
    const QString detailTip=QStringLiteral("档案游标尚未确认到当前时标的完整边界");
    if(!check(healthAction&&bottom&&healthView,"actual status and Health diagnostic controls exist"))return 1;
    healthAction->trigger();w.statusBar()->clearMessage();pump(50);
    const auto partialNotice=[&] {
        return bottom->isVisible()&&healthView->isVisible()&&bottom->text().contains(shortPrefix)&&
            bottom->text().contains(QStringLiteral("回放前缀 2/"))&&
            healthView->toPlainText().contains(detailPrefix)&&bottom->toolTip().contains(detailTip)&&
            bottom->toolTip().contains(QStringLiteral("有界历史"))&&
            bottom->toolTip().contains(QStringLiteral("当前回放历史裁剪"));
    };
    const bool partialNoticeReady=waitFor(partialNotice,1500);
    qInfo().noquote()<<"exact partial status/health/tooltip"<<bottom->text()<<healthView->toPlainText().left(440)<<bottom->toolTip();
    if(!check(partialNoticeReady&&partialTarget()&&w.selectedSeq()==target&&active(w),
              "exact frame remains verified; visible status and Health identify only incomplete time-prefix boundary, not uncertain frame position"))return 1;
    if(!check(w.hideWorkspaceView("healthDock"),"close only transient diagnostic pane before ordinary time command"))return 1;
    keyEndpoint();
    if(!check(waitFor(ordinaryEndpoint,5000)&&progressCount.shown==1,
              "same-value actual keyboard Home/End restores inclusive prefix with exactly one indexed task"))return 1;
    healthAction->trigger();w.statusBar()->clearMessage();pump(50);
    const auto confirmedNotice=[&] {
        return bottom->isVisible()&&healthView->isVisible()&&
            bottom->text().contains(QStringLiteral("回放前缀 %1/").arg(expectedPrefix))&&
            healthView->toPlainText().contains(QStringLiteral("当前回放分发前缀"))&&
            !bottom->text().contains(shortPrefix)&&!bottom->toolTip().contains(detailTip)&&
            !healthView->toPlainText().contains(detailPrefix);
    };
    if(!check(waitFor(confirmedNotice,1500)&&ordinaryEndpoint()&&active(w),
              "ordinary inclusive boundary confirmation removes only incomplete-prefix notices, retains archive identity and lock"))return 1;
    if(!check(w.hideWorkspaceView("healthDock"),"hide diagnostic pane again without altering source controls"))return 1;
    int duplicateResets=0;
    const auto duplicateWatch=QObject::connect(w.hub(),&EventHub::reset,&lifetime,[&]{++duplicateResets;});
    keyEndpoint();pump(260);
    if(!check(ordinaryEndpoint()&&!duplicateResets&&progressCount.shown==1,
              "same endpoint command when fully confirmed never repeats indexed work"))return 1;
    if(!check(treeHit(tree,markerKey)&&partialTarget(),"actual bookmark remains independently reachable after ordinary endpoint"))return 1;
    const auto beforeMouse=progressCount.shown;
    if(!check(mouseEndpoint()&&waitFor(ordinaryEndpoint,5000)&&progressCount.shown==beforeMouse+1,
              "same-value actual mouse handle restores inclusive prefix with exactly one indexed task"))return 1;
    const auto confirmedResets=duplicateResets;
    const auto confirmedProgress=progressCount.shown;
    if(!check(mouseEndpoint(),"actual mouse handle accepts repeated confirmed endpoint gesture"))return 1;
    pump(260);
    if(!check(ordinaryEndpoint()&&duplicateResets==confirmedResets&&progressCount.shown==confirmedProgress,
              "confirmed same-value mouse release creates no extra async seek or progress task"))return 1;
    qApp->removeEventFilter(&progressCount);
    QObject::disconnect(duplicateWatch);
    if(!check(treeHit(tree,markerKey)&&partialTarget(),"exact earlier bookmark remains usable after time-prefix restoration"))return 1;

    auto *leave=w.findChild<QAction *>("workspaceReplayAction");
    if(!check(leave&&leave->isEnabled()&&w.hub()->replayMode(),"actual replay exit action before opening saved project"))return 1;
    leave->trigger();pump(50);
    if(!check(!w.hub()->replayMode()&&active(w)&&w.updateInstallIdle()&&physicalTx==0,
              "leaving exact replay restores idle handoff eligibility without physical activity"))return 1;
    if(!check(!w.hub()->replayMode()&&active(w)&&
              w.openProject(projectPath,&why)&&!w.hub()->replayMode()&&active(w)&&
              w.openReplayAt(path,&why)&&w.bindWorkspaceView("trace","replay:CAN0",&why)&&
              w.bindWorkspaceView("denseother","replay:CAN0",&why)&&item(tree,markerKey)&&
              !w.hub()->retainedEventTime(target),"explicit project reopen then original archive restores bookmark identity, not playback/device activation"))return 1;
    // A different verified archive can have the exact same sequence and time.
    // The queued old preparation is intentionally stale when its actual
    // progress dialog is shown; never commit the old result or select by IDs.
    QFile alternative(replacementPath);
    const auto alternate=fx::line({{"type","radardesk"},{"schema",1},{"source","mock"}})+
        fx::line({{"type","event"},{"seq",QString::number(target)},{"monoNs",QString::number(clusterTime)},
                  {"channel","CAN0"},{"serial",false},{"tx",false},{"note","SYNTHETIC COLLIDING REPLACEMENT"},{"id",0x457},{"fd",false},
                  {"extended",false},{"brs",false},{"data64","aw=="}});
    if(!check(alternative.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&alternative.write(alternate)==alternate.size(),
              "separate same-sequence/time but different-byte synthetic archive"))return 1;
    alternative.close();
    const auto replacement=EventHub::prepareReplay(replacementPath,&why);
    if(!check(bool(replacement)&&EventHub::replayFileSha256(replacement)!=identity,"verify distinct replacement identity"))return 1;
    class ReplaceDuringLocate final:public QObject {
       public:
        MainWindow *w=nullptr;EventHub::ReplayArchivePtr replacement;bool switched=false;
        bool eventFilter(QObject *obj,QEvent *e) override {
            auto *d=qobject_cast<QDialog *>(obj);
            if(!switched&&e->type()==QEvent::Show&&d&&d->objectName()=="indexedReplayProgress"){
                QString error;
                switched=w->hub()->installPreparedReplay(replacement,&error);
            }
            return false;
        }
    } replace;
    replace.w=&w;replace.replacement=replacement;
    qApp->installEventFilter(&replace);
    const bool clickedStale=treeHit(tree,markerKey);
    qApp->removeEventFilter(&replace);pump(100);
    const auto altRaw=w.hub()->snapshot();
    if(!check(clickedStale&&replace.switched&&w.hub()->replayArchive()==replacement&&w.hub()->replayCursorIndex()==1&&
              altRaw.size()==1&&altRaw[0].seq==target&&altRaw[0].monoNs==clusterTime&&altRaw[0].can.id==0x457&&
              altRaw[0].can.data==QByteArray(1,char(0x6B))&&!item(tree,markerKey)&&active(w),
              "actual pending exact tree navigation cannot commit old content into replacement scene with matching seq/time"))return 1;
    // Real DBC decoding of the unique target leaves one sparse sample in
    // the actual Curve when the same required resume naturally evicts its raw
    // row. No injected fake sample and no extra whole recorded playback.
    const auto dbcPath=tmp.filePath("dense-watch.dbc");
    QFile dbc(dbcPath);
    const QByteArray definition= "VERSION \"Synthetic dense exact sample\"\nNS_ :\nBS_:\nBU_: DemoHost DemoNode\n"
        "BO_ 1110 Dense_Exact: 1 DemoHost\n SG_ ExactByte : 0|8@1+ (1,0) [0|255] \"\" DemoNode\n";
    if(!check(dbc.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&dbc.write(definition)==definition.size(),
              "local synthetic DBC for only original 0x456 sample"))return 1;
    dbc.close();
    if(!check(w.txPanel()->loadDbc("CAN0",dbcPath,&why)&&w.addWatch("CAN0",0x456,false,"ExactByte"),
              "explicit actual DBC watch configured before same exact replay"))return 1;
    if(!check(w.openReplayAt(path,&why)&&w.bindWorkspaceView("trace","replay:CAN0",&why)&&
              w.bindWorkspaceView("denseother","replay:CAN0",&why)&&item(tree,markerKey)&&
              w.hideWorkspaceView("trace")&&treeHit(tree,markerKey)&&
              w.hub()->replayCursorIndex()==2&&w.hub()->retainedEventTime(target)==clusterTime&&
              w.workspaceViewVisible("trace")&&filterFor()&&filterFor()->text()=="0x400"&&!otherHasTarget(),
              "after stale attempt, reopen exact original saved project target and restore only its source instance"))return 1;
    w.showScope();pump(80);
    auto *scope=w.findChild<SignalScope *>("signalScopePage");
    auto *legend=scope?scope->findChild<QTableWidget *>("scopeLegend"):nullptr;
    if(!check(scope&&scope->isVisible()&&legend&&legend->isVisible()&&scope->retainedSampleCount()==1&&
               legend->item(0,4)&&legend->item(0,4)->data(Qt::UserRole).toULongLong()==target,
              "exact bookmark rebuild decodes the real 0x456 sample into visible Curve"))return 1;
    QVector<quint64> resumed;
    // Dispatch genuine buttons/keys without an intervening pump. Qt may
    // deliver a newer user command before a queued zero-delay Curve seek;
    // both requests must be observed in order rather than racing a sleep.
    const auto playWithoutPump=[&] {
        if(!play->isVisible()||!play->isEnabled())return false;
        const auto pt=play->rect().center();
        for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent e(t,QPointF(pt),QPointF(play->mapToGlobal(pt)),Qt::LeftButton,
                          t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(play,&e);
        }
        return true;
    };
    bool pausedAfterEviction=false;
    const auto remaining=QObject::connect(w.hub(),&EventHub::eventBatch,&lifetime,[&](const QVector<RawEvent>& batch){
        for(const auto &r:batch)resumed.append(r.seq);
        if(!pausedAfterEviction&&w.hub()->replayPlaying()&&!w.hub()->retainedEventTime(target)&&
                w.hub()->replayCursorIndex()<Count)
            pausedAfterEviction=playWithoutPump()&&!w.hub()->replayPlaying();
    });
    const bool firstPlay=hit(play,play->rect().center())&&waitFor([&]{return pausedAfterEviction||
        (!w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()==Count);},20000);
    if(!check(firstPlay&&pausedAfterEviction&&!w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()<Count&&
              !w.hub()->retainedEventTime(target)&&scope->retainedSampleCount()==1&&legend->item(0,4)&&
              legend->item(0,4)->data(Qt::UserRole).toULongLong()==target,
              "actual Pause before EOF after natural raw eviction, real sparse Curve sample still accessible"))return 1;
    const auto archiveForRace=w.hub()->replayArchive();
    int raceResets=0;
    const auto resetWatch=QObject::connect(w.hub(),&EventHub::reset,&lifetime,[&]{++raceResets;});
    const auto queueCurveReturn=[&] {
        legend->setCurrentCell(0,4);legend->setFocus(Qt::OtherFocusReason);
        QKeyEvent e(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(legend,&e); // queues exact old sample navigation on actual signal path
    };
    const auto pausedOrdinal=w.hub()->replayCursorIndex();
    queueCurveReturn();
    if(!check(!w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()==pausedOrdinal&&raceResets==0,
              "actual Curve Return schedules uncached navigation without synchronously replacing current scene"))return 1;
    const bool acceptedPlay=playWithoutPump()&&w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()==pausedOrdinal;
    pump(60); // deliver queued old Curve callback and actual play ticks
    qInfo().noquote()<<"DEFERRED CURVE then PLAY actual accepted/ordinal before/after/playing/resets/raw target"
                     <<acceptedPlay<<pausedOrdinal<<w.hub()->replayCursorIndex()<<w.hub()->replayPlaying()
                     <<raceResets<<w.hub()->retainedEventTime(target).has_value();
    if(!check(acceptedPlay&&raceResets==0&&w.hub()->replayArchive()==archiveForRace&&
              w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()>=pausedOrdinal&&w.hub()->replayCursorIndex()<Count&&
              !w.hub()->retainedEventTime(target),
              "a newer actual Play before deferred Curve callback wins without stale pause/rebuild"))return 1;
    const auto newerOrdinal=w.hub()->replayCursorIndex();const auto newerTime=w.hub()->replayPositionNs();
    queueCurveReturn();
    const bool acceptedPause=playWithoutPump()&&!w.hub()->replayPlaying();
    pump(80);
    qInfo().noquote()<<"DEFERRED CURVE then PAUSE actual accepted/ordinal before/after/playing/resets/raw target"
                     <<acceptedPause<<newerOrdinal<<w.hub()->replayCursorIndex()<<w.hub()->replayPlaying()
                     <<raceResets<<w.hub()->retainedEventTime(target).has_value();
    if(!check(acceptedPause&&raceResets==0&&w.hub()->replayArchive()==archiveForRace&&!w.hub()->replayPlaying()&&
              w.hub()->replayCursorIndex()==newerOrdinal&&w.hub()->replayPositionNs()==newerTime&&
              !w.hub()->retainedEventTime(target),
              "a newer actual Pause before deferred Curve callback wins and preserves the actual paused position"))return 1;
    QObject::disconnect(resetWatch);
    const bool played=hit(play,play->rect().center())&&waitFor([&]{return !w.hub()->replayPlaying()&&w.hub()->replayCursorIndex()==Count;},20000);
    QObject::disconnect(remaining);
    bool exactRemaining=played&&resumed.size()==Count-2;
    for(qsizetype i=0;exactRemaining&&i<resumed.size();++i)exactRemaining=resumed[i]==dense::seq(int(i)+2);
    if(!check(exactRemaining&&w.hub()->replayCursorIndexConfirmed()&&fx::sha(path)==identity&&
              fx::bytes(projectPath)==projectBytes&&item(tree,markerKey)&&active(w)&&!physicalTx,
              "real Play after exact bookmark consumes each remaining original frame exactly once, including equal final timestamp"))return 1;
    if(!check(!w.hub()->retainedEventTime(target)&&scope->retainedSampleCount()==1&&legend->item(0,4)&&
              legend->item(0,4)->data(Qt::UserRole).toULongLong()==target,
              "same actual dense resume naturally evicts raw target but retains decoded exact Curve sample"))return 1;
    legend->setCurrentCell(0,4);legend->setFocus(Qt::OtherFocusReason);
    QKeyEvent curveReturn(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
    QApplication::sendEvent(legend,&curveReturn);
    const bool exactCurve=waitFor([&]{return w.hub()->replayCursorIndex()==2;},5000)&&
        w.hub()->retainedEventTime(target)==clusterTime&&w.selectedSeq()==target&&scope->isVisible()&&
        w.hub()->replayPositionNs()==clusterTime-dense::FirstNs&&!w.hub()->replayCursorIndexConfirmed()&&
        filterFor()&&filterFor()->text()=="0x400"&&!otherHasTarget()&&fx::sha(path)==identity&&
        fx::bytes(projectPath)==projectBytes&&active(w)&&!physicalTx;
    bool ok=check(exactCurve,"real Curve legend Return also locates same-time exact earlier ordinal without opening other filtered view or altering originals");
    if(ok&&!screens.isEmpty())
        ok=check(w.grab().save(QDir(screens).filePath("dense-curve-exact.png")),"actual Curve after exact sparse-sample navigation screenshot");
    qInfo().noquote()<<"DENSE BOOKMARK PROBE"<<(ok?"ALL PASS":"FAILED");
    return ok?0:1;
}
} // namespace rd
