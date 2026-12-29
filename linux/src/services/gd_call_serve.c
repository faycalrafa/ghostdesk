#include "gd_call_internal.h"

#include "nearby/tr_nearby_guard.h"
#include "nearby/tr_nearby_identity.h"
#include "nearby/tr_person.h"
#include "nearby/tr_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The service "call" as the engine sees it: who is let in, and what comes over a channel. */

#define SERVICE "call"

/* ---- the service ---- */

static bool hex16(const char *s) { return strlen(s) == 16 && strspn(s, "0123456789abcdef") == 16; }

/* The contact of who asks: the one the chat knows the device by, else the person of the card it
 * showed, else the device itself. `talk`: how it is answered. False when it is blocked. */
static bool contact_of(gd_call_t *c, const tr_nearby_service_ask_t *ask, char contact[TR_NEARBY_ID_LEN + 1],
                       gd_talk_t *talk) {
    char ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    contact[0] = '\0';
    *talk = c->people.talk_of ? c->people.talk_of(c->people.user, ask->id, contact) : GD_TALK_ASK;
    tr_card_t card;
    bool shown = tr_card_parse(tr_jv_get(ask->args, "person"), &card) && tr_card_names(&card, ask->id);
    if (!contact[0]) snprintf(contact, TR_NEARBY_ID_LEN + 1, "%s", shown ? card.id : ask->id);
    if (!c->people.devices_of) return true;
    if (c->people.devices_of(c->people.user, contact, ids) == -2) return false;
    return !shown || c->people.devices_of(c->people.user, card.id, ids) != -2;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_call_t *c = user;
    const char *mode = tr_jv_str(tr_jv_get(ask->args, "mode"), "");
    if (tr_jv_i64(tr_jv_get(ask->args, "v"), 0) != 1 || !hex16(tr_jv_str(tr_jv_get(ask->args, "call"), "")) ||
        (strcmp(mode, "call") != 0 && strcmp(mode, "screen") != 0)) {
        *reason = "invalid";
        return TR_NEARBY_TURN_AWAY;
    }
    if (strcmp(mode, "screen") == 0) {
        const tr_jv_t *wv = tr_jv_get(ask->args, "want");
        const char *want = wv ? tr_jv_str(wv, "") : "control";
        if (strcmp(want, "view") != 0 && strcmp(want, "control") != 0) {
            *reason = "invalid";
            return TR_NEARBY_TURN_AWAY;
        }
        if (c->other) c = c->other;
        char contact[TR_NEARBY_ID_LEN + 1];
        gd_talk_t talk;
        bool allowed = ask->relation == TR_NEARBY_OWN || contact_of(c, ask, contact, &talk);
        pthread_mutex_lock(&c->mu);
        bool busy = c->state != CALL_IDLE;
        pthread_mutex_unlock(&c->mu);
        if (ask->relation == TR_NEARBY_OWN) {
            if (!gd_call_can_ring()) *reason = "unavailable";
            else if (busy) *reason = "busy";
            else {
                *answer_args = strdup("{\"ring\":false}");
                return TR_NEARBY_LET_IN;
            }
            return TR_NEARBY_TURN_AWAY;
        }
        if (!allowed) *reason = "hidden";
        else if (ask->relation != TR_NEARBY_FRIEND && !(c->people.knows && c->people.knows(c->people.user, ask->id)))
            *reason = "unpaired";
        else if (!gd_call_can_ring()) *reason = "unavailable";
        else if (busy) *reason = "busy";
        else {
            *answer_args = strdup("{\"ring\":true}");
            return TR_NEARBY_LET_IN;
        }
        return TR_NEARBY_TURN_AWAY;
    }
    char contact[TR_NEARBY_ID_LEN + 1];
    gd_talk_t talk;
    bool allowed = contact_of(c, ask, contact, &talk);
    pthread_mutex_lock(&c->mu);
    bool busy = c->state != CALL_IDLE;
    pthread_mutex_unlock(&c->mu);
    if (ask->relation == TR_NEARBY_OWN) *reason = "invalid";
    else if (!allowed) *reason = "hidden";
    else if (ask->relation != TR_NEARBY_FRIEND && !(c->people.knows && c->people.knows(c->people.user, ask->id)))
        *reason = "unpaired";
    else if (talk == GD_TALK_OFF) *reason = "off";
    else if (!gd_call_can_ring()) *reason = "unavailable";
    else if (busy) *reason = "busy";
    else {
        *answer_args = strdup("{\"ring\":true}");
        return TR_NEARBY_LET_IN;
    }
    return TR_NEARBY_TURN_AWAY;
}

