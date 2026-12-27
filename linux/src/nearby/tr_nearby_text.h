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

/* Room for a username and a device name, both as tr_nearby_display_name() makes them. */
#define TR_NEARBY_PERSON_CAP (TR_NEARBY_DISPLAY_CAP * 2 + 8)

/* "Karim · Pixel 8", or only the device name without a username. Neither part can hold the
 * "·" that joins them. `cap` of `out` is TR_NEARBY_PERSON_CAP. */
void tr_nearby_person(const char *user, const char *name, char *out);

/* "Karim is calling": the notification of a ringing call. */
void tr_nearby_call_title(const char *name, char *out, size_t cap);

/* Why a request to control failed, as a sentence for people. Never NULL. */
const char *tr_nearby_access_failure_text(const char *reason);

/* "A nearby device wants to send 3 files": every request starts with this, so that
 * nothing the sender chose comes before its code. */
void tr_nearby_heading(int64_t count, char out[64]);

/* Every request to pair starts with this, for the same reason; then come the number, the code
 * and the quoted name. */
#define TR_NEARBY_PAIR_HEADING "Pair with a nearby device?"

/* Makes text from another device harmless where markup is understood. Cut at a
 * whole character when `cap` is too small; five times the length always fits. */
void tr_nearby_escape(const char *text, char *out, size_t cap);

/* "waiting", "active", "done", "refused", "failed" or "cancelled" */
const char *tr_nearby_state_name(tr_nearby_state_t state);

/* How a finished transfer ended, as a sentence for people. `state` is a
 * tr_nearby_state_name(), `reason` the transfer's reason. Never NULL. */
const char *tr_nearby_outcome_text(bool incoming, const char *state, const char *reason);

/* "connecting", "confirmed", "paired" or "failed" */
const char *tr_nearby_pair_state_name(tr_nearby_pair_state_t state);

/* Why pairing failed, as a sentence for people. Never NULL. */
const char *tr_nearby_pair_failure_text(const char *reason);

/* After removing a device by the panel of 1.9. */
#define TR_NEARBY_REMOVED_HINT "It can pair again with your passkey. Change that too to keep it out."

/* Said once when wrong passkeys pause automatic pairing. */
#define TR_NEARBY_PAUSE_TEXT "Several devices tried a wrong passkey. Automatic pairing is paused."

/* Why this must not become this device's passkey, as a sentence to show, when it is among the
 * first that anybody would try; otherwise NULL. Comes after tr_nearby_passkey_problem(). */
const char *tr_nearby_easy_passkey(const char *passkey);

/* "512 bytes", "1.5 MB" */
void tr_nearby_size_text(uint64_t bytes, char out[24]);
