#include "gd_call_internal.h"

#include "nearby/tr_person.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the hub page sees of the call and what it does, and the notification of a ringing one. */

#pragma weak tr_nearby_notify_prompts

void gd_call_ring(gd_call_t *c) {
    if (!tr_nearby_notify_prompts || !c->notify) return;
    tr_nearby_prompt_t p = {.service = "call", .relation = TR_NEARBY_FRIEND};
    pthread_mutex_lock(&c->mu);
    bool ringing = c->state == CALL_RINGING_IN;
    if (ringing) {
        memcpy(p.id, c->id, sizeof(p.id));
        memcpy(p.peer_id, c->device, sizeof(p.peer_id));
        memcpy(p.name, c->name, sizeof(p.name));
    }
    pthread_mutex_unlock(&c->mu);
    tr_nearby_notify_prompts(c->notify, &p, ringing ? 1 : 0);
}

static void media_json(tr_jb_t *jb, const char *key, const call_media_t *m) {
    tr_jb_kv_obj_begin(jb, key);
    tr_jb_kv_bool(jb, "mic", m->mic);
    tr_jb_kv_bool(jb, "cam", m->cam);
    tr_jb_kv_bool(jb, "screen", m->screen);
    tr_jb_kv_int(jb, "w", m->w);
    tr_jb_kv_int(jb, "h", m->h);
    tr_jb_obj_end(jb);
}

static void signal_json(tr_jb_t *jb, const call_signal_t *s) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_uint(jb, "n", s->n);
    tr_jb_kv_str(jb, "type", s->ice ? "ice" : "sdp");
    tr_jb_kv_obj_begin(jb, s->ice ? "ice" : "sdp");
    if (s->ice) {
        tr_jb_kv_str(jb, "c", s->text);
        tr_jb_kv_str(jb, "mid", s->word);
        tr_jb_kv_int(jb, "line", s->line);
    } else {
        tr_jb_kv_str(jb, "type", s->word);
        tr_jb_kv_str(jb, "sdp", s->text);
    }
    tr_jb_obj_end(jb);
    tr_jb_obj_end(jb);
}

void gd_call_state(void *self, tr_jb_t *jb) {
    static const char *const states[] = {"idle", "ringing_out", "ringing_in", "open"};
    gd_call_t *c = self;
    pthread_mutex_lock(&c->mu);
    tr_jb_kv_str(jb, "state", states[c->state]);
    tr_jb_kv_str(jb, "id", c->id);
    tr_jb_kv_str(jb, "mode", "call");
    tr_jb_kv_str(jb, "contact", c->contact);
    tr_jb_kv_str(jb, "name", c->name);
    tr_jb_kv_str(jb, "device", c->device);
    tr_jb_kv_bool(jb, "incoming", c->incoming);
    tr_jb_kv_int(jb, "since", c->since);
    media_json(jb, "media", &c->mine);
    media_json(jb, "theirs", &c->theirs);
    tr_jb_kv_str(jb, "why", c->state == CALL_IDLE ? c->why : "");
    tr_jb_kv_arr_begin(jb, "ice"); /* the servers for the page; none without the Internet */
    tr_jb_arr_end(jb);
    tr_jb_kv_uint(jb, "seq", c->seq);
    tr_jb_kv_arr_begin(jb, "signals");
    for (uint64_t i = 0; i < CALL_SIGNALS_MAX; ++i) {
        const call_signal_t *s = &c->signals[(c->seq + i) % CALL_SIGNALS_MAX]; /* oldest first */
        if (s->n) signal_json(jb, s);
    }
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&c->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* The devices of the contact in reach, and what to call them. -1: no such contact, -2: blocked. */
static int find(gd_call_t *c, const char *contact, char (*ids)[TR_NEARBY_ID_LEN + 1], char name[64]) {
    int count = c->people.devices_of ? c->people.devices_of(c->people.user, contact, ids) : -1;
    if (count >= 0 && c->people.name_of) c->people.name_of(c->people.user, contact, name);
    if (count == -2) return count;
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t n = tr_nearby_devices(c->n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < n; ++i) {
        if (count == -1 && !list[i].paired && strcmp(list[i].id, contact) == 0) { /* not written to yet */
            memcpy(ids[0], list[i].id, sizeof(ids[0]));
            count = 1;
        }
        if (count > 0 && !name[0] && strcmp(list[i].id, ids[0]) == 0) snprintf(name, 64, "%s", list[i].name);
    }
    return count;
}

/* {"v":1,"call":id,"mode":"call","person":card}; the caller frees it. */
static char *call_args(gd_call_t *c, const char *id) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "call", id);
    tr_jb_kv_str(&jb, "mode", "call");
    tr_person_t *person = tr_nearby_person_of(c->n);
    if (person) {
        tr_card_t card;
        tr_person_card(person, &card);
        tr_jb_key(&jb, "person");
        tr_card_json(&jb, &card);
    }
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

