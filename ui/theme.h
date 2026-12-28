// SPDX-License-Identifier: MIT
#pragma once
#include <QColor>
#include <QIcon>
#include <QString>
class QApplication;
class QWidget;
class QAction;
namespace rd::theme {
enum class Density { Compact, Comfortable };
enum class Appearance { Light, Dark };
enum class Tone { Neutral, Primary, Success, Warning, Danger, Muted, OnDark };
struct Tokens {
    QColor canvas, surface, chrome, line, text, secondary, muted, accent, accentWash;
    QColor teal, warning, danger, selection, focus;
    QColor surfaceAlt, hover, chromeStrong, foregroundOnAccent, statusBar, statusBarText;
    QColor successFill, successText, successLine, warningFill, warningText, warningLine,
           dangerFill, dangerText, dangerLine, infoFill, infoText, infoLine,
           mutedFill, mutedText, mutedLine;
    QColor disabledFill, disabledText, disabledLine, grid, editor, placeholder,
           focusWash, selectionInactive, selectionText, selectionInactiveText,
           softBorder, controlHover, accentHover, accentPressed, tooltipFill,
           tooltipText, tooltipLine, scrollHandle, scrollHover, iconNeutral;
};
const Tokens &tokens();
Appearance currentAppearance();
Density currentDensity();
QColor color(Tone tone = Tone::Neutral);
QColor seriesColor(int index);
void apply(QApplication &app, Density density = Density::Compact, Appearance appearance = Appearance::Light);
void setAppearance(QApplication &app, Appearance appearance);
// Apply points before repolishing Qt stylesheet fonts on existing controls.
void setInterfacePointSize(QApplication &app, int points);
QString styleSheet(Density density = Density::Compact);
QString styleSheet(Density density, Appearance appearance);
// Original vector glyphs rendered at logical sizes with device-pixel-ratio variants.
// Unknown names fall back to a document glyph. Names are case-insensitive.
// Use decorate() for actions which must recolor automatically after appearance changes.
QIcon icon(const QString &name, Tone tone = Tone::Neutral);
QIcon icon(const QString &name, const QColor &color);
QIcon appIcon();
void setState(QWidget *widget, const QString &state);
void setRole(QWidget *widget, const QString &role);
void decorate(QAction *action, const QString &iconName, const QString &tooltip = {},
              Tone tone = Tone::Neutral);
void refreshDecoratedActions();
} // namespace rd::theme
