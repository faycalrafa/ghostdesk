#include "gd_cast_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CACHE_BLOCKS 512u
#define TELL_MS 5000
#define TICK_MS 200

/* The real clock, which timed waits need. */
static int64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#ifdef GD_CAST_TEST_HOOKS
static _Atomic int64_t g_ahead;

void gd_cast_test_advance(int64_t ms) { atomic_fetch_add(&g_ahead, ms); }
#endif

int64_t gd_cast_now(void) {
#ifdef GD_CAST_TEST_HOOKS
    return monotonic_ms() + atomic_load(&g_ahead);
#else
    return monotonic_ms();
#endif
}

/* ---- the clock ---- */

int64_t gd_cast_clock_pos(const gd_cast_clock_t *k, int64_t now) {
    int64_t pos = k->pos + (k->playing && k->started ? now - k->at : 0);
    if (k->dur > 0 && pos > k->dur) pos = k->dur;
    return pos < 0 ? 0 : pos;
}

bool gd_cast_clock_do(gd_cast_clock_t *k, const char *what, int64_t pos, int64_t now) {
    int64_t here = gd_cast_clock_pos(k, now);
    if (strcmp(what, "play") == 0) {
        if (k->dur > 0 && here >= k->dur) here = 0; /* from the start again */
        k->playing = true;
    } else if (strcmp(what, "pause") == 0) {
        k->playing = false;
    } else if (strcmp(what, "seek") == 0 && pos >= 0 && pos < (1ll << 50)) {
        here = k->dur > 0 && pos > k->dur ? k->dur : pos;
    } else {
        return false;
    }
    k->pos = here;
    k->at = now;
    return true;
}

/* ---- ends ---- */

static void send_stop(tr_nearby_channel_t *ch) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "cmd");
    tr_jb_kv_str(&jb, "do", "stop");
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

void gd_cast_leave(gd_cast_t *c, recv_t *r, const char *why, int64_t grace) {
    (void)c;
    if (!r->used || r->closed) return;
    r->closed = true;
    snprintf(r->state, sizeof(r->state), "closed");
    snprintf(r->why, sizeof(r->why), "%s", why);
    r->until = gd_cast_now() + grace;
    if (!r->ch) return;
    if (grace) send_stop(r->ch);
    tr_nearby_channel_close(r->ch, "ended");
    tr_nearby_channel_unref(r->ch);
    r->ch = NULL;
}

void gd_cast_end(gd_cast_t *c, const char *why, const char *error) {
    if (c->phase != OPENING && c->phase != CASTING) return;
    c->phase = c->phase == OPENING && why[0] ? FAILED : ENDED;
    c->gen++;
    atomic_store(&c->abort, true);
    if (c->what_fd >= 0) close(c->what_fd); /* never reached the worker */
    c->what_fd = -1;
    snprintf(c->why, sizeof(c->why), "%s", why);
    snprintf(c->error, sizeof(c->error), "%s", error);
    c->clock.pos = gd_cast_clock_pos(&c->clock, gd_cast_now());
    c->clock.playing = false;
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) gd_cast_leave(c, &c->recv[i], "", GRACE_MS);
    c->free_at = gd_cast_now() + GRACE_MS;
    pthread_cond_signal(&c->cond);
}

/* ---- opening and freeing: the worker's, without the lock ---- */

static bool load(asset_t *a, const char *web, const char *name) {
    char path[PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/%s", web, name) >= (int)sizeof(path)) return false;
    FILE *f = fopen(path, "rbe");
    if (!f) return false;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len > 0 && len < (4 << 20) && fseek(f, 0, SEEK_SET) == 0 && (a->data = malloc((size_t)len)) &&
        fread(a->data, 1, (size_t)len, f) != (size_t)len) {
        free(a->data);
        a->data = NULL;
    }
    fclose(f);
    a->len = a->data ? (size_t)len : 0;
    return a->data != NULL;
}

/* A minified package has ghost.js beside the player; a source tree has it one folder up. */
static bool load_player(asset_t *a, const char *web) {
    return load(&a[0], web, "cast/index.html") && load(&a[1], web, "cast/cast.css") &&
           load(&a[2], web, "cast/cast.js") &&
           (load(&a[3], web, "cast/ghost.js") || load(&a[3], web, "ghost.js")) && load(&a[4], web, "ghost.css") &&
           load(&a[5], web, "cast/hls.light.min.js");
}

/* The last part of the path, as valid UTF-8 without control characters. */
static void title_of(const char *what, char out[TITLE_CAP]) {
    const bool address = strstr(what, "://") != NULL;
    const char *from = address ? strstr(what, "://") + 3 : what;
    size_t end = address ? strcspn(from, "?#") : strlen(from);
    while (end > 0 && from[end - 1] == '/') --end;
    size_t begin = end;
    while (begin > 0 && from[begin - 1] != '/') --begin;
    const unsigned char *s = (const unsigned char *)from + begin;
    size_t left = end - begin, n = 0;
    while (left > 0) {
        size_t len = *s < 0x80 ? 1 : (*s & 0xe0) == 0xc0 && *s >= 0xc2 ? 2 : (*s & 0xf0) == 0xe0 ? 3
                                 : (*s & 0xf8) == 0xf0 && *s <= 0xf4   ? 4 : 0;
        bool ok = len > 0 && len <= left && *s >= 0x20 && *s != 0x7f;
        for (size_t i = 1; ok && i < len; ++i) ok = (s[i] & 0xc0) == 0x80;
        if (!ok) len = 1;
        if (n + len >= TITLE_CAP) break;
        if (ok) memcpy(out + n, s, len);
        else out[n] = '?';
        n += len;
        s += len;
        left -= len;
    }
    out[n] = '\0';
    if (!n) snprintf(out, TITLE_CAP, "Video");
}

