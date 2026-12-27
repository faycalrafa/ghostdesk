#include "gd_walkie_internal.h"

#include "nearby/tr_nearby_account.h"
#include "tr_settings.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The walkie-talkie as the hub page sees it, and walkie.json. */

void gd_walkie_state(void *self, tr_jb_t *jb) {
    gd_walkie_t *w = self;
    char mine[GD_WALKIE_CALLSIGN_CAP];
    pthread_mutex_lock(&w->mu);
    tr_jb_kv_bool(jb, "on", w->on);
    tr_jb_kv_str(jb, "callsign", gd_walkie_callsign_of(w, mine));
    tr_jb_key(jb, "channel");
    if (w->role == IDLE) {
        tr_jb_null(jb);
    } else {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", w->id);
        tr_jb_kv_str(jb, "name", w->name);
        tr_jb_kv_str(jb, "direct", w->direct);
        tr_jb_kv_bool(jb, "owner", w->role == OWNER);
        tr_jb_kv_bool(jb, "joining", w->role == JOINING);
        tr_jb_kv_bool(jb, "locked", w->locked);
        gd_walkie_add_members(w, jb, "members", w->me, w->role == OWNER);
        tr_jb_kv_int(jb, "floor", w->floor);
        tr_jb_kv_bool(jb, "talking", w->button && w->floor == w->me);
        tr_jb_kv_int(jb, "level", w->floor ? gd_walkie_sound_level(w->sound) : 0);
        tr_jb_obj_end(jb);
    }
    tr_jb_kv_arr_begin(jb, "channels");
    for (size_t i = 0; i < w->found_count; ++i) {
        const found_t *f = &w->found[i];
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "device", f->device);
        tr_jb_kv_str(jb, "channel", f->channel);
        tr_jb_kv_str(jb, "name", f->name);
        tr_jb_kv_str(jb, "owner", f->owner);
        tr_jb_kv_int(jb, "count", f->count);
        tr_jb_kv_bool(jb, "locked", f->locked);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_str(jb, "note", w->note);
    tr_jb_kv_str(jb, "by", w->by);
    pthread_mutex_unlock(&w->mu);
}

