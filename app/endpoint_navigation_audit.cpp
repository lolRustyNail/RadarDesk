// SPDX-License-Identifier: MIT
#include "app/endpoint_navigation_audit.h"
#include "app/endpoint_navigation.h"
#include "app/mainwindow.h"
#include "ui/tx_panel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <functional>

namespace rd {
namespace {
void settle(int t = 40) {
    QEventLoop e;
    QTimer::singleShot(t, &e, &QEventLoop::quit);
    e.exec();
}
bool writeNew(const QString &path, const QByteArray &body) {
    QFile f(path);
    return f.open(QIODevice::NewOnly | QIODevice::WriteOnly) && f.write(body) == body.size() && f.flush();
}
QTreeWidgetItem *item(QTreeWidget *t, const QString &key) {
    for (QTreeWidgetItemIterator it(t); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == key)
            return *it;
    return nullptr;
}
bool nodePosition(QTreeWidget *tree, const QString &key, QPoint *pos) {
    auto *n = item(tree, key);
    if (!n || !tree->isVisible())
        return false;
    tree->scrollToItem(n);
    settle();
    n = item(tree, key);
    if (!n)
        return false;
    const auto bounds = tree->visualItemRect(n).intersected(tree->viewport()->rect());
    if (bounds.isEmpty() || tree->itemAt(bounds.center()) != n)
        return false;
    *pos = bounds.center();
    return true;
}
bool pick(QTreeWidget *tree, const QString &key, bool deselect = false) {
    QPoint pos;
    if (!nodePosition(tree, key, &pos))
        return false;
    auto *v = tree->viewport();
    const auto mods = deselect ? Qt::ControlModifier : Qt::NoModifier;
    const auto global = v->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(pos), QPointF(global), Qt::LeftButton, Qt::LeftButton,
                      mods);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pos), QPointF(global), Qt::LeftButton,
                        Qt::NoButton, mods);
    QApplication::sendEvent(v, &press);
    QApplication::sendEvent(v, &release);
    settle();
    return tree->selectedItems().size() == (deselect ? 0 : 1) && tree->currentItem() &&
           tree->currentItem() == item(tree, key);
}
enum class MenuUse { Choose, Cancel, Disabled, Absent };
bool context(QTreeWidget *tree, const QString &key, const QString &ch, MenuUse use, const QString &shot = {},
             const std::function<void()> &whileMenuIsOpen = {}) {
    QPoint pos;
    if (!nodePosition(tree, key, &pos))
        return false;
    bool seen = false, right = false;
    QTimer timer;
    timer.setInterval(50);
    QObject::connect(&timer, &QTimer::timeout, &timer, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu || seen)
            return;
        seen = true;
        auto *a = menu->findChild<QAction *>("endpointOpenCanRx");
        right = use == MenuUse::Absent
                    ? !a
                    : a && a->text().contains(ch) && a->isEnabled() == (use != MenuUse::Disabled);
        if (right && !shot.isEmpty())
            right = menu->grab().save(shot);
        if (whileMenuIsOpen)
            whileMenuIsOpen();
        if (right && use == MenuUse::Choose) {
            menu->setActiveAction(a);
            QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &e);
        } else
            menu->close();
    });
    timer.start();
    QContextMenuEvent ev(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
    QApplication::sendEvent(tree->viewport(), &ev);
    timer.stop();
    settle();
    return seen && right;
}
bool importMapping(QPushButton *button, const QString &channel, const QString &path = {}) {
    bool seen = false, right = false;
    QTimer poll;
    poll.setInterval(35);
    QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *f = qobject_cast<QFileDialog *>(dialog);
        if (!f) {
            right = false;
            dialog->reject();
            return;
        }
        if (seen)
            return;
        seen = true;
        right = f->windowTitle().endsWith(channel);
        if (!right || path.isEmpty()) {
            f->reject();
            return;
        }
        auto *edit = f->findChild<QLineEdit *>("fileNameEdit");
        auto *box = f->findChild<QDialogButtonBox *>();
        auto *op = box ? box->button(QDialogButtonBox::Open) : nullptr;
        if (!op || !edit) {
            right = false;
            f->reject();
            return;
        }
        f->selectFile(path);
        edit->setText(path);
        QTimer::singleShot(75, f, [f, op, &right] {
            if (op->isEnabled())
                op->click();
            else {
                right = false;
                f->reject();
            }
        });
    });
    poll.start();
    button->click();
    poll.stop();
    settle();
    return seen && right;
}
} // namespace
int runEndpointNavigationAudit(MainWindow &w, const QString &shots) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    int checks = 0;
    bool all = true;
    const auto check = [&](bool ok, const char *text) {
        ++checks;
        all &= ok;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << text;
        return ok;
    };
    auto *h = w.hub();
    int sends = 0;
    QObject life;
    QObject::connect(h, &EventHub::physicalCanTxRequested, &life, [&] { ++sends; });
    const auto safe = [&] {
        return !h->externalCanActive() && !h->txArmed() && !h->isMockRunning() && !h->mockAllowed() &&
               !h->health().txDepth && !sends && !h->recording();
    };
    QTemporaryDir tmp;
    const auto a = tmp.filePath("A.dbc"), b = tmp.filePath("B.dbc"), asc = tmp.filePath("same-channel.asc");
    const auto ascTwin = tmp.filePath("same-bytes-other-archive.asc");
    const auto contents = [](int scale) {
        return QByteArray("BO_ 321 Demo: 1 R\n SG_ Offline : 0|8@1+ (") + QByteArray::number(scale) +
               ",0) [0|510] \"u\" R\n";
    };
    const QByteArray input =
        "base hex timestamps absolute\n0.000000001 2 321 Rx d 1 B0\n0.000000003 2 321 Tx d 1 B1\n";
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    auto *device = w.findChild<QAction *>("workspaceConfigureDevice");
    auto *manage = w.findChild<QAction *>("manageDbcMappings");
    if (!check(tree && device && manage && safe() && w.workspaceRegistry().devices().isEmpty() &&
                   tmp.isValid() && writeNew(a, contents(1)) && writeNew(b, contents(2)) &&
                   writeNew(asc, input) && writeNew(ascTwin, input) &&
                   (shots.isEmpty() || QDir().mkpath(shots)),
               "normal empty workbench with private synthetic DBC/ASC fixtures"))
        return 1;
    bool added = false;
    QTimer::singleShot(75, &w, [&] {
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            auto *ok = d->findChild<QPushButton *>("confirmAddDevice");
            if (ok) {
                added = true;
                ok->click();
            } else
                d->reject();
        }
    });
    device->trigger();
    settle();
    if (!check(added && w.workspaceRegistry().devices().size() == 1 && safe(),
               "empty project: top device button creates only an idle profile"))
        return 1;
    const auto id = w.workspaceRegistry().devices().first().id, ep0 = id + "/can0", ep1 = id + "/can1",
               k0 = "endpoint:" + ep0, k1 = "endpoint:" + ep1;
    if (!check(pick(tree, k1), "click the actual CAN1 row, not its display label"))
        return 1;
    const auto *before = item(tree, k1);
    if (!before || !before->isSelected())
        return 1;
    QString renameError;
    if (!check(w.renameWorkspaceDevice(id, "ZLG 200U (offline)", &renameError) &&
                   tree->currentItem() == item(tree, k1) && tree->selectedItems().size() == 1 &&
                   tree->currentItem()->isSelected(),
               "a genuinely selected stable CAN1 endpoint remains selected across a label rebuild"))
        return 1;
    manage->trigger();
    settle();
    auto *combo = w.findChild<QComboBox *>("dbcChannel");
    auto *imp = w.findChild<QPushButton *>("dbcImportForChannel");
    auto *tx = w.txPanel();
    const auto map = [&](const QString &ch) { return tx->dbcPathForChannel(ch); };
    if (!check(combo && imp && combo->currentText() == "CAN1" && imp->isVisible() && imp->isEnabled(),
               "top DBC honors explicitly selected CAN1"))
        return 1;
    if (!check(importMapping(imp, "CAN1") && map("CAN0").isEmpty() && map("CAN1").isEmpty(),
               "cancel the actual CAN1 chooser: no DBC assigned"))
        return 1;
    if (!check(importMapping(imp, "CAN1", b) && map("CAN1") == b && map("CAN0").isEmpty() && safe(),
               "same CAN1 chooser maps only CAN1; CAN0 untouched"))
        return 1;
    if (!check(pick(tree, k0), "select the actual CAN0 row"))
        return 1;
    manage->trigger();
    settle();
    if (!check(combo->currentText() == "CAN0" && importMapping(imp, "CAN0", a) && map("CAN0") == a &&
                   map("CAN1") == b,
               "selecting CAN0 targets CAN0 and preserves its CAN1 sibling's map"))
        return 1;
    combo->setCurrentText("CAN1");
    if (!check(pick(tree, k0) && pick(tree, k0, true),
               "Ctrl+click CAN0 leaves keyboard focus there but explicitly deselects the row"))
        return 1;
    auto *generic = w.findChild<QAction *>("workspaceViewAction_trace");
    if (!generic)
        return 1;
    generic->trigger();
    settle();
    const auto firstTrace = w.workspaceRegistry().view("trace");
    if (!check(tree->selectedItems().isEmpty() && tree->currentItem() == item(tree, k0) && firstTrace &&
                   firstTrace->binding.isEmpty() && safe(),
               "actual top CAN RX rebuilds the tree but cannot reselect/bind a deselected endpoint"))
        return 1;
    bool unexpected = false;
    QTimer modalGuard;
    modalGuard.setInterval(40);
    QObject::connect(&modalGuard, &QTimer::timeout, &modalGuard, [&] {
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            unexpected = true;
            d->reject();
        }
    });
    modalGuard.start();
    for (const char *name :
         {"workspaceRenameSelection", "workspaceEditSelection", "workspaceRemoveSelection"}) {
        auto *a = w.findChild<QAction *>(name);
        if (!a)
            return 1;
        a->trigger();
    }
    modalGuard.stop();
    settle();
    if (!check(!unexpected && w.workspaceRegistry().devices().size() == 1 &&
                   w.workspaceRegistry().view("trace")->binding.isEmpty() &&
                   tree->selectedItems().isEmpty() && safe(),
               "keyboard edit/rename/delete on the old unselected focus opens no dialog or device"))
        return 1;
    manage->trigger();
    settle();
    check(combo->currentText() == "CAN1",
          "no selection preserves dictionary channel, even with a stale current row");
    if (!check(pick(tree, "group:devices"), "select device-group heading"))
        return 1;
    manage->trigger();
    settle();
    check(combo->currentText() == "CAN1", "non-endpoint selection does not imply CAN0");
    if (!check(pick(tree, k0), "select CAN0 before opening non-contextual dictionary"))
        return 1;
    w.showDbcBrowser();
    settle();
    check(combo->currentText() == "CAN1", "other dictionary entry points do not inherit a stale tree target");
    if (!check(pick(tree, k0), "click CAN0 and collapse its physical device"))
        return 1;
    auto *parent = item(tree, k0)->parent();
    parent->setExpanded(false);
    settle();
    manage->trigger();
    settle();
    check(combo->currentText() == "CAN1",
          "a collapsed/hidden endpoint row does not override the prescribed dictionary");
    if (auto *d = item(tree, "device:" + id))
        d->setExpanded(true);
    settle();
    QString err, blank;
    if (!check(w.addWorkspaceView(ViewKind::Trace, {}, QStringLiteral("保留：未绑定"), &blank, &err),
               "create an intentionally unbound receive workbench"))
        return 1;
    const auto views = [&] { return w.workspaceRegistry().views().size(); };
    const auto binding = [&](const QString &v) {
        auto p = w.workspaceRegistry().view(v);
        return p ? p->binding : QStringLiteral("<missing>");
    };
    const auto exact = [&](const QString &ep) {
        return readerForEndpoint(w.workspaceRegistry().views(), ep, {}, {});
    };
    const auto source = [&](const QString &view) {
        auto *p = w.findChild<QWidget *>("workspacePane_" + view);
        return p ? p->findChild<QComboBox *>("sourceBindingCombo") : nullptr;
    };
    const int start = views();
    if (!check(context(tree, k1, "CAN1", MenuUse::Cancel) && views() == start && binding(blank).isEmpty(),
               "cancel endpoint menu: existing unbound window is unchanged"))
        return 1;
    if (!check(context(tree, k0, "CAN0", MenuUse::Choose) && views() == start + 1,
               "open CAN0 from the real physical endpoint menu"))
        return 1;
    const auto rx0 = exact(ep0);
    if (!check(!rx0.isEmpty() && source(rx0) && source(rx0)->currentData().toString() == ep0 &&
                   binding(blank).isEmpty(),
               "new CAN0 reader has exact device UUID+channel; blank reader not stolen"))
        return 1;
    const auto shot = [&](const QString &file) {
        return shots.isEmpty() ? QString{} : QDir(shots).filePath(file);
    };
    if (!check(context(tree, k1, "CAN1", MenuUse::Choose, shot("can1-context.png")) && views() == start + 2,
               "open CAN1 separately with no rebind of CAN0"))
        return 1;
    const auto rx1 = exact(ep1);
    if (!check(!rx1.isEmpty() && rx1 != rx0 && binding(rx0) == ep0 && binding(blank).isEmpty() &&
                   source(rx1) && source(rx1)->currentData().toString() == ep1 && safe(),
               "CAN1 input and CAN0 input stay independently bound, still offline"))
        return 1;
    check(shots.isEmpty() || w.grab().save(shot("can1-workbench.png")), "capture real working native widget");
    check(context(tree, k1, "CAN1", MenuUse::Choose) && views() == start + 2 && exact(ep1) == rx1,
          "repeat opens same exact reader");
    if (!check(w.hideWorkspaceView(rx0) && !w.workspaceViewVisible(rx0),
               "hide the CAN0 reader without deleting its binding"))
        return 1;
    check(context(tree, k0, "CAN0", MenuUse::Choose) && w.workspaceViewVisible(rx0) && views() == start + 2 &&
              binding(rx1) == ep1,
          "reopen hidden CAN0 without creating or stealing CAN1");
    const QVector<ViewProfile> profiles = {
        {"a", "CAN1", "A/can1", ViewKind::Trace},        {"bHidden", "CAN1", "B/can1", ViewKind::Trace},
        {"bVisible", "CAN1", "B/can1", ViewKind::Trace}, {"bActive", "CAN1", "B/can1", ViewKind::Trace},
        {"other", "CAN1", "B/can1", ViewKind::Scope},    {"blank", "B/can1", {}, ViewKind::Trace}};
    check(readerForEndpoint(profiles, "B/can1", "a", {"a", "bVisible"}) == "bVisible" &&
              readerForEndpoint(profiles, "B/can1", "bActive", {"a", "bVisible", "bActive"}) == "bActive" &&
              readerForEndpoint(profiles, "B/can1", "a", {"a"}) == "bHidden" &&
              readerForEndpoint(profiles, "C/can1", "a", {"a"}).isEmpty(),
          "two offline metadata devices with identical aliases: exact identities only; active, visible, "
          "hidden priority");
    QString serial;
    if (!check(w.addWorkspaceDevice(DeviceKind::Serial, "CAN1", "COM27", 0, &serial, &err) &&
                   context(tree, "endpoint:" + serial + "/uart", {}, MenuUse::Absent) &&
                   context(tree, "device:" + id, {}, MenuUse::Absent),
               "second supported device called CAN1 and device headings do not offer physical CAN RX"))
        return 1;
    if (!check(!w.addWorkspaceDevice(DeviceKind::Zlg200U, "duplicate", {}, 1, nullptr, &err) && safe(),
               "concurrent second physical ZLG is not supported; no hardware opened"))
        return 1;
    if (!check(w.openReplayAt(asc, &err) && h->replayMode() && safe(),
               "open synthetic same-alias CAN1 replay without authorization"))
        return 1;
    const auto archive = h->replayArchive();
    const int nReplay = views();
    const auto cursor = h->replayCursorIndex();
    if (!check(context(tree, k1, "CAN1", MenuUse::Disabled) && views() == nReplay && binding(rx0) == ep0 &&
                   binding(rx1) == ep1 && h->replayArchive() == archive && h->replayCursorIndex() == cursor &&
                   safe(),
               "physical CAN1 right-click is disabled during replay; archive/cursor/bindings unchanged"))
        return 1;
    combo->setCurrentText("CAN0");
    if (!check(pick(tree, k1), "click same-named physical CAN1 in replay"))
        return 1;
    manage->trigger();
    settle();
    check(combo->currentText() == "CAN0" && map("CAN0") == a && map("CAN1") == b,
          "no physical dictionary target inferred during replay");
    // Exercise archive-qualified bookmarks together with the actual endpoint navigation.
    // Both imported ASC files intentionally have identical raw bytes/channel/seq/time.
    auto *bookmark = w.findChild<QAction *>("workspaceBookmarkAction");
    const auto createReplayMark = [&]() -> QString {
        if (!bookmark || h->snapshot().isEmpty())
            return {};
        bookmark->trigger(); settle();
        const auto seq = w.selectedSeq();
        const auto key = QStringLiteral("mark:%1").arg(seq);
        return seq && item(tree, key) ? key : QString();
    };
    const auto markA = createReplayMark();
    if (!check(!markA.isEmpty() && w.openReplayAt(ascTwin, &err) && h->replayArchive() != archive && safe(),
               "toolbar marks imported ASC A, then opens independent identical ASC B"))
        return 1;
    const auto markB = createReplayMark();
    if (!check(markA == markB && w.openReplayAt(asc, &err) && pick(tree, markA),
               "independent ASC archives contain the same bookmark sequence; explicitly click A's mark"))
        return 1;
    if (!check(w.openReplayAt(ascTwin, &err) && item(tree, markB) && !item(tree, markB)->isSelected() &&
                   tree->selectedItems().isEmpty() && safe(),
               "switching identical ASC archives never restores the other archive's selection"))
        return 1;
    w.activateWindow(); tree->setFocus(Qt::OtherFocusReason); settle();
    QKeyEvent delPress(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QKeyEvent delRelease(QEvent::KeyRelease, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(tree, &delPress); QApplication::sendEvent(tree, &delRelease); settle();
    if (!check(item(tree, markB) && !item(tree, markB)->isSelected() && safe(),
               "real Delete cannot remove an unselected same-number ASC bookmark"))
        return 1;
    combo->setCurrentText("CAN0");
    manage->trigger(); settle();
    const auto twinArchive = h->replayArchive();
    const auto twinCursor = h->replayCursorIndex();
    if (!check(combo->currentText() == "CAN0" && map("CAN0") == a && map("CAN1") == b &&
                   context(tree, k1, "CAN1", MenuUse::Disabled) && h->replayArchive() == twinArchive &&
                   h->replayCursorIndex() == twinCursor && binding(rx0) == ep0 && binding(rx1) == ep1 &&
                   item(tree, markB) && safe(),
               "after a cross-archive bookmark reset, real DBC and endpoint actions cannot infer hardware or change replay"))
        return 1;
    h->leaveReplay();
    settle();
    QString replacement;
    const int whenOpened = views();
    bool didReplace = false;
    const bool oldMenu = context(tree, k1, "CAN1", MenuUse::Choose, {}, [&] {
        didReplace = w.editWorkspaceDevice(id, "新的离线设备", {}, 1, &replacement, &err);
    });
    if (!check(
            oldMenu && didReplace && replacement != id && !w.workspaceRegistry().endpoint(ep1) &&
                views() == whenOpened && binding(rx0).isEmpty() && binding(rx1).isEmpty() && safe(),
            "stale open menu cannot redirect to replacement hardware: bindings cleared, no reader created"))
        return 1;
    const auto epNew = replacement + "/can1";
    const int beforeReplacement = views();
    if (!check(context(tree, "endpoint:" + epNew, "CAN1", MenuUse::Choose) &&
                   views() == beforeReplacement + 1 && binding(rx0).isEmpty() && binding(rx1).isEmpty() &&
                   binding(blank).isEmpty() && !exact(epNew).isEmpty() && safe(),
               "new physical device sharing CAN1 does not inherit or repurpose former device readers"))
        return 1;
    const auto last = exact(epNew);
    const auto project = tmp.filePath("endpoint.rdproj");
    check(w.saveProject(project, &err) && w.openProject(project, &err) && binding(last) == epNew &&
              binding(blank).isEmpty() && binding(rx0).isEmpty() && binding(rx1).isEmpty() &&
              map("CAN0") == a && map("CAN1") == b && safe(),
          "saved/reopened project preserves exact bindings, independent maps and disarmed state");
    QFile original(asc), twin(ascTwin);
    check(original.open(QIODevice::ReadOnly) && twin.open(QIODevice::ReadOnly) &&
              original.readAll() == input && twin.readAll() == input && safe(),
          "both original ASC files unchanged, no authorization, connection, hardware requests or sends");
    qInfo() << "ENDPOINT NAVIGATION" << (all ? "PASS" : "FAIL") << "checks" << checks;
    return all ? 0 : 1;
}
} // namespace rd