/* With the lock held, and released around it: what a cast had goes. */
static void teardown(gd_cast_t *c) {
    gd_cast_http_t *http = c->http;
    gd_cast_source_t *source = c->source;
    gd_cast_cache_t *cache = c->cache;
    c->http = NULL;
    c->source = NULL;
    c->cache = NULL;
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) c->recv[i].http = -1;
    pthread_mutex_unlock(&c->mu);
    gd_cast_http_free(http); /* first: its threads read all the rest */
    gd_cast_source_unref(source);
    gd_cast_cache_free(cache);
    for (size_t i = 0; i < ASSETS; ++i) {
        free(c->asset[i].data);
        c->asset[i] = (asset_t){0};
    }
    pthread_mutex_lock(&c->mu);
}

/* With the lock held, and released while it fetches. */
static void open_cast(gd_cast_t *c) {
    const uint32_t gen = c->gen;
    char what[GD_CAST_URL_MAX], web[PATH_MAX], err[200] = "", title[TITLE_CAP];
    snprintf(what, sizeof(what), "%s", c->what);
    snprintf(web, sizeof(web), "%s", c->web);
    const bool shared = c->shared;
    int fd = c->what_fd; /* ours now */
    c->what_fd = -1;
    atomic_store(&c->abort, false);
    pthread_mutex_unlock(&c->mu);

    const char *why = NULL;
    bool live = false;
    gd_cast_cache_t *cache = gd_cast_cache_new(CACHE_BLOCKS);
    gd_cast_source_t *source = NULL;
    if (cache && !shared) source = gd_cast_source_open(cache, what, &c->abort, &why, err, sizeof(err));
    if (cache && shared) {
        source = gd_cast_source_open_fd(cache, fd, what);
        fd = -1;
        if (!source) why = "unavailable", snprintf(err, sizeof(err), "This file cannot be opened.");
    }
    if (fd >= 0) close(fd);
    if (!source && !why) why = "unavailable", snprintf(err, sizeof(err), "Not enough memory.");
    if (source && gd_cast_source_playlist(source)) {
        char base[GD_CAST_URL_MAX];
        bool allow_private;
        size_t len;
        char *text = gd_cast_source_text(source, &c->abort, &len, base, &allow_private);
        if (!text) why = "connection", snprintf(err, sizeof(err), "This address cannot be reached.");
        else if (gd_cast_hls_drm(text))
            why = "drm", snprintf(err, sizeof(err), "This service protects its videos. They cannot be cast.");
        else live = strstr(text, "#EXTINF") && !strstr(text, "#EXT-X-ENDLIST");
        free(text);
    }
    asset_t asset[ASSETS] = {0};
    if (!why && !load_player(asset, web))
        why = "unavailable", snprintf(err, sizeof(err), "The player is missing from this installation.");
    title_of(what, title);

    pthread_mutex_lock(&c->mu);
    gd_cast_http_t *http = NULL;
    if (gen == c->gen && !why) {
        memcpy(c->asset, asset, sizeof(asset));
        memset(asset, 0, sizeof(asset));
        const gd_cast_http_ops_t ops = {.asset = gd_cast_on_asset, .clock = gd_cast_on_clock, .state = gd_cast_on_state, .user = c};
        http = gd_cast_http_new(cache, source, &ops);
        if (!http) why = "unavailable", snprintf(err, sizeof(err), "The cast could not be started.");
    }
    if (gen != c->gen || why) {
        if (gen == c->gen) gd_cast_end(c, why, err);
        pthread_mutex_unlock(&c->mu);
        gd_cast_source_unref(source);
        gd_cast_cache_free(cache);
        for (size_t i = 0; i < ASSETS; ++i) free(asset[i].data);
        pthread_mutex_lock(&c->mu);
        for (size_t i = 0; i < ASSETS; ++i) {
            free(c->asset[i].data);
            c->asset[i] = (asset_t){0};
        }
        return;
    }
    c->cache = cache;
    c->source = source;
    c->http = http;
    c->live = live;
    snprintf(c->title, sizeof(c->title), "%s", title);
    const char *mime = gd_cast_source_type(source);
    snprintf(c->mime, sizeof(c->mime), "%s", mime);
    snprintf(c->kind, sizeof(c->kind), "%s",
             strncmp(mime, "audio/", 6) == 0 ? "audio" : strncmp(mime, "image/", 6) == 0 ? "image" : "video");
    c->phase = CASTING;
    c->told = gd_cast_now();
}

