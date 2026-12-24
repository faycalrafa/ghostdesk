# Master plan — steady 30/60 fps

- Run slug: `steady-fps`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-24 (auto-proceed: owner said "approved finish all the way")

## Goal

`720p30`/`720p60` send exactly 30/60 frames a second; `Data Saver`/`Native` stay variable but never
exceed their maximum. One small pacer decides when a frame may go out, in both capture paths.

## Inputs read

- `linux/CONTEXT.md`, `icm/_rules/02-auto-plan.md`, `icm/_rules/09-deployment.md`
- `linux/src/capture/tr_capture_{hypr.c,pipewire.c,pipewire.h,pipewire_internal.h,internal.h}`,
  `linux/src/host/tr_host_{media,offer,sessions}.c`, `linux/src/session/tr_game_presets.{c,h}`,
  `web/panels.js`

## Slice checklist

- [x] Slice 1 — pace frames in both captures
- [x] Slice 2 — host picks steady or variable
- [x] Slice 3 — viewer sends quality live

## Slice 1 — pace frames in both captures

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/capture/tr_frame_pacer.h` | create | `gd_frame_pacer_t`, `gd_frame_pacer_wake_us`, `gd_frame_pacer_take` |
| `linux/tests/test_frame_pacer.c` | create | `main` |
| `linux/CMakeLists.txt` | edit | target `test_frame_pacer` |
| `linux/include/tr_capture.h` | edit | `tr_capture_set_steady` |
| `linux/src/capture/tr_capture_internal.h` | edit | `struct tr_capture` field `steady` |
| `linux/src/capture/tr_capture_pipewire_internal.h` | edit | fields `steady`, `pace_timer`, `pacer` |
| `linux/src/capture/tr_capture_pipewire.h` | edit | `tr_capture_pw_set_steady` |
| `linux/src/capture/tr_capture_pipewire.c` | edit | `pace_step` and the functions named below |
| `linux/src/capture/tr_capture_hypr.c` | edit | `capture_thread_main`, `tr_capture_create`, `tr_capture_start`, `tr_capture_set_steady` |

**Edit instructions**

1. Create `linux/src/capture/tr_frame_pacer.h` with exactly:

```c
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Decides when the next frame may go out. Steady: one every interval, repeating the last one.
 * Variable: only new frames, never closer together than the interval on average.
 * Times are CLOCK_MONOTONIC microseconds. Not thread safe: one capture thread owns it. */
typedef struct {
    int64_t next_us; /* earliest time for the next frame */
    bool fresh;      /* a frame arrived that was not sent yet */
} gd_frame_pacer_t;

static inline int64_t gd_frame_pacer_interval_us(int fps) {
    return 1000000LL / (int64_t)(fps > 0 ? fps : 60);
}

/* When to look again, or 0 when there is nothing to wait for. */
static inline int64_t gd_frame_pacer_wake_us(const gd_frame_pacer_t *p, bool steady) {
    if (!steady && !p->fresh) return 0;
    return p->next_us > 0 ? p->next_us : 1;
}

