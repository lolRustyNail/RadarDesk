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
#include <QScreen>
#include <QFontMetrics>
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

TerminalHighlightDelegate::TerminalHighlightDelegate(QObject *parent, bool cacheBoldWrap)
    : QStyledItemDelegate(parent), cacheBoldWrap_(cacheBoldWrap) {
    engine_.setRules(TerminalHighlightEngine::defaults());
    if (qApp) {
        connect(qApp, &QGuiApplication::fontDatabaseChanged, this, &TerminalHighlightDelegate::clearWrapCache);
        connect(qApp, &QGuiApplication::primaryScreenChanged, this,
                [this](QScreen *) { clearWrapCache(); });
    }
}

bool TerminalHighlightDelegate::ScreenMetrics::operator==(const ScreenMetrics &other) const {
    return identity == other.identity && logicalX == other.logicalX && logicalY == other.logicalY &&
           physicalX == other.physicalX && physicalY == other.physicalY && dpr == other.dpr;
}
bool TerminalHighlightDelegate::WrapContext::operator==(const WrapContext &other) const {
    return width == other.width && alignment == other.alignment && direction == other.direction &&
           features == other.features && elide == other.elide && logicalX == other.logicalX &&
           logicalY == other.logicalY && physicalX == other.physicalX && physicalY == other.physicalY &&
           dpr == other.dpr && fontDpi == other.fontDpi && applicationFontDpi == other.applicationFontDpi &&
           styleIdentity == other.styleIdentity && primary == other.primary &&
           widgetScreen == other.widgetScreen && conservative == other.conservative &&
           conservative.resolveMask() == other.conservative.resolveMask() &&
           applicationFont == other.applicationFont && applicationFont.resolveMask() == other.applicationFont.resolveMask() &&
           locale == other.locale && defaultLocale == other.defaultLocale;
}
TerminalHighlightDelegate::WrapContext TerminalHighlightDelegate::wrapContext(
    const QStyleOptionViewItem &opt, const QFont &conservative, int width, const QWidget *widget) {
    const auto metrics = [](const QScreen *screen) {
        ScreenMetrics result;
        if (screen) {
            result.identity = reinterpret_cast<quintptr>(screen);
            result.logicalX = screen->logicalDotsPerInchX();
            result.logicalY = screen->logicalDotsPerInchY();
            result.physicalX = screen->physicalDotsPerInchX();
            result.physicalY = screen->physicalDotsPerInchY();
            result.dpr = screen->devicePixelRatio();
        }
        return result;
    };
    WrapContext result;
    result.conservative = conservative;
    result.applicationFont = QApplication::font();
    // QFont equality alone need not compare its paint-device DPI. Metrics
    // built from the exact fonts expose that DPI without changing the layout.
    result.fontDpi = QFontMetricsF(conservative).fontDpi();
    result.applicationFontDpi = QFontMetricsF(result.applicationFont).fontDpi();
    result.locale = opt.locale;
    result.defaultLocale = QLocale();
    result.primary = metrics(QGuiApplication::primaryScreen());
    result.width = width;
    result.alignment = int(opt.displayAlignment & Qt::AlignHorizontal_Mask);
    result.direction = int(opt.direction);
    result.features = int(opt.features);
    result.elide = int(opt.textElideMode);
    result.styleIdentity = reinterpret_cast<quintptr>(itemStyle(opt));
    if (widget) {
        result.widgetScreen = metrics(widget->screen());
        result.logicalX = widget->logicalDpiX();
        result.logicalY = widget->logicalDpiY();
        result.physicalX = widget->physicalDpiX();
        result.physicalY = widget->physicalDpiY();
        result.dpr = widget->devicePixelRatioF();
    }
    return result;
}

bool TerminalHighlightDelegate::setRules(const HighlightRules &rules, QString *error) {
    if (!engine_.setRules(rules, error))
        return false;
    clearCache();
    return true;
}

void TerminalHighlightDelegate::clearCache() {
    cache_.clear();
    clearWrapCache();
}
void TerminalHighlightDelegate::clearWrapCache() {
    wrapCache_.clear();
    wrapContext_.reset();
    ++wrapEpoch_;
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
    // The global list hover wash can look like a second selection. Apply
    // the same policy to plain rows and rows with custom text formatting.
    opt.state &= ~QStyle::State_MouseOver;
    initStyleOption(&opt, index);
    int offset = 0;
    const auto found = matchPayload(opt, index, &offset);
    if (found.spans.isEmpty() && found.wholeLineRule < 0) {
        QStyledItemDelegate::paint(painter, opt, index);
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
    const int innerWidth = qMax(1, width - 2 * horizontalMargin(opt));
    const auto uncachedHeight = [&] {
        QTextLayout layout(opt.text, conservative);
        return int(std::ceil(layoutText(layout, opt, innerWidth))) + 2;
    };
    if (!cacheBoldWrap_)
        return QSize(base.width(), qMax(base.height(), uncachedHeight()));

    // QTextLayout's actual inputs are text, full bold QFont, final usable
    // width, horizontal alignment, direction and our unchanged wrap mode.
    // Also invalidate on screen/paint-device/locale/font/style context changes.
    const auto *widget = opt.widget ? opt.widget : qobject_cast<const QWidget *>(parent());
    const auto context = wrapContext(opt, conservative, innerWidth, widget);
    if (!wrapContext_ || !(*wrapContext_ == context)) {
        wrapCache_.clear();
        wrapContext_ = context;
        ++wrapEpoch_;
    }
    if (const auto *cached = wrapCache_.object(opt.text))
        return QSize(base.width(), qMax(base.height(), *cached));

    const auto epoch = wrapEpoch_;
    const int extra = uncachedHeight();
    // A font-database notification may clear this cache during layout. An
    // epoch also covers a reentrant change back to an apparently equal key.
    constexpr qsizetype overhead = 256;
    const auto chargedChars = qMax(opt.text.size(), opt.text.capacity());
    if (wrapEpoch_ == epoch && wrapContext_ && *wrapContext_ == context &&
        chargedChars <= (wrapCache_.maxCost() - overhead) / qsizetype(sizeof(QChar))) {
        const qsizetype cost = overhead + chargedChars * qsizetype(sizeof(QChar));
        wrapCache_.insert(opt.text, new int(extra), cost);
    }
    return QSize(base.width(), qMax(base.height(), extra));
}
} // namespace rd