static bool save(const gd_walkie_t *w) {
    tr_jb_t jb;
    gd_walkie_begin(&jb, NULL);
    tr_jb_kv_bool(&jb, "on", w->on);
    tr_jb_kv_str(&jb, "callsign", w->callsign);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    const bool ok = json && tr_settings_write_atomic_0600(w->path, json, len);
    free(json);
    return ok;
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* A device id of the body, or NULL. */
static const char *device_of(const tr_jv_t *body) {
    const tr_jv_t *v = tr_jv_get(body, "device");
    const char *id = tr_jv_str(v, "");
    char code[TR_NEARBY_CODE_LEN + 1];
    return tr_jv_is_str(v) && v->u.str.len == ID_LEN && tr_nearby_code(id, code) ? id : NULL;
}

static int talk(gd_walkie_t *w, bool on, char *err, size_t cap) {
    if (!on) {
        gd_walkie_talk_off(w);
        return 200;
    }
    if (w->role != OWNER && !(w->role == MEMBER && w->me)) return fail(409, "Not in a channel.", err, cap);
    if (w->button) return 200;
    w->note[0] = '\0';
    if (w->role == OWNER) {
        const gd_walkie_floor_t res = gd_walkie_room_ask_floor(&w->room, 1, gd_walkie_now_ms());
        if (res != GD_WALKIE_GRANTED) {
            gd_walkie_refused(w, res == GD_WALKIE_BUSY ? "busy" : "wait");
            return fail(409, res == GD_WALKIE_BUSY ? "Somebody else is speaking." : "Wait a moment.", err, cap);
        }
    }
    if (!gd_walkie_sound_record(w->sound, true)) {
        gd_walkie_room_release(&w->room, 1, gd_walkie_now_ms());
        return fail(503, "No microphone is available.", err, cap);
    }
    w->button = true;
    w->held_since = gd_walkie_now_ms();
    gd_walkie_tell(w);
    if (w->role == OWNER) {
        if (w->floor == w->me) gd_walkie_sound_tone(w->sound, GD_WALKIE_TONE_GO);
        (void)gd_walkie_sync_floor(w);
    } else {
        tr_jb_t jb;
        gd_walkie_begin(&jb, "talk");
        tr_jb_kv_bool(&jb, "on", true);
        (void)gd_walkie_finish(w->link, &jb);
    }
    return 200;
}

static int create(gd_walkie_t *w, const tr_jv_t *v, bool locked, char *err, size_t cap);

/* A live talk with a contact: a channel of its own, and every device of theirs in reach is asked. */
static int direct(gd_walkie_t *w, const char *contact, const char (*ids)[GD_CHAT_ID_LEN + 1], int count, char *err,
                  size_t cap) {
    if (count == -1) return fail(404, "This chat is no longer here.", err, cap);
    if (count == -2) return fail(409, "You blocked this device.", err, cap);
    if (w->role != IDLE) {
        return strcmp(w->direct, contact) == 0 ? 200 : fail(409, "You are already in a channel.", err, cap);
    }
    if (!count) return fail(409, "They are not in reach.", err, cap);
    char callsign[GD_WALKIE_CALLSIGN_CAP];
    gd_walkie_callsign_of(w, callsign);
    tr_jv_t name = {.type = TR_JV_STRING, .u.str = {.s = callsign, .len = strlen(callsign)}};
    int status = create(w, &name, false, err, cap);
    if (status != 200) return status;
    snprintf(w->direct, sizeof(w->direct), "%s", contact);
    bool asked = false;
    for (int i = 0; i < count; ++i) asked = gd_walkie_invite(w, ids[i], err, cap) == 200 || asked;
    if (!asked) {
        gd_walkie_leave(w, "");
        return 409;
    }
    err[0] = '\0'; /* one device was asked: that will do */
    return 200;
}

static int create(gd_walkie_t *w, const tr_jv_t *v, bool locked, char *err, size_t cap) {
    char name[GD_WALKIE_NAME_CAP] = "";
    const size_t points = tr_jv_is_str(v) ? gd_walkie_text(v->u.str.s, v->u.str.len, GD_WALKIE_NAME_MAX, name) : 0;
    if (!points || points > GD_WALKIE_NAME_MAX) return fail(400, "A channel name is 1 to 24 characters.", err, cap);
    unsigned char raw[8];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return fail(503, "The channel could not be opened.", err, cap);
    gd_walkie_leave(w, "");
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(w->id + 2 * i, 3, "%02x", raw[i]);
    memcpy(w->name, name, sizeof(name));
    gd_walkie_room_init(&w->room);
    w->me = gd_walkie_room_join(&w->room);
    gd_walkie_callsign_of(w, w->peers[0].callsign);
    w->locked = locked;
    gd_walkie_enter(w, OWNER);
    return 200;
}

static int join(gd_walkie_t *w, const tr_jv_t *body, char *err, size_t cap) {
    const char *device = device_of(body), *room = tr_jv_str(tr_jv_get(body, "channel"), "");
    if (!device || strlen(room) != 16 || strspn(room, "0123456789abcdef") != 16) {
        return fail(400, "Invalid request.", err, cap);
    }
    char mine[GD_WALKIE_CALLSIGN_CAP];
    tr_jb_t jb;
    gd_walkie_begin(&jb, NULL);
    tr_jb_kv_str(&jb, "op", "join");
    tr_jb_kv_str(&jb, "channel", room);
    tr_jb_kv_str(&jb, "callsign", gd_walkie_callsign_of(w, mine));
    gd_walkie_add_codecs(&jb, "codecs");
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    gd_walkie_leave(w, "");
    const bool ok = args && tr_nearby_channel_open(w->n, device, SERVICE, args, NULL, w->link_id, err, cap);
    free(args);
    if (!ok) return 409;
    memcpy(w->id, room, 17);
    for (size_t i = 0; i < w->found_count; ++i) {
        const found_t *f = &w->found[i];
        if (strcmp(f->device, device) != 0 || strcmp(f->channel, room) != 0) continue;
        memcpy(w->name, f->name, sizeof(w->name));
        memcpy(w->by, f->owner, sizeof(w->by));
        w->locked = f->locked;
    }
    gd_walkie_enter(w, JOINING);
    return 200;
}

/* With the lock held. */
static int run(gd_walkie_t *w, const char *what, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *on = tr_jv_get(body, "on");
    if (strcmp(what, "on") == 0) {
        if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, cap);
        const bool was = w->on;
        w->on = tr_jv_bool(on, false);
        if (!save(w)) {
            w->on = was;
            return fail(503, "This setting could not be saved.", err, cap);
        }
        return 200;
    }
    if (strcmp(what, "callsign") == 0) {
        const tr_jv_t *v = tr_jv_get(body, "name");
        char name[GD_WALKIE_CALLSIGN_CAP] = "", was[GD_WALKIE_CALLSIGN_CAP];
        const size_t points =
            tr_jv_is_str(v) ? gd_walkie_text(v->u.str.s, v->u.str.len, GD_WALKIE_CALLSIGN_MAX, name) : 0;
        if (!tr_jv_is_str(v) || points > GD_WALKIE_CALLSIGN_MAX || (v->u.str.len && !points)) {
            return fail(400, "A callsign is 1 to 16 characters.", err, cap);
        }
        memcpy(was, w->callsign, sizeof(was));
        memcpy(w->callsign, name, sizeof(name));
        if (!save(w)) {
            memcpy(w->callsign, was, sizeof(was));
            return fail(503, "This setting could not be saved.", err, cap);
        }
        if (w->role == OWNER) {
            gd_walkie_callsign_of(w, w->peers[0].callsign);
            gd_walkie_tell_members(w);
        }
        return 200;
    }
    if (strcmp(what, "create") == 0) {
        return create(w, tr_jv_get(body, "name"), tr_jv_bool(tr_jv_get(body, "locked"), false), err, cap);
    }
    if (strcmp(what, "lock") == 0) {
        if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, cap);
        if (w->role != OWNER || w->direct[0]) return fail(409, "Only who opened the channel can lock it.", err, cap);
        const bool locked = tr_jv_bool(on, false);
        if (locked == w->locked) return 200;
        w->locked = locked;
        for (int i = 1; i < MEMBERS; ++i) {
            if (w->peers[i].ch) gd_walkie_send_lock(w->peers[i].ch, locked);
        }
        return 200;
    }
    if (strcmp(what, "join") == 0) return join(w, body, err, cap);
    if (strcmp(what, "leave") == 0) {
        gd_walkie_leave(w, "");
        return 200;
    }
    if (strcmp(what, "talk") == 0) {
        if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, cap);
        return talk(w, tr_jv_bool(on, false), err, cap);
    }
    if (strcmp(what, "invite") == 0) {
        const char *device = device_of(body);
        if (!device) return fail(400, "Invalid request.", err, cap);
        w->note[0] = '\0';
        if (w->direct[0]) return fail(409, "This talk is between two.", err, cap);
        if (w->role == OWNER) {
            return gd_walkie_known(w, device) ? gd_walkie_invite(w, device, err, cap) : fail(404, "That device is not paired.", err, cap);
        }
        if (w->role != MEMBER) return fail(409, "Not in a channel.", err, cap);
        tr_jb_t jb;
        gd_walkie_begin(&jb, "invite");
        tr_jb_kv_str(&jb, "device", device);
        (void)gd_walkie_finish(w->link, &jb);
        return 200;
    }
    if (strcmp(what, "kick") == 0) {
        const int64_t n = tr_jv_i64(tr_jv_get(body, "member"), 0);
        if (w->role != OWNER) return fail(403, "Only the owner of the channel can do that.", err, cap);
        if (n < 2 || n > MEMBERS || !w->peers[n - 1].ch) return fail(404, "That member has left.", err, cap);
        memcpy(w->kicked[w->kicks++ % MEMBERS], tr_nearby_channel_device(w->peers[n - 1].ch), ID_LEN + 1);
        tr_jb_t jb;
        gd_walkie_begin(&jb, "kicked");
        (void)gd_walkie_finish(w->peers[n - 1].ch, &jb);
        tr_nearby_channel_close(w->peers[n - 1].ch, "ended");
        gd_walkie_drop(w, (int)n);
        return 200;
    }
    if (strcmp(what, "scan") == 0) {
        const uint64_t now = gd_walkie_now_ms();
        if (now >= w->look_until) w->next_look = now;
        w->look_until = now + LOOK_MS;
        pthread_cond_signal(&w->cond);
        return 200;
    }
    return fail(404, "Endpoint not implemented", err, cap);
}

