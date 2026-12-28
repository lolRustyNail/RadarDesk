// SPDX-License-Identifier: MIT
#pragma once
#include <QFont>
#include <QGlyphRun>
#include <QRawFont>
#include <QStringList>
#include <QTextLayout>
namespace rd::audit {
// Measure the glyphs Qt will actually paint (including fallback runs).
// Used only by offline visual audits; inputs have no controls or newlines.
inline bool fontCovers(const QString &s, const QFont &font, QStringList &faces) {
    QTextLayout layout(s, font);
    layout.beginLayout();
    auto line = layout.createLine();
    if (line.isValid()) line.setLineWidth(100000);
    layout.endLayout();
    const auto runs = layout.glyphRuns();
    if (!line.isValid() || runs.isEmpty()) return false;
    bool ok = true;
    for (const auto &run : runs) {
        const auto glyphs = run.glyphIndexes();
        ok &= run.rawFont().isValid() && !glyphs.isEmpty() && !glyphs.contains(0u);
        const QString face = run.rawFont().familyName();
        if (!faces.contains(face)) faces.append(face);
    }
    return ok;
}
} // namespace rd::audit
