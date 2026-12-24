# Feature catalog

Canonical inventory of every user-facing and system feature in `{Project name}` and its purpose.
Governed by [`icm/_rules/12-feature-catalog.md`](../_rules/12-feature-catalog.md).

Update this file in the same change whenever a feature is added, changed, renamed, or removed. If
this file approaches 500 lines, split it into `icm/docs/features/` with a `CONTEXT.md` index.

## Summary table

| Feature | Area / Module | Purpose | Entry points | Status |
|---|---|---|---|---|
| `{Feature name}` | `{module}` | `{one-line purpose}` | `{UI / CLI / API / service}` | `active` |

## Feature details

### `{Feature name}`

- **Area / Module:** `{source root(s)}`
- **Purpose:** `{Why this feature exists and what problem it solves.}`
- **Entry points:** `{UI control, CLI command, API route, background service, etc.}`
- **Owning files:** `{path/to/file}`
- **Status:** `active` | `beta` | `planned` | `deprecated`
