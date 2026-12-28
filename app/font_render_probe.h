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
inline bool fontCovers(const QString &s, const QFont &font, QStringList &faces, QStringList *weights = nullptr) {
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
        if (weights) {
            const auto actual=face + QLatin1Char(':') + QString::number(run.rawFont().weight());
            if (!weights->contains(actual)) weights->append(actual);
        }
    }
    return ok;
}
} // namespace rd::audit
