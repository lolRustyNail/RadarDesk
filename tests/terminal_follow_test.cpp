// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QKeyEvent>
#include <QMenu>
#include <QDebug>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <array>
#include <functional>

using namespace rd;
namespace {
void settle(int ms) {
    QEventLoop wait;
    QTimer::singleShot(ms, &wait, &QEventLoop::quit);
    wait.exec();
}
RawEvent fixture(int role, int i) {
    RawEvent e;
    e.serial = role == 2;
    e.channel = e.serial ? "COM7" : "CAN0";
    e.can.id = role == 0 ? 0x580 : role == 1 ? 0x100 : 0;
    e.data = QByteArray(1, char('A' + role)) + QByteArray::number(i) + "\r\n";
    if (!e.serial)
        e.can.data = e.data;
    return e;
}
struct Controls {
    TerminalPanel *panel;
    QListWidget *lines;
    QCheckBox *follow;
    QPushButton *clear;
};
bool tailVisible(const Controls &p) {
    if (!p.lines->isVisible() || !p.lines->count())
        return false;
    const auto *last = p.lines->item(p.lines->count() - 1);
    const QRect rect = p.lines->visualItemRect(last);
    const auto clipped = p.lines->viewport()->rect().intersected(rect);
    return !last->isHidden() && rect.isValid() && clipped.height() == rect.height() && clipped.width() > 20 &&
           p.lines->verticalScrollBar()->value() == p.lines->verticalScrollBar()->maximum();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("RadarDeskTerminalFollowAudit");
    theme::apply(app);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok)
            ++failures;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << message;
        return ok;
    };
    EventHub hub;
    QWidget host;
    auto *layout = new QHBoxLayout(&host);
    const std::array<TerminalPanel::Kind, 3> roles{TerminalPanel::Kind::Console, TerminalPanel::Kind::Log,
                                                   TerminalPanel::Kind::Uart};
    std::array<Controls, 3> panels{};
    std::array<int, 3> observedLines{};
    for (int i = 0; i < 3; ++i) {
        auto *p = new TerminalPanel(&hub, roles[i], &host);
        QObject::connect(p, &TerminalPanel::textLineReady, &host, [&, i](const TerminalLine &line) {
            if (line.complete)
                ++observedLines[i];
        });
        auto config = p->config();
        config["channel"] = i == 2 ? "COM7" : "CAN0";
        if (i < 2)
            config["rx"] = i == 0 ? "0x580" : "0x100";
        config["framing"] = i == 2 ? 1 : 0;
        config["follow"] = true;
        config["timeoutMs"] = 0;
        p->applyConfig(config);
        layout->addWidget(p);
        panels[i] = {p, p->findChild<QListWidget *>("terminalLines"),
                     p->findChild<QCheckBox *>("terminalFollow"),
                     p->findChild<QPushButton *>("terminalClear")};
    }
    if (!check(std::all_of(panels.begin(), panels.end(),
                           [](const Controls &p) { return p.lines && p.follow && p.clear; }),
               "actual three terminal views and controls exist"))
        return 1;
    host.resize(1350, 360);
    host.show();
    settle(120);
    auto all = [&](const std::function<bool(const Controls &)> &f) {
        return std::all_of(panels.begin(), panels.end(), f);
    };
    int n = 0;
    auto feed = [&](int count) {
        for (int i = 0; i < count; ++i, ++n)
            for (int k = 0; k < 3; k++)
                hub.injectMock(fixture(k, n));
    };
    QTemporaryDir dir;
    const auto input = dir.filePath("synthetic-only.jsonl");
    QString why;
    if (!check(dir.isValid() && hub.startRecording(input, &why),
               "start recording in isolated temporary directory"))
        return 1;
    // Multiple independent visible peeks while the input is still active, not merely after shutting down.
    int peeks = 0, observations = 0, maxLag = 0;
    for (int burst = 0; burst < 48; burst++) {
        feed(50);
        settle(55);
        if (burst < 8)
            continue;
        ++observations;
        if (all([](const Controls &p) { return p.follow->isChecked() && tailVisible(p); }))
            ++peeks;
        // Compare a row actually drawn at the bottom to the *source input*, not
        // merely to the most recent row admitted into an asynchronously updated model.
        for (int k = 0; k < 3; k++) {
            auto *view = panels[k].lines;
            QModelIndex idx;
            for (int y = view->viewport()->height() - 1; y >= 0 && !idx.isValid(); --y)
                idx = view->indexAt(QPoint(view->viewport()->width() / 2, y));
            const auto last = idx.isValid() ? idx.data(Qt::UserRole + 3).value<TerminalLine>().lastSeq : 0;
            const quint64 expected = quint64(n - 1) * 3 + k + 1;
            maxLag = std::max(maxLag, last && last <= expected ? int((expected - last) / 3) : n);
        }
    }
    settle(250);
    bool latest = all([](const Controls &p) { return p.follow->isChecked() && tailVisible(p); });
    for (int k = 0; k < 3; k++) {
        auto *v = panels[k].lines;
        latest &= v->count() == 2000 &&
                  v->item(v->count() - 1)->data(Qt::UserRole + 3).value<TerminalLine>().lastSeq ==
                      quint64(n - 1) * 3 + k + 1;
    }
    check(maxLag <= 150 && latest, "rolling 2000 variable-height rows: actual visible tails keep up with "
                                   "source input and reach its exact last sequence");
    qInfo() << "visible tail samples" << peeks << "/" << observations
            << "worst accepted-to-visible lag in lines per role" << maxLag;

    // Right-click in the same delivery turn as a changing tail. The action must
    // use the exact displayed row under the mouse, not one shifted into its place
    // by a pending layout. All text here is an isolated synthetic fixture.
    feed(8);
    settle(40);
    bool menuOpened = false, copiedExact = false;
    const auto rightClick =
        QObject::connect(&hub, &EventHub::eventBatch, &host, [&](const QVector<RawEvent> &) {
            if (menuOpened)
                return;
            menuOpened = true;
            auto *list = panels[1].lines;
            const QPoint point(list->viewport()->width() / 2, list->viewport()->height() / 2);
            auto *underMouse = list->itemAt(point);
            if (!underMouse)
                return;
            const QString wanted = underMouse->text();
            QTimer::singleShot(0, &host, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (!menu || menu->actions().isEmpty())
                    return;
                menu->setActiveAction(menu->actions().first()); // copy rendered row
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &enter);
            });
            // A broken native menu must fail this fixture rather than hang CI.
            QTimer::singleShot(350, &host, [] {
                if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
                    menu->close();
            });
            QMetaObject::invokeMethod(list, "customContextMenuRequested", Qt::DirectConnection,
                                      Q_ARG(QPoint, point));
            copiedExact = QApplication::clipboard()->text() == wanted;
        });
    feed(15);
    settle(180);
    QObject::disconnect(rightClick);
    check(menuOpened && copiedExact,
          "native context menu copies the exact rendered row originally under the pointer");
    for (auto &p : panels)
        p.follow->setChecked(true);
    // Set up a non-evicting visible range so any jump in pixel position is a genuine
    // scroll movement, not a natural index change caused by front eviction.
    for (auto &p : panels)
        p.clear->click();
    feed(320);
    settle(250);
    // Pause *after* a real delivered GUI batch, before a deferred follow can run.
    // Rows still accumulate; manual scroll and exact evidence selection must remain independent.
    bool paused = false;
    std::array<int, 3> top{};
    std::array<quint64, 3> selected{};
    const auto pause = QObject::connect(&hub, &EventHub::eventBatch, &host, [&](const QVector<RawEvent> &) {
        if (paused)
            return;
        paused = true;
        for (int k = 0; k < 3; k++) {
            auto &p = panels[k];
            p.lines->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
            auto *item = p.lines->item(180);
            p.lines->setCurrentItem(item);
            p.lines->scrollToItem(item, QAbstractItemView::PositionAtCenter);
            TerminalLine line;
            if (p.panel->currentLine(&line))
                selected[k] = line.lastSeq;
            top[k] = p.lines->visualItemRect(item).top();
        }
    });
    feed(2);
    settle(100);
    QObject::disconnect(pause);
    feed(48);
    settle(260);
    bool anchored = paused;
    for (int k = 0; k < 3; k++) {
        auto &p = panels[k];
        TerminalLine line;
        auto *item = p.lines->currentItem();
        anchored &= !p.follow->isChecked() && selected[k] && p.panel->currentLine(&line) &&
                    line.lastSeq == selected[k] && item &&
                    p.lines->viewport()->rect().intersects(p.lines->visualItemRect(item)) &&
                    std::abs(p.lines->visualItemRect(item).top() - top[k]) <= 2 && !tailVisible(p);
    }
    check(anchored,
          "manual scrollbar and selected raw line keep their viewport through a pending follow and new rows");
    for (auto &p : panels)
        p.follow->setChecked(true);
    settle(200);
    check(all([](const Controls &p) { return tailVisible(p); }),
          "explicit resume follows the current last row on every independent view");
    // Clear the local display in the same delivery turn; old scheduled presentation must not recreate lines.
    bool cleared = false;
    const auto clear = QObject::connect(&hub, &EventHub::eventBatch, &host, [&](const QVector<RawEvent> &) {
        if (cleared)
            return;
        cleared = true;
        for (auto &p : panels)
            p.clear->click();
    });
    feed(1);
    settle(240);
    QObject::disconnect(clear);
    check(cleared && all([](const Controls &p) { return !p.lines->count(); }),
          "clear during a follow cycle never repopulates old rows");
    feed(25);
    settle(250);
    check(all([](const Controls &p) { return p.lines->count() == 25 && tailVisible(p); }),
          "after clear the new rows alone are present and the exact last row is visible");
    check(std::all_of(observedLines.begin(), observedLines.end(), [n](int rows) { return rows == n; }),
          "passive line observers receive every complete decoded line independently of display batching");
    hub.stopRecording();
    const auto stats = hub.health();
    check(stats.accepted == quint64(n) * 3 && stats.recorded == stats.accepted && !stats.ingressDropped &&
              !stats.displayDropped && !stats.recordDropped && !hub.txArmed() && !hub.externalCanActive(),
          "recorded every synthetic input and reflected real independent loss/authorization state");
    EventHub replay;
    QVector<RawEvent> rows;
    bool archive = replay.loadReplay(input, &why);
    if (archive)
        rows = replay.snapshot();
    if (rows.size() != n * 3)
        archive = false;
    for (int i = 0; archive && i < rows.size(); i++)
        archive = rows[i].data == fixture(i % 3, i / 3).data && rows[i].seq == quint64(i + 1) && !rows[i].tx;
    check(archive && !replay.txArmed(),
          "complete strict read-only replay matches every original byte and sequence");

    // A closing scene can have a follow overdue. Reset then start a different scene, reusing low sequence
    // numbers.
    feed(3);
    settle(36);
    check(hub.resetIdleWorkspace(), "reset passive offline scene");
    settle(180);
    check(all([](const Controls &p) { return !p.lines->count(); }),
          "a pending old scene does not resurrect display data or selection");
    n = 0;
    feed(42);
    settle(250);
    check(all([](const Controls &p) { return p.lines->count() == 42 && tailVisible(p); }),
          "new scene follows only its new, sequence-reusing rows");
    return failures ? 1 : 0;
}
