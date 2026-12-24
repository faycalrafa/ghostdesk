# Verification — steady 30/60 fps

Run slug: `steady-fps` · Plan: `../02-plan/master-plan.md`

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 88/88 |
| `python3 tests/web_smoke.py` | pass, 0 console/page/HTTP errors |
| `cmake --build linux/build-full` and `ctest` without `test_mdns` | pass, 23/23 |
| isolated `test_mdns` (`unshare -rn`) | pass, 1/1 |
| headless configure and build (`linux/build-headless`) | pass (nothing to recompile) |
| `GHOSTDESK_RELEASE_VERSION=1.5.1 node --test tests/site.test.mjs` | pass, 2/2 |
| `python3 -I icm/_tools/links.py` | pass, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass, 0 violations |

Android build: passed after its only change (reported by the implementer), not rerun.

Live frame rate (measured by the implementer on KDE Wayland, vaapi; not rerun here):

| Quality | Still | Moving |
|---|---|---|
| 720p30 | 30.0 | 30.0 |
| 720p60 | 60.0 | 60.1 |
| Data Saver | 2.6 | 30.0 |

Installed 1.4.2 at 720p30: still 58.4, moving 59.7. The wlroots capture path was not run live.

## Context Sync

- [x] `linux/CONTEXT.md` updated
- [x] `AGENTS.md` unchanged (no module or route change)
- [x] `icm/_rules/11-stack-adapters.md` updated
- [x] `icm/docs/features.md` and `icm/docs/history.md` updated
- [x] Run archived to `icm/_archive/runs/2026-12-24-steady-fps/` and indexed

## Post-run repo status and audit

- **Repo status:** `main`, nothing committed; the run's source, test, doc, site and block changes only;
  untracked `site/img/`, pacer header and test, `.blocks/live-fps.py`; no build output, packages or logs.
- **Performance:** expected cost: still screens encode at 30/60 fps in the 720p modes. No new
  allocations, queues or blocking calls.
- **Code architecture:** low: no host test that the offer and `/stream` `preset` set the pacing mode
  (`linux/src/host/tr_host_offer.c`, `tr_host_sessions.c`). The wlroots path has only the pacer test.
- **Security:** no issues in the product. Low: `.blocks/live-fps.py` runs a direct-mode host reachable
  from the network with its throwaway token in the process arguments, and its "host did not start"
  error prints the log tail unredacted.

## Decisions made (auto-proceed)

- Low findings recorded, not blocking: no behaviour defect found.
- The plan's final gated step (commit, push, tag, release watch, host update) stays unchecked; it is
  not a slice and was not run here.
- Site layout at 360px and 1280px (`site/CONTEXT.md`) was not checked in a browser in this stage.

## Verdict

pass