/* True when a frame must go out now. Late slots are skipped, never made up. */
static inline bool gd_frame_pacer_take(gd_frame_pacer_t *p, int64_t now_us, int fps, bool steady) {
    if ((!steady && !p->fresh) || now_us < p->next_us) return false;
    int64_t interval = gd_frame_pacer_interval_us(fps);
    p->next_us = (now_us - p->next_us < interval) ? p->next_us + interval : now_us + interval;
    p->fresh = false;
    return true;
}
```

2. Create `linux/tests/test_frame_pacer.c`. Use the same `CHECK` macro as
   `linux/tests/test_game_presets.c`. Include `capture/tr_frame_pacer.h`. Write a helper
   `static int run(int fps, bool steady, int64_t input_us, int64_t *min_gap)` that simulates
   10,000,000 us from t=1000000 in 100 us steps with a zeroed pacer; `fresh` is set on each
   multiple of `input_us` (`input_us == 0` means no input after one first frame); each step calls
   `gd_frame_pacer_take`, counts sends and records the smallest gap between sends. In `main` CHECK:
   steady 30 without input gives 299..301; steady 60 without input 599..601; steady 30 and 60 with
   `input_us` 6944 (144 Hz) the same ranges; variable 30 and 60 with 6944 at most 301 and 601 and
   at least 290 and 580; variable 30 with `input_us` 500000 gives 19..21; variable without input
   gives exactly 1; steady 30 without input has a smallest gap of at least 33000. Then CHECK a
   stall: steady 30 pacer with `next_us` 1000000, take at 2000000 returns true, take at 2000001
   returns false (no burst). Then CHECK `gd_frame_pacer_wake_us` returns 0 for a zeroed pacer when
   variable and non-zero when steady.
   Round `input_us` to simulation steps by comparing `t / input_us != (t - 100) / input_us`.
3. In `linux/CMakeLists.txt`, directly after `add_test(NAME test_game_presets COMMAND test_game_presets)`,
   add an executable `test_frame_pacer` from `tests/test_frame_pacer.c` with include directory
   `"${CMAKE_CURRENT_SOURCE_DIR}/src"`, options `-Wall -Wextra -Werror`, and
   `add_test(NAME test_frame_pacer COMMAND test_frame_pacer)`.
4. PipeWire path.
   - `tr_capture_pipewire_internal.h`: include `"tr_frame_pacer.h"`; in `struct tr_capture_pw` add
     `atomic_bool steady;` after `stopping`, `struct spa_source *pace_timer;` and
     `gd_frame_pacer_t pacer;` after `settle_event`.
   - `tr_capture_pipewire.h`: declare `void tr_capture_pw_set_steady(tr_capture_pw_t *pw, bool steady);`
     after `tr_capture_pw_set_fps`.
   - `tr_capture_pipewire.c`: after `emit_buffer`, add:

```c
/* Sends the last buffer when the pacer allows it, then arms the timer for the next slot.
 * Runs on the loop thread only. */
static void pace_step(tr_capture_pw_t *pw) {
    if (atomic_load(&pw->stopping) || !pw->last_buffer || !pw->pace_timer) {
        return;
    }
    bool steady = atomic_load(&pw->steady);
    if (gd_frame_pacer_take(&pw->pacer, mono_us(), atomic_load(&pw->target_fps), steady)) {
        emit_buffer(pw, pw->last_buffer);
    }
    int64_t wake = gd_frame_pacer_wake_us(&pw->pacer, steady);
    struct timespec at = { .tv_sec = wake / 1000000LL, .tv_nsec = (wake % 1000000LL) * 1000LL };
    pw_loop_update_timer(pw_thread_loop_get_loop(pw->loop), pw->pace_timer, &at, NULL, true);
}

static void on_pace_timer(void *userdata, uint64_t expirations) {
    (void)expirations;
    pace_step((tr_capture_pw_t *)userdata);
}
```

     `pw->loop` is set to NULL by `tr_capture_pw_destroy` before the loop stops, so read it once
     into a local `struct pw_thread_loop *loop` at the top of `pace_step`, return when it is NULL,
     and use the local.
   - `on_pw_settle_event`: replace the body after `tr_capture_pw_t *pw = userdata;` with
     `pw->pacer.fresh = true; pace_step(pw);`.
   - `on_stream_process`: replace the last line `if (pw->last_buffer) emit_buffer(pw, pw->last_buffer);`
     with `pw->pacer.fresh = true; pace_step(pw);`.
   - `tr_capture_pw_create_for_kind`: `atomic_init(&pw->steady, false);` next to the other
     `atomic_init` calls. Create the timer with
     `pw->pace_timer = pw_loop_add_timer(pw_thread_loop_get_loop(pw->loop), on_pace_timer, pw);`
     right after the `settle_event` creation and its NULL check, with `if (!pw->pace_timer) goto fail_locked;`.
     In `fail_locked`, destroy `pace_timer` the way `settle_event` is destroyed.
   - `tr_capture_pw_destroy`: destroy `pace_timer` and set it to NULL directly before the
     `settle_event` block.
   - After `tr_capture_pw_set_fps` add `tr_capture_pw_set_steady`: return when `pw` is NULL; when
     `atomic_exchange(&pw->steady, steady) != steady`, call `tr_capture_pw_request_settle(pw)`.
     Declare nothing extra: the header already declares it. Add a no-op version to the `#else`
     stubs: `void tr_capture_pw_set_steady(tr_capture_pw_t *pw, bool steady) { (void)pw; (void)steady; }`.
