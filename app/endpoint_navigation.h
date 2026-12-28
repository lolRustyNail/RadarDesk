// SPDX-License-Identifier: MIT
#pragma once
#include "core/workspace_registry.h"
#include <QSet>
namespace rd {
// A label/alias (e.g. CAN1) is not a physical endpoint identity. Prefer the current
// exact reader, then another visible one, then reopen an exact hidden reader.
inline QString readerForEndpoint(const QVector<ViewProfile> &views, const QString &endpoint,
                                 const QString &active, const QSet<QString> &visible) {
    if (endpoint.isEmpty())
        return {};
    QString first, shown;
    for (const auto &v : views) {
        if (v.kind != ViewKind::Trace || v.binding != endpoint)
            continue;
        if (v.id == active && visible.contains(active))
            return v.id;
        if (shown.isEmpty() && visible.contains(v.id))
            shown = v.id;
        if (first.isEmpty())
            first = v.id;
    }
    return shown.isEmpty() ? first : shown;
}
} // namespace rd
