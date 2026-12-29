// SPDX-License-Identifier: MIT
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QDebug>
#include <QEventLoop>
#include <QDir>
#include <QScrollBar>
#include <QHeaderView>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QImage>
#include <QPointer>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <algorithm>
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
// A header's full and abbreviated strings can differ by one channel level
// on an edge blended into the background (Qt 6.4 / FreeType 2.13, 150%).
// Compare every pixel in place, without allowing shifts or missing strokes.
// Require strong visible ink in both halves: blank crops never count.
int colorDistance(QRgb a, QRgb b) {
    return std::max({qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b)),
                     qAbs(qBlue(a) - qBlue(b)), qAbs(qAlpha(a) - qAlpha(b))});
}
bool sameVisiblePrefix(const QImage &actual, const QImage &reference, const QImage &background) {
    if (actual.isNull() || actual.size() != reference.size() || actual.size() != background.size()) return false;
    int strong[2]{};
    for (int y = 0; y < actual.height(); ++y)
        for (int x = 0; x < actual.width(); ++x) {
            const QRgb pixel = actual.pixel(x, y);
            if (colorDistance(pixel, reference.pixel(x, y)) > 2) return false;
            if (colorDistance(pixel, background.pixel(x, y)) >= 32) ++strong[x >= actual.width() / 2];
        }
    return strong[0] >= 6 && strong[1] >= 6;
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
    auto rect = view->visualRect(index);
    rect.setHeight(qMin(rect.height(), view->verticalHeader()->defaultSectionSize()));
    const QRect hit = rect.intersected(view->viewport()->rect());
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
    const bool dark = qEnvironmentVariableIsSet("RADARDESK_INLINE_DARK");
    theme::apply(app, theme::Density::Compact, dark ? theme::Appearance::Dark : theme::Appearance::Light);
    if (qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        check(app.devicePixelRatio() > 1.24, "real scaled Qt fixture");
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
        int signalCount = 6;
        panel->setSignalDecoder([&](const RawEvent &) -> QList<QStringList> {
            QList<QStringList> rows;
            for (int i = 0; i < signalCount; ++i)
                rows.append(QStringList{QStringLiteral("BodySensor%1").arg(i), QString::number(i * .125),
                                        "m/s", QString::number(i), i == 5
                                            ? QStringLiteral("Synthetic status: sensor calibration in progress, pending in-memory alignment verification. ").repeated(2)
                                            : QStringLiteral("OK")});
            return rows;
        });
        panel->showAggregate(aggregate);
        panel->show();
        hub.eventBatch({frame});
        settle();
        auto *view = panel->findChild<QTableView *>("traceTable");
        check(view && view->model()->rowCount() == 1, "synthetic raw/aggregate has one real frame");
        clickMessage(view);
        auto *inlineView = view->findChild<QTableWidget *>("traceInlineSignals");
        check(inlineView && inlineView->isVisible() && inlineView->rowCount() == 6,
              "real mouse click opens the exact decoded signals, not extra capture rows");
        const auto fitsVisibleRows = [&] {
            return inlineView->rowViewportPosition(0) == 0 &&
                   inlineView->viewport()->height() >=
                       inlineView->rowViewportPosition(5) + inlineView->rowHeight(5);
        };
        for (int font : {9, 11, 10}) {
            theme::setInterfacePointSize(app, font);
            for (int requestedWidth : {990, 560}) {
                panel->resize(requestedWidth, 420);
                settle();
                check(inlineView->isVisible() && fitsVisibleRows() &&
                      !inlineView->verticalScrollBar()->isVisible() &&
                      view->model()->rowCount() == 1,
                      "last of six signals fully visible after live resize/font change; no vertical scroll");
                if (requestedWidth == 560) {
                    check(inlineView->horizontalScrollBar()->maximum() > 0,
                          "long enumeration actually exercises a horizontal scroll bar");
                    if (font == 11 && aggregate) {
                        // Compare actual native header pixels against the same
                        // section without its text. A long enum can put a
                        // centred caption entirely outside the viewport.
                        auto *h = inlineView->horizontalHeader();
                        const auto crop = [h](int col, int width) {
                            const QRect area(h->sectionViewportPosition(col) + 1, 1,
                                             width, h->viewport()->height() - 2);
                            check(h->viewport()->rect().contains(area), "header probe is inside real viewport");
                            return h->viewport()->grab(area).toImage();
                        };
                        const auto snapWith = [&](int col, const QString &text, int width) {
                            inlineView->horizontalHeaderItem(col)->setText(text);
                            settle();
                            return crop(col, width);
                        };
                        auto *enumItem = inlineView->horizontalHeaderItem(4);
                        const QString enumText = enumItem->text();
                        const int enumWidth = h->fontMetrics().horizontalAdvance(enumText) + 18;
                        const QImage caption = crop(4, enumWidth);
                        const QImage blank = snapWith(4, {}, enumWidth);
                        check(caption != blank, "actual enum heading ink appears at the visible start of its wide column");
                        snapWith(4, enumText, enumWidth);

                        auto *nameItem = inlineView->horizontalHeaderItem(0);
                        const QString fullName = nameItem->text(), prefix = QStringLiteral("信号");
                        const int prefixWidth = qMax(10, h->fontMetrics().horizontalAdvance(prefix) - 2);
                        const QImage title = crop(0, prefixWidth);
                        const QImage shortName = snapWith(0, prefix, prefixWidth);
                        const QImage empty = snapWith(0, {}, prefixWidth);
                        check(sameVisiblePrefix(title, shortName, empty) && nameItem->toolTip() == fullName,
                              "narrow signal heading retains its leading Han characters and full accessible tooltip");
                        snapWith(0, fullName, prefixWidth);
                        inlineView->setCurrentCell(5, 0);
                        inlineView->setFocus();
                        for (int i = 0; i < 4; ++i) {
                            QKeyEvent next(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                            QApplication::sendEvent(inlineView, &next);
                        }
                        settle();
                        check(inlineView->currentColumn() == 4 &&
                              inlineView->currentItem()->toolTip().contains("Synthetic status"),
                              "native arrow keys reach the complete long enumeration");
                        inlineView->setCurrentCell(5, 0);
                        inlineView->horizontalScrollBar()->setValue(0);
                        settle();
                    }
                    if (argc > 1 && font == 11 && aggregate) {
                        QDir captures(QString::fromLocal8Bit(argv[1]));
                        check(captures.mkpath(".") && panel->grab().save(captures.filePath("inline-signals.png")),
                              "actual scaled, themed aggregate widget screenshot recorded");
                    }
                }
            }
        }
        clickMessage(view);
        check(inlineView->isHidden() && view->rowHeight(0) == view->verticalHeader()->defaultSectionSize(),
              "collapse removes all expanded row geometry");
        signalCount = 9;
        clickMessage(view);
        check(inlineView->rowCount() == 9 && fitsVisibleRows() &&
              inlineView->viewport()->height() < inlineView->rowViewportPosition(6) + inlineView->rowHeight(6) &&
              inlineView->verticalScrollBar()->maximum() > 0,
              "long signal lists stay capped at six full rows and scroll");
        inlineView->scrollToBottom();
        settle();
        check(inlineView->rowViewportPosition(8) >= 0 &&
              inlineView->rowViewportPosition(8) + inlineView->rowHeight(8) <= inlineView->viewport()->height(),
              "last signal in a long list reachable and fully visible");
        check(view->model()->rowCount() == 1 && view->model()->index(0, 8).data().toString() == hexBytes(frame.can.data) &&
              !hub.externalCanActive() && !hub.txArmed(), "layout changes preserve original bytes and offline state");
        // Deleting a visible native panel hides its header during QWidget's
        // base destructor. In a checked Qt build this aborted when a slot
        // still targeted the already-destructed TracePanel.
        delete panel.data();
        settle();
        check(!panel && !hub.externalCanActive() && !hub.txArmed(), "visible expanded Trace destroyed safely");
        theme::setInterfacePointSize(app, 9);
    }
    // MainWindow creates its shared hub before the child workspaces. Destroy
    // a whole owner to exercise Qt's real hub-first sibling teardown as well.
    auto *owner = new QWidget;
    QPointer<EventHub> sharedHub = new EventHub(owner);
    QPointer<TracePanel> sibling = new TracePanel(sharedHub, owner);
    owner->show();
    settle();
    owner->hide();
    delete owner;
    settle();
    check(!sharedHub && !sibling, "whole owner closes when EventHub is destroyed before the TracePanel");
    return 0;
}
