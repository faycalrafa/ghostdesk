#pragma once

#include "tr_nearby.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Wording shared by notifications, commands and the panel. */

/* Room for any name tr_nearby_display_name() makes. */
#define TR_NEARBY_DISPLAY_CAP 256

/* A name of a device or file as people may see it: on one line, with nothing that
 * hides or reorders text, and at most 60 characters. A long one loses its middle,
 * so a file keeps its extension. Anything that looks like a device code becomes "…",
 * since the code is what proves who is asking. Every name from another device goes through here
 * before it is shown. `name` is valid UTF-8; `cap` is TR_NEARBY_DISPLAY_CAP. */
void tr_nearby_display_name(const char *name, char *out, size_t cap);

/* The same in quotes, for a request. The name cannot end the quotes itself. `cap` is
 * at least TR_NEARBY_DISPLAY_CAP. */
void tr_nearby_quoted_name(const char *name, char *out, size_t cap);

/* "A nearby device wants to send 3 files": every request starts with this, so that
 * nothing the sender chose comes before its code. */
void tr_nearby_heading(int64_t count, char out[64]);

/* Makes text from another device harmless where markup is understood. Cut at a
 * whole character when `cap` is too small; five times the length always fits. */
void tr_nearby_escape(const char *text, char *out, size_t cap);

/* "waiting", "active", "done", "refused", "failed" or "cancelled" */
const char *tr_nearby_state_name(tr_nearby_state_t state);

/* How a finished transfer ended, as a sentence for people. `state` is a
 * tr_nearby_state_name(), `reason` the transfer's reason. Never NULL. */
const char *tr_nearby_outcome_text(bool incoming, const char *state, const char *reason);

/* "512 bytes", "1.5 MB" */
void tr_nearby_size_text(uint64_t bytes, char out[24]);
