#include "gd_call_internal.h"

#include "cli_desktop.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* The service "call": what a call is at any time. Who is let in and what comes over the channels is
 * in gd_call_serve.c. */

#define SERVICE "call"
#define RING_MS 45000
#define RUNG_MS 50000 /* the caller ends it first */
#define TICK_MS 200

static const char *g_program = GD_DESKTOP_PROGRAM;
static _Atomic int64_t g_ahead_ms;

#ifdef TR_NEARBY_TEST_HOOKS
void gd_call_test_program(const char *program) { g_program = program; }
void gd_call_test_advance(int64_t ms) { atomic_fetch_add(&g_ahead_ms, ms); }
#endif

bool gd_call_can_ring(void) {
#ifdef GHOSTDESK_HEADLESS_ONLY
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    if (getenv("GHOSTDESK_TEST_CALL")) return true;
#endif
    return false;
#else
    return access(g_program, X_OK) == 0;
#endif
}

int64_t gd_call_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + atomic_load(&g_ahead_ms);
}

static int64_t wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- what goes over a channel ---- */

bool gd_call_send_locked(tr_nearby_channel_t *ch, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    bool ok = ch && json && len <= TR_NEARBY_JSON_MAX &&
              tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, json, len, false);
    free(json);
    return ok;
}

static void say(tr_nearby_channel_t *ch, const char *type) {
    tr_jb_t jb;
    tr_jb_init(&jb, 32);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    tr_jb_obj_end(&jb);
    (void)gd_call_send_locked(ch, &jb);
}

void gd_call_send_media_locked(gd_call_t *c) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "media");
    tr_jb_kv_bool(&jb, "mic", c->mine.mic);
    tr_jb_kv_bool(&jb, "cam", c->mine.cam);
    tr_jb_kv_bool(&jb, "screen", c->mine.screen);
    tr_jb_kv_str(&jb, "what", c->mine.window ? "window" : "screen");
    if (c->mine.w && c->mine.h) {
        tr_jb_kv_int(&jb, "w", c->mine.w);
        tr_jb_kv_int(&jb, "h", c->mine.h);
    }
    tr_jb_obj_end(&jb);
    (void)gd_call_send_locked(c->ch, &jb);
}

void gd_call_send_what_locked(tr_nearby_channel_t *ch, const char *t, const char *what, int yes) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", t);
    tr_jb_kv_str(&jb, "what", what);
    if (yes >= 0) tr_jb_kv_bool(&jb, "yes", yes != 0);
    tr_jb_obj_end(&jb);
    (void)gd_call_send_locked(ch, &jb);
}

static bool gives_control(gd_call_t *c, const char *device) {
    pthread_mutex_lock(&c->mu);
    bool yes = c->state == CALL_OPEN && c->given && c->mine.screen && strcmp(c->device, device) == 0;
    pthread_mutex_unlock(&c->mu);
    return yes;
}

bool gd_call_has_control(gd_call_t *c, const char *device) {
    return gives_control(c, device) || (c->other && gives_control(c->other, device));
}

/* ---- the states ---- */

static void forget_signals(gd_call_t *c) {
    for (size_t i = 0; i < CALL_SIGNALS_MAX; ++i) {
        free(c->signals[i].text);
        c->signals[i] = (call_signal_t){0};
    }
}

void gd_call_signal_locked(gd_call_t *c, bool ice, const char *text, const char *word, int line) {
    char *copy = strdup(text);
    if (!copy) return;
    call_signal_t *s = &c->signals[c->seq % CALL_SIGNALS_MAX]; /* the oldest goes */
    free(s->text);
    *s = (call_signal_t){.n = ++c->seq, .ice = ice, .text = copy, .line = line};
    snprintf(s->word, sizeof(s->word), "%s", word);
}

/* Forgets the call before: for the next one. */
void gd_call_reset_locked(gd_call_t *c) {
    forget_signals(c);
    c->id[0] = c->contact[0] = c->name[0] = c->device[0] = c->why[0] = '\0';
    c->mine = c->theirs = (call_media_t){0};
    c->incoming = c->ch_reach = c->screen = c->view_only = c->window = c->given = c->got = c->looking = false;
    c->ask[0] = c->asked[0] = '\0';
    c->refused = c->stops = 0;
    c->leg_count = 0;
    c->opened_ms = 0;
}