/* The leg of a call made here that this channel belongs to, or NULL. */
static call_leg_t *leg_of(gd_call_t *c, const tr_nearby_channel_t *ch) {
    if (c->state != CALL_RINGING_OUT || tr_nearby_channel_incoming(ch) ||
        (uintptr_t)tr_nearby_channel_tag(ch) != c->generation) {
        return NULL;
    }
    for (size_t i = 0; i < c->leg_count; ++i) {
        if (strcmp(c->legs[i].device, tr_nearby_channel_device(ch)) == 0) return &c->legs[i];
    }
    return NULL;
}

/* The session owning `ch`, live first; never holds both locks at once. */
static gd_call_t *session_of(gd_call_t *c, const tr_nearby_channel_t *ch) {
    gd_call_t *pair[2] = {c->other, c};
    for (int i = 0; i < 2; ++i) {
        if (!pair[i]) continue;
        pthread_mutex_lock(&pair[i]->mu);
        bool yes = pair[i]->ch == ch || leg_of(pair[i], ch) != NULL;
        pthread_mutex_unlock(&pair[i]->mu);
        if (yes) return pair[i];
    }
    return NULL;
}

static bool over_reach(gd_call_t *c, const char *device) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, device) == 0) return list[i].via_reach;
    }
    return false;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_call_t *c = user;
    (void)answer_args;
    const char *device = tr_nearby_channel_device(ch);
    if (!tr_nearby_channel_incoming(ch)) {
        c = session_of(c, ch);
        if (!c) {
            tr_nearby_channel_close(ch, "ended");
            return;
        }
        pthread_mutex_lock(&c->mu);
        call_leg_t *leg = leg_of(c, ch);
        if (leg) leg->ch = tr_nearby_channel_ref(ch);
        else tr_nearby_channel_close(ch, c->state == CALL_OPEN ? "taken" : "ended");
        pthread_mutex_unlock(&c->mu);
        return;
    }
    if (strcmp(tr_jv_str(tr_jv_get(ask->args, "mode"), ""), "screen") == 0 && c->other) c = c->other;
    char contact[TR_NEARBY_ID_LEN + 1], name[64] = "";
    gd_talk_t talk;
    (void)contact_of(c, ask, contact, &talk);
    if (c->people.name_of) c->people.name_of(c->people.user, contact, name);
    if (!name[0]) snprintf(name, sizeof(name), "%s", ask->user[0] ? ask->user : ask->name);
    pthread_mutex_lock(&c->mu);
    bool ok = c->state == CALL_IDLE;
    if (ok) {
        gd_call_reset_locked(c);
        snprintf(c->id, sizeof(c->id), "%s", tr_jv_str(tr_jv_get(ask->args, "call"), ""));
        memcpy(c->contact, contact, sizeof(c->contact));
        memcpy(c->name, name, sizeof(c->name));
        snprintf(c->device, sizeof(c->device), "%s", device);
        c->incoming = true;
        c->screen = c->live && ask->relation == TR_NEARBY_OWN;
        c->view_only = c->live && strcmp(tr_jv_str(tr_jv_get(ask->args, "want"), "control"), "view") == 0;
        c->ch = tr_nearby_channel_ref(ch);
        c->ch_reach = tr_nearby_key_is_reach(ask->addr);
        c->state = CALL_RINGING_IN;
        gd_call_started_locked(c);
    } else {
        tr_nearby_channel_close(ch, "busy");
    }
    pthread_mutex_unlock(&c->mu);
    if (ok) {
        gd_call_ring(c);
        gd_services_changed(c->services);
    }
}

