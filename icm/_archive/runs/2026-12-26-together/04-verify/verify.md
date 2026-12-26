# Verification — Together: one app for every device in the room (2.0.0)

Run slug: `together` · Plan: `icm/_archive/runs/2026-12-26-together/02-plan/master-plan.md` (historical after archive)

## Commands run

| Command | Result |
|---|---|
| `python3 -c "import yaml; yaml.safe_load(open('.github/workflows/ci.yml')); yaml.safe_load(open('.github/workflows/release.yml')); print('YAML OK')"` | pass — `YAML OK` |
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass — 142/142 passed, 0 failed (`690.6ms`) |
| `cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9` | pass — 9/9 passed, 0 failed (`1.75s`) |
| `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` | pass — 57/57 passed, 0 failed (`43.58s`) |
| `unshare -rn ... test_mdns` / direct `ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure` | pass — `test_mdns` 1/1 passed (`0.01s`); `unshare -rn` blocked by host `uid_map` EPERM so ran directly (also passed inside `build-local-deb.sh`) |
| `cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless && ! ldd linux/build-headless/ghostdesk-cli \| grep -qiE 'libcairo\|libpango\|libgtk\|libQt\|libwayland-cursor'` | pass — `HEADLESS OK` (no GUI toolkit links) |
| `./scripts/build-local-deb.sh` | pass — 58/58 Linux CTests passed (`164.87s`); built `dist/ghostdesk_2.0.0_amd64.deb` (727564 bytes) and `dist/ghostdesk-headless_2.0.0_amd64.deb` (660148 bytes) |
| `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8)` | pass — `BUILD SUCCESSFUL` (33 suites, 225 tests, 0 failures; lint clean; R8 shrink clean) |
| `python3 -I icm/_tools/links.py` | pass — 60 files, 78 links and inputs checked, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass — 897 files checked, 0 violations, 121 exceptions |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass (run after archiving `icm/specs/` into `icm/_archive/runs/2026-12-26-together/`) |

## Context Sync

- [x] `linux/CONTEXT.md`, `android/CONTEXT.md`, `web/CONTEXT.md`, `tests/CONTEXT.md` updated (slice 55)
- [x] `AGENTS.md` routing updated (slice 55)
- [x] `icm/_rules/11-stack-adapters.md` updated (Windows CI/release paused by owner request)
- [x] `icm/docs/features.md`, `icm/docs/site-coverage.json`, `site/index.html`, `site/features.html`, `icm/docs/roadmap-todos.md`, and `icm/docs/history.md` updated (slice 55)
- [x] Run archived to `icm/_archive/runs/2026-12-26-together/` and indexed in `icm/_archive/runs/INDEX.md`

## Post-run repo status and audit (massive runs)

- **Repo status:** `git status -sb` clean except workflow pause edits (`.github/workflows/ci.yml`, `.github/workflows/release.yml`, `icm/_rules/11-stack-adapters.md`) and run archive; `git diff --stat v1.10.0..HEAD` shows `374 files changed, 47597 insertions(+), 1520 deletions(-)`. No secrets, `.env`, `.deb`, or build outputs tracked.
- **Performance:** Low — LAN jitter/keyframe pacing/local route fixes implemented (slices 40–42) and verified by unit tests; live Wi-Fi stutter comparison against `1.10.0` deferred to final Pixel 5 checklist.
- **Code architecture:** Info — 121 documented cap exceptions remain (0 violations); Windows CI/release paused (`if: false` in `ci.yml` and `release.yml`, dropped from `publish-release.needs`).
- **Security:** Medium (deferred, non-blocking for Linux/Android) — pre-existing Windows CI test `test_privileged_boundaries` failed at `vdd::isApprovedVddMirrorUrl("HTTPS://DL.GHOSTDESK.COM:443/drivers/vdd/driver.zip")` (`test_privileged_boundaries.cpp:219`); deferred while Windows builds are paused.
- **Real-device testing:** Info — Pixel 5 + KDE desktop tests (LAN stutter, KDE single-permission, card merge, chat/files, remote/BT HID, walkie Opus, folders, webcam/mic/speaker, cast background tab) deferred by owner request until all planned releases are built.
- **Environment:** Info — `unshare -rn` returned `uid_map: Operation not permitted` in this environment; `test_mdns` passed directly in both standalone and `build-local-deb.sh` runs.

## Decisions made

- Paused Windows `x64` jobs in `.github/workflows/ci.yml` and `.github/workflows/release.yml` (and removed `windows-x64` from `publish-release.needs`) by owner request on 2026-12-26.
- Deferred `v2.0.0` tagging/release and real-device Pixel 5 testing until after `2.1.0` and `2.2.0` work is finished, per owner instruction ("leave it last once all is done we will do a check list").

## Verdict

pass — recorded in `check.md`, whose first line is `pass`.
