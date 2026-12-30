#include "gd_call_internal.h"

#include "gd_remote_wire.h"
#include "nearby/tr_person.h"
#include "net/gd_dir_turn.h"
#include "net/gd_net.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the hub page sees of the call and what it does, and the notification of a ringing one. */

#pragma weak tr_nearby_notify_prompts
#pragma weak gd_remote_area
#pragma weak gd_net_on
#pragma weak gd_net_want
#pragma weak gd_net_dir
#pragma weak gd_net_state
#pragma weak gd_dir_turn_want
#pragma weak gd_dir_turn

#define LOOK_MS 15000

bool gd_call_can_ring(void);
bool gd_call_is_busy(gd_call_t *c) {
    if (!c) return false;
    gd_call_t *l = c->live ? c : c->other;
    if (!l) return false;
    pthread_mutex_lock(&l->mu);
    bool busy = l->state != CALL_IDLE;
    pthread_mutex_unlock(&l->mu);
    return busy;
}

static gd_net_t *net_of(gd_call_t *c) {
    gd_net_t *net = gd_net_on ? gd_services_net(c->services) : NULL;
    return net && gd_net_on(net) ? net : NULL;
}

static void want_turn(gd_call_t *c) {
    gd_net_t *net = net_of(c);
    if (net && gd_net_dir && gd_dir_turn_want && gd_net_dir(net)) gd_dir_turn_want(gd_net_dir(net));
}

void gd_call_ring(gd_call_t *c) {
    pthread_mutex_lock(&c->mu);
    bool ringing = c->state == CALL_RINGING_IN && !c->screen;
    tr_nearby_prompt_t p = {.relation = TR_NEARBY_FRIEND};
    snprintf(p.service, sizeof(p.service), "%s", c->live ? "live" : "call");
    if (ringing) {
        memcpy(p.id, c->id, sizeof(p.id));
        memcpy(p.peer_id, c->device, sizeof(p.peer_id));
        memcpy(p.name, c->name, sizeof(p.name));
        if (c->live) snprintf(p.args, sizeof(p.args), "{\"want\":\"%s\"}", c->view_only ? "view" : "control");
    }
    pthread_mutex_unlock(&c->mu);
    if (ringing) want_turn(c);
    if (tr_nearby_notify_prompts && c->notify) tr_nearby_notify_prompts(c->notify, &p, ringing ? 1 : 0);
}

