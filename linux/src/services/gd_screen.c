#define TR_NEARBY_NOTIFY_INTERNAL
#include "gd_screen_internal.h"

#include "nearby/tr_nearby_notify.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define AHEAD (1u << 20)   /* bytes queued before the sender waits */
#define TAIL (16u * 1024)  /* the last part is small: closing leaves little time for it */
#define WAIT_US 5000

static atomic_int g_total_ms = 15 * 1000; /* from `accept` to the last byte */
static atomic_int g_keep_ms = 60 * 1000;

#ifdef GD_SCREEN_TEST_HOOKS
void gd_screen_test_times(int total_ms, int keep_ms) {
    atomic_store(&g_total_ms, total_ms);
    atomic_store(&g_keep_ms, keep_ms);
}
#endif

int64_t gd_screen_total_ms(void) { return atomic_load(&g_total_ms); }
int64_t gd_screen_keep_ms(void) { return atomic_load(&g_keep_ms); }

int64_t gd_screen_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- the picture of this computer, on the worker's thread ---- */

typedef struct {
    tr_nearby_channel_t *ch;
    char name[64];
    int64_t until_ms;
} job_t;

/* Is there still somebody to send to, in time? */
static bool alive(gd_screen_t *g, const job_t *j) {
    pthread_mutex_lock(&g->mu);
    const bool gone = g->stopping || g->job.ended;
    pthread_mutex_unlock(&g->mu);
    return !gone && gd_screen_now_ms() < j->until_ms;
}

static bool drained(gd_screen_t *g, const job_t *j, size_t limit) {
    while (alive(g, j)) {
        if (tr_nearby_channel_backlog(j->ch) <= limit) return true;
        usleep(WAIT_US);
    }
    return false;
}

static bool send_picture(gd_screen_t *g, const job_t *j, const uint8_t *png, size_t len, uint32_t width,
                         uint32_t height, bool *shown) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "image");
    tr_jb_kv_str(&jb, "type", "image/png");
    tr_jb_kv_uint(&jb, "width", width);
    tr_jb_kv_uint(&jb, "height", height);
    tr_jb_kv_uint(&jb, "bytes", len);
    tr_jb_obj_end(&jb);
    if (!tr_nearby_channel_json(j->ch, &jb)) return false;
    for (size_t at = 0, part; at < len; at += part) {
        const size_t left = len - at;
        part = left <= TAIL ? left : left - TAIL < PART_MAX ? left - TAIL : PART_MAX;
        if (!drained(g, j, AHEAD) || !tr_nearby_channel_send(j->ch, PICTURE, png + at, part, false)) return false;
        *shown = true; /* from here on something of the screen may have been seen */
    }
    return drained(g, j, 0);
}

static void serve(gd_screen_t *g, const job_t *j, gd_still_fn still, void *user) {
    uint8_t *png = NULL;
    size_t len = 0;
    uint32_t width = 0, height = 0;
    bool shown = false;
    const char *why = alive(g, j) ? still(user, &png, &len, &width, &height) : "timeout";
    if (!why && (!png || !len || len > BYTES_MAX || !width || !height || width > SIDE_MAX || height > SIDE_MAX)) {
        why = "unavailable";
    }
    if (!why) why = send_picture(g, j, png, len, width, height, &shown) ? "ended" : "timeout";
    if (png) explicit_bzero(png, len);
    free(png);
    pthread_mutex_lock(&g->mu);
    g->job.busy = false; /* before the asker hears of the end and may ask again */
    g->job.ch = NULL;
    pthread_mutex_unlock(&g->mu);
    tr_nearby_channel_close(j->ch, why); /* without effect when it ended before */
    tr_nearby_channel_unref(j->ch);
    if (!shown) return;
    /* Also when the asker hung up half way, and never cut short: this is how the owner knows. */
    const atomic_bool never = false;
    char name[TR_NOTIFY_NAME_CAP], summary[TR_NOTIFY_NAME_CAP + 32];
    tr_notify_name(j->name, name);
    snprintf(summary, sizeof(summary), "%s looked at this screen", name);
    (void)tr_notify_send(&never, TR_NOTIFY_QUICK_MS, NULL, summary, "", NULL);
}

static void *worker_main(void *arg) {
    gd_screen_t *g = arg;
    pthread_mutex_lock(&g->mu);
    for (;;) {
        while (!g->stopping && !g->job.waiting) pthread_cond_wait(&g->cond, &g->mu);
        if (g->stopping) break;
        job_t j = {.ch = g->job.ch, .until_ms = g->job.until_ms};
        memcpy(j.name, g->job.name, sizeof(j.name));
        g->job.waiting = false;
        gd_still_fn still = g->still;
        void *user = g->still_user;
        pthread_mutex_unlock(&g->mu);
        serve(g, &j, still, user);
        pthread_mutex_lock(&g->mu);
    }
    if (g->job.waiting) tr_nearby_channel_unref(g->job.ch);
    pthread_mutex_unlock(&g->mu);
    return NULL;
}

/* Ends what takes too long: the worker may be held up by the desktop. */
static void *clock_main(void *arg) {
    gd_screen_t *g = arg;
    pthread_mutex_lock(&g->mu);
    while (!g->stopping) {
        const int64_t now = gd_screen_now_ms();
        int64_t next = INT64_MAX;
        const bool changed = gd_screen_shots_tick(g, now, &next);
        if (g->job.busy && !g->job.late) {
            if (now < g->job.until_ms) {
                if (g->job.until_ms < next) next = g->job.until_ms;
            } else {
                g->job.late = true;
                tr_nearby_channel_close(g->job.ch, "timeout");
            }
        }
        if (changed) {
            pthread_mutex_unlock(&g->mu);
            gd_services_changed(g->services);
            pthread_mutex_lock(&g->mu);
            continue;
        }
        if (next == INT64_MAX) {
            pthread_cond_wait(&g->cond, &g->mu);
        } else {
            const struct timespec ts = {.tv_sec = next / 1000, .tv_nsec = next % 1000 * 1000000};
            (void)pthread_cond_timedwait(&g->cond, &g->mu, &ts);
        }
    }
    pthread_mutex_unlock(&g->mu);
    return NULL;
}

