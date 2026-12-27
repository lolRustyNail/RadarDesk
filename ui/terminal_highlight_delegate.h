// SPDX-License-Identifier: MIT
#pragma once

#include "ui/terminal_highlight.h"
#include <QCache>
#include <QStyledItemDelegate>
#include <QFont>
#include <QLocale>
#include <optional>

namespace rd {

// Local presentation only. Metadata, raw bytes and model DisplayRole are never
// changed. Cache costs include the UTF-16 key and matched span storage.
class TerminalHighlightDelegate final : public QStyledItemDelegate {
public:
    // Passing false is an internal deterministic reference for geometry tests.
    explicit TerminalHighlightDelegate(QObject *parent = nullptr, bool cacheBoldWrap = true);
    bool setRules(const HighlightRules &, QString *error = nullptr);
    const HighlightRules &rules() const { return engine_.rules(); }
    void clearCache();
    void clearWrapCache();
    int cacheBytes() const { return cache_.totalCost(); }
    qsizetype wrapCacheBytes() const { return wrapCache_.totalCost(); }
    qsizetype wrapCacheEntries() const { return wrapCache_.size(); }
    void paint(QPainter *, const QStyleOptionViewItem &, const QModelIndex &) const override;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override;

protected:
    void initStyleOption(QStyleOptionViewItem *, const QModelIndex &) const override;

private:
    HighlightMatch matchPayload(const QStyleOptionViewItem &, const QModelIndex &, int *offset) const;
    struct ScreenMetrics {
        quintptr identity = 0;
        qreal logicalX = 0, logicalY = 0, physicalX = 0, physicalY = 0, dpr = 0;
        bool operator==(const ScreenMetrics &) const;
    };
    struct WrapContext {
        QFont conservative, applicationFont;
        QLocale locale, defaultLocale;
        ScreenMetrics primary, widgetScreen;
        int width = 0, alignment = 0, direction = 0, features = 0, elide = 0;
        int logicalX = 0, logicalY = 0, physicalX = 0, physicalY = 0;
        qreal dpr = 0, fontDpi = 0, applicationFontDpi = 0;
        quintptr styleIdentity = 0;
        bool operator==(const WrapContext &) const;
    };
    static WrapContext wrapContext(const QStyleOptionViewItem &, const QFont &, int width, const QWidget *);
    TerminalHighlightEngine engine_;
    mutable QCache<QString, HighlightMatch> cache_{512 * 1024};
    // Only the old conservative bold QTextLayout height; never the native
    // Qt base QSize, a layout object, or a model/item pointer. A context
    // change invalidates all entries, and each complete displayed text is
    // an exact key (not just payload or a hash). Costs charge UTF-16 text
    // plus minimum key/node/value overhead; no unbounded long entry.
    const bool cacheBoldWrap_;
    mutable std::optional<WrapContext> wrapContext_;
    mutable quint64 wrapEpoch_ = 0;
    mutable QCache<QString, int> wrapCache_{1024 * 1024};
};

} // namespace rd
