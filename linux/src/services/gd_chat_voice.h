#pragma once

/* Voice messages of the chat: recording one and playing one, on a thread with a 20 ms clock. The
 * content is [16-bit big-endian length][Opus packet] repeated, 20 ms each (C4). Safe from any
 * thread; it takes no lock of the chat. */

#include "gd_services.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_CHAT_VOICE_MIME "audio/x-lightsout-voice"

typedef struct gd_chat_voice gd_chat_voice_t;

/* NULL on failure. It tells `s` when what gd_chat_voice_json() writes changed. */
gd_chat_voice_t *gd_chat_voice_new(gd_services_t *s);
/* Takes NULL. */
void gd_chat_voice_free(gd_chat_voice_t *v);

/* Starts recording a message for this contact. Returns the HTTP status, with a sentence in `err`
 * unless 200. Recording for the same contact already is 200. */
int gd_chat_voice_record(gd_chat_voice_t *v, const char *contact, char *err, size_t cap);
/* Ends the recording for this contact. With `keep`, one of at least 0.5 s is returned, which the
 * caller frees; else NULL, as when there is none. */
uint8_t *gd_chat_voice_take(gd_chat_voice_t *v, const char *contact, bool keep, size_t *len, int64_t *ms);
/* Plays this message in place of any other. Takes `data`, also when it fails. */
bool gd_chat_voice_play(gd_chat_voice_t *v, const char *message, uint8_t *data, size_t len);
/* Stops this message, or whatever plays for NULL. */
void gd_chat_voice_stop(gd_chat_voice_t *v, const char *message);
/* What the walkie-talkie does: its microphone is open, somebody speaks. Playing waits meanwhile.
 * Takes no lock. */
void gd_chat_voice_walkie(gd_chat_voice_t *v, bool recording, bool talking);
/* The members "recording" and "playing" of the chat's state. */
void gd_chat_voice_json(gd_chat_voice_t *v, tr_jb_t *jb);