/* ---- the service ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_screen_t *g = user;
    (void)answer_args;
    pthread_mutex_lock(&g->mu);
    if (ask->relation == TR_NEARBY_STRANGER) *reason = "unpaired";
    else if (!g->still || g->stopping) *reason = "unavailable";
    else if (g->job.busy) *reason = "full";
    pthread_mutex_unlock(&g->mu);
    if (*reason) return TR_NEARBY_TURN_AWAY;
    return ask->relation == TR_NEARBY_OWN ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}

/* A device that was let in. Returns why not, or NULL. With the lock held. */
static const char *admit(gd_screen_t *g, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask) {
    /* Checked again: the owner may have changed their mind since judge(). A friend is shown under
     * the name it was accepted with, not the one it says now. */
    tr_nearby_friend_t f;
    const char *name = ask->name;
    if (ask->relation == TR_NEARBY_OWN) {
        if (!tr_nearby_trust_find(g->trust, ask->id, NULL)) return "unpaired";
    } else {
        if (ask->relation != TR_NEARBY_FRIEND ||
            !tr_nearby_friends_find(tr_nearby_friends_of(g->n), ask->id, &f)) {
            return "unpaired";
        }
        if (f.name[0]) name = f.name;
    }
    if (tr_nearby_channel_via_bluetooth(ch)) return "slow";
    if (!g->still || g->stopping) return "unavailable";
    if (g->job.busy) return "full";
    g->job.busy = g->job.waiting = true;
    g->job.late = g->job.ended = false;
    g->job.ch = tr_nearby_channel_ref(ch);
    g->job.until_ms = gd_screen_now_ms() + gd_screen_total_ms();
    snprintf(g->job.channel, sizeof(g->job.channel), "%s", tr_nearby_channel_id(ch));
    snprintf(g->job.name, sizeof(g->job.name), "%s", name);
    return NULL;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_screen_t *g = user;
    (void)answer_args;
    const char *why = NULL;
    bool changed = false;
    pthread_mutex_lock(&g->mu);
    if (tr_nearby_channel_incoming(ch)) why = admit(g, ch, ask);
    else changed = gd_screen_shot_opened(g, ch);
    pthread_cond_broadcast(&g->cond);
    pthread_mutex_unlock(&g->mu);
    if (why) tr_nearby_channel_close(ch, why);
    if (changed) gd_services_changed(g->services);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_screen_t *g = user;
    if (tr_nearby_channel_incoming(ch)) return; /* who asks has nothing to say */
    pthread_mutex_lock(&g->mu);
    const bool changed = gd_screen_shot_packet(g, ch, kind, data, len);
    pthread_mutex_unlock(&g->mu);
    if (changed) gd_services_changed(g->services);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_screen_t *g = user;
    bool changed = false;
    pthread_mutex_lock(&g->mu);
    if (!tr_nearby_channel_incoming(ch)) changed = gd_screen_shot_closed(g, ch, reason);
    else if (strcmp(g->job.channel, tr_nearby_channel_id(ch)) == 0) g->job.ended = true;
    pthread_cond_broadcast(&g->cond);
    pthread_mutex_unlock(&g->mu);
    if (changed) gd_services_changed(g->services);
}

/* ---- life ---- */

static void destroy(gd_screen_t *g) {
    gd_screen_shots_clear(g);
    pthread_cond_destroy(&g->cond);
    pthread_mutex_destroy(&g->mu);
    free(g);
}

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_screen_t *g = self;
    pthread_mutex_lock(&g->mu);
    g->stopping = true;
    pthread_cond_broadcast(&g->cond);
    pthread_mutex_unlock(&g->mu);
    pthread_join(g->clock, NULL);
    pthread_join(g->worker, NULL);
    destroy(g);
}

gd_screen_t *gd_screen_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_screen_t *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->services = s;
    g->n = gd_services_nearby(s);
    g->trust = trust;
    pthread_mutex_init(&g->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&g->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (pthread_create(&g->clock, NULL, clock_main, g) != 0) {
        destroy(g);
        return NULL;
    }
    if (pthread_create(&g->worker, NULL, worker_main, g) != 0) {
        pthread_mutex_lock(&g->mu);
        g->stopping = true;
        pthread_cond_broadcast(&g->cond);
        pthread_mutex_unlock(&g->mu);
        pthread_join(g->clock, NULL);
        destroy(g);
        return NULL;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_screen_state, .action = gd_screen_action, .stop = stop};
    if (gd_services_add(s, &ops, g)) return g;
    stop(g);
    return NULL;
}

void gd_screen_serve(gd_screen_t *g) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                         .on_close = on_close, .user = g, .fast_only = true};
    if (!tr_nearby_service_add(g->n, &service)) fprintf(stderr, "Screen picture: the service could not be added\n");
}

void gd_screen_source(gd_screen_t *g, gd_still_fn fn, void *user) {
    pthread_mutex_lock(&g->mu);
    g->still = fn;
    g->still_user = user;
    pthread_mutex_unlock(&g->mu);
}

bool gd_screen_has_source(gd_screen_t *g) {
    if (!g) return false;
    pthread_mutex_lock(&g->mu);
    bool has = g->still != NULL;
    pthread_mutex_unlock(&g->mu);
    return has;
}