static void media_json(tr_jb_t *jb, const char *key, const call_media_t *m) {
    tr_jb_kv_obj_begin(jb, key);
    tr_jb_kv_bool(jb, "mic", m->mic);
    tr_jb_kv_bool(jb, "cam", m->cam);
    tr_jb_kv_bool(jb, "screen", m->screen);
    tr_jb_kv_str(jb, "what", m->window ? "window" : "screen");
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

static bool net_tunnel(gd_net_t *net) {
    if (!net || !gd_net_state) return false;
    tr_jb_t nb;
    tr_jb_init(&nb, 512);
    tr_jb_obj_begin(&nb);
    gd_net_state(net, &nb);
    tr_jb_obj_end(&nb);
    size_t len = 0;
    char *json = tr_jb_take(&nb, &len);
    bool tunnel = false;
    if (json) {
        tr_jv_t *root = tr_json_parse(json, len);
        if (root) {
            tunnel = tr_jv_bool(tr_jv_get(tr_jv_get(root, "relay"), "tunnel"), false);
            tr_json_free(root);
        }
        free(json);
    }
    return tunnel;
}

static bool turn_is_udp(const char *urls) {
    return urls && strncmp(urls, "turn:", 5) == 0 && !strstr(urls, "transport=tcp") && !strstr(urls, "transport=tls");
}

void gd_call_state(void *self, tr_jb_t *jb) {
    static const char *const states[] = {"idle", "ringing_out", "ringing_in", "open"};
    gd_call_t *c = self;
    gd_net_t *net = net_of(c);
    bool internet = net != NULL;
    bool tunnel = internet && net_tunnel(net);
    gd_turn_t turns[2];
    size_t tn = internet && !tunnel && gd_net_dir && gd_dir_turn ? gd_dir_turn(gd_net_dir(net), turns) : 0;
    pthread_mutex_lock(&c->mu);
    tr_jb_kv_str(jb, "state", states[c->state]);
    tr_jb_kv_bool(jb, "looking", c->looking);
    tr_jb_kv_str(jb, "id", c->id);
    tr_jb_kv_str(jb, "mode", c->live ? "screen" : "call");
    tr_jb_kv_str(jb, "want", c->live && c->state != CALL_IDLE ? (c->view_only ? "view" : "control") : "");
    tr_jb_kv_str(jb, "ask", c->ask);
    tr_jb_kv_str(jb, "asked", c->asked);
    tr_jb_kv_bool(jb, "given", c->given);
    tr_jb_kv_bool(jb, "got", c->got);
    tr_jb_kv_uint(jb, "refused", c->refused);
    tr_jb_kv_uint(jb, "stops", c->stops);
    tr_jb_kv_str(jb, "contact", c->contact);
    tr_jb_kv_str(jb, "name", c->name);
    tr_jb_kv_str(jb, "device", c->device);
    tr_jb_kv_bool(jb, "incoming", c->incoming);
    tr_jb_kv_int(jb, "since", c->since);
    media_json(jb, "media", &c->mine);
    media_json(jb, "theirs", &c->theirs);
    tr_jb_kv_str(jb, "why", c->state == CALL_IDLE ? c->why : "");
    tr_jb_kv_arr_begin(jb, "ice"); /* the servers for the page; none without the Internet */
    static const char *const servers[] = {"stun:stun.cloudflare.com:3478", "stun:stun.l.google.com:19302"};
    for (size_t i = 0; internet && i < 2; ++i) {
        tr_jb_obj_begin(jb); tr_jb_kv_str(jb, "urls", servers[i]); tr_jb_obj_end(jb);
    }
    for (size_t i = 0; i < tn; ++i) {
        if (!turn_is_udp(turns[i].urls)) continue;
        tr_jb_obj_begin(jb); tr_jb_kv_str(jb, "urls", turns[i].urls);
        tr_jb_kv_str(jb, "username", turns[i].username); tr_jb_kv_str(jb, "credential", turns[i].credential);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "relay");
    for (size_t i = 0; i < tn; ++i) {
        if (!turn_is_udp(turns[i].urls)) continue;
        const char *p = strncmp(turns[i].urls, "turn:", 5) == 0 ? turns[i].urls + 5 : turns[i].urls;
        const char *q = strchr(p, '?');
        char addr[96];
        size_t al = q ? (size_t)(q - p) : strlen(p);
        if (al >= sizeof(addr)) al = sizeof(addr) - 1;
        memcpy(addr, p, al); addr[al] = '\0';
        tr_jb_obj_begin(jb); tr_jb_kv_str(jb, "addr", addr); tr_jb_obj_end(jb);
    }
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

/* {"v":1,"call":id,"mode":"call"|"screen","want":"view"|"control","person":card}; the caller frees it. */
static char *call_args(gd_call_t *c, const char *id, bool screen, const char *want) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "call", id);
    tr_jb_kv_str(&jb, "mode", screen ? "screen" : "call");
    if (screen && want) tr_jb_kv_str(&jb, "want", want);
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

/* A look at a screen: that device alone, an own one or a friend's device. */
static int find_screen(gd_call_t *c, const char *device, char (*ids)[TR_NEARBY_ID_LEN + 1], char name[64]) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t n = tr_nearby_devices(c->n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < n; ++i) {
        if (strcmp(list[i].id, device) != 0 || (!list[i].paired && !list[i].friend_)) continue;
        memcpy(ids[0], list[i].id, sizeof(ids[0]));
        snprintf(name, 64, "%s", list[i].name);
        return 1;
    }
    return -1;
}

/* A channel to every device in `ids`; `err` says why one could not be opened. */
static void dial_locked(gd_call_t *c, char (*ids)[TR_NEARBY_ID_LEN + 1], int count, const char *args, char *err,
                        size_t cap) {
    for (int i = 0; i < count; ++i) {
        char channel[17], why[320];
        if (!tr_nearby_channel_open(c->n, ids[i], "call", args, (void *)c->generation, channel, why, sizeof(why))) {
            snprintf(err, cap, "%s", why);
            continue;
        }
        call_leg_t *leg = &c->legs[c->leg_count++];
        *leg = (call_leg_t){0};
        memcpy(leg->device, ids[i], sizeof(leg->device));
    }
}

