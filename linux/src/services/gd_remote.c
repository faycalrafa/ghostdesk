#define TR_NEARBY_NOTIFY_INTERNAL
#include "gd_remote_internal.h"

#include "input/tr_gamepad.h"
#include "input/tr_uinput_remote.h"
#include "nearby/tr_nearby_notify.h"
#include "tr_input.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void device_key(void *user, uint32_t code, bool down) {
    tr_uinput_remote_key(((gd_remote_t *)user)->device, code, down);
}

static void device_button(void *user, int i, bool down) {
    tr_uinput_remote_button(((gd_remote_t *)user)->device, i, down);
}

static void device_point(void *user, uint16_t x, uint16_t y, bool down) {
    gd_remote_area_map(&x, &y);
    tr_uinput_remote_point(((gd_remote_t *)user)->device, x, y, down);
}

#define OUTPUT(r) (&(gd_remote_out_t){.key = device_key, .button = device_button, .point = device_point, .user = (r)})

/* ---- being controlled; all with the lock held ---- */

static bool anybody(const gd_remote_t *r) {
    for (size_t i = 0; i < IN_MAX; ++i) {
        if (r->in[i].ch && !r->in[i].over) return true;
    }
    return false;
}

void gd_remote_end(gd_remote_t *r, in_t *s) {
    if (s->over) return;
    s->over = true;
    gd_remote_release_all(&s->held, OUTPUT(r));
    gd_gamepad_destroy(s->pad);
    s->pad = NULL;
    atomic_store(&s->quiet, true);
    if (anybody(r)) return;
    tr_uinput_remote_destroy(r->device);
    r->device = NULL;
    tr_input_destroy(r->input);
    r->input = NULL;
}

static in_t *in_of(gd_remote_t *r, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < IN_MAX; ++i) {
        if (r->in[i].ch == ch) return &r->in[i];
    }
    return NULL;
}

static void tell(tr_nearby_channel_t *ch, const char *t, const char *what, size_t count) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", t);
    if (what) tr_jb_kv_str(&jb, "what", what);
    else tr_jb_kv_uint(&jb, "count", count);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

/* The virtual keyboard's text, gathered until a key of this device is needed. */
static void flush_text(gd_remote_t *r, char *buf, size_t *len) {
    buf[*len] = '\0';
    if (*len) tr_input_text(r->input, buf);
    *len = 0;
}

static void type_text(gd_remote_t *r, in_t *s, const uint8_t *data, size_t len) {
    static const struct {
        uint32_t mask, key;
    } mods_of[] = {{1u << 0, 42}, {1u << 2, 29}, {1u << 3, 56}, {1u << 6, 125}, {1u << 7, 100}};
    if (!r->input) r->input = tr_input_create();
    char rest[GD_REMOTE_TEXT_MAX + 1];
    size_t rest_len = 0, untyped = 0;
    for (size_t i = 0; i < len;) {
        uint8_t c = data[i];
        size_t n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        uint32_t cp = n == 1 ? c : c & (0x7fu >> n);
        for (size_t k = 1; k < n; ++k) cp = cp << 6 | (data[i + k] & 0x3f);
        uint32_t evdev = 0, mods = 0;
        if (tr_input_lookup_char(r->input, cp, &evdev, &mods)) {
            flush_text(r, rest, &rest_len);
            gd_remote_hold_key(&s->held, OUTPUT(r), evdev, 0, false, 0);
            for (size_t m = 0; m < 5; ++m) {
                if (mods & mods_of[m].mask) tr_uinput_remote_key(r->device, mods_of[m].key, true);
            }
            tr_uinput_remote_key(r->device, evdev, true);
            tr_uinput_remote_key(r->device, evdev, false);
            for (size_t m = 0; m < 5; ++m) {
                if (mods & mods_of[m].mask) tr_uinput_remote_key(r->device, mods_of[m].key, false);
            }
        } else if (evdev) {
            memcpy(rest + rest_len, data + i, n);
            rest_len += n;
        } else {
            ++untyped;
        }
        i += n;
    }
    flush_text(r, rest, &rest_len);
    if (untyped) tell(s->ch, "untyped", NULL, untyped);
}

