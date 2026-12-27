#include "gd_walkie_internal.h"

#include "gd_tick.h"
#include "tr_settings.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- the service ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_walkie_t *w = user;
    const char *op = tr_jv_str(tr_jv_get(ask->args, "op"), "");
    const bool status = strcmp(op, "status") == 0, join = strcmp(op, "join") == 0;
    /* A live talk from a chat: the contact answers for itself, the switch does not matter. */
    char contact[GD_CHAT_ID_LEN + 1] = "";
    gd_talk_t talk = GD_TALK_ASK;
    if (strcmp(op, "invite") == 0 && w->people.talk_of && tr_jv_bool(tr_jv_get(ask->args, "direct"), false)) {
        talk = w->people.talk_of(w->people.user, ask->id, contact);
    }
    const bool direct = contact[0] != '\0';
    /* Any device of a known person may ask for a live talk (K7), not only the one that is a friend. */
    const bool stranger = ask->relation == TR_NEARBY_STRANGER &&
                          !(direct && w->people.knows && w->people.knows(w->people.user, ask->id));
    char mine[GD_WALKIE_CALLSIGN_CAP];
    tr_jb_t jb;
    gd_walkie_begin(&jb, NULL);
    pthread_mutex_lock(&w->mu);
    if (stranger) *reason = "unpaired";
    else if (direct ? talk == GD_TALK_OFF : !w->on) *reason = "off";
    else if (direct && w->role != IDLE) *reason = "busy";
    else if (!status && !join && strcmp(op, "invite") != 0) *reason = "invalid";
    else if (join && (w->role != OWNER || w->direct[0] || strcmp(tr_jv_str(tr_jv_get(ask->args, "channel"), ""), w->id) != 0))
        *reason = "ended";
    else if (join && gd_walkie_room_count(&w->room) >= MEMBERS) *reason = "full";
    else if (ask->via_bluetooth && (join || strcmp(op, "invite") == 0) &&
             (!gd_voice_available() || !gd_walkie_has_opus(tr_jv_get(ask->args, "codecs")) ||
              (join && !w->opus))) {
        *reason = "slow";
    }
    tr_jb_kv_str(&jb, "callsign", gd_walkie_callsign_of(w, mine));
    if (join) tr_jb_kv_str(&jb, "name", w->name);
    if (!status) gd_walkie_add_codecs(&jb, "codecs");
    if (status) {
        tr_jb_kv_arr_begin(&jb, "channels");
        if (w->role == OWNER && !w->direct[0]) {
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "id", w->id);
            tr_jb_kv_str(&jb, "name", w->name);
            tr_jb_kv_str(&jb, "owner", mine);
            tr_jb_kv_int(&jb, "count", gd_walkie_room_count(&w->room));
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
    }
    pthread_mutex_unlock(&w->mu);
    tr_jb_obj_end(&jb);
    free(*answer_args);
    *answer_args = tr_jb_take(&jb, NULL);
    if (*reason) return TR_NEARBY_TURN_AWAY;
    return status || join || (direct && talk == GD_TALK_ON) ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}

/* A device that asked here. Returns why the channel ends at once, or NULL. */
static const char *admit(gd_walkie_t *w, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                         const char *contact) {
    const char *op = tr_jv_str(tr_jv_get(ask->args, "op"), "");
    const char *room = tr_jv_str(tr_jv_get(ask->args, "channel"), "");
    char callsign[GD_WALKIE_CALLSIGN_CAP];
    gd_walkie_text_of(tr_jv_get(ask->args, "callsign"), GD_WALKIE_CALLSIGN_MAX, callsign);
    if (strcmp(op, "status") == 0) return "ended";
    if (!w->on && !contact[0]) return "off";
    if (strcmp(op, "join") == 0) {
        if (w->role != OWNER || w->direct[0] || strcmp(room, w->id) != 0) return "ended";
        const bool has_opus = gd_walkie_has_opus(tr_jv_get(ask->args, "codecs"));
        if (tr_nearby_channel_via_bluetooth(ch) && (!gd_voice_available() || !has_opus || !w->opus)) return "slow";
        return gd_walkie_take(w, ch, callsign, ask->name, has_opus);
    }
    if (tr_nearby_channel_via_bluetooth(ch) &&
        (!gd_voice_available() || !gd_walkie_has_opus(tr_jv_get(ask->args, "codecs")))) {
        return "slow";
    }
    char name[GD_WALKIE_NAME_CAP];
    gd_walkie_text_of(tr_jv_get(ask->args, "name"), GD_WALKIE_NAME_MAX, name);
    if (strlen(room) != 16 || !name[0]) return "invalid";
    if (contact[0] && w->role != IDLE) return "busy";
    gd_walkie_leave(w, "");
    memcpy(w->direct, contact, sizeof(w->direct));
    w->link = tr_nearby_channel_ref(ch);
    memcpy(w->id, room, 17);
    memcpy(w->name, name, sizeof(name));
    gd_walkie_enter(w, MEMBER);
    return NULL;
}