void gd_call_look(gd_call_t *c) {
    char ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1], contact[TR_NEARBY_ID_LEN + 1], id[17], why[320];
    pthread_mutex_lock(&c->mu);
    memcpy(contact, c->contact, sizeof(contact));
    memcpy(id, c->id, sizeof(id));
    pthread_mutex_unlock(&c->mu);
    int count = c->people.devices_of ? c->people.devices_of(c->people.user, contact, ids) : -1;
    gd_net_t *net = net_of(c);
    if (count <= 0 && net) (void)gd_net_want(net, contact);
    char *args = count > 0 ? call_args(c, id, false, NULL) : NULL;
    call_after_t after = {0};
    pthread_mutex_lock(&c->mu);
    if (c->looking && strcmp(c->id, id) == 0) {
        if (args) {
            c->looking = false;
            dial_locked(c, ids, count, args, why, sizeof(why));
            after.changed = true;
            if (!c->leg_count) gd_call_end_locked(c, "noway", &after);
        } else if (gd_call_now_ms() - c->started_ms >= LOOK_MS) {
            gd_call_end_locked(c, "noway", &after);
        }
    }
    pthread_mutex_unlock(&c->mu);
    free(args);
    gd_call_after(c, &after);
}

static int start(gd_call_t *c, const char *contact, const char *want, char *err, size_t cap) {
    char ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1], name[64] = "";
    bool screen = c->live;
    size_t len = strlen(contact);
    if (len != TR_NEARBY_ID_LEN || strspn(contact, "0123456789abcdef") != len ||
        (screen && strcmp(want, "view") != 0 && strcmp(want, "control") != 0)) {
        return fail(400, "Invalid request.", err, cap);
    }
    int count = screen ? find_screen(c, contact, ids, name) : find(c, contact, ids, name);
    if (count == -2) return fail(409, "You blocked this device.", err, cap);
    if (count < 0) {
        return fail(404, screen ? "This device is not in reach." : "This chat is no longer here.", err, cap);
    }
    gd_net_t *net = count == 0 && !screen ? net_of(c) : NULL;
    bool looking = net && gd_net_want(net, contact); /* a friend can be looked for */
    if (count == 0 && !looking) {
        snprintf(err, cap, "%s is not in reach.", name[0] ? name : "This person");
        return 409;
    }
    unsigned char raw[8];
    char id[17];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return fail(503, "The call could not be started.", err, cap);
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(id + 2 * i, 3, "%02x", raw[i]);
    char *args = call_args(c, id, screen, want);
    if (!args) return fail(503, "The call could not be started.", err, cap);
    pthread_mutex_lock(&c->mu);
    int status = c->state == CALL_IDLE
                     ? 200
                     : fail(409, screen ? "A screen is open already." : "You are in a call already.", err, cap);
    if (status == 200) {
        gd_call_reset_locked(c);
        memcpy(c->id, id, sizeof(c->id));
        snprintf(c->contact, sizeof(c->contact), "%s", contact);
        memcpy(c->name, name, sizeof(c->name));
        c->generation++;
        c->screen = screen;
        c->view_only = screen && strcmp(want, "view") == 0;
        c->state = CALL_RINGING_OUT;
        gd_call_started_locked(c);
        c->looking = looking;
        dial_locked(c, ids, count, args, err, cap);
        if (!c->leg_count && !looking) { /* `err` says why */
            c->state = CALL_IDLE;
            c->since = 0;
            status = 409;
        } else if (cap) {
            err[0] = '\0';
        }
    }
    pthread_mutex_unlock(&c->mu);
    free(args);
    if (status == 200) {
        want_turn(c);
        gd_services_changed(c->services);
    }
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