/* With the lock held. */
static void ask(gd_cast_t *c, recv_t *r) {
    char token[GD_CAST_TOKEN_LEN + 1], err[128];
    unsigned place;
    r->asked = true;
    /* The token serves nobody until the connection says which address it goes to. */
    if (!gd_cast_http_add(c->http, 0, token, &place)) {
        gd_cast_leave(c, r, "full", 0);
        return;
    }
    r->http = (int)place;
    tr_jb_t jb;
    tr_jb_init(&jb, 384);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "port", gd_cast_http_port(c->http));
    tr_jb_kv_str(&jb, "token", token);
    tr_jb_kv_str(&jb, "title", c->title);
    tr_jb_kv_str(&jb, "kind", c->kind);
    tr_jb_kv_str(&jb, "mime", c->mime);
    tr_jb_kv_bool(&jb, "live", c->live);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    if (!args || !tr_nearby_channel_open(c->n, r->id, SERVICE, args, NULL, r->channel, err, sizeof(err)))
        gd_cast_leave(c, r, "connection", 0);
    if (args) explicit_bzero(args, strlen(args));
    explicit_bzero(token, sizeof(token));
    free(args);
}

/* With the lock held; true when what the hub shows changed. */
static bool tick(gd_cast_t *c) {
    const int64_t now = gd_cast_now();
    const char *broken = gd_cast_http_reason(c->http);
    if (broken) {
        gd_cast_end(c, broken,
                    strcmp(broken, "drm") == 0 ? "This service protects its videos. They cannot be cast."
                                               : "The connection to the video was lost.");
        return true;
    }
    bool changed = false;
    int live = 0;
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) {
        recv_t *r = &c->recv[i];
        if (!r->used) continue;
        if (!r->closed && !r->asked) ask(c, r), changed = true;
        if (!r->closed && r->ch && now >= r->until) gd_cast_leave(c, r, "left", 0), changed = true;
        if (r->closed && r->http >= 0 && now >= r->until) {
            gd_cast_http_remove(c->http, (unsigned)r->http);
            r->http = -1;
        }
        live += !r->closed;
    }
    if (!live) {
        gd_cast_end(c, "", "");
        return true;
    }
    if (c->clock.playing && c->clock.dur > 0 && gd_cast_clock_pos(&c->clock, now) >= c->clock.dur) {
        (void)gd_cast_clock_do(&c->clock, "pause", 0, now);
        gd_cast_tell(c);
        changed = true;
    }
    if (now - c->told >= TELL_MS) gd_cast_tell(c);
    return changed;
}

static void *worker_main(void *arg) {
    gd_cast_t *c = arg;
    pthread_mutex_lock(&c->mu);
    while (!c->stopping) {
        bool changed = false;
        if (c->http && c->phase != CASTING && (c->phase == OPENING || gd_cast_now() >= c->free_at)) teardown(c);
        if (c->phase == OPENING && !c->http) {
            open_cast(c);
            changed = true;
        }
        if (c->phase == CASTING) changed = tick(c) || changed;
        if (changed) {
            pthread_mutex_unlock(&c->mu);
            gd_services_changed(c->services);
            pthread_mutex_lock(&c->mu);
            continue;
        }
        const int64_t until = monotonic_ms() + TICK_MS;
        const struct timespec ts = {.tv_sec = until / 1000, .tv_nsec = until % 1000 * 1000000};
        pthread_cond_timedwait(&c->cond, &c->mu, &ts);
    }
    teardown(c);
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

/* ---- life ---- */

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_cast_t *c = self;
    atomic_store(&c->quitting, true); /* ends an open file dialog */
    pthread_mutex_lock(&c->mu);
    c->stopping = true;
    atomic_store(&c->abort, true);
    pthread_cond_signal(&c->cond);
    pthread_mutex_unlock(&c->mu);
    pthread_join(c->worker, NULL);
    if (c->picking) pthread_join(c->picker, NULL);
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) tr_nearby_channel_unref(c->recv[i].ch);
    for (size_t i = 0; i < SHOWN_MAX; ++i) tr_nearby_channel_unref(c->shown[i].ch);
    if (c->what_fd >= 0) close(c->what_fd);
    pthread_cond_destroy(&c->cond);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

void gd_cast_web(gd_cast_t *c, const char *dir) {
    pthread_mutex_lock(&c->mu);
    snprintf(c->web, sizeof(c->web), "%s", dir);
    pthread_mutex_unlock(&c->mu);
}

gd_cast_t *gd_cast_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_cast_t *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->services = s;
    c->n = gd_services_nearby(s);
    c->trust = trust;
    c->what_fd = -1;
    snprintf(c->web, sizeof(c->web), "web");
    pthread_mutex_init(&c->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&c->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (pthread_create(&c->worker, NULL, worker_main, c) != 0) {
        pthread_cond_destroy(&c->cond);
        pthread_mutex_destroy(&c->mu);
        free(c);
        return NULL;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_cast_state, .action = gd_cast_action, .stop = stop};
    if (!gd_services_add(s, &ops, c)) {
        stop(c);
        return NULL;
    }
    return c;
}

