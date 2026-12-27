#include "gd_walkie_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* What a channel does: messages, the floor, coming and going, and looking for others. */

uint64_t gd_walkie_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

void gd_walkie_text_of(const tr_jv_t *v, size_t max, char *out) {
    out[0] = '\0';
    if (tr_jv_is_str(v)) (void)gd_walkie_text(v->u.str.s, v->u.str.len, max, out);
}

const char *gd_walkie_callsign_of(const gd_walkie_t *w, char out[GD_WALKIE_CALLSIGN_CAP]) {
    const char *name = w->callsign[0] ? w->callsign : tr_nearby_name(w->n);
    if (!gd_walkie_text(name, strlen(name), GD_WALKIE_CALLSIGN_MAX, out)) strcpy(out, "Lightsout");
    return out;
}

/* Own or friend: who may see and be called. */
bool gd_walkie_known(gd_walkie_t *w, const char *id) {
    return tr_nearby_trust_find(w->trust, id, NULL) || tr_nearby_friends_find(tr_nearby_friends_of(w->n), id, NULL);
}

/* ---- messages ---- */

void gd_walkie_begin(tr_jb_t *jb, const char *t) {
    tr_jb_init(jb, 128);
    tr_jb_obj_begin(jb);
    if (t) tr_jb_kv_str(jb, "t", t);
}

bool gd_walkie_finish(tr_nearby_channel_t *ch, tr_jb_t *jb) {
    tr_jb_obj_end(jb);
    return tr_nearby_channel_json(ch, jb);
}

static void send_floor(tr_nearby_channel_t *ch, int n) {
    tr_jb_t jb;
    gd_walkie_begin(&jb, "floor");
    tr_jb_kv_int(&jb, "n", n);
    (void)gd_walkie_finish(ch, &jb);
}

void gd_walkie_send_denied(tr_nearby_channel_t *ch, const char *why) {
    tr_jb_t jb;
    gd_walkie_begin(&jb, "denied");
    tr_jb_kv_str(&jb, "why", why);
    (void)gd_walkie_finish(ch, &jb);
}

void gd_walkie_send_lock(tr_nearby_channel_t *ch, bool on) {
    tr_jb_t jb;
    gd_walkie_begin(&jb, "lock");
    tr_jb_kv_bool(&jb, "on", on);
    (void)gd_walkie_finish(ch, &jb);
}