/* A channel asked for here was accepted. */
static const char *accepted(gd_walkie_t *w, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                            const tr_jv_t *args) {
    if (w->role == JOINING && strcmp(w->link_id, tr_nearby_channel_id(ch)) == 0) {
        if (tr_nearby_channel_via_bluetooth(ch) &&
            (!gd_voice_available() || !gd_walkie_has_opus(tr_jv_get(args, "codecs")))) {
            return "slow";
        }
        w->link = tr_nearby_channel_ref(ch);
        w->role = MEMBER;
        char name[GD_WALKIE_NAME_CAP];
        gd_walkie_text_of(tr_jv_get(args, "name"), GD_WALKIE_NAME_MAX, name);
        if (name[0]) memcpy(w->name, name, sizeof(name));
        return NULL;
    }
    pending_t *p = gd_walkie_pending_of(w, tr_nearby_channel_id(ch));
    if (!p) return "ended";
    p->answered = true;
    if (!p->room[0]) {
        gd_walkie_found(w, ask->id, args);
        return "ended";
    }
    if (w->role != OWNER || strcmp(p->room, w->id) != 0) return "ended";
    memset(p, 0, sizeof(*p)); /* a member now, no longer an invitation that waits */
    char callsign[GD_WALKIE_CALLSIGN_CAP];
    gd_walkie_text_of(tr_jv_get(args, "callsign"), GD_WALKIE_CALLSIGN_MAX, callsign);
    const bool has_opus = gd_walkie_has_opus(tr_jv_get(args, "codecs"));
    if (tr_nearby_channel_via_bluetooth(ch) && (!gd_voice_available() || !has_opus || !w->opus)) return "slow";
    if (w->direct[0] && gd_walkie_room_count(&w->room) > 1) return "ended"; /* another device was first */
    const char *why = gd_walkie_take(w, ch, callsign, ask->name, has_opus);
    for (size_t i = 0; !why && w->direct[0] && i < PENDING_MAX; ++i) { /* the other invitations end */
        if (strcmp(w->pending[i].room, w->id) == 0) memset(&w->pending[i], 0, sizeof(w->pending[i]));
    }
    return why;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_walkie_t *w = user;
    char contact[GD_CHAT_ID_LEN + 1] = "";
    if (tr_nearby_channel_incoming(ch) && w->people.talk_of && tr_jv_bool(tr_jv_get(ask->args, "direct"), false) &&
        strcmp(tr_jv_str(tr_jv_get(ask->args, "op"), ""), "invite") == 0) {
        (void)w->people.talk_of(w->people.user, ask->id, contact); /* before the lock: it takes the chat's */
    }
    pthread_mutex_lock(&w->mu);
    const char *why =
        tr_nearby_channel_incoming(ch) ? admit(w, ch, ask, contact) : accepted(w, ch, ask, answer_args);
    pthread_mutex_unlock(&w->mu);
    if (why) tr_nearby_channel_close(ch, why);
    gd_services_changed(w->services);
}

static void sound_to_all(gd_walkie_t *w, int from, uint8_t kind, const uint8_t *data, size_t len) {
    for (int i = 1; i < MEMBERS; ++i) {
        tr_nearby_channel_t *ch = w->peers[i].ch;
        if (ch && i + 1 != from && (kind != VOICE || w->peers[i].opus) &&
            (kind != SOUND || !tr_nearby_channel_via_bluetooth(ch))) {
            (void)tr_nearby_channel_send(ch, kind, data, len, true);
        }
    }
}

