# Design language

Canonical source for the look of the desktop app, the Android app, and the web viewer: matte neutral
surfaces, hairline borders, one monochrome action colour. The values are in code: `web/tokens.css` for
the desktop app and the viewer, `android/app/src/main/java/com/ghostdesk/android/theme/` for Android.
Which components and page shapes to use is in `icm/docs/ui-kit.md`; how to work is in
`icm/_rules/15-ui-consistency.md`.

## 1. Which token for what

| Part | Desktop and web (`var(…)`) | Android (`colors` = `MaterialTheme.colorScheme`) |
|---|---|---|
| Page background | `--bg-canvas` | `colors.background` |
| Bars, rail, list pane | `--bg-chrome` | `colors.surface` |
| Cards, rows on a page, received bubble | `--bg-surface` | `colors.surfaceContainer` |
| Dialogs, sheets, menus | `--bg-elevated` | `colors.surfaceContainer` |
| Pointer hover | `--bg-hover` | — |
| Selected, pressed, icon tile, avatar | `--bg-active` | `colors.primaryContainer` |
| Body text | `--text-primary` | `colors.onSurface` |
| Second line, labels, idle icons | `--text-muted` | `colors.onSurfaceVariant` |
| Time stamps, placeholders | `--text-dim` | `colors.onSurfaceVariant` |
| The one main action, unread badge | `--cta-bg` with `--cta-fg` | `colors.primary` with `colors.onPrimary` |
| Card and control border | `--border-hairline` | `hairlineBorder()` |
| Edge of a bar, line between rows | `--border-divider` | `Modifier.panelEdge()`, `LocalAppTokens.current.panelDivider` |
| Field border, open menu border | `--border-strong` | `colors.outline` |
| Links, codes, ids, versions, desktop focus ring | `--chip-fg` on `--chip-bg` | `codeText` on `codeBackground` of `LocalAppTokens.current` |
| Online, done | `--status-ok` | `LocalAppTokens.current.success` |
| Needs attention, on air | `--status-warn` | `LocalAppTokens.current.warning` |
| Failed, delete | `--status-err` | `colors.error`, `LocalAppTokens.current.danger` |

- Colour appears only for links and codes, and for status. Never a brand hue, a tinted surface, a
  gradient, or a glow. The ghost's own colours belong to the ghost only (`icm/_rules/14-mascot.md`).
- A new colour is added to the token files, dark and light on Android, or not at all.
- Android is dark by default and has a light theme; the desktop app and the viewer are dark only.

## 2. Shape and depth

- Depth is the surface step plus a 1px hairline. No drop shadow, no tonal elevation (`0.dp`).
- Desktop and web radii: `--radius-btn` 8 for buttons and rows, `--radius-card` 12 for cards,
  `--radius-input` 16 for the composer and bubbles, `--radius-pill` for switches and badges.
- Android radii: `MaterialTheme.shapes.small` 8 for buttons and tiles, `medium` 12 for cards and bubbles,
  `large` 18 for search and the composer, 20 for the top of a sheet (`AppSheet` does it), `CircleShape`
  for avatars and dots.

## 3. Type

| Use | Desktop and web | Android |
|---|---|---|
| Page title | 18px, 650 | `typography.titleLarge` |
| List pane title | `--text-lg`, 650 | `typography.titleLarge` |
| Row title | `--text-md`, 550 | `typography.titleMedium` |
| Body, message text | `--text-md`, 400 | `typography.bodyMedium` |
| Second line of a row | 12.5px, muted | `typography.bodySmall` |
| Label above a group | 12px, 600, muted | `typography.labelMedium` |
| Time, state under a bubble | 11.5px, dim | `typography.labelSmall` |
| Codes, versions, sizes | `--font-mono`, 12px | `CodeTextStyle`, with `.ltr()` |

## 4. Space and motion

- Steps 4, 8, 12, 16, 24. Side margin of a page: 28 wide and 16 narrow on the desktop, 16 on Android.
- Targets are at least 44px on the desktop and 48dp on Android, also where the drawing is smaller.
- Motion only explains a change: `--fast` for states, `--slow` for panels, 250 ms at most. Reduced motion
  and switched-off system animations leave an instant change.

## Applies to

`desktop/`, `web/`, `android/`; `site/` takes the same colours from its Tailwind configuration. Routed
from `AGENTS.md`.