static void take_signal(gd_call_t *c, const char *type, const tr_jv_t *m) {
    if (strcmp(type, "sdp") == 0) {
        const tr_jv_t *sdp = tr_jv_get(m, "sdp");
        const char *word = tr_jv_str(tr_jv_get(m, "type"), "");
        if (tr_jv_is_str(sdp) && sdp->u.str.len <= CALL_SDP_MAX &&
            (strcmp(word, "offer") == 0 || strcmp(word, "answer") == 0)) {
            gd_call_signal_locked(c, false, sdp->u.str.s, word, 0);
        }
    } else {
        const tr_jv_t *ice = tr_jv_get(m, "c"), *mid = tr_jv_get(m, "mid");
        int64_t line = tr_jv_i64(tr_jv_get(m, "line"), -1);
        if (tr_jv_is_str(ice) && ice->u.str.len <= CALL_ICE_MAX && tr_jv_is_str(mid) &&
            mid->u.str.len <= CALL_MID_MAX && line >= 0 && line <= 255) {
            gd_call_signal_locked(c, true, ice->u.str.s, mid->u.str.s, (int)line);
        }
    }
}

static void take_media(gd_call_t *c, const tr_jv_t *m) {
    int64_t w = tr_jv_i64(tr_jv_get(m, "w"), 0), h = tr_jv_i64(tr_jv_get(m, "h"), 0);
    bool window = strcmp(tr_jv_str(tr_jv_get(m, "what"), "screen"), "window") == 0;
    c->theirs = (call_media_t){.mic = tr_jv_bool(tr_jv_get(m, "mic"), false),
                               .cam = tr_jv_bool(tr_jv_get(m, "cam"), false),
                               .screen = tr_jv_bool(tr_jv_get(m, "screen"), false),
                               .window = window,
                               .w = w > 0 && w <= 32768 ? (int)w : 0,
                               .h = h > 0 && h <= 32768 ? (int)h : 0};
    if (!c->theirs.screen) c->got = false;
}

/* "ask", "say" and "stop": the questions about the screens and about control. False for anything else. */
static bool take_question(gd_call_t *c, const char *type, const tr_jv_t *m) {
    const char *what = tr_jv_str(tr_jv_get(m, "what"), "");
    bool control = strcmp(what, "control") == 0;
    if (!control && strcmp(what, "screen") != 0) return false;
    if (strcmp(type, "ask") == 0) {
        if (control && c->window) {
            gd_call_send_what_locked(c->ch, "say", "control", 0);
            return false;
        }
        snprintf(c->ask, sizeof(c->ask), "%s", what);
        c->ask_until = gd_call_now_ms() + CALL_ASK_MS;
    } else if (strcmp(type, "say") == 0 && strcmp(c->asked, what) == 0) {
        bool yes = tr_jv_bool(tr_jv_get(m, "yes"), false);
        c->asked[0] = '\0';
        if (!yes) c->refused++;
        else if (control) c->got = true;
    } else if (strcmp(type, "stop") == 0) {
        c->given = false;
        if (control) c->got = false;
        else c->stops++;
    } else {
        return false;
    }
    return true;
}