int gd_walkie_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_walkie_t *w = self;
    (void)out;
    char ids[TR_NEARBY_DEVICES_MAX][GD_CHAT_ID_LEN + 1];
    const char *contact = tr_jv_str(tr_jv_get(body, "id"), "");
    int count = -1;
    const bool talk_to = strcmp(what, "direct") == 0;
    if (talk_to) { /* before the lock: it takes the chat's */
        if (strlen(contact) != GD_CHAT_ID_LEN || strspn(contact, "0123456789abcdef") != GD_CHAT_ID_LEN) {
            return fail(400, "Invalid request.", err, cap);
        }
        if (w->people.devices_of) count = w->people.devices_of(w->people.user, contact, ids);
    }
    pthread_mutex_lock(&w->mu);
    const int status = talk_to ? direct(w, contact, (const char (*)[GD_CHAT_ID_LEN + 1])ids, count, err, cap)
                               : run(w, what, body, err, cap);
    pthread_mutex_unlock(&w->mu);
    if (strcmp(what, "scan") != 0) gd_services_changed(w->services); /* a repeated look changes nothing */
    return status;
}

void gd_walkie_load(gd_walkie_t *w) {
    tr_jv_t *root = NULL;
    const tr_nearby_file_result_t res = tr_nearby_file_read(w->path, &root);
    if (res != TR_NEARBY_FILE_OK && res != TR_NEARBY_FILE_MISSING) {
        fprintf(stderr, "Walkie-talkie: %s could not be read\n", w->path);
    }
    w->on = tr_jv_bool(tr_jv_get(root, "on"), true); /* no choice made yet: tell */
    char callsign[GD_WALKIE_CALLSIGN_CAP];
    gd_walkie_text_of(tr_jv_get(root, "callsign"), GD_WALKIE_CALLSIGN_MAX, callsign);
    memcpy(w->callsign, callsign, sizeof(callsign));
    tr_json_free(root);
}
