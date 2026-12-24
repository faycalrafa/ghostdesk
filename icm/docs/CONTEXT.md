# Documentation shelf

One job: route to the detailed documentation packs and the change ledger.

## Contents

| Path | Holds |
|---|---|
| `README.md` | Human index and quick orientation |
| `icm/docs/<pack>/` | One pack per real area (service, client, shared contracts); create only the packs the project has |
| `features.md` | Canonical catalog of every user-facing and system feature and its purpose (`icm/_rules/12-feature-catalog.md`) |
| `file-transfer-feasibility.md` | Feasibility study for drag-and-drop, remote-to-local transfer, and mounted-drive options |
| `linux-portability-feasibility.md` | Feasibility study for installing on any Wayland Linux distribution |
| `nearby-sharing-draft.md` | Draft requirements for nearby discovery, pairing and direct file sharing |
| `nearby-sharing-spec.md`, `nearby-sharing-plan.md` | Queued spec and master plan for step 1 (Wi-Fi, Linux and Android) |
| `history.md` | Change ledger, newest first |

## Rules

- One canonical home per fact. A module `CONTEXT.md` summarizes and links here; it does not
  duplicate the pack.
- Update the affected pack in the same change as the code.
- Superseded docs move to `icm/_archive/`; never leave a stale active copy.

## Applies

- `icm/_rules/03-docs-and-context-sync.md`
- `icm/_rules/12-feature-catalog.md`