/* One device took it: the others are told. */
static void chosen_locked(gd_call_t *c, call_leg_t *leg, bool reach) {
    c->ch = leg->ch;
    leg->ch = NULL;
    c->ch_reach = reach;
    memcpy(c->device, leg->device, sizeof(c->device));
    for (size_t i = 0; i < c->leg_count; ++i) {
        if (!c->legs[i].ch) continue;
        tr_nearby_channel_close(c->legs[i].ch, "taken");
        tr_nearby_channel_unref(c->legs[i].ch);
        c->legs[i].ch = NULL;
    }
    c->leg_count = 0;
    gd_call_open_locked(c);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_call_t *c = session_of(user, ch);
    if (!c || kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *m = tr_json_parse((const char *)data, len);
    const char *type = tr_jv_str(tr_jv_get(m, "t"), "");
    bool take = strcmp(type, "take") == 0;
    bool reach = take && over_reach(c, tr_nearby_channel_device(ch)); /* before the lock */
    call_after_t after = {0};
    pthread_mutex_lock(&c->mu);
    call_leg_t *leg = leg_of(c, ch);
    if (leg && take && leg->ch) {
        chosen_locked(c, leg, reach);
        after.changed = true;
    } else if (leg && strcmp(type, "no") == 0) {
        gd_call_end_locked(c, "declined", &after);
    } else if (ch == c->ch && c->state == CALL_OPEN) {
        after.changed = true;
        if (strcmp(type, "sdp") == 0 || strcmp(type, "ice") == 0) take_signal(c, type, m);
        else if (strcmp(type, "media") == 0) take_media(c, m);
        else after.changed = take_question(c, type, m);
    }
    pthread_mutex_unlock(&c->mu);
    tr_json_free(m);
    gd_call_after(c, &after);
}

/* The more telling of two reasons why a device did not ring. */
static const char *telling(const char *a, const char *b) {
    static const char *const order[] = {"busy", "off", "timeout", "hidden", "unpaired", "old"};
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        if (strcmp(a, order[i]) == 0 || strcmp(b, order[i]) == 0) return order[i];
    }
    return b[0] ? b : a;
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_call_t *c = session_of(user, ch);
    if (!c) return;
    call_after_t after = {0};
    pthread_mutex_lock(&c->mu);
    call_leg_t *leg = leg_of(c, ch);
    if (c->ch == ch) {
        gd_call_end_locked(c, reason, &after);
    } else if (leg && !leg->done) {
        leg->done = true;
        if (leg->ch) tr_nearby_channel_unref(leg->ch);
        leg->ch = NULL;
        /* An app without calls does not know the service. */
        bool unknown = strcmp(reason, "invalid") == 0 || (!c->live && strcmp(reason, "unavailable") == 0);
        const char *why = unknown ? "old" : reason;
        char best[16];
        snprintf(best, sizeof(best), "%s", c->why[0] ? telling(c->why, why) : why);
        memcpy(c->why, best, sizeof(c->why)); /* of the devices so far */
        size_t left = 0;
        for (size_t i = 0; i < c->leg_count; ++i) left += !c->legs[i].done;
        if (strcmp(why, "declined") == 0 || !left) {
            gd_call_end_locked(c, strcmp(why, "declined") == 0 ? "declined" : best, &after);
        }
    }
    pthread_mutex_unlock(&c->mu);
    gd_call_after(c, &after);
}

static void on_datagram(void *user, const char *from, const uint8_t *data, size_t len) {
    gd_call_t *c = user, *pair[2] = {c, c->other};
    for (int i = 0; i < 2; ++i) {
        if (!pair[i]) continue;
        pthread_mutex_lock(&pair[i]->mu);
        if (pair[i]->bridge && strcmp(from, pair[i]->device) == 0) {
            gd_call_bridge_give(pair[i]->bridge, data, len);
        }
        pthread_mutex_unlock(&pair[i]->mu);
    }
}

void gd_call_serve(gd_call_t *c) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = c,
                                         .fast_only = true};
    if (!tr_nearby_service_add(c->n, &service)) fprintf(stderr, "Call: the service could not be added\n");
    tr_reach_dgram_listen(c->n, on_datagram, c);
}
