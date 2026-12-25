#include "services/gd_cast_hls.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define OUTPUT_MAX (16u << 20)
#define SPOOLED_MAX 8 /* parts of a server without ranges kept at once */

typedef struct {
    uint64_t n; /* 0: free */
    uint64_t used;
    char *url;
    bool allow_private;
    bool opening;
    gd_cast_source_t *source;
} entry_t;

struct gd_cast_hls {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    gd_cast_cache_t *cache;
    uint64_t last, clock;
    int failures;
    bool dead;
    entry_t entry[GD_CAST_HLS_ENTRIES];
};

gd_cast_hls_t *gd_cast_hls_new(gd_cast_cache_t *cache) {
    gd_cast_hls_t *h = calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->cache = cache;
    pthread_mutex_init(&h->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&h->cv, &attr);
    pthread_condattr_destroy(&attr);
    return h;
}

void gd_cast_hls_free(gd_cast_hls_t *h) {
    if (!h) return;
    for (size_t i = 0; i < GD_CAST_HLS_ENTRIES; ++i) {
        gd_cast_source_unref(h->entry[i].source);
        free(h->entry[i].url);
    }
    pthread_cond_destroy(&h->cv);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

bool gd_cast_hls_drm(const char *text) {
    static const char *const marks[] = {"METHOD=SAMPLE-AES", "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed",
                                        "com.widevine", "com.apple.streamingkeydelivery",
                                        "com.microsoft.playready", "skd://"};
    for (const char *line = text; *line;) {
        size_t n = strcspn(line, "\n");
        if (strncmp(line, "#EXT-X-KEY:", 11) == 0 || strncmp(line, "#EXT-X-SESSION-KEY:", 19) == 0) {
            for (size_t m = 0; m < sizeof(marks) / sizeof(marks[0]); ++m) {
                size_t len = strlen(marks[m]);
                for (size_t i = 0; i + len <= n; ++i)
                    if (strncasecmp(line + i, marks[m], len) == 0) return true;
            }
        }
        line += n + (line[n] == '\n');
    }
    return false;
}

/* The number of an address, a new one when it has none; 0 for one that is never fetched. */
static uint64_t number(gd_cast_hls_t *h, const char *base, const char *ref, size_t ref_len,
                       bool allow_private) {
    char raw[GD_CAST_URL_MAX], url[GD_CAST_URL_MAX];
    if (ref_len == 0 || ref_len >= sizeof(raw)) return 0;
    memcpy(raw, ref, ref_len);
    raw[ref_len] = '\0';
    if (!gd_cast_url_resolve(base, raw, url, sizeof(url))) return 0;

    pthread_mutex_lock(&h->mu);
    entry_t *old = NULL;
    for (size_t i = 0; i < GD_CAST_HLS_ENTRIES; ++i) {
        entry_t *e = &h->entry[i];
        if (e->n && e->allow_private == allow_private && strcmp(e->url, url) == 0) {
            e->used = ++h->clock;
            uint64_t n = e->n;
            pthread_mutex_unlock(&h->mu);
            return n;
        }
        if (!e->opening && (!old || (old->n && (!e->n || e->used < old->used)))) old = e;
    }
    uint64_t n = 0;
    gd_cast_source_t *gone = NULL;
    char *copy = old ? strdup(url) : NULL;
    if (copy) {
        gone = old->source;
        free(old->url);
        n = ++h->last;
        *old = (entry_t){.n = n, .used = ++h->clock, .url = copy, .allow_private = allow_private};
    }
    pthread_mutex_unlock(&h->mu);
    gd_cast_source_unref(gone);
    return n;
}

typedef struct {
    char *p;
    size_t len, cap;
    bool failed;
} text_t;

static void put(text_t *t, const char *s, size_t n) {
    if (t->failed || t->len + n >= OUTPUT_MAX) {
        t->failed = true;
        return;
    }
    if (t->len + n >= t->cap) {
        size_t cap = (t->len + n) * 2 + 1;
        char *p = realloc(t->p, cap);
        if (!p) {
            t->failed = true;
            return;
        }
        t->p = p;
        t->cap = cap;
    }
    memcpy(t->p + t->len, s, n);
    t->len += n;
    t->p[t->len] = '\0';
}

static void put_part(text_t *t, const char *prefix, uint64_t n) {
    char digits[24];
    int len = snprintf(digits, sizeof(digits), "%llu", (unsigned long long)n);
    put(t, prefix, strlen(prefix));
    put(t, digits, (size_t)len);
}

char *gd_cast_hls_rewrite(gd_cast_hls_t *h, const char *text, const char *base, bool allow_private,
                          const char *prefix, size_t *len) {
    text_t out = {0};
    for (const char *line = text; *line && !out.failed;) {
        size_t n = strcspn(line, "\n");
        const char *next = line + n + (line[n] == '\n');
        while (n && (line[n - 1] == '\r' || line[n - 1] == ' ' || line[n - 1] == '\t')) --n;
        while (n && (*line == ' ' || *line == '\t')) ++line, --n;
        /* These name addresses in other ways and nothing needs them to play. */
        if (strncmp(line, "#EXT-X-DATERANGE:", 17) == 0 || strncmp(line, "#EXT-X-CONTENT-STEERING:", 24) == 0) {
            line = next;
            continue;
        }
        if (n && line[0] == '#') {
            size_t done = 0;
            for (size_t i = 0; i + 5 <= n; ++i) {
                if (memcmp(line + i, "URI=\"", 5) != 0) continue;
                const char *from = line + i + 5;
                const char *end = memchr(from, '"', (size_t)(line + n - from));
                size_t ref = end ? (size_t)(end - from) : (size_t)(line + n - from);
                put(&out, line + done, i + 5 - done);
                put_part(&out, prefix, number(h, base, from, ref, allow_private));
                done = i + 5 + ref;
                i = done - 1;
            }
            put(&out, line + done, n - done);
        } else if (n) {
            put_part(&out, prefix, number(h, base, line, n, allow_private));
        }
        put(&out, "\n", 1);
        line = next;
    }
    if (out.failed) {
        free(out.p);
        return NULL;
    }
    *len = out.len;
    return out.p;
}

static entry_t *entry_of(gd_cast_hls_t *h, uint64_t n) {
    for (size_t i = 0; n && i < GD_CAST_HLS_ENTRIES; ++i)
        if (h->entry[i].n == n) return &h->entry[i];
    return NULL;
}

/* Under h->mu. */
static void count(gd_cast_hls_t *h, bool ok) {
    if (ok) h->failures = 0;
    else if (++h->failures >= 3) h->dead = true;
}

void gd_cast_hls_note(gd_cast_hls_t *h, uint64_t n, bool ok) {
    gd_cast_source_t *gone = NULL;
    pthread_mutex_lock(&h->mu);
    count(h, ok);
    entry_t *e = entry_of(h, n);
    if (!ok && e && e->source && gd_cast_source_spooled(e->source)) {
        gone = e->source;
        e->source = NULL;
    }
    pthread_mutex_unlock(&h->mu);
    gd_cast_source_unref(gone);
}

bool gd_cast_hls_dead(gd_cast_hls_t *h) {
    pthread_mutex_lock(&h->mu);
    bool dead = h->dead;
    pthread_mutex_unlock(&h->mu);
    return dead;
}

/* Under h->mu: the oldest download file to let go of when there are too many. */
static gd_cast_source_t *spare(gd_cast_hls_t *h, const entry_t *keep) {
    entry_t *old = NULL;
    int spooled = 0;
    for (size_t i = 0; i < GD_CAST_HLS_ENTRIES; ++i) {
        entry_t *e = &h->entry[i];
        if (!e->source || !gd_cast_source_spooled(e->source)) continue;
        ++spooled;
        if (e != keep && (!old || e->used < old->used)) old = e;
    }
    if (spooled <= SPOOLED_MAX || !old) return NULL;
    gd_cast_source_t *gone = old->source;
    old->source = NULL;
    return gone;
}

gd_cast_source_t *gd_cast_hls_part(gd_cast_hls_t *h, uint64_t n, const atomic_bool *stop, bool *known) {
    gd_cast_source_t *got = NULL, *gone = NULL;
    pthread_mutex_lock(&h->mu);
    entry_t *e = entry_of(h, n);
    *known = e != NULL;
    while (e && e->opening && !(stop && atomic_load(stop))) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += 1;
        pthread_cond_timedwait(&h->cv, &h->mu, &ts);
        e = entry_of(h, n);
    }
    if (e && !e->opening) {
        e->used = ++h->clock;
        if (!e->source && !h->dead) {
            /* An entry being opened is never given to another address. */
            e->opening = true;
            pthread_mutex_unlock(&h->mu);
            gd_cast_source_t *s = gd_cast_source_open_part(h->cache, e->url, e->allow_private, stop);
            pthread_mutex_lock(&h->mu);
            e->opening = false;
            e->source = s;
            if (!(stop && atomic_load(stop))) count(h, s != NULL);
            if (s) gone = spare(h, e);
            pthread_cond_broadcast(&h->cv);
        }
        if (e->source) got = gd_cast_source_ref(e->source);
    }
    pthread_mutex_unlock(&h->mu);
    gd_cast_source_unref(gone);
    return got;
}