5. Public API and wlroots path.
   - `linux/include/tr_capture.h`: after `tr_capture_set_fps` declare
     `/* Steady: send exactly the target fps, repeating the last frame. Otherwise the target is a maximum. */`
     and `void tr_capture_set_steady(tr_capture_t *cap, bool steady);`.
   - `tr_capture_internal.h`: `atomic_bool  steady;` after `target_fps`.
   - `tr_capture_hypr.c`: `atomic_init(&cap->steady, false);` in `tr_capture_create`; in
     `tr_capture_start`, right after `cap->pw_cap = pw;`, call
     `tr_capture_pw_set_steady(pw, atomic_load(&cap->steady));`; after `tr_capture_set_fps` add
     `tr_capture_set_steady`: return on NULL; exchange the atomic, return when unchanged; when
     `use_portal`, forward to `tr_capture_pw_set_steady` if `pw_cap`, and return; otherwise
     `wake_capture_thread(cap)`.
   - `capture_thread_main`: include `"tr_frame_pacer.h"` at the top of the file and declare
     `gd_frame_pacer_t pacer = {0};` beside `has_any_frame`. At the top of the `while` body add
     `bool steady = atomic_load(&cap->steady);`.
   - In `frame_done`: replace `cap->mb_has_new     = true;` by nothing (delete the line), delete the
     `pthread_cond_signal(&cap->mb_cv);` in that block, and add `pacer.fresh = true;` after
     `has_any_frame        = true;`.
   - Replace the wake-up block `if (settle_remaining > 0 && has_any_frame) { ... next_wake_us = settle_due; } }`
     (before `int timeout_ms`) and the final `if (settle_remaining > 0 && has_any_frame) { ... }`
     block with:

```c
        if (has_any_frame) {
            int64_t send_at = gd_frame_pacer_wake_us(&pacer, steady);
            if (send_at == 0 && settle_remaining > 0) {
                int64_t due = settle_due_us(last_emit_us, settle_remaining);
                send_at = due > pacer.next_us ? due : pacer.next_us;
            }
            if (send_at > 0 && send_at < next_wake_us) {
                next_wake_us = send_at;
            }
        }
```

```c
        if (has_any_frame) {
            bool fresh = pacer.fresh;
            bool settle = !fresh && settle_remaining > 0 &&
                          t_now >= settle_due_us(last_emit_us, settle_remaining);
            if (settle) {
                pacer.fresh = true;
            }
            if (gd_frame_pacer_take(&pacer, t_now, fps, steady)) {
                pthread_mutex_lock(&cap->mb_mu);
                /* A new frame waits for a busy encoder; a repeat is skipped. */
                if (cap->mb_has_frame && (fresh || (!cap->mb_has_new && cap->worker_idx < 0))) {
                    if (!fresh) {
                        cap->mb_is_settle = true;
                        cap->mb_pts_us    = t_now;
                    }
                    cap->mb_has_new = true;
                    pthread_cond_signal(&cap->mb_cv);
                }
                pthread_mutex_unlock(&cap->mb_mu);
                if (settle) {
                    settle_remaining--;
                    last_emit_us = t_now;
                }
            } else if (settle) {
                pacer.fresh = false;
            }
        }
```

     and add this helper above `capture_thread_main`:

