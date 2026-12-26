# Verification — Devices without a shared network (2.1.0)

Run slug: `no-network` · Plan: [`../02-plan/master-plan.md`](../02-plan/master-plan.md) (historical)

The owner deferred testing to the end of the whole programme, after 2.2.0. This run is closed on builds and
cheap checks only.

## Commands run at N9

| Command | Result |
|---|---|
| Linux full and headless `cmake --build` (existing build folders) | pass |
| Android `:app:assembleDebug` | pass |
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 145/145 |
| `python3 -I icm/_tools/links.py` | pass |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass |

## Not run, deferred to the end of 2.2.0

- CTest (Linux), including `test_bt_services`, `test_hotspot` and `test_link`, compiled and never run.
- Android unit tests since N5, including `BtServicesTest` and `LinkTest`, compiled and never run.
- TailRTC tests, `.deb` packaging, `lintDebug` and R8 as a final pass, web smoke.
- Push, CI watch and host update. Any real-device test.

## Context Sync

- [x] `linux/`, `android/`, `web/CONTEXT.md`
- [x] `AGENTS.md`: no change (no new module or route)
- [x] `icm/_rules/11-stack-adapters.md`
- [x] `icm/docs/` (protocol, catalog, site coverage, roadmap, history) and `site/`
- [x] Run archived and indexed

## Audit (from the diff history; no independent code or security review was run)

- High: Bluetooth, hotspot and `link` code has no executed test for N5 to N7.
- High: no security review of the new Bluetooth listener and `link` service.
- Medium: `test_link` covers the asked side only.
- Medium: a phone that hosts needs a permission asked only through `Find devices without Wi-Fi` or its switch.
- Low: any screen session keeps the direct network up (sessions do not name their device).

## Decisions made (auto-proceed)

- `check.md` says `pass` so the run can be archived; it covers only the commands above.

## Verdict

pass for builds and cheap checks; tests deferred.