static bool is_sound(uint8_t kind, size_t len) {
    return kind == SOUND ? len == PACKET : kind == VOICE && len > 2 && len <= 2 + GD_VOICE_MAX;
}

/* What cannot be decoded is dropped: the jitter buffer fills the gap. */
static void play(gd_walkie_t *w, uint8_t kind, const uint8_t *data, size_t len) {
    int16_t block[GD_WALKIE_FRAMES];
    if (kind == VOICE) {
        if (!gd_voice_decode(w->dec, data + 2, len - 2, block)) return;
    } else {
        for (size_t i = 0; i < GD_WALKIE_FRAMES; ++i) block[i] = (int16_t)(data[2 + 2 * i] | data[3 + 2 * i] << 8);
    }
    gd_walkie_sound_hear(w->sound, (uint16_t)(data[0] << 8 | data[1]), block, gd_walkie_now_ms());
}

/* The owner, from member `n`. Returns whether the state changed. */
static bool from_member(gd_walkie_t *w, int n, uint8_t kind, const uint8_t *data, size_t len, const tr_jv_t *root) {
    tr_nearby_channel_t *ch = w->peers[n - 1].ch;
    if (kind == SOUND || kind == VOICE) {
        if (kind == SOUND && tr_nearby_channel_via_bluetooth(ch)) return false;
        if (is_sound(kind, len) && gd_walkie_room_sound(&w->room, n, gd_walkie_now_ms())) {
            sound_to_all(w, n, kind, data, len);
            play(w, kind, data, len);
        }
        return gd_walkie_sync_floor(w);
    }
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    if (strcmp(t, "talk") == 0 && tr_jv_is_bool(tr_jv_get(root, "on"))) {
        if (!tr_jv_bool(tr_jv_get(root, "on"), false)) {
            gd_walkie_room_release(&w->room, n, gd_walkie_now_ms());
            return gd_walkie_sync_floor(w);
        }
        const gd_walkie_floor_t res = gd_walkie_room_ask_floor(&w->room, n, gd_walkie_now_ms());
        if (res == GD_WALKIE_BUSY || res == GD_WALKIE_WAIT) gd_walkie_send_denied(ch, res == GD_WALKIE_BUSY ? "busy" : "wait");
        return gd_walkie_sync_floor(w);
    }
    if (strcmp(t, "codecs") == 0 && tr_jv_get(root, "list")) {
        const bool has_opus = gd_walkie_has_opus(tr_jv_get(root, "list"));
        if (!has_opus && tr_nearby_channel_via_bluetooth(ch)) {
            tr_nearby_channel_close(ch, "slow");
            return false;
        }
        w->peers[n - 1].opus = has_opus;
        gd_walkie_sync_codec(w);
        return false;
    }
    if (strcmp(t, "invite") == 0 && !w->direct[0]) {
        const tr_jv_t *v = tr_jv_get(root, "device");
        const char *device = tr_jv_str(v, "");
        char err[96];
        if (tr_jv_is_str(v) && v->u.str.len == ID_LEN && gd_walkie_known(w, device)) {
            (void)gd_walkie_invite(w, device, err, sizeof(err));
        } else {
            gd_walkie_send_denied(ch, "unpaired");
        }
    }
    return false;
}