```c
static int64_t settle_due_us(int64_t last_emit_us, int settle_remaining) {
    int idx = TR_SETTLE_STEPS - settle_remaining;
    if (idx < 0) idx = 0;
    if (idx >= TR_SETTLE_STEPS) idx = TR_SETTLE_STEPS - 1;
    return last_emit_us + (int64_t)k_settle_intervals_ms[idx] * 1000LL;
}
```

   - In the `frame_failed` DMA-BUF branch, add `pacer.fresh = false;` after `has_any_frame = false;`.

**Do not touch**

- `linux/src/host/`, `linux/src/encoder/`, `web/`, the PipeWire format negotiation.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$' && python3 -I icm/_tools/check_caps.py
```

Pass when: exit 0, `test_frame_pacer` is listed as Passed, `100% tests passed`, no new compiler
warnings in the edited files.

**Line cap and boundaries**

- `tr_frame_pacer.h` ~40, `test_frame_pacer.c` ~90 lines. `tr_capture_hypr.c` and
  `tr_capture_pipewire.c` already carry `cap-exception:` headers; add under 50 lines to each.
- `tr_frame_pacer.h` includes only `stdbool.h` and `stdint.h`.

**Context Sync and rollback**

- Sync: none here (Slice 3). Rollback: `git checkout -- linux && rm linux/src/capture/tr_frame_pacer.h linux/tests/test_frame_pacer.c`.

## Slice 2 — host picks steady or variable

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/session/tr_game_presets.h`, `.c` | edit | `gd_preset_is_steady` |
| `linux/src/host/tr_host_internal.h` | edit | `tr_session_t.steady_fps` |
| `linux/src/host/tr_host_offer.c` | edit | session setup beside `s->fps = fps;` |
| `linux/src/host/tr_host_media.c` | edit | `tr_host_create_capture` |
| `linux/src/host/tr_host_sessions.c` | edit | `POST .../stream` handler |
| `linux/tests/test_game_presets.c`, `linux/tests/test_host_media_wire.c` | edit | new checks, stub |

**Edit instructions**

1. `tr_game_presets.h`: declare `bool gd_preset_is_steady(gd_stream_preset_t preset);` after
   `gd_preset_key` with the comment `/* True for the presets that promise an exact frame rate. */`.
   `.c`: return `preset == GD_PRESET_GAME_720P60 || preset == GD_PRESET_GAME_720P30`.
2. `tr_host_internal.h`: add `bool steady_fps;` directly after `int fps;` in `tr_session_t`.
3. `tr_host_offer.c`: directly after `s->fps = fps;` add `s->steady_fps = gd_preset_is_steady(preset);`
   (`preset` stays `GD_PRESET_NATIVE` when the offer has none).
4. `tr_host_media.c`, `tr_host_create_capture`: inside the existing `new_cap` check, also call
   `tr_capture_set_steady(new_cap, s->steady_fps);` (use braces).
5. `tr_host_sessions.c`: include `"session/tr_game_presets.h"`. In the `/stream` handler, after
   `has_fps` is computed, add `gd_stream_preset_t new_preset = GD_PRESET_NATIVE;` and
   `bool has_preset = gd_preset_parse(tr_jv_str(tr_jv_get(body, "preset"), NULL), &new_preset);`.
   First confirm `gd_preset_parse(NULL, ...)` returns false; if it does not, guard the NULL. Add
   `|| has_preset` to the `if (has_fps || has_bitrate || ...)` condition; inside it set
   `if (has_preset) s->steady_fps = gd_preset_is_steady(new_preset);`. In `if (cap) { ... }` add
   `if (has_preset) tr_capture_set_steady(cap, gd_preset_is_steady(new_preset));` after the
   `tr_capture_set_fps` line. A missing or unknown preset changes nothing.