static int start(gd_call_t *c, const char *contact, char *err, size_t cap) {
    char ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1], name[64] = "";
    size_t len = strlen(contact);
    if (len != TR_NEARBY_ID_LEN || strspn(contact, "0123456789abcdef") != len) {
        return fail(400, "Invalid request.", err, cap);
    }
    int count = find(c, contact, ids, name);
    if (count == -2) return fail(409, "You blocked this device.", err, cap);
    if (count < 0) return fail(404, "This chat is no longer here.", err, cap);
    if (count == 0) {
        snprintf(err, cap, "%s is not in reach.", name[0] ? name : "This person");
        return 409;
    }
    unsigned char raw[8];
    char id[17];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return fail(503, "The call could not be started.", err, cap);
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(id + 2 * i, 3, "%02x", raw[i]);
    char *args = call_args(c, id);
    if (!args) return fail(503, "The call could not be started.", err, cap);
    pthread_mutex_lock(&c->mu);
    int status = c->state == CALL_IDLE ? 200 : fail(409, "You are in a call already.", err, cap);
    if (status == 200) {
        gd_call_reset_locked(c);
        memcpy(c->id, id, sizeof(c->id));
        snprintf(c->contact, sizeof(c->contact), "%s", contact);
        memcpy(c->name, name, sizeof(c->name));
        c->generation++;
        c->state = CALL_RINGING_OUT;
        gd_call_started_locked(c);
        for (int i = 0; i < count; ++i) {
            char channel[17], why[320];
            if (!tr_nearby_channel_open(c->n, ids[i], "call", args, (void *)c->generation, channel, why,
                                        sizeof(why))) {
                snprintf(err, cap, "%s", why);
                continue;
            }
            call_leg_t *leg = &c->legs[c->leg_count++];
            *leg = (call_leg_t){0};
            memcpy(leg->device, ids[i], sizeof(leg->device));
        }
        if (!c->leg_count) { /* `err` says why */
            c->state = CALL_IDLE;
            c->since = 0;
            status = 409;
        } else if (cap) {
            err[0] = '\0';
        }
    }
    pthread_mutex_unlock(&c->mu);
    free(args);
    if (status == 200) gd_services_changed(c->services);
    return status;
}