void gd_call_started_locked(gd_call_t *c) {
    c->started_ms = gd_call_now_ms();
    c->since = wall_ms();
}

void gd_call_open_locked(gd_call_t *c) {
    c->state = CALL_OPEN;
    c->opened_ms = gd_call_now_ms();
    c->since = wall_ms();
    gd_call_send_media_locked(c);
    char candidate[128];
    if (c->ch_reach && (c->bridge = gd_call_bridge_start(c->n, c->device, candidate))) {
        gd_call_signal_locked(c, true, candidate, "0", 0); /* one of the other side's, for the page */
    }
}

/* Never rang there: nothing to tell in the chat. */
static bool never_rang(const char *why) {
    static const char *const whys[] = {"old",         "off",      "hidden", "unpaired",
                                       "unreachable", "identity", "limit",  "noway"};
    for (size_t i = 0; i < sizeof(whys) / sizeof(whys[0]); ++i) {
        if (strcmp(why, whys[i]) == 0) return true;
    }
    return false;
}

/* `why` is a reason of a channel: 1 to 15 of a-z. */
void gd_call_end_locked(gd_call_t *c, const char *why, call_after_t *after) {
    if (c->state == CALL_IDLE) return;
    snprintf(c->why, sizeof(c->why), "%s", why);
    after->changed = true;
    after->over = c->state == CALL_RINGING_IN && !c->screen;
    /* Another device of this person took it: that one tells of the call. */
    after->line = !c->live && !c->screen && strcmp(why, "taken") != 0 && (c->incoming || !never_rang(why));
    c->given = c->got = c->looking = false;
    c->ask[0] = c->asked[0] = '\0';
    after->out = !c->incoming;
    after->ms = c->state == CALL_OPEN ? gd_call_now_ms() - c->opened_ms : 0;
    if (c->state == CALL_OPEN && after->ms < 1) after->ms = 1;
    memcpy(after->contact, c->contact, sizeof(after->contact));
    memcpy(after->id, c->id, sizeof(after->id));
    memcpy(after->why, c->why, sizeof(after->why));
    for (size_t i = 0; i < c->leg_count; ++i) {
        if (!c->legs[i].ch) continue;
        tr_nearby_channel_close(c->legs[i].ch, why);
        tr_nearby_channel_unref(c->legs[i].ch);
        c->legs[i].ch = NULL;
    }
    c->leg_count = 0;
    if (c->ch) {
        tr_nearby_channel_close(c->ch, why);
        tr_nearby_channel_unref(c->ch);
        c->ch = NULL;
    }
    if (c->bridge) gd_call_bridge_stop(c->bridge);
    c->bridge = NULL;
    forget_signals(c);
    c->state = CALL_IDLE;
    c->since = 0;
}

void gd_call_after(gd_call_t *c, const call_after_t *after) {
    if (after->over) gd_call_ring(c);
    if (after->line && after->contact[0] && c->people.call_line) {
        c->people.call_line(c->people.user, after->contact, after->id, after->out, after->ms, after->why);
    }
    if (after->changed) gd_services_changed(c->services);
}

bool gd_call_take(gd_call_t *c, const char *id) {
    pthread_mutex_lock(&c->mu);
    bool ok = c->state == CALL_RINGING_IN && (!id || strcmp(c->id, id) == 0);
    if (ok) {
        say(c->ch, "take");
        gd_call_open_locked(c);
    }
    pthread_mutex_unlock(&c->mu);
    if (ok) {
        gd_call_ring(c);
        gd_services_changed(c->services);
    }
    return ok;
}

/* "Decline" of a ringing call, or "end" of any. */
bool gd_call_hang_up(gd_call_t *c, const char *id) {
    call_after_t after = {0};
    pthread_mutex_lock(&c->mu);
    bool ok = c->state != CALL_IDLE && (!id || strcmp(c->id, id) == 0);
    if (ok) {
        bool declined = c->state == CALL_RINGING_IN;
        if (declined) say(c->ch, "no");
        gd_call_end_locked(c, declined ? "declined" : "ended", &after);
    }
    pthread_mutex_unlock(&c->mu);
    gd_call_after(c, &after);
    return ok;
}