6. Tests: `test_game_presets.c` CHECKs `gd_preset_is_steady` true for both 720p presets, false for
   `GD_PRESET_SAVER` and `GD_PRESET_NATIVE`, and that `gd_preset_parse(NULL, &p)` is false.
   `test_host_media_wire.c`: beside the `tr_capture_set_show_cursor` stub add
   `void tr_capture_set_steady(tr_capture_t *cap, bool steady) { (void)cap; (void)steady; }`.

**Do not touch**

- `linux/src/capture/`, `web/`, preset limits and bitrates.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$' && cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
```

Pass when: exit 0 and `100% tests passed`.

**Line cap and boundaries**

- Fewer than 15 lines added per file. `session/` must not include `host/` or `capture/`.

**Context Sync and rollback**

- Sync: none here (Slice 3). Rollback: `git checkout -- linux/src/host linux/src/session linux/tests`.

## Slice 3 — viewer sends quality live

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `web/panels.js` | edit | `setQuality` |
| `tests/quality.test.mjs` | edit | one new test |
| `linux/CONTEXT.md`, `icm/docs/features.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/history.md` | edit | lines below |

**Edit instructions**

1. `web/panels.js`, `setQuality`: add `preset: id,` as the first field of both
   `updateLiveStream({ ... })` calls in that function. No other call changes.
2. `tests/quality.test.mjs`: add a test `a live quality change tells the host which preset paces it`
   that reads `web/panels.js` with `fs.readFileSync`, takes the text from `function setQuality(id)`
   to `function openControlCenter`, and asserts the count of `updateLiveStream({` equals the count
   of `preset: id,` and is 2. Add an `fs` import only if the file has none.
3. `icm/_rules/11-stack-adapters.md`, table row `Stream presets`: append
   ` The two 720p presets hold their exact frame rate; the others treat it as a maximum. Offers and live stream updates both take the optional preset field.`
   to the value cell, before the closing ` |`.
4. `linux/CONTEXT.md`, `## Invariants and gotchas`: add
   `- src/capture/tr_frame_pacer.h decides when a frame goes out in both capture paths: exact rate for 720p30/60 (last frame repeated), a maximum otherwise. Never call on_frame around it.`
   with backticks around the path and `on_frame`.
5. `icm/docs/features.md`, table row `Quality Setting`: append to the purpose cell
   ` The 720p choices hold a steady 30 or 60 fps; the others vary up to their maximum.`
6. `icm/docs/history.md`: add as the newest entry, in the same position and format as the current
   newest entry: `- **2026-12-24 — GhostDesk v1.5.1:** Steady 30/60 fps pacing for the 720p presets, measured video and sound delay instead of the ping, single-column connection card on phones, visible tab for the collapsed dock, and site screenshots.`

**Do not touch**

- `site/`, `VERSION` (already 1.5.1), other `web/` files.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs && python3 tests/web_smoke.py && python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when: exit 0, `# fail 0`, `web_smoke.py: PASS`, `0 broken`, `0 violations`.

**Line cap and boundaries**

- `web/panels.js` 559 → 561 lines (has a `cap-exception:` header). No new imports.

**Context Sync and rollback**

- Sync: the four files above. Archive at `04-verify`: move the run to
  `icm/_archive/runs/2026-12-24-steady-fps/`.
- Rollback: `git checkout -- web/panels.js tests/quality.test.mjs linux/CONTEXT.md icm`.

## Final gated step (approved by the owner in chat, 2026-12-24)

- [ ] Site for 1.5.1 with screenshots; push `main`; tag `v1.5.1`; watch CI, Release and Pages;
      update this desktop. Rollback: reinstall `v1.4.2` with `install.sh --version 1.4.2`.

## Risks

- More GPU work on a still screen in the 720p modes (accepted in the spec).
- The wlroots path cannot be run on this KDE machine; it is covered by the shared pacer test only.