/* As tr_host_media.c does with the viewer's messages. */
static void gamepad(in_t *s, const gd_remote_event_t *e) {
    uint32_t seq = 0;
    gd_gamepad_state_t state;
    if (e->kind == GD_REMOTE_PAD_STATE) {
        if (gd_gamepad_decode(e->data, e->len, &seq, &state) && s->pad && gd_gamepad_seq_newer(seq, s->pad_seq)) {
            s->pad_seq = seq;
            gd_gamepad_update(s->pad, &state);
        }
        return;
    }
    gd_gamepad_destroy(s->pad);
    s->pad = NULL;
    if (e->kind == GD_REMOTE_PAD_CONNECT) {
        s->pad_seq = 0;
        s->pad = gd_gamepad_create((gd_gamepad_type_t)e->data[1]);
        if (!s->pad && gd_gamepad_unavailable_reason()) tell(s->ch, "need", "uinput", 0);
    }
}

static void act(gd_remote_t *r, in_t *s, const gd_remote_event_t *e) {
    int64_t now = now_ms();
    switch (e->kind) {
    case GD_REMOTE_ACTION: {
        uint32_t key = gd_remote_action_key(e->code);
        if (e->code == 7) { /* home: pressed and released */
            if (!e->down) break;
            gd_remote_hold_key(&s->held, OUTPUT(r), key, 0, true, now);
            gd_remote_hold_key(&s->held, OUTPUT(r), key, 0, false, now);
        } else if (key) {
            gd_remote_hold_key(&s->held, OUTPUT(r), key, 0, e->down, now);
        }
        break;
    }
    case GD_REMOTE_MOVE: tr_uinput_remote_move(r->device, e->dx, e->dy); break;
    case GD_REMOTE_SCROLL: tr_uinput_remote_wheel(r->device, e->dx, e->dy); break;
    case GD_REMOTE_BUTTON: gd_remote_hold_button(&s->held, OUTPUT(r), e->code, e->down, now); break;
    case GD_REMOTE_POINT: gd_remote_hold_point(&s->held, OUTPUT(r), e->code, e->x, e->y, now); break;
    case GD_REMOTE_TEXT: type_text(r, s, e->data, e->len); break;
    case GD_REMOTE_KEY:
        gd_remote_hold_key(&s->held, OUTPUT(r), tr_input_dom_keycode(e->dom), e->mods, e->down, now);
        break;
    default: gamepad(s, e); break;
    }
}

/* ---- the notice with "Stop" ---- */

typedef struct {
    in_t *s;
    tr_nearby_channel_t *ch;
    char name[64];
} notice_t;

static void *notice_main(void *arg) {
    notice_t *m = arg;
    atomic_bool *quiet = &m->s->quiet;
    char name[TR_NOTIFY_NAME_CAP], summary[TR_NOTIFY_NAME_CAP + 64], id[16] = "", out[16] = "";
    tr_notify_name(m->name, name);
    snprintf(summary, sizeof(summary), "%s controls this computer", name);
    const char *show[] = {"-p", "-u", "critical", NULL};
    if (tr_notify_send(quiet, TR_NOTIFY_QUICK_MS, show, summary, "", id) == TR_NOTIFY_OK &&
        id[0] && strspn(id, "0123456789") == strlen(id)) {
        const char *ask[] = {"-u", "critical", "-r", id, "-A", "stop=Stop", NULL};
        tr_notify_result_t res = tr_notify_send(quiet, NOTICE_MS, ask, summary, "", out);
        if (res == TR_NOTIFY_OK && strcmp(out, "stop") == 0) tr_nearby_channel_close(m->ch, "ended");
        if (atomic_load(quiet)) { /* over: the question leaves the screen */
            const atomic_bool never = false;
            const char *done[] = {"-r", id, "-t", "3000", NULL};
            snprintf(summary, sizeof(summary), "%s no longer controls this computer", name);
            (void)tr_notify_send(&never, TR_NOTIFY_QUICK_MS, done, summary, "", NULL);
        }
    } else {
        (void)tr_notify_send(quiet, TR_NOTIFY_QUICK_MS, NULL, summary, "", NULL);
    }
    tr_nearby_channel_unref(m->ch);
    free(m);
    return NULL;
}

static void start_notice(in_t *s) {
    notice_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->s = s;
    m->ch = tr_nearby_channel_ref(s->ch);
    memcpy(m->name, s->name, sizeof(m->name));
    s->noticing = pthread_create(&s->notice, NULL, notice_main, m) == 0;
    if (s->noticing) return;
    tr_nearby_channel_unref(m->ch);
    free(m);
}

