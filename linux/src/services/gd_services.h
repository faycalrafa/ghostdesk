#pragma once

#include "gd_chat_contacts.h" /* gd_talk_t */
#include "nearby/tr_nearby.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The features on top of nearby channels, and what the local hub page sees of them
 * (icm/docs/nearby-services.md, C3). Safe from any thread. */

#define GD_SERVICES_MAX 20
#define GD_SERVICES_WAITING_MAX 8

typedef struct {
    const char *name; /* 1 to 15 of a-z, not "ticket", "state", "prompt" or "friend"; kept */
    /* Writes the members of the object "<name>" in the state. */
    void (*state)(void *self, tr_jb_t *jb);
    /* Returns the HTTP status: 200 with an object in `out` or nothing, else a sentence in `err`.
     * `body` is an object; `action` is 1 to 31 of a-z, 0-9, "-" and "_". */
    int (*action)(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t err_cap);
    /* The last call: after the nearby engine stopped. */
    void (*stop)(void *self);
} gd_service_ops_t;

typedef struct gd_services gd_services_t;

/* The people of the chat, for the services that talk (C6, R9). None of these may be called with a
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
    /* The name of a contact, "" without one. */
    void (*name_of)(void *user, const char *contact, char out[64]);
    /* A call ended: one line of the chat, kept here and on the own devices. `ms`: 0 when it never
     * opened; `call`: its id, 16 hex. */
    void (*call_line)(void *user, const char *contact, const char *call, bool out, int64_t ms, const char *why);
    void *user;
} gd_people_t;

/* May this device control this computer because of a call (R9): allowed there, the screen shared and
 * the call open. */
bool gd_call_controls(gd_services_t *s, const char *device);

/* Reached over the Internet (net/gd_net.h), or NULL. */
struct gd_net *gd_services_net(gd_services_t *s);

/* `n` and `trust` must outlive every call but gd_services_free(). */
gd_services_t *gd_services_new(tr_nearby_t *n, tr_nearby_trust_t *trust);
/* Stops the services. No other call may be running or follow. */
void gd_services_free(gd_services_t *s);
/* Only before the registry is used by others. */
bool gd_services_add(gd_services_t *s, const gd_service_ops_t *ops, void *self);
tr_nearby_t *gd_services_nearby(const gd_services_t *s);
/* The cast service, or NULL. */
struct gd_cast *gd_services_cast(gd_services_t *s);
struct gd_can *gd_services_can(gd_services_t *s);
/* The list of transfers (gd_transfer_log.h); NULL without one. */
struct gd_transfer_log *gd_services_transfers(gd_services_t *s);
/* Tells whether somebody looks at this computer's screen: that keeps a direct network up. */
void gd_services_screen_probe(gd_services_t *s, bool (*fn)(void *user), void *user);
/* Takes one picture of this computer's screen for the service "screen": a PNG that the caller wipes
 * and frees, and its size. Returns NULL, or why not (C10). It may block, and is called on a thread
 * of the service, one call at a time, until gd_services_free() returns. */
typedef const char *(*gd_still_fn)(void *user, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height);
void gd_services_still(gd_services_t *s, gd_still_fn fn, void *user);
/* Calls `fn` with the finished picture of another device's screen that came over this channel.
 * False when there is none (any more). */
typedef void (*gd_picture_fn)(void *user, const uint8_t *png, size_t len);
bool gd_services_picture(gd_services_t *s, const char *channel, gd_picture_fn fn, void *user);
/* A small file of a chat message: its type as the message says, and its bytes. Returns whether it
 * was taken. */
typedef bool (*gd_chat_media_fn)(void *user, const char *mime, const uint8_t *data, size_t len);
bool gd_services_chat_media(gd_services_t *s, const char *contact, const char *message, gd_chat_media_fn fn,
                            void *user);
/* The picture of a person (R14), as "image/jpeg". Returns whether it was taken. */
bool gd_services_face(gd_services_t *s, const char *person, gd_chat_media_fn fn, void *user);
/* Writes "face": the sha of the picture of `person`, NULL for the own one, "" without one. */
void gd_services_face_kv(gd_services_t *s, tr_jb_t *jb, const char *person);
/* The service "face", or NULL. */
struct gd_face *gd_services_face_of(gd_services_t *s);
/* The web folder of the host, for the features that serve pages of their own. */
void gd_services_web_dir(gd_services_t *s, const char *dir);

/* Something in the state changed: raises the version and wakes who waits. */
void gd_services_changed(gd_services_t *s);
/* Returns once the version is not `since`, after `timeout_ms`, or soon after `stopping` says
 * so. False, at once, when GD_SERVICES_WAITING_MAX others wait already. */
bool gd_services_wait(gd_services_t *s, uint64_t since, int timeout_ms, bool (*stopping)(void *), void *user);
/* The whole state object. */
void gd_services_state(gd_services_t *s, tr_jb_t *jb);

/* The owner's answer to a waiting request, from the page or a notification. False unless it
 * still waits. */
bool gd_services_answer(gd_services_t *s, const char *prompt_id, bool accept);
/* These return the HTTP status, with a sentence in `err` unless 200. */
int gd_services_prompt(gd_services_t *s, const tr_jv_t *body, char *err, size_t err_cap);
int gd_services_friend(gd_services_t *s, const tr_jv_t *body, char *err, size_t err_cap);
int gd_services_action(gd_services_t *s, const char *service, const char *action, const tr_jv_t *body,
                       tr_jb_t *out, char *err, size_t err_cap);
