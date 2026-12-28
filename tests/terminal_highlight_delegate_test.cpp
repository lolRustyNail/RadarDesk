// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight_delegate.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QImage>
#include <QListWidget>
#include <QPainter>
#include <QStyleOptionViewItem>

namespace {
int fails = 0;
void check(bool value, const char *label) {
    if (value)
        qInfo() << "PASS" << label;
    else {
        qCritical() << "FAIL" << label;
        ++fails;
    }
}
int pixels(const QImage &image, QColor color) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y) == color)
                ++count;
    return count;
}
QListWidgetItem *makeRow(QListWidget &view, QString payload, QString prefix = "00.123  RX  ") {
    auto *item = new QListWidgetItem(prefix + payload, &view);
    rd::TerminalLine line;
    line.text = payload;
    item->setData(Qt::UserRole + 3, QVariant::fromValue(line));
    item->setData(Qt::UserRole + 4, prefix.size());
    item->setData(Qt::UserRole + 5, payload.size());
    return item;
}
QImage draw(QListWidget &view, rd::TerminalHighlightDelegate &delegate, int row, bool selected,
            int width = 250, int height = 100, bool hovered = false) {
    QStyleOptionViewItem opt;
    opt.initFrom(&view);
    opt.widget = &view;
    opt.rect = QRect(0, 0, width, height);
    opt.features = QStyleOptionViewItem::WrapText;
    opt.displayAlignment = Qt::AlignLeft | Qt::AlignTop;
    opt.state |= QStyle::State_Active | QStyle::State_Enabled;
    opt.state.setFlag(QStyle::State_MouseOver, hovered);
    if (selected)
        opt.state |= QStyle::State_Selected;
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(view.palette().color(QPalette::Base));
    QPainter painter(&image);
    delegate.paint(&painter, opt, view.model()->index(row, 0));
    painter.end();
    return image;
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    rd::theme::apply(app);
    QListWidget list;
    list.setObjectName("terminalLines");
    list.setWordWrap(true);
    list.resize(260, 300);
    list.show();
    app.processEvents();
    rd::TerminalHighlightDelegate delegate(&list);
    rd::HighlightRule token;
    token.pattern = "ERROR";
    token.wholeWord = true;
    token.foregroundLight = QColor("#1739a8");
    token.foregroundDark = QColor("#8efbf6");
    token.backgroundLight = QColor("#f8e700");
    token.backgroundDark = QColor("#765122");
    token.bold = true;
    rd::HighlightRule row;
    row.pattern = "42 41";
    row.wholeLine = true;
    row.foregroundLight = QColor("#552211");
    row.foregroundDark = QColor("#eecbaa");
    row.backgroundLight = QColor("#f5ddcc");
    row.backgroundDark = QColor("#422811");
    check(delegate.setRules({token, row}), "valid two rules");
    auto *first = makeRow(list, "prefix ERROR suffix text to wrap many words at the edge and retain original content");
    makeRow(list, "normal payload", "ERROR metadata  ");
    makeRow(list, "42 41 00 42");
    makeRow(list, "ERROR suffix", "prefix  ");
    list.item(3)->setData(Qt::UserRole + 4, 0); // malformed offset, never match prefix
    QStyleOptionViewItem offscreen;
    offscreen.initFrom(&list);
    offscreen.widget = &list;
    offscreen.rect = QRect(0, 0, 250, 30);
    offscreen.features = QStyleOptionViewItem::WrapText;
    for (int i = 0; i < list.count(); ++i)
        delegate.sizeHint(offscreen, list.model()->index(i, 0));
    check(delegate.cacheBytes() == 0, "offscreen size hints do not perform regex matching");
    const auto light = draw(list, delegate, 0, false);
    check(pixels(light, token.backgroundLight) > 10 && pixels(light, token.backgroundLight) < light.width() * light.height() / 3,
          "partial token background is visibly local");
    check(pixels(light, token.foregroundLight) > 0, "actual token ink uses configured color");
    const auto meta = draw(list, delegate, 1, false);
    check(meta == draw(list, delegate, 1, false, 250, 100, true) &&
          light == draw(list, delegate, 0, false, 250, 100, true) &&
          meta != draw(list, delegate, 1, true),
          "hover leaves ordinary and rule-highlighted rows unchanged, selection remains distinct");
    check(pixels(meta, token.backgroundLight) == 0 && pixels(meta, token.foregroundLight) == 0, "metadata ignored");
    const auto whole = draw(list, delegate, 2, false);
    check(pixels(whole, row.backgroundLight) > whole.width() * whole.height() / 2, "whole line background extends row");
    const auto bad = draw(list, delegate, 3, false);
    check(pixels(bad, token.backgroundLight) == 0, "invalid payload offset ignored");
    const auto selected = draw(list, delegate, 0, true);
    check(pixels(selected, token.backgroundLight) == 0 && pixels(selected, token.foregroundLight) == 0,
          "native selection overrides local colors");
    const auto before = first->text();
    QStyleOptionViewItem narrow;
    narrow.initFrom(&list);
    narrow.widget = &list;
    narrow.rect = QRect(0, 0, 110, 30);
    narrow.features = QStyleOptionViewItem::WrapText;
    auto wide = narrow;
    wide.rect.setWidth(250);
    check(delegate.sizeHint(narrow, list.model()->index(0, 0)).height() >
          delegate.sizeHint(wide, list.model()->index(0, 0)).height(), "wrapped match grows height at narrow width");
    check(first->text() == before && first->data(Qt::UserRole + 3).value<rd::TerminalLine>().text.startsWith("prefix ERROR"),
          "rendering preserves raw line and full DisplayRole");
    const auto oldCache = delegate.cacheBytes();
    check(oldCache > 0 && oldCache <= 512 * 1024, "bounded match cache populated");
    rd::theme::setAppearance(app, rd::theme::Appearance::Dark);
    app.processEvents();
    const auto dark = draw(list, delegate, 0, false);
    check(pixels(dark, token.backgroundDark) > 10 && pixels(dark, token.backgroundLight) == 0,
          "cached match recolors dark without stale light brush");
    const auto darkWhole = draw(list, delegate, 2, false);
    check(pixels(darkWhole, row.backgroundDark) > darkWhole.width() * darkWhole.height() / 2,
          "dark HEX whole line output is styled");
    // Empty payload is a valid whole-row regex match (metadata itself is
    // never matched). Zero-width partial matches remain invisible.
    rd::HighlightRule empty;
    empty.pattern = "^$";
    empty.regex = true;
    empty.wholeLine = true;
    empty.backgroundDark = QColor("#214263");
    check(delegate.setRules({empty}), "empty whole-line regex configured");
    makeRow(list, QString());
    const auto blank = draw(list, delegate, list.count() - 1, false);
    check(pixels(blank, empty.backgroundDark) > blank.width() * blank.height() / 2,
          "whole-row regex can match an actual empty payload");
    check(delegate.setRules({token, row}), "restore independent token and row rules");
    // Real 2,000-item view layout plus repeated visible paint. Do not impose
    // a machine-speed timing threshold; assert semantic work/cache bounds.
    delegate.clearCache();
    for (int i = list.count(); i < 2000; ++i)
        makeRow(list, QStringLiteral("ERROR sample %1 payload and more text to wrap").arg(i));
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < list.count(); ++i)
        delegate.sizeHint(offscreen, list.model()->index(i, 0));
    const auto sizeMs = timer.elapsed();
    check(delegate.cacheBytes() == 0, "2000-row layout performs no regex cache population");
    timer.restart();
    for (int i = 0; i < 600; ++i)
        draw(list, delegate, 4 + i, false, 250, 30);
    const auto paintMs = timer.elapsed();
    const int boundedCost = delegate.cacheBytes();
    timer.restart();
    for (int i = 0; i < 600; ++i)
        draw(list, delegate, 584 + i % 20, false, 250, 30);
    qInfo() << "Measured 2000 size hints ms" << sizeMs << "600 distinct paints ms" << paintMs
            << "600 repeated visible paints ms" << timer.elapsed() << "cache bytes" << boundedCost;
    check(boundedCost > 0 && boundedCost <= 512 * 1024 && delegate.cacheBytes() <= 512 * 1024,
          "LRU cache stays bounded under sustained scrolling");
    check(delegate.setRules({}), "empty rule set accepted");
    check(delegate.cacheBytes() == 0 && pixels(draw(list, delegate, 0, false), token.backgroundDark) == 0,
          "rule replacement clears cache and rendering");
    return fails ? 1 : 0;
}
