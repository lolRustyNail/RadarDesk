// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight_delegate.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>

namespace rd {
namespace {

QStyle *itemStyle(const QStyleOptionViewItem &opt) {
    return opt.widget ? opt.widget->style() : QApplication::style();
}

QColor foreground(const HighlightRule &r) {
    return theme::currentAppearance() == theme::Appearance::Dark ? r.foregroundDark : r.foregroundLight;
}
QColor background(const HighlightRule &r) {
    return theme::currentAppearance() == theme::Appearance::Dark ? r.backgroundDark : r.backgroundLight;
}

// Non-overlapping format ranges preserve first-rule-wins matching; the
// whole-line rule is the baseline for metadata and gaps between matches.
QList<QTextLayout::FormatRange> formats(const HighlightMatch &m, const HighlightRules &rules,
                                      int offset, int displayLength, const QStyleOptionViewItem &opt) {
    const bool selected = opt.state & QStyle::State_Selected;
    QTextCharFormat base;
    if (m.wholeLineRule >= 0 && m.wholeLineRule < rules.size()) {
        const auto &r = rules.at(m.wholeLineRule);
        if (!selected && foreground(r).isValid())
            base.setForeground(foreground(r));
        if (r.bold)
            base.setFontWeight(QFont::Bold);
    }
    QList<QTextLayout::FormatRange> out;
    auto append = [&](int start, int end, const QTextCharFormat &f) {
        if (end > start && !f.isEmpty())
            out.append({start, end - start, f});
    };
    int cursor = 0;
    for (const auto &span : m.spans) {
        if (span.ruleIndex < 0 || span.ruleIndex >= rules.size() || span.length <= 0)
            continue;
        const int start = qBound(cursor, offset + span.start, displayLength);
        const int end = qBound(start, offset + span.start + span.length, displayLength);
        append(cursor, start, base);
        const auto &r = rules.at(span.ruleIndex);
        auto f = base;
        if (!selected) {
            if (foreground(r).isValid())
                f.setForeground(foreground(r));
            if (background(r).isValid() && span.ruleIndex != m.wholeLineRule)
                f.setBackground(background(r));
        }
        if (r.bold)
            f.setFontWeight(QFont::Bold);
        append(start, end, f);
        cursor = end;
    }
    append(cursor, displayLength, base);
    return out;
}

qreal layoutText(QTextLayout &layout, const QStyleOptionViewItem &opt, int width) {
    QTextOption textOption;
    textOption.setAlignment(opt.displayAlignment & Qt::AlignHorizontal_Mask);
    textOption.setTextDirection(opt.direction);
    textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(textOption);
    layout.beginLayout();
    qreal height = 0;
    for (;;) {
        auto line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(qMax(1, width));
        line.setPosition(QPointF(0, height));
        height += line.height();
    }
    layout.endLayout();
    return height;
}

int horizontalMargin(const QStyleOptionViewItem &opt) {
    // Match Qt's common item-view text inset. The viewport clips long content.
    return itemStyle(opt)->pixelMetric(QStyle::PM_FocusFrameHMargin, &opt, opt.widget) + 1;
}

} // namespace

TerminalHighlightDelegate::TerminalHighlightDelegate(QObject *parent) : QStyledItemDelegate(parent) {
    engine_.setRules(TerminalHighlightEngine::defaults());
}

bool TerminalHighlightDelegate::setRules(const HighlightRules &rules, QString *error) {
    if (!engine_.setRules(rules, error))
        return false;
    clearCache();
    return true;
}

void TerminalHighlightDelegate::clearCache() {
    cache_.clear();
}

void TerminalHighlightDelegate::initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const {
    QStyledItemDelegate::initStyleOption(option, index);
    if (option->state & QStyle::State_Selected)
        return;
    const auto value = index.data(Qt::UserRole + 3);
    if (!value.canConvert<TerminalLine>())
        return;
    const auto line = value.value<TerminalLine>();
    if (line.uncertain)
        option->palette.setColor(QPalette::Text, theme::color(theme::Tone::Warning));
    else if (line.tx)
        option->palette.setColor(QPalette::Text, theme::color(theme::Tone::Primary));
}

HighlightMatch TerminalHighlightDelegate::matchPayload(const QStyleOptionViewItem &opt,
                                                        const QModelIndex &index, int *offset) const {
    *offset = 0;
    const QVariant value = index.data(Qt::UserRole + 3);
    if (engine_.rules().isEmpty() || !value.canConvert<TerminalLine>())
        return {};
    bool offsetOk = false, lengthOk = false;
    const int start = index.data(Qt::UserRole + 4).toInt(&offsetOk);
    const int length = index.data(Qt::UserRole + 5).toInt(&lengthOk);
    const auto line = value.value<TerminalLine>();
    if (!offsetOk || !lengthOk || start < 0 || length < 0 ||
        start > opt.text.size() || length > opt.text.size() - start || length > line.text.size())
        return {};
    const QString payload = opt.text.mid(start, length);
    if (payload != line.text.left(length))
        return {};
    *offset = start;
    if (const auto *cached = cache_.object(payload))
        return *cached;
    const auto result = engine_.match(payload);
    const int cost = qMax(1024, 256 + int(qMin<qsizetype>(payload.size(), 512 * 1024) * sizeof(QChar)) +
                     int(result.spans.size() * sizeof(HighlightSpan)));
    // Let QCache evict least recently used entries. Minimum charge limits
    // both total memory and number of keys (512), even for tiny no-match rows.
    if (cost <= cache_.maxCost())
        cache_.insert(payload, new HighlightMatch(result), cost);
    return result;
}

void TerminalHighlightDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                      const QModelIndex &index) const {
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    int offset = 0;
    const auto found = matchPayload(opt, index, &offset);
    if (found.spans.isEmpty() && found.wholeLineRule < 0) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    const bool selected = opt.state & QStyle::State_Selected;
    QColor rowBackground;
    if (!selected && found.wholeLineRule >= 0 && found.wholeLineRule < rules().size()) {
        const QColor bg = background(rules().at(found.wholeLineRule));
        if (bg.isValid()) {
            rowBackground = bg;
            opt.backgroundBrush = QBrush(bg);
        }
    }
    // Let Qt paint the standard selection, focus and whole-row background.
    // Suppress only its text; the formatted representation draws it once.
    QStyleOptionViewItem chrome(opt);
    chrome.text.clear();
    auto *style = itemStyle(opt);
    painter->save();
    painter->setClipRect(opt.rect, Qt::IntersectClip);
    style->drawControl(QStyle::CE_ItemViewItem, &chrome, painter, opt.widget);
    // Qt stylesheet item backgrounds may override option.backgroundBrush.
    // Apply the explicit whole-line rule only on unselected rows, inset by
    // one pixel so the native focus frame/edge stays visible.
    if (rowBackground.isValid())
        painter->fillRect(opt.rect.adjusted(1, 1, -1, -1), rowBackground);
    if (opt.rect.width() > 0 && opt.rect.height() > 0) {
        const int margin = horizontalMargin(opt);
        QRect textRect = opt.rect.adjusted(margin, 1, -margin, -1);
        QTextLayout layout(opt.text, opt.font);
        layout.setFormats(formats(found, rules(), offset, int(opt.text.size()), opt));
        const qreal height = layoutText(layout, opt, textRect.width());
        const qreal y = textRect.top() + ((opt.displayAlignment & Qt::AlignVCenter)
                                             ? qMax<qreal>(0, (textRect.height() - height) / 2) : 0);
        painter->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        layout.draw(painter, QPointF(textRect.left(), y));
    }
    painter->restore();
}

