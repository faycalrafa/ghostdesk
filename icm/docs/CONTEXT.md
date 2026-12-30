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
| `nearby-services.md` | Protocol of the nearby services: opening, packets, payloads and who may do what |
| `reach.md` | Contracts R1 to R9: finding devices, the service `reach`, people, QR codes, Internet, node, `call` |
| `nearby-sharing-draft.md` | Draft requirements for nearby discovery, pairing and direct file sharing |
| `no-network-plan.md` | Plan for 2.1.0: Bluetooth and direct Wi-Fi when there is no shared network |
| `cast-and-tv-plan.md` | Plan for 2.2.0: casting from the hub and Android, Android TV |
| `plans/` | Plans of later versions that wait; one moves to `icm/specs/` when its run starts |
| `ui-kit.md` | Components, page frames and measures of the desktop and Android screens |
| `history.md` | Change ledger, newest first |

## Rules

- One canonical home per fact. A module `CONTEXT.md` summarizes and links here; it does not
  duplicate the pack.
- Update the affected pack in the same change as the code.
- Superseded docs move to `icm/_archive/`; never leave a stale active copy.

## Applies

- `icm/_rules/03-docs-and-context-sync.md`
- `icm/_rules/12-feature-catalog.md`