void gd_walkie_add_members(const gd_walkie_t *w, tr_jb_t *jb, const char *key, int you, bool codes) {
    tr_jb_kv_arr_begin(jb, key);
    for (int i = 0; i < MEMBERS; ++i) {
        if (!w->peers[i].callsign[0]) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_int(jb, "n", i + 1);
        tr_jb_kv_str(jb, "callsign", w->peers[i].callsign);
        tr_jb_kv_bool(jb, "you", i + 1 == you);
        if (codes && w->peers[i].code[0]) tr_jb_kv_str(jb, "code", w->peers[i].code);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

/* The owner: the list to all. It holds no device codes, so nobody learns one here. */
void gd_walkie_tell_members(gd_walkie_t *w) {
    for (int i = 1; i < MEMBERS; ++i) {
        if (!w->peers[i].ch) continue;
        tr_jb_t jb;
        gd_walkie_begin(&jb, "members");
        gd_walkie_add_members(w, &jb, "list", i + 1, false);
        (void)gd_walkie_finish(w->peers[i].ch, &jb);
    }
}

/* ---- the codec; all with the lock held ---- */

/* What this device can, in `args` and in "codecs" messages. */
void gd_walkie_add_codecs(tr_jb_t *jb, const char *key) {
    tr_jb_kv_arr_begin(jb, key);
    if (gd_voice_available()) tr_jb_str(jb, "opus");
    tr_jb_arr_end(jb);
}

/* Absent means PCM only. */
bool gd_walkie_has_opus(const tr_jv_t *list) {
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        if (strcmp(tr_jv_str(tr_jv_at(list, i), ""), "opus") == 0) return true;
    }
    return false;
}

static void send_codec(tr_nearby_channel_t *ch, bool opus) {
    tr_jb_t jb;
    gd_walkie_begin(&jb, "codec");
    tr_jb_kv_str(&jb, "name", opus ? "opus" : "pcm");
    (void)gd_walkie_finish(ch, &jb);
}

/* The owner: Opus only while everybody has it. Tells all when that changed. */
static bool decide_codec(gd_walkie_t *w) {
    bool opus = gd_voice_available();
    for (int i = 1; i < MEMBERS; ++i) opus = opus && (!w->peers[i].ch || w->peers[i].opus);
    if (opus == w->opus) return false;
    w->opus = opus;
    for (int i = 1; i < MEMBERS; ++i) {
        tr_nearby_channel_t *ch = w->peers[i].ch;
        if (!ch) continue;
        if (!opus && tr_nearby_channel_via_bluetooth(ch)) tr_nearby_channel_close(ch, "slow");
        else send_codec(ch, opus);
    }
    return true;
}

void gd_walkie_sync_codec(gd_walkie_t *w) {
    if (w->role == OWNER) (void)decide_codec(w);
}

/* A change of this device's own ability: the owner decides anew, a member says so. */
void gd_walkie_codec_tick(gd_walkie_t *w) {
    gd_walkie_sync_codec(w);
    if (w->role != MEMBER || !w->link || w->told == gd_voice_available()) return;
    w->told = !w->told;
    tr_jb_t jb;
    gd_walkie_begin(&jb, "codecs");
    gd_walkie_add_codecs(&jb, "list");
    (void)gd_walkie_finish(w->link, &jb);
}

/* ---- the floor and the button; all with the lock held ---- */

void gd_walkie_close_mic(gd_walkie_t *w) {
    w->button = false;
    (void)gd_walkie_sound_record(w->sound, false);
    gd_walkie_tell(w);
}

void gd_walkie_tell(gd_walkie_t *w) {
    if (w->people.busy) w->people.busy(w->people.user, w->button, w->floor != 0);
}

void gd_walkie_set_floor(gd_walkie_t *w, int n) {
    const int old = w->floor;
    if (n == old) return;
    w->floor = n;
    if (old && old == w->me) gd_walkie_close_mic(w); /* ended by the owner, or by us */
    if (old && !n) gd_walkie_sound_tone(w->sound, GD_WALKIE_TONE_OVER);
    if (n && n != w->me) {
        gd_walkie_sound_fresh(w->sound);
        gd_voice_decoder_free(w->dec);
        w->dec = gd_voice_decoder_new();
    }
    if (n && n == w->me && w->button) gd_walkie_sound_tone(w->sound, GD_WALKIE_TONE_GO);
    gd_walkie_tell(w);
}

/* The owner: tells everybody when the floor changed. */
bool gd_walkie_sync_floor(gd_walkie_t *w) {
    if (w->role != OWNER || w->room.floor == w->floor) return false;
    for (int i = 1; i < MEMBERS; ++i) {
        if (w->peers[i].ch) send_floor(w->peers[i].ch, w->room.floor);
    }
    gd_walkie_set_floor(w, w->room.floor);
    return true;
}

void gd_walkie_refused(gd_walkie_t *w, const char *why) {
    gd_walkie_close_mic(w);
    snprintf(w->note, sizeof(w->note), "%s", why);
    gd_walkie_sound_tone(w->sound, GD_WALKIE_TONE_REFUSED);
}

void gd_walkie_talk_off(gd_walkie_t *w) {
    if (!w->button) return;
    gd_walkie_close_mic(w);
    if (w->role == OWNER) {
        gd_walkie_room_release(&w->room, 1, gd_walkie_now_ms());
        (void)gd_walkie_sync_floor(w);
    } else if (w->link) {
        tr_jb_t jb;
        gd_walkie_begin(&jb, "talk");
        tr_jb_kv_bool(&jb, "on", false);
        (void)gd_walkie_finish(w->link, &jb);
    }
}

/* ---- coming and going; all with the lock held ---- */

void gd_walkie_leave(gd_walkie_t *w, const char *note) {
    gd_walkie_close_mic(w);
    for (int i = 0; i < MEMBERS; ++i) {
        if (!w->peers[i].ch) continue;
        tr_nearby_channel_close(w->peers[i].ch, "ended");
        tr_nearby_channel_unref(w->peers[i].ch);
    }
    memset(w->peers, 0, sizeof(w->peers));
    if (w->link) {
        tr_nearby_channel_close(w->link, "ended");
        tr_nearby_channel_unref(w->link);
        w->link = NULL;
    }
    w->link_id[0] = w->id[0] = w->name[0] = w->direct[0] = '\0';
    if (w->role != JOINING) w->by[0] = '\0'; /* a refusal still says who refused */
    w->locked = false;
    memset(w->kicked, 0, sizeof(w->kicked));
    w->kicks = 0;
    w->role = IDLE;
    w->me = w->floor = 0;
    w->opus = false;
    gd_voice_encoder_free(w->enc);
    gd_voice_decoder_free(w->dec);
    w->enc = NULL;
    w->dec = NULL;
    snprintf(w->note, sizeof(w->note), "%s", note);
    gd_walkie_sound_listen(w->sound, false);
    gd_walkie_tell(w);
}

void gd_walkie_direct_over(gd_walkie_t *w, const char *why) {
    if (w->role != OWNER || !w->direct[0] || gd_walkie_room_count(&w->room) > 1) return;
    for (size_t i = 0; i < PENDING_MAX; ++i) {
        if (w->pending[i].channel[0] && strcmp(w->pending[i].room, w->id) == 0) return;
    }
    gd_walkie_leave(w, why);
}

void gd_walkie_enter(gd_walkie_t *w, role_t role) {
    w->role = role;
    w->told = gd_voice_available();
    w->opus = role == OWNER && w->told;
    gd_walkie_sound_listen(w->sound, true);
    pthread_cond_signal(&w->cond);
}

/* The owner takes a member in. Returns why not, or NULL. */
const char *gd_walkie_take(gd_walkie_t *w, tr_nearby_channel_t *ch, const char *callsign, const char *fallback,
                           bool opus) {
    const int n = gd_walkie_room_join(&w->room);
    if (!n) return "full";
    peer_t *p = &w->peers[n - 1];
    p->ch = tr_nearby_channel_ref(ch);
    p->opus = opus;
    const char *device = tr_nearby_channel_device(ch);
    if (!gd_walkie_known(w, device)) (void)tr_nearby_code(device, p->code);
    if (callsign[0]) memcpy(p->callsign, callsign, strlen(callsign) + 1);
    else if (!gd_walkie_text(fallback, strlen(fallback), GD_WALKIE_CALLSIGN_MAX, p->callsign)) strcpy(p->callsign, "?");
    gd_walkie_tell_members(w);
    if (!decide_codec(w)) send_codec(ch, w->opus); /* the new one hears it in any case */
    if (w->floor) send_floor(ch, w->floor);
    if (w->locked) gd_walkie_send_lock(ch, true);
    return NULL;
}

void gd_walkie_drop(gd_walkie_t *w, int n) {
    tr_nearby_channel_unref(w->peers[n - 1].ch);
    memset(&w->peers[n - 1], 0, sizeof(w->peers[0]));
    gd_walkie_room_leave(&w->room, n);
    gd_walkie_tell_members(w);
    gd_walkie_sync_codec(w);
    (void)gd_walkie_sync_floor(w);
}

int gd_walkie_number_of(const gd_walkie_t *w, const tr_nearby_channel_t *ch) {
    for (int i = 1; i < MEMBERS; ++i) {
        if (w->peers[i].ch == ch) return i + 1;
    }
    return 0;
}

static bool is_member(const gd_walkie_t *w, const char *device) {
    for (int i = 1; i < MEMBERS; ++i) {
        if (w->peers[i].ch && strcmp(tr_nearby_channel_device(w->peers[i].ch), device) == 0) return true;
    }
    return false;
}

pending_t *gd_walkie_pending_of(gd_walkie_t *w, const char *channel) {
    for (size_t i = 0; i < PENDING_MAX; ++i) {
        if (strcmp(w->pending[i].channel, channel) == 0) return &w->pending[i];
    }
    return NULL;
}

/* The owner calls a device. Returns the HTTP status. */
int gd_walkie_invite(gd_walkie_t *w, const char *device, char *err, size_t cap) {
    pending_t *p = gd_walkie_pending_of(w, "");
    size_t invites = 0;
    for (size_t i = 0; i < PENDING_MAX; ++i) {
        if (!w->pending[i].channel[0] || strcmp(w->pending[i].room, w->id) != 0) continue;
        if (strcmp(w->pending[i].device, device) == 0) return 200;
        ++invites;
    }
    if (is_member(w, device)) return 200;
    if (gd_walkie_room_count(&w->room) >= MEMBERS) return snprintf(err, cap, "The channel is full."), 409;
    if (!p || invites >= INVITES_MAX) return snprintf(err, cap, "Wait for the other invitations."), 409;
    char mine[GD_WALKIE_CALLSIGN_CAP];
    tr_jb_t jb;
    gd_walkie_begin(&jb, NULL);
    tr_jb_kv_str(&jb, "op", "invite");
    tr_jb_kv_str(&jb, "channel", w->id);
    tr_jb_kv_str(&jb, "name", w->name);
    tr_jb_kv_str(&jb, "callsign", gd_walkie_callsign_of(w, mine));
    gd_walkie_add_codecs(&jb, "codecs");
    if (w->direct[0]) tr_jb_kv_bool(&jb, "direct", true);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    const bool ok = args && tr_nearby_channel_open(w->n, device, SERVICE, args, NULL, p->channel, err, cap);
    free(args);
    if (!ok) return 409;
    snprintf(p->device, sizeof(p->device), "%s", device);
    memcpy(p->room, w->id, sizeof(p->room));
    p->answered = false;
    p->direct = w->direct[0] != '\0';
    return 200;
}

/* ---- looking for channels; all with the lock held ---- */

bool gd_walkie_forget_found(gd_walkie_t *w, const char *device) {
    size_t kept = 0;
    for (size_t i = 0; i < w->found_count; ++i) {
        if (strcmp(w->found[i].device, device) != 0) w->found[kept++] = w->found[i];
    }
    const bool any = kept != w->found_count;
    w->found_count = kept;
    return any;
}

void gd_walkie_found(gd_walkie_t *w, const char *device, const tr_jv_t *args) {
    char owner[GD_WALKIE_CALLSIGN_CAP];
    gd_walkie_text_of(tr_jv_get(args, "callsign"), GD_WALKIE_CALLSIGN_MAX, owner);
    (void)gd_walkie_forget_found(w, device);
    const tr_jv_t *list = tr_jv_get(args, "channels");
    for (size_t i = 0; i < tr_jv_len(list) && i < 4 && w->found_count < FOUND_MAX; ++i) {
        const tr_jv_t *c = tr_jv_at(list, i);
        found_t *f = &w->found[w->found_count];
        const char *id = tr_jv_str(tr_jv_get(c, "id"), "");
        const int64_t count = tr_jv_i64(tr_jv_get(c, "count"), 0);
        gd_walkie_text_of(tr_jv_get(c, "name"), GD_WALKIE_NAME_MAX, f->name);
        if (strlen(id) != 16 || !f->name[0] || count < 1 || count > MEMBERS) continue;
        memcpy(f->device, device, ID_LEN + 1);
        memcpy(f->channel, id, 17);
        memcpy(f->owner, owner, sizeof(owner));
        f->count = (int)count;
        f->locked = tr_jv_bool(tr_jv_get(c, "locked"), false);
        w->found_count++;
    }
}

/* Returns whether what was found changed. */
bool gd_walkie_look(gd_walkie_t *w, uint64_t now) {
    bool changed = false;
    if (now >= w->next_look) {
        tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
        const size_t count = tr_nearby_devices(w->n, devices, TR_NEARBY_DEVICES_MAX);
        const bool all = tr_nearby_trust_who(w->trust) == TR_NEARBY_WHO_EVERYONE;
        w->queued = 0;
        for (size_t i = 0; i < count; ++i) {
            if (all || devices[i].paired || devices[i].friend_) memcpy(w->queue[w->queued++], devices[i].id, ID_LEN + 1);
        }
        for (size_t i = w->found_count; i-- > 0;) {
            size_t k = 0;
            while (k < w->queued && strcmp(w->queue[k], w->found[i].device) != 0) ++k;
            if (k < w->queued || i >= w->found_count) continue;
            changed = gd_walkie_forget_found(w, w->found[i].device) || changed;
        }
        w->next_look = now + SCAN_MS;
    }
    size_t asking = 0;
    for (size_t i = 0; i < PENDING_MAX; ++i) asking += w->pending[i].channel[0] && !w->pending[i].room[0];
    for (pending_t *p; w->queued && asking < SCANS_MAX && (p = gd_walkie_pending_of(w, "")); ++asking) {
        const char *device = w->queue[--w->queued];
        char err[96];
        if (!tr_nearby_channel_open(w->n, device, SERVICE, "{\"op\":\"status\"}", NULL, p->channel, err,
                                    sizeof(err))) {
            continue;
        }
        memcpy(p->device, device, ID_LEN + 1);
        p->room[0] = '\0';
        p->answered = false;
    }
    return changed;
}