QSize TerminalHighlightDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const {
    const QSize base = QStyledItemDelegate::sizeHint(option, index);
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    // Qt can ask sizeHint for every retained list row, including offscreen
    // ones. Never run regex matching here. A conservative bold wrap gives
    // enough height if any enabled rule can change font width; ordinary
    // rules do not change geometry at all.
    const bool mayUseBold = std::any_of(rules().cbegin(), rules().cend(),
                                      [](const HighlightRule &rule) { return rule.enabled && rule.bold; });
    if (!mayUseBold || !index.data(Qt::UserRole + 3).canConvert<TerminalLine>())
        return base;
    int width = opt.rect.width();
    if (width <= 0)
        if (const auto *view = qobject_cast<const QAbstractItemView *>(opt.widget))
            width = view->viewport()->width();
    if (width <= 0)
        if (const auto *view = qobject_cast<const QAbstractItemView *>(parent()))
            width = view->viewport()->width();
    if (width <= 0)
        width = base.width();
    QFont conservative = opt.font;
    conservative.setBold(true);
    QTextLayout layout(opt.text, conservative);
    const auto height = layoutText(layout, opt, qMax(1, width - 2 * horizontalMargin(opt)));
    return QSize(base.width(), qMax(base.height(), int(std::ceil(height)) + 2));
}
} // namespace rd
