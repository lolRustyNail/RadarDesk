# RadarDesk v0.6 native workspace style

An independent light/dark engineering workbench with flat navigation, subtle separators, selectable native tables and compact typography. The neutral surfaces prioritize dense trace data; blue is reserved for selection and a primary action, teal for success, amber for warnings, and red for danger. No third-party visual assets or product logos are included.

## API

```cpp
#include "ui/theme.h"

rd::theme::apply(app, rd::theme::Density::Compact, rd::theme::Appearance::Light);
rd::theme::decorate(action, "trace", tr("Open Trace"));
rd::theme::setRole(primaryButton, "primary");
rd::theme::setState(connectionBadge, "warning");

// Runtime switch (keeps density, widgets, and current workspace):
rd::theme::setAppearance(app, rd::theme::Appearance::Dark);
```

- `Appearance::Light` and `Appearance::Dark` are explicit; `currentAppearance()` and `currentDensity()` report current values.
- `Density::Compact` is intended for 1366 × 768 logical workspaces. `Density::Comfortable` gives slightly larger font and padding.
- `tokens()` returns the current semantic palette. Use it when painting custom views and when setting model foreground/background roles. Do not retain a copied palette across appearance changes. A custom painter or model should repaint/re-emit relevant roles on palette/style changes.
- `color(Tone)` resolves the current semantic glyph color. `seriesColor(index)` supplies a light/dark chart series palette. Use `foregroundOnAccent` for text or glyphs on filled `accent` backgrounds. `statusBarText` pairs with `statusBar`; neither relies on a fixed white-on-blue assumption.
- All QSS text and surfaces are generated from palette tokens in both modes. The native Fusion checkbox, combo arrow, and other platform primitives are deliberately retained.

### Token groups

| Tokens | Use |
| --- | --- |
| canvas, surface, surfaceAlt, editor | Workspace base, content, alternating rows, terminal/editor surface |
| chrome, chromeStrong, line, softBorder, grid | Toolbars, rails, separators, subtle boundaries, table grid |
| text, secondary, muted, placeholder | Main labels, secondary labels, hints, input placeholders |
| accent, accentWash, foregroundOnAccent, accentHover, accentPressed | Active navigation, primary button, interactive states |
| selection, selectionText, selectionInactive, selectionInactiveText, focus, focusWash | Active/inactive row selection and keyboard focus |
| teal, warning, danger | Semantic foreground/icon accents |
| successFill/Text/Line, warningFill/Text/Line, dangerFill/Text/Line, infoFill/Text/Line, mutedFill/Text/Line | Explicit semantic panels and badges |
| disabledFill/Text/Line | Unavailable controls |
| statusBar, statusBarText, tooltipFill/Text/Line, scrollHandle, scrollHover, iconNeutral | Chrome and transient controls |

## Roles, states and iconography

- `rdRole`: `rail`, `railItem`, `topbar`, `toolbar`, `tool`, `title`, `section`, `muted`, `pill`, `card`, `primary`, `danger`, `success`, `evidence`, `step`, `empty`, `error`, `mono`.
- `rdState`: `success`, `warning`, `danger` / `error`, `info`, `muted` / `neutral`. Use text labels in addition to color. A disabled or locked control must not look actionable.
- `setRole` / `setState` repolish the widget and update geometry as needed. Low-priority toolbar buttons use `tool`. The selected rail item uses `railItem` with a checkable button.
- Use `decorate(QAction*, name, tooltip, Tone)` for QActions that should automatically recolor after switching appearance. Buttons, tabs, tree items and custom glyphs set with `icon(...)` directly should refresh those icons after a theme change. Explicit `icon(name,QColor)` uses the supplied color.
- The 24-unit original vector glyphs render into logical 16, 18, 20, 24, 32, 48 and 64 px icons at 1×, 1.25×, 1.5× and 2× device-pixel ratios. Use 18–20 logical px in primary toolbar/rail; avoid manually scaling widget dimensions by physical DPI.

Glyphs: `app`, `play`, `pause`, `stop`, `record`, `new` / `plus`, `remove`, `project` / `open`, `save`, `export`, `import`, `connect`, `disconnect`, `settings`, `trace`, `terminal`, `log`, `timeline`, `send`, `scope`, `database` / `dbc`, `session`, `watch`, `health` / `diagnostic`, `trigger`, `serial`, `layout`, `filter`, `search`, `pin`, `bookmark`, `reset`, `warning`, `check` / `acceptance`, `lock`, `unlock`, `arrow-left`, `arrow-right`, `copy`, `clear` / `trash`, `edit`, `close`, `dock-close`, `undock`, `help`, `stats`, `inspector`, `theme` (sun/moon). Unknown glyphs render a document symbol.

## QA

`tests/theme_test.cpp` verifies readable foreground/background pairs, runtime light/dark/light switching, dynamic QActions, focus and local evidence/error/empty roles. It constructs actual native Qt widgets and optionally writes four light/dark screenshots for logical 1366 × 768 and 1720 × 1000.

Run with offscreen Qt in CI. Test DPI explicitly in separate processes, for example:

```sh
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 theme_tests ./qa-100
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.25 theme_tests ./qa-125
```

Screenshot contents in this test are synthetic. They are not a representation of connected hardware.