/* ---- the service ---- */

static void forget_asked(gd_remote_t *r, const char *id) {
    for (size_t i = 0; i < ASKED_MAX; ++i) {
        if (strcmp(r->asked[i], id) == 0) r->asked[i][0] = '\0';
    }
}

static bool was_asked(const gd_remote_t *r, const char *id) {
    for (size_t i = 0; i < ASKED_MAX; ++i) {
        if (strcmp(r->asked[i], id) == 0) return true;
    }
    return false;
}

static bool lets_in(gd_remote_t *r, const char *id) {
    tr_nearby_friend_t f;
    return tr_nearby_friends_find(tr_nearby_friends_of(r->n), id, &f) && f.remote;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_remote_t *r = user;
    const char *use = tr_jv_str(tr_jv_get(ask->args, "use"), "");
    bool called = gd_call_controls(r->services, ask->id); /* before its own rule */
    if (ask->relation == TR_NEARBY_STRANGER && !called) *reason = "unpaired";
    else if (strcmp(use, "remote") != 0 && strcmp(use, "gamepad") != 0) *reason = "invalid";
    else if (tr_uinput_remote_unavailable_reason()) *reason = "unavailable";
    if (*reason) return TR_NEARBY_TURN_AWAY;
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "form", "");
    tr_jb_kv_bool(&jb, "text", true);
    tr_jb_kv_bool(&jb, "pointer", true);
    tr_jb_kv_bool(&jb, "nav", true);
    tr_jb_kv_bool(&jb, "point", true); /* uinput works, or it was turned away above */
    tr_jb_kv_bool(&jb, "gamepad", !gd_gamepad_unavailable_reason());
    tr_jb_obj_end(&jb);
    free(*answer_args);
    *answer_args = tr_jb_take(&jb, NULL);
    if (called || ask->relation == TR_NEARBY_OWN || lets_in(r, ask->id)) return TR_NEARBY_LET_IN;
    pthread_mutex_lock(&r->mu);
    if (!was_asked(r, ask->id)) {
        memcpy(r->asked[r->asked_next], ask->id, ID_LEN + 1);
        r->asked_next = (r->asked_next + 1) % ASKED_MAX;
    }
    pthread_mutex_unlock(&r->mu);
    return TR_NEARBY_ASK_OWNER;
}

/* A device that controls this computer. Returns why not, or NULL. */
static const char *admit(gd_remote_t *r, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask) {
    bool own = ask->relation == TR_NEARBY_OWN, called = gd_call_controls(r->services, ask->id);
    /* Checked again: the owner may have changed their mind since judge(). */
    if (!called && (own ? !tr_nearby_trust_find(r->trust, ask->id, NULL)
                        : !tr_nearby_friends_find(tr_nearby_friends_of(r->n), ask->id, NULL) ||
                              (!lets_in(r, ask->id) && !was_asked(r, ask->id)))) {
        return "permission";
    }
    in_t *s = in_of(r, NULL);
    if (!s) return "full";
    if (!r->device && !(r->device = tr_uinput_remote_create())) {
        tell(ch, "need", "uinput", 0);
        return "unavailable";
    }
    memset(s, 0, sizeof(*s));
    s->ch = tr_nearby_channel_ref(ch);
#ifdef GHOSTDESK_TEST_HOOKS
    s->ch_id = ++r->next_ch_id;
#endif
    s->own = own;
    s->by_call = called;
    memcpy(s->name, ask->name, sizeof(s->name));
    start_notice(s);
    pthread_cond_signal(&r->cond);
    return NULL;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_remote_t *r = user;
    const char *why = NULL;
    pthread_mutex_lock(&r->mu);
    if (tr_nearby_channel_incoming(ch)) {
        why = admit(r, ch, ask);
    } else {
        why = gd_remote_sender_open(r, ch, answer_args);
    }
    pthread_mutex_unlock(&r->mu);
    if (why) tr_nearby_channel_close(ch, why);
    gd_services_changed(r->services);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_remote_t *r = user;
    if (tr_nearby_channel_incoming(ch)) {
        if (kind == TR_NEARBY_PACKET_JSON) return;
        gd_remote_event_t e;
        gd_remote_result_t res = gd_remote_decode(kind, data, len, &e);
        pthread_mutex_lock(&r->mu);
        in_t *s = in_of(r, ch);
        if (s && !s->over && res == GD_REMOTE_OK) {
#ifdef GHOSTDESK_TEST_HOOKS
            ++s->rx_packets;
#endif
            act(r, s, &e);
        }
        if (s && res == GD_REMOTE_INVALID) gd_remote_end(r, s);
        pthread_mutex_unlock(&r->mu);
        if (res == GD_REMOTE_INVALID) tr_nearby_channel_close(ch, "invalid");
        return;
    }
    if (kind != TR_NEARBY_PACKET_JSON) return;
    pthread_mutex_lock(&r->mu);
    gd_remote_sender_packet(r, ch, data, len);
    pthread_mutex_unlock(&r->mu);
    gd_services_changed(r->services);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_remote_t *r = user;
    in_t *s = NULL;
    pthread_mutex_lock(&r->mu);
    if (tr_nearby_channel_incoming(ch)) {
        if ((s = in_of(r, ch))) gd_remote_end(r, s);
    } else {
        gd_remote_sender_close(r, ch, reason);
    }
    pthread_mutex_unlock(&r->mu);
    if (s) { /* only this call frees the place, so it stays ours meanwhile */
        if (s->noticing) pthread_join(s->notice, NULL);
        pthread_mutex_lock(&r->mu);
        tr_nearby_channel_unref(s->ch);
        s->ch = NULL;
        pthread_mutex_unlock(&r->mu);
    }
    gd_services_changed(r->services);
}