/* {"sdp":{"type","sdp"}} or {"ice":{"c","mid","line"}}, handed on as it is. */
static int signal_action(gd_call_t *c, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *sdp = tr_jv_get(body, "sdp"), *ice = tr_jv_get(body, "ice");
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    bool ok = false;
    if (sdp) {
        const char *word = tr_jv_str(tr_jv_get(sdp, "type"), "");
        const tr_jv_t *text = tr_jv_get(sdp, "sdp");
        ok = tr_jv_is_str(text) && text->u.str.len <= CALL_SDP_MAX && strlen(text->u.str.s) == text->u.str.len &&
             (strcmp(word, "offer") == 0 || strcmp(word, "answer") == 0);
        tr_jb_kv_str(&jb, "t", "sdp");
        tr_jb_kv_str(&jb, "type", word);
        tr_jb_kv_str(&jb, "sdp", ok ? text->u.str.s : "");
    } else {
        const tr_jv_t *line_of = tr_jv_get(ice, "c"), *mid = tr_jv_get(ice, "mid");
        int64_t line = tr_jv_i64(tr_jv_get(ice, "line"), -1);
        ok = tr_jv_is_str(line_of) && line_of->u.str.len <= CALL_ICE_MAX && tr_jv_is_str(mid) &&
             mid->u.str.len <= CALL_MID_MAX && line >= 0 && line <= 255;
        tr_jb_kv_str(&jb, "t", "ice");
        tr_jb_kv_str(&jb, "c", ok ? line_of->u.str.s : "");
        tr_jb_kv_str(&jb, "mid", ok ? mid->u.str.s : "");
        tr_jb_kv_int(&jb, "line", line);
    }
    tr_jb_obj_end(&jb);
    if (!ok) {
        tr_jb_free(&jb);
        return fail(400, "Invalid request.", err, cap);
    }
    pthread_mutex_lock(&c->mu);
    int status = 200;
    if (c->state != CALL_OPEN) {
        tr_jb_free(&jb);
        status = fail(409, "There is no open call.", err, cap);
    } else if (!gd_call_send_locked(c->ch, &jb)) {
        status = fail(400, "This could not be sent.", err, cap);
    }
    pthread_mutex_unlock(&c->mu);
    return status;
}

static int media_action(gd_call_t *c, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *mic = tr_jv_get(body, "mic"), *cam = tr_jv_get(body, "cam"), *screen = tr_jv_get(body, "screen");
    int64_t w = tr_jv_i64(tr_jv_get(body, "w"), 0), h = tr_jv_i64(tr_jv_get(body, "h"), 0);
    if (!tr_jv_is_bool(mic) || !tr_jv_is_bool(cam) || !tr_jv_is_bool(screen) || w < 0 || w > 32768 || h < 0 ||
        h > 32768) {
        return fail(400, "Invalid request.", err, cap);
    }
    pthread_mutex_lock(&c->mu);
    bool there = c->state != CALL_IDLE;
    if (there) {
        c->mine = (call_media_t){.mic = tr_jv_bool(mic, false), .cam = tr_jv_bool(cam, false),
                                 .screen = tr_jv_bool(screen, false), .w = (int)w, .h = (int)h};
        if (c->state == CALL_OPEN) gd_call_send_media_locked(c);
    }
    pthread_mutex_unlock(&c->mu);
    if (!there) return fail(409, "There is no open call.", err, cap);
    gd_services_changed(c->services);
    return 200;
}

int gd_call_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_call_t *c = self;
    (void)out;
    if (strcmp(action, "start") == 0) return start(c, tr_jv_str(tr_jv_get(body, "contact"), ""), err, cap);
    if (strcmp(action, "signal") == 0) return signal_action(c, body, err, cap);
    if (strcmp(action, "media") == 0) return media_action(c, body, err, cap);
    bool ok;
    if (strcmp(action, "take") == 0) {
        ok = gd_call_take(c, NULL);
    } else if (strcmp(action, "decline") == 0) {
        pthread_mutex_lock(&c->mu);
        ok = c->state == CALL_RINGING_IN;
        char id[17];
        memcpy(id, c->id, sizeof(id));
        pthread_mutex_unlock(&c->mu);
        ok = ok && gd_call_hang_up(c, id);
    } else if (strcmp(action, "end") == 0) {
        (void)gd_call_hang_up(c, NULL);
        ok = true; /* over is over */
    } else {
        return fail(404, "Endpoint not implemented", err, cap);
    }
    return ok ? 200 : fail(409, "That call is no longer ringing.", err, cap);
}
