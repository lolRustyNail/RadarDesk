// SPDX-License-Identifier: MIT
#pragma once

#include "ui/terminal_highlight.h"
#include <QCache>
#include <QStyledItemDelegate>

namespace rd {

// Local presentation only. Metadata, raw bytes and model DisplayRole are never
// changed. Cache costs include the UTF-16 key and matched span storage.
class TerminalHighlightDelegate final : public QStyledItemDelegate {
public:
    explicit TerminalHighlightDelegate(QObject *parent = nullptr);
    bool setRules(const HighlightRules &, QString *error = nullptr);
    const HighlightRules &rules() const { return engine_.rules(); }
    void clearCache();
    int cacheBytes() const { return cache_.totalCost(); }
    void paint(QPainter *, const QStyleOptionViewItem &, const QModelIndex &) const override;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override;

protected:
    void initStyleOption(QStyleOptionViewItem *, const QModelIndex &) const override;

private:
    HighlightMatch matchPayload(const QStyleOptionViewItem &, const QModelIndex &, int *offset) const;
    TerminalHighlightEngine engine_;
    mutable QCache<QString, HighlightMatch> cache_{512 * 1024};
};

} // namespace rd
