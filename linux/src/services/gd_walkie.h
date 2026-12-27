#pragma once

#include "gd_chat_contacts.h" /* gd_talk_t */
#include "gd_services.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The service "walkie" (icm/docs/nearby-services.md, C6): push-to-talk channels between devices.
 * gd_services registers it when this module is linked in. Voice is never stored, and the
 * microphone is open only while the talk button is held. */

typedef struct gd_walkie gd_walkie_t;

/* Adds itself to the registry, which stops and frees it. NULL on failure. */
gd_walkie_t *gd_walkie_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_walkie_serve(gd_walkie_t *w);

/* The people of the chat, for a live talk from a chat (C6). None of these may be called with a
 * lock of the chat held; `busy` is called with the walkie-talkie's held and takes none. */
typedef struct {
    /* The contact of a device, "" for none, and how a talk from them is answered. */
    gd_talk_t (*talk_of)(void *user, const char *device_id, char contact[GD_CHAT_ID_LEN + 1]);
    /* Is this device on the card of somebody accepted here, or of a friend? */
    bool (*knows)(void *user, const char *device_id);
    /* The devices of a contact that are in reach, at most TR_NEARBY_DEVICES_MAX; -1 for no such
     * contact, -2 for a blocked one. */
    int (*devices_of)(void *user, const char *contact, char (*ids)[GD_CHAT_ID_LEN + 1]);
    void (*busy)(void *user, bool recording, bool talking);
    void *user;
} gd_walkie_people_t;
/* Before gd_walkie_serve(). */
void gd_walkie_people(gd_walkie_t *w, gd_walkie_people_t people);

/* ---- gd_walkie_sound.c: recording, playing and tones ---- */

#define GD_WALKIE_RATE 16000
#define GD_WALKIE_FRAMES 320 /* 20 ms */

typedef enum { GD_WALKIE_TONE_GO, GD_WALKIE_TONE_OVER, GD_WALKIE_TONE_REFUSED } gd_walkie_tone_t;

typedef struct gd_walkie_sound gd_walkie_sound_t;

/* Safe from any thread. Nothing is opened before record() or listen(). */
gd_walkie_sound_t *gd_walkie_sound_new(void);
void gd_walkie_sound_free(gd_walkie_sound_t *s);
/* Opens or closes the recording stream. False when there is no microphone. */
bool gd_walkie_sound_record(gd_walkie_sound_t *s, bool on);
/* The next recorded block, if one waits. */
bool gd_walkie_sound_captured(gd_walkie_sound_t *s, int16_t out[GD_WALKIE_FRAMES]);
/* Opens or closes the playing stream. */
void gd_walkie_sound_listen(gd_walkie_sound_t *s, bool on);
/* Forgets what waits to be played: another one speaks now. */
void gd_walkie_sound_fresh(gd_walkie_sound_t *s);
void gd_walkie_sound_hear(gd_walkie_sound_t *s, uint16_t seq, const int16_t block[GD_WALKIE_FRAMES],
                          uint64_t now_ms);
/* Heard only while listening. */
void gd_walkie_sound_tone(gd_walkie_sound_t *s, gd_walkie_tone_t tone);
/* Call every 20 ms. */
void gd_walkie_sound_play(gd_walkie_sound_t *s, uint64_t now_ms);
/* 0 to 100: of the microphone while it records, else of what is played. */
int gd_walkie_sound_level(gd_walkie_sound_t *s);
