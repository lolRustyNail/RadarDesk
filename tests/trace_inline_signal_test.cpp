// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QDebug>
#include <QEventLoop>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPointer>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <cstdlib>

using namespace rd;
namespace {
void check(bool ok, const char *name) {
    if (!ok) {
        qCritical() << "FAIL" << name;
        std::exit(1);
    }
    qInfo() << "PASS" << name;
}
void settle() {
    QEventLoop loop;
    QTimer::singleShot(40, &loop, &QEventLoop::quit);
    loop.exec();
}
void clickMessage(QTableView *view) {
    const auto index = view->model()->index(0, 21);
    view->scrollTo(index);
    settle();
    const QRect hit = view->visualRect(index).intersected(view->viewport()->rect());
    check(!hit.isEmpty(), "mapped message name reachable through the actual table viewport");
    const QPoint local = hit.center(), global = view->viewport()->mapToGlobal(local);
    QMouseEvent down(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &down);
    QApplication::sendEvent(view->viewport(), &up);
    settle();
}
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    theme::apply(app);
    EventHub hub;
    RawEvent frame;
    frame.seq = frame.sourceSeq = frame.epoch = 1;
    frame.monoNs = frame.captureMonoNs = 1000000000;
    frame.channel = "CAN0"; frame.sourceKey = "synthetic/inline-layout";
    frame.can.fd = true; frame.can.id = 0x321;
    frame.can.data = QByteArray::fromHex("003C9680");
    for (const bool aggregate : {false, true}) {
        QPointer<TracePanel> panel = new TracePanel(&hub);
        panel->resize(990, 420);
        panel->setDbcNames("CAN0", {{0x321, "BodyStatus"}});
        panel->setSignalDecoder([](const RawEvent &) -> QList<QStringList> {
            return {QStringList{"BodySensor", "12.5", "m/s", "25", ""}};
        });
        panel->showAggregate(aggregate);
        panel->show();
        hub.eventBatch({frame});
        settle();
        auto *view = panel->findChild<QTableView *>("traceTable");
        check(view && view->model()->rowCount() == 1, "synthetic raw/aggregate has one real frame");
        clickMessage(view);
        auto *inlineView = view->findChild<QTableWidget *>("traceInlineSignals");
        check(inlineView && inlineView->isVisible() && inlineView->rowCount() == 1,
              "real mouse click opens the inline DBC table");
        theme::setInterfacePointSize(app, 11);
        panel->resize(560, 420);
        settle();
        // Deleting a visible native panel hides its header during QWidget's
        // base destructor. In a checked Qt build this aborted when a slot
        // still targeted the already-destructed TracePanel.
        delete panel.data();
        settle();
        check(!panel && !hub.externalCanActive() && !hub.txArmed(), "visible expanded Trace destroyed safely");
        theme::setInterfacePointSize(app, 9);
    }
    return 0;
}