/* A member, from the owner. */
static bool from_owner(gd_walkie_t *w, uint8_t kind, const uint8_t *data, size_t len, const tr_jv_t *root) {
    if (kind == SOUND || kind == VOICE) {
        if (kind == SOUND && w->link && tr_nearby_channel_via_bluetooth(w->link)) return false;
        if (is_sound(kind, len) && w->floor && w->floor != w->me) play(w, kind, data, len);
        return false;
    }
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    if (strcmp(t, "members") == 0) {
        const tr_jv_t *list = tr_jv_get(root, "list");
        memset(w->peers, 0, sizeof(w->peers));
        w->me = 0;
        for (size_t i = 0; i < tr_jv_len(list) && i < MEMBERS; ++i) {
            const tr_jv_t *m = tr_jv_at(list, i);
            const int64_t n = tr_jv_i64(tr_jv_get(m, "n"), 0);
            if (n < 1 || n > MEMBERS) continue;
            gd_walkie_text_of(tr_jv_get(m, "callsign"), GD_WALKIE_CALLSIGN_MAX, w->peers[n - 1].callsign);
            if (tr_jv_bool(tr_jv_get(m, "you"), false)) w->me = (int)n;
        }
    } else if (strcmp(t, "codec") == 0) {
        w->opus = strcmp(tr_jv_str(tr_jv_get(root, "name"), ""), "opus") == 0;
        if (!w->opus && w->link && tr_nearby_channel_via_bluetooth(w->link)) {
            gd_walkie_leave(w, "slow");
            return true;
        }
        return false;
    } else if (strcmp(t, "floor") == 0) {
        const int64_t n = tr_jv_i64(tr_jv_get(root, "n"), -1);
        if (n < 0 || n > MEMBERS) return false;
        gd_walkie_set_floor(w, (int)n);
    } else if (strcmp(t, "denied") == 0) {
        const char *why = tr_jv_str(tr_jv_get(root, "why"), "");
        if (strcmp(why, "busy") == 0 || strcmp(why, "wait") == 0) gd_walkie_refused(w, why);
        else if (strcmp(why, "unpaired") == 0) snprintf(w->note, sizeof(w->note), "%s", why);
        else return false;
    } else if (strcmp(t, "kicked") == 0) {
        gd_walkie_leave(w, "kicked");
    } else {
        return false;
    }
    return true;
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_walkie_t *w = user;
    if (kind != SOUND && kind != VOICE && kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    bool changed = false;
    pthread_mutex_lock(&w->mu);
    const int n = w->role == OWNER ? gd_walkie_number_of(w, ch) : 0;
    if (n) changed = from_member(w, n, kind, data, len, root);
    else if (ch == w->link) changed = from_owner(w, kind, data, len, root);
    pthread_mutex_unlock(&w->mu);
    tr_json_free(root);
    if (changed) gd_services_changed(w->services);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_walkie_t *w = user;
    pthread_mutex_lock(&w->mu);
    const int n = w->role == OWNER ? gd_walkie_number_of(w, ch) : 0;
    pending_t *p = gd_walkie_pending_of(w, tr_nearby_channel_id(ch));
    if (n) {
        gd_walkie_drop(w, n);
    } else if (ch == w->link || (w->role == JOINING && strcmp(w->link_id, tr_nearby_channel_id(ch)) == 0)) {
        gd_walkie_leave(w, reason);
    }
    if (p) {
        if (!p->answered && !p->room[0]) (void)gd_walkie_forget_found(w, p->device);
        else if (!p->answered) snprintf(w->note, sizeof(w->note), "%s", reason);
        memset(p, 0, sizeof(*p));
    }
    gd_walkie_direct_over(w, reason);
    pthread_mutex_unlock(&w->mu);
    gd_services_changed(w->services);
}

/* ---- the clock ---- */

/* What was recorded goes out only while the floor is ours. */
static void send_recorded(gd_walkie_t *w) {
    int16_t block[GD_WALKIE_FRAMES];
    uint8_t data[PACKET];
    while (gd_walkie_sound_captured(w->sound, block)) {
        if (!w->button || !w->me || w->floor != w->me) continue;
        data[0] = (uint8_t)(w->seq >> 8);
        data[1] = (uint8_t)w->seq++;
        uint8_t kind = SOUND;
        size_t len = PACKET;
        if (w->opus) { /* a block that does not encode goes out as PCM */
            if (!w->enc) w->enc = gd_voice_encoder_new();
            const int n = gd_voice_encode(w->enc, block, data + 2, GD_VOICE_MAX);
            if (n) {
                kind = VOICE;
                len = 2 + (size_t)n;
            }
        }
        for (size_t i = 0; kind == SOUND && i < GD_WALKIE_FRAMES; ++i) {
            data[2 + 2 * i] = (uint8_t)block[i];
            data[3 + 2 * i] = (uint8_t)((uint16_t)block[i] >> 8);
        }
        if (w->role == OWNER && gd_walkie_room_sound(&w->room, 1, gd_walkie_now_ms())) {
            sound_to_all(w, 1, kind, data, len);
        } else if (w->link && (kind != SOUND || !tr_nearby_channel_via_bluetooth(w->link))) {
            (void)tr_nearby_channel_send(w->link, kind, data, len, true);
        }
    }
}

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

static void *tick_main(void *arg) {
    gd_walkie_t *w = arg;
    uint64_t level_at = 0, next = now_us();
    pthread_mutex_lock(&w->mu);
    while (!w->stopping) {
        uint64_t now = gd_walkie_now_ms();
        if (w->role == IDLE && now >= w->look_until) {
            w->queued = 0;
            pthread_cond_wait(&w->cond, &w->mu);
            next = now_us();
            continue;
        }
        bool changed = now < w->look_until && gd_walkie_look(w, now);
        gd_walkie_codec_tick(w);
        send_recorded(w);
        if (w->role == OWNER) {
            (void)gd_walkie_room_tick(&w->room, gd_walkie_now_ms()); /* not before what was just heard */
            changed = gd_walkie_sync_floor(w) || changed;
        }
        /* Whatever the owner says, the microphone does not stay open longer than a talk. */
        if (w->button && now - w->held_since >= GD_WALKIE_TALK_MS) {
            gd_walkie_talk_off(w);
            changed = true;
        }
        gd_walkie_sound_play(w->sound, now);
        if (w->floor && now - level_at >= LEVEL_MS) {
            level_at = now;
            changed = true;
        }
        pthread_mutex_unlock(&w->mu);
        if (changed) gd_services_changed(w->services);
        next = gd_tick_next(next, now_us());
        const struct timespec at = {.tv_sec = (time_t)(next / 1000000), .tv_nsec = (long)(next % 1000000) * 1000};
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL) == EINTR) {}
        pthread_mutex_lock(&w->mu);
    }
    pthread_mutex_unlock(&w->mu);
    return NULL;
}

