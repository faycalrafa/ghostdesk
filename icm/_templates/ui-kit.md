# UI kit — {project}

What the app's screens are made of. How to use it: `icm/_rules/15-ui-consistency.md`. Colours, type and
spacing: `icm/_rules/13-design-language.md`. A component that is not listed here does not exist: add its
row in the change that adds it.

## Components

| Need | Component | File | Notes: variants, limits, when not |
|---|---|---|---|
| Button | `{Button}` | `{path}` | `{primary at most once per view, plain, quiet, danger}` |
| Icon-only button | `{IconButton}` | `{path}` | `{always with a label}` |
| Row in a list | `{Row}` | `{path}` | `{icon, title, one line, end}` |
| Group of rows | `{Card}` | `{path}` | `{title above, note below}` |
| Switch, choice of one | `{SwitchRow}`, `{Choice}` | `{path}` | |
| Two to four views of one thing | `{Tabs}` | `{path}` | |
| Question | `{Dialog}` | `{path}` | |
| Choices, more about one thing | `{Sheet}` | `{path}` | |
| Rare actions | `{Menu}` | `{path}` | |
| News, result of an action | `{Toast}` | `{path}` | |
| Nothing here yet | `{Empty}` | `{path}` | |
| Icons | `{set}` | `{path}` | `{sizes}` |

## Page frames

| Recipe | Frame and slots | Best example to open |
|---|---|---|
| List | `{ListPane → Row}` | `{path}` |
| Detail | `{PageHead → Card → Row}` | `{path}` |
| Conversation | `{…}` | `{path}` |
| Settings | `{…}` | `{path}` |

## Measures

| Thing | Value |
|---|---|
| Side margin, narrow / wide | `{16 / 28}` |
| Row height | `{56}` |
| Bar height | `{64 / 72}` |
| Icon in a row / in a bar | `{20 / 20}` |
| Wide layout from | `{720 px}` |

## Pictures

How to take them: `{command of the screenshot block}`. Reference pictures: `{path or "none"}`.
