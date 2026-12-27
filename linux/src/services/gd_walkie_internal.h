#pragma once

/* Shared by gd_walkie.c (the service and its clock), gd_walkie_channel.c (what a channel does)
 * gd_walkie_judge.c (who is let in) and gd_walkie_page.c (what the hub page sees and does). */

#include "gd_voice.h"
#include "gd_walkie.h"
#include "gd_walkie_room.h"

#include <limits.h>
#include <pthread.h>

#define SERVICE "walkie"
#define MEMBERS GD_WALKIE_MEMBERS_MAX
#define ID_LEN TR_NEARBY_ID_LEN
#define PENDING_MAX 16
#define INVITES_MAX 4
#define SCANS_MAX 4
#define FOUND_MAX 64
#define TICK_MS 20
#define LEVEL_MS 250
#define SCAN_MS 10000
#define LOOK_MS 30000 /* looking goes on this long after the page last asked for it */
#define SOUND 0x30 /* [2 bytes number][PCM] */
#define VOICE 0x31 /* [2 bytes number][Opus], the same count */
#define PACKET (2 + 2 * GD_WALKIE_FRAMES)

typedef enum { IDLE, OWNER, JOINING, MEMBER } role_t;

/* One of the channel, by number: at [n - 1]. The owner keeps its link to each of the others. */
typedef struct {
    tr_nearby_channel_t *ch;
    char callsign[GD_WALKIE_CALLSIGN_CAP]; /* empty in a member's list: nobody has this number */
    bool opus;                             /* the owner's: this member can */
    char code[TR_NEARBY_CODE_LEN + 1];     /* the owner's: the device code of a stranger, else empty */
} peer_t;

/* A channel asked for here that is only a question or an invitation */
typedef struct {
    char channel[17]; /* of the connection; empty: the place is free */
    char device[ID_LEN + 1];
    char room[17]; /* empty for a status question */
    bool answered;
    bool direct; /* an invitation of a live talk */
} pending_t;

typedef struct {
    char device[ID_LEN + 1];
    char channel[17];
    char name[GD_WALKIE_NAME_CAP];
    char owner[GD_WALKIE_CALLSIGN_CAP];
    int count;
    bool locked;
} found_t;

struct gd_walkie {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_walkie_sound_t *sound;
    char path[PATH_MAX];
    pthread_t thread;
    pthread_mutex_t mu; /* guards what follows; never held around gd_services_changed() */
    pthread_cond_t cond;
    bool stopping, on; /* on: tell the owner about new channels nearby */
    char callsign[GD_WALKIE_CALLSIGN_CAP]; /* empty: the device name */

    role_t role;
    char id[17], name[GD_WALKIE_NAME_CAP];
    gd_walkie_room_t room; /* the owner's */
    bool locked;           /* the owner is asked before someone joins */
    char kicked[MEMBERS][ID_LEN + 1]; /* the owner removed them: asked for each time */
    unsigned kicks;
    char by[GD_WALKIE_CALLSIGN_CAP]; /* whose channel was last asked to join */
    peer_t peers[MEMBERS];
    tr_nearby_channel_t *link; /* a member's channel to the owner */
    char link_id[17];
    int me, floor;
    bool button;
    uint64_t held_since;
    uint16_t seq;
    bool opus;           /* the channel's codec: decided by the owner, told to a member */
    bool told;           /* a member's: the ability the owner last heard */
    gd_voice_enc_t *enc; /* ours, when we speak */
    gd_voice_dec_t *dec; /* of who speaks now */
    char note[16]; /* why the last thing did not work */
    gd_walkie_people_t people;
    char direct[GD_CHAT_ID_LEN + 1]; /* the contact of a live talk; "" for another channel */

    pending_t pending[PENDING_MAX];
    found_t found[FOUND_MAX];
    size_t found_count;
    char queue[TR_NEARBY_DEVICES_MAX][ID_LEN + 1]; /* still to be asked in this round */
    size_t queued;
    uint64_t look_until, next_look;
};

/* All that follows: with the lock held. */
uint64_t gd_walkie_now_ms(void);
void gd_walkie_text_of(const tr_jv_t *v, size_t max, char *out);
const char *gd_walkie_callsign_of(const gd_walkie_t *w, char out[GD_WALKIE_CALLSIGN_CAP]);
bool gd_walkie_known(gd_walkie_t *w, const char *id);
void gd_walkie_begin(tr_jb_t *jb, const char *t);
bool gd_walkie_finish(tr_nearby_channel_t *ch, tr_jb_t *jb);
/* `codes`: with the device codes of strangers, for the owner's own page only. */
void gd_walkie_add_members(const gd_walkie_t *w, tr_jb_t *jb, const char *key, int you, bool codes);
void gd_walkie_send_denied(tr_nearby_channel_t *ch, const char *why);
void gd_walkie_send_lock(tr_nearby_channel_t *ch, bool on);
void gd_walkie_tell_members(gd_walkie_t *w);
void gd_walkie_close_mic(gd_walkie_t *w);
/* The chat learns what the microphone and the floor do. */
void gd_walkie_tell(gd_walkie_t *w);
/* A live talk ends when nobody is left or still asked. */
void gd_walkie_direct_over(gd_walkie_t *w, const char *why);
void gd_walkie_set_floor(gd_walkie_t *w, int n);
bool gd_walkie_sync_floor(gd_walkie_t *w);
void gd_walkie_refused(gd_walkie_t *w, const char *why);
void gd_walkie_talk_off(gd_walkie_t *w);
void gd_walkie_leave(gd_walkie_t *w, const char *note);
void gd_walkie_enter(gd_walkie_t *w, role_t role);
const char *gd_walkie_take(gd_walkie_t *w, tr_nearby_channel_t *ch, const char *callsign,
    const char *fallback, bool opus);
void gd_walkie_add_codecs(tr_jb_t *jb, const char *key);
bool gd_walkie_has_opus(const tr_jv_t *list);
void gd_walkie_sync_codec(gd_walkie_t *w);
void gd_walkie_codec_tick(gd_walkie_t *w);
void gd_walkie_drop(gd_walkie_t *w, int n);
int gd_walkie_number_of(const gd_walkie_t *w, const tr_nearby_channel_t *ch);
pending_t *gd_walkie_pending_of(gd_walkie_t *w, const char *channel);
int gd_walkie_invite(gd_walkie_t *w, const char *device, char *err, size_t cap);
bool gd_walkie_forget_found(gd_walkie_t *w, const char *device);
void gd_walkie_found(gd_walkie_t *w, const char *device, const tr_jv_t *args);
bool gd_walkie_look(gd_walkie_t *w, uint64_t now);

/* gd_walkie_judge.c; locks. */
tr_nearby_verdict_t gd_walkie_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                    char **answer_args);

/* gd_walkie_page.c: the service's part of the hub state, its actions and walkie.json; state and
 * action lock. */
void gd_walkie_state(void *self, tr_jb_t *jb);
int gd_walkie_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
void gd_walkie_load(gd_walkie_t *w);