static void *tick(void *arg) {
    gd_call_t *c = arg;
    pthread_mutex_lock(&c->mu);
    while (!c->quit) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += TICK_MS * 1000000L;
        ts.tv_sec += ts.tv_nsec / 1000000000L;
        ts.tv_nsec %= 1000000000L;
        (void)pthread_cond_timedwait(&c->cond, &c->mu, &ts);
        int64_t now = gd_call_now_ms(), rung = now - c->started_ms;
        call_after_t after = {0};
        if (c->quit) continue;
        if (c->looking) {
            pthread_mutex_unlock(&c->mu);
            gd_call_look(c);
            pthread_mutex_lock(&c->mu);
            continue;
        }
        if (c->state == CALL_RINGING_IN && c->screen && rung >= CALL_WAIT_MS) {
            gd_call_end_locked(c, "unavailable", &after); /* no desktop app took it */
        } else if ((c->state == CALL_RINGING_OUT && rung >= RING_MS) ||
                   (c->state == CALL_RINGING_IN && !c->screen && rung >= RUNG_MS)) {
            gd_call_end_locked(c, "timeout", &after);
        } else if (c->state == CALL_OPEN && c->ask[0] && now >= c->ask_until) {
            gd_call_send_what_locked(c->ch, "say", c->ask, 0);
            c->ask[0] = '\0';
            after.changed = true;
        } else {
            continue;
        }
        pthread_mutex_unlock(&c->mu);
        gd_call_after(c, &after);
        pthread_mutex_lock(&c->mu);
    }
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

#pragma weak gd_desktop_open
#pragma weak tr_nearby_notify_start
#pragma weak tr_nearby_notify_stop

/* "Answer" takes a call and opens the app; "Open" for a live screen only opens the app. */
static void on_answer(void *user, const char *id, bool accept) {
    gd_call_t *c = user;
    if (!accept) {
        (void)gd_call_hang_up(c, id);
        return;
    }
    if (c->live) {
        pthread_mutex_lock(&c->mu);
        bool ok = c->state == CALL_RINGING_IN && (!id || strcmp(c->id, id) == 0);
        pthread_mutex_unlock(&c->mu);
        if (!ok) return;
    } else if (!gd_call_take(c, id)) {
        return;
    }
    if (!gd_desktop_open) return;
    pid_t child = fork(); /* twice: nothing is left to wait for */
    if (child == 0) {
        if (fork() == 0) gd_desktop_open(g_program);
        _exit(0);
    }
    if (child > 0) (void)waitpid(child, NULL, 0);
}

/* The nearby engine has stopped: every channel is closed. */
static void stop(void *self) {
    gd_call_t *c = self;
    if (c->notify) tr_nearby_notify_stop(c->notify);
    if (c->ticking) {
        pthread_mutex_lock(&c->mu);
        c->quit = true;
        pthread_cond_signal(&c->cond);
        pthread_mutex_unlock(&c->mu);
        pthread_join(c->ticker, NULL);
    }
    forget_signals(c);
    pthread_cond_destroy(&c->cond);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

static gd_call_t *make_one(gd_services_t *s, bool live) {
    gd_call_t *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->services = s;
    c->n = gd_services_nearby(s);
    c->live = live;
    c->generation = live ? 0x40000000u : 0;
    pthread_mutex_init(&c->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&c->cond, &attr);
    pthread_condattr_destroy(&attr);
    c->ticking = pthread_create(&c->ticker, NULL, tick, c) == 0;
    const tr_nearby_notify_actions_t actions = {.prompt_answer = on_answer, .user = c};
    if (tr_nearby_notify_start) c->notify = tr_nearby_notify_start("", &actions);
    const gd_service_ops_t ops = {
        .name = live ? "live" : SERVICE, .state = gd_call_state, .action = gd_call_action, .stop = stop};
    if (!c->ticking || !gd_services_add(s, &ops, c)) {
        stop(c);
        return NULL;
    }
    return c;
}

gd_call_t *gd_call_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    if (!trust) return NULL;
    gd_call_t *c = make_one(s, false);
    if (!c) return NULL;
    gd_call_t *l = make_one(s, true);
    if (l) {
        c->other = l;
        l->other = c;
    }
    return c;
}

void gd_call_people(gd_call_t *c, gd_people_t people) {
    c->people = people;
    if (c->other) c->other->people = people;
}