/* ---- life ---- */

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_walkie_t *w = self;
    pthread_mutex_lock(&w->mu);
    w->stopping = true;
    pthread_cond_signal(&w->cond);
    pthread_mutex_unlock(&w->mu);
    pthread_join(w->thread, NULL);
    gd_walkie_leave(w, "");
    gd_walkie_sound_free(w->sound);
    pthread_cond_destroy(&w->cond);
    pthread_mutex_destroy(&w->mu);
    free(w);
}

gd_walkie_t *gd_walkie_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_walkie_t *w = calloc(1, sizeof(*w));
    char config[PATH_MAX - 32];
    if (!w || !tr_settings_config_dir(config, sizeof(config)) || !(w->sound = gd_walkie_sound_new())) {
        free(w);
        return NULL;
    }
    (void)mkdir(config, 0700);
    snprintf(w->path, sizeof(w->path), "%s/walkie.json", config);
    w->services = s;
    w->n = gd_services_nearby(s);
    w->trust = trust;
    pthread_mutex_init(&w->mu, NULL);
    pthread_cond_init(&w->cond, NULL);
    gd_walkie_load(w);
    if (pthread_create(&w->thread, NULL, tick_main, w) != 0) {
        gd_walkie_sound_free(w->sound);
        pthread_cond_destroy(&w->cond);
        pthread_mutex_destroy(&w->mu);
        free(w);
        return NULL;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_walkie_state, .action = gd_walkie_action, .stop = stop};
    if (!gd_services_add(s, &ops, w)) {
        stop(w);
        return NULL;
    }
    return w;
}

void gd_walkie_people(gd_walkie_t *w, gd_walkie_people_t people) {
    pthread_mutex_lock(&w->mu);
    w->people = people;
    pthread_mutex_unlock(&w->mu);
}

void gd_walkie_serve(gd_walkie_t *w) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = w};
    if (!tr_nearby_service_add(w->n, &service)) fprintf(stderr, "Walkie-talkie: the service could not be added\n");
}