/* "ask", "say" and "stop" of the page. */
static int question_action(gd_call_t *c, const char *action, const tr_jv_t *body, char *err, size_t cap) {
    const char *what = tr_jv_str(tr_jv_get(body, "what"), "");
    bool control = strcmp(what, "control") == 0;
    const tr_jv_t *yes_of = tr_jv_get(body, "yes");
    bool say = strcmp(action, "say") == 0, yes = tr_jv_bool(yes_of, false);
    if ((!control && strcmp(what, "screen") != 0) || (say && !tr_jv_is_bool(yes_of))) {
        return fail(400, "Invalid request.", err, cap);
    }
    int status = 200;
    pthread_mutex_lock(&c->mu);
    if (c->state != CALL_OPEN) {
        status = fail(409, "There is no open call.", err, cap);
    } else if (say && strcmp(c->ask, what) != 0) {
        status = fail(409, "That question is no longer open.", err, cap);
    } else if (say && yes && control && !c->mine.screen) {
        status = fail(409, "The screen is not shared.", err, cap);
    } else if (say && yes && control && c->window) { /* asked before the window came (R21) */
        status = fail(409, "Only a window is shared.", err, cap);
    } else {
        gd_call_send_what_locked(c->ch, action, what, say ? yes : -1);
        if (say) {
            c->ask[0] = '\0';
            if (control) c->given = yes;
        } else if (strcmp(action, "ask") == 0) {
            snprintf(c->asked, sizeof(c->asked), "%s", what);
        } else if (control) {
            c->given = c->got = false;
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (status == 200) {
        want_turn(c);
        gd_services_changed(c->services);
    }
    return status;
}

/* {"x","y","w","h","tw","th"}: where the shared screen is on the whole desktop; absent: all of it. */
static void set_area(const tr_jv_t *area) {
    static const char *const keys[] = {"x", "y", "w", "h", "tw", "th"};
    int v[6] = {0};
    for (size_t i = 0; i < 6; ++i) {
        int64_t n = tr_jv_i64(tr_jv_get(area, keys[i]), 0);
        v[i] = n >= 0 && n <= 65535 ? (int)n : 0;
    }
    if (gd_remote_area) gd_remote_area(v[0], v[1], v[2], v[3], v[4], v[5]);
}

static int media_action(gd_call_t *c, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *mic = tr_jv_get(body, "mic"), *cam = tr_jv_get(body, "cam"), *screen = tr_jv_get(body, "screen");
    const tr_jv_t *wv = tr_jv_get(body, "what");
    const char *what = wv ? tr_jv_str(wv, "") : "screen";
    int64_t w = tr_jv_i64(tr_jv_get(body, "w"), 0), h = tr_jv_i64(tr_jv_get(body, "h"), 0);
    if (!tr_jv_is_bool(mic) || !tr_jv_is_bool(cam) || !tr_jv_is_bool(screen) || w < 0 || w > 32768 || h < 0 ||
        h > 32768 || (strcmp(what, "screen") != 0 && strcmp(what, "window") != 0)) {
        return fail(400, "Invalid request.", err, cap);
    }
    bool window = strcmp(what, "window") == 0;
    pthread_mutex_lock(&c->mu);
    bool there = c->state != CALL_IDLE;
    if (there) {
        c->mine = (call_media_t){.mic = tr_jv_bool(mic, false), .cam = tr_jv_bool(cam, false),
                                 .screen = tr_jv_bool(screen, false), .window = window, .w = (int)w, .h = (int)h};
        c->window = c->mine.screen && window;
        if (c->state == CALL_OPEN) gd_call_send_media_locked(c);
        if ((!c->mine.screen || c->window) && c->given) { /* the end of sharing or window-only ends control */
            c->given = false;
            gd_call_send_what_locked(c->ch, "stop", "control", -1);
        }
        set_area(c->mine.screen ? tr_jv_get(body, "area") : NULL);
    }
    pthread_mutex_unlock(&c->mu);
    if (!there) return fail(409, "There is no open call.", err, cap);
    gd_services_changed(c->services);
    return 200;
}

int gd_call_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_call_t *c = self;
    (void)out;
    if (strcmp(action, "start") == 0) {
        const char *contact = tr_jv_str(tr_jv_get(body, "contact"), "");
        if (!c->live && strcmp(tr_jv_str(tr_jv_get(body, "mode"), "call"), "screen") == 0 && c->other) {
            return start(c->other, contact, "control", err, cap);
        }
        const tr_jv_t *wv = tr_jv_get(body, "want");
        return start(c, contact, wv ? tr_jv_str(wv, "") : "control", err, cap);
    }
    if (strcmp(action, "ask") == 0 || strcmp(action, "say") == 0 || strcmp(action, "stop") == 0) {
        return question_action(c, action, body, err, cap);
    }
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