void gd_remote_revoke(gd_remote_t *r, const char *device_id) {
    pthread_mutex_lock(&r->mu);
    forget_asked(r, device_id);
    for (size_t i = 0; i < IN_MAX; ++i) {
        in_t *s = &r->in[i];
        if (!s->ch || s->own || strcmp(tr_nearby_channel_device(s->ch), device_id) != 0) continue;
        gd_remote_end(r, s);
        tr_nearby_channel_close(s->ch, "permission");
    }
    pthread_mutex_unlock(&r->mu);
}

/* Releases what is no longer repeated. */
static void *tick_main(void *arg) {
    gd_remote_t *r = arg;
    pthread_mutex_lock(&r->mu);
    while (!r->stopping) {
        if (!anybody(r)) {
            pthread_cond_wait(&r->cond, &r->mu);
            continue;
        }
        for (size_t i = 0; i < IN_MAX; ++i) {
            in_t *s = &r->in[i];
            if (!s->ch || s->over) continue;
            if (s->by_call && !gd_call_controls(r->services, tr_nearby_channel_device(s->ch))) {
                gd_remote_end(r, s);
                tr_nearby_channel_close(s->ch, "permission");
                continue;
            }
            gd_remote_held_tick(&s->held, OUTPUT(r), now_ms());
        }
        pthread_mutex_unlock(&r->mu);
        usleep(TICK_MS * 1000);
        pthread_mutex_lock(&r->mu);
    }
    pthread_mutex_unlock(&r->mu);
    return NULL;
}

/* ---- life ---- */

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_remote_t *r = self;
    pthread_mutex_lock(&r->mu);
    r->stopping = true;
    pthread_cond_signal(&r->cond);
    pthread_mutex_unlock(&r->mu);
    pthread_join(r->ticker, NULL);
    for (size_t i = 0; i < OUT_MAX; ++i) tr_nearby_channel_unref(r->out[i].ch);
    tr_uinput_remote_destroy(r->device);
    tr_input_destroy(r->input);
    pthread_cond_destroy(&r->cond);
    pthread_mutex_destroy(&r->mu);
    free(r);
}

gd_remote_t *gd_remote_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_remote_t *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->services = s;
    r->n = gd_services_nearby(s);
    r->trust = trust;
    pthread_mutex_init(&r->mu, NULL);
    pthread_cond_init(&r->cond, NULL);
    if (pthread_create(&r->ticker, NULL, tick_main, r) != 0) {
        pthread_cond_destroy(&r->cond);
        pthread_mutex_destroy(&r->mu);
        free(r);
        return NULL;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_remote_state, .action = gd_remote_action, .stop = stop};
    if (!gd_services_add(s, &ops, r)) {
        stop(r);
        return NULL;
    }
    return r;
}

void gd_remote_serve(gd_remote_t *r) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = r};
    if (!tr_nearby_service_add(r->n, &service)) fprintf(stderr, "Remote: the service could not be added\n");
}
