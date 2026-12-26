#include "services/gd_cast_source.h"

#include "services/gd_cast_net.h"

#include "tr_proc.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct gd_cast_source {
    atomic_int refs;
    uint64_t id;
    gd_cast_cache_t *cache;
    int fd; /* the file, or the download of a server without ranges */
    bool file;
    char url[GD_CAST_URL_MAX];
    bool allow_private;
    const char *type;
    bool playlist;
    atomic_llong size;
    atomic_int failures;
    atomic_bool cancel;
    /* The first request, on its own thread; `mu` guards what follows. */
    pthread_t thread;
    bool threaded;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool headed, done, failed, ranges, html;
    bool child_private;
    char final_url[GD_CAST_URL_MAX];
    uint64_t arrived;
    char first[8];
};

/* ---- types -------------------------------------------------------------------------------- */

static const struct {
    const char *type, *end;
} TYPES[] = {
    {"video/mp4", ".mp4"},        {"video/mp4", ".m4v"},        {"video/webm", ".webm"},
    {"video/ogg", ".ogv"},        {"video/x-matroska", ".mkv"}, {"video/quicktime", ".mov"},
    {"video/mp2t", ".ts"},        {"audio/mpeg", ".mp3"},       {"audio/mp4", ".m4a"},
    {"audio/aac", ".aac"},        {"audio/ogg", ".ogg"},        {"audio/ogg", ".opus"},
    {"audio/wav", ".wav"},        {"audio/flac", ".flac"},      {"audio/webm", ".weba"},
    {"image/jpeg", ".jpg"},       {"image/jpeg", ".jpeg"},      {"image/png", ".png"},
    {"image/gif", ".gif"},        {"image/webp", ".webp"},      {"text/vtt", ".vtt"},
    {"application/vnd.apple.mpegurl", ".m3u8"},
};
#define OTHER_TYPE "application/octet-stream"

static const char *type_of(const char *content_type, const char *path) {
    size_t n = content_type ? strcspn(content_type, "; ") : 0;
    for (size_t i = 0; n && i < sizeof(TYPES) / sizeof(TYPES[0]); ++i)
        if (strlen(TYPES[i].type) == n && strncasecmp(TYPES[i].type, content_type, n) == 0) return TYPES[i].type;
    size_t end = strcspn(path, strstr(path, "://") ? "?#" : "");
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); ++i) {
        size_t e = strlen(TYPES[i].end);
        if (end > e && strncasecmp(path + end - e, TYPES[i].end, e) == 0) return TYPES[i].type;
    }
    return OTHER_TYPE;
}

/* ---- sources ------------------------------------------------------------------------------ */

static atomic_ullong g_ids;

static gd_cast_source_t *source_new(gd_cast_cache_t *cache) {
    gd_cast_source_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    atomic_init(&s->refs, 1);
    s->id = atomic_fetch_add(&g_ids, 1) + 1;
    s->cache = cache;
    s->fd = -1;
    s->type = OTHER_TYPE;
    atomic_init(&s->size, -1);
    pthread_mutex_init(&s->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cv, &attr);
    pthread_condattr_destroy(&attr);
    return s;
}

gd_cast_source_t *gd_cast_source_ref(gd_cast_source_t *s) {
    atomic_fetch_add(&s->refs, 1);
    return s;
}

void gd_cast_source_unref(gd_cast_source_t *s) {
    if (!s || atomic_fetch_sub(&s->refs, 1) != 1) return;
    atomic_store(&s->cancel, true);
    if (s->threaded) pthread_join(s->thread, NULL);
    if (s->fd >= 0) {
        if (!s->file) gd_cast_cache_release(s->cache, s->arrived);
        close(s->fd);
    }
    gd_cast_cache_drop(s->cache, s->id);
    pthread_cond_destroy(&s->cv);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

static void note(gd_cast_source_t *s, bool ok, const atomic_bool *stop) {
    if (ok) {
        if (atomic_load(&s->failures) < 3) atomic_store(&s->failures, 0);
    } else if (!(stop && atomic_load(stop)) && !atomic_load(&s->cancel)) {
        atomic_fetch_add(&s->failures, 1);
    }
}

static bool first_head(gd_cast_get_t *g) {
    gd_cast_source_t *s = g->user;
    bool ranges = g->status == 206 && g->range_start == 0 && g->range_total > 0;
    if (g->status != 200 && !ranges) return false;
    pthread_mutex_lock(&s->mu);
    s->ranges = ranges;
    s->html = strncasecmp(g->type, "text/html", 9) == 0;
    s->type = type_of(g->type, g->final_url);
    atomic_store(&s->size, ranges ? g->range_total : g->length);
    snprintf(s->final_url, sizeof(s->final_url), "%s", g->final_url);
    s->child_private = g->allow_private && !g->saw_public;
    s->headed = true;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    return !s->html;
}

static bool first_body(gd_cast_get_t *g, const void *data, size_t len) {
    gd_cast_source_t *s = g->user;
    if (s->ranges && s->arrived + len > GD_CAST_BLOCK) return false;
    if (!gd_cast_cache_reserve(s->cache, len)) return false;
    if (pwrite(s->fd, data, len, (off_t)s->arrived) != (ssize_t)len) {
        gd_cast_cache_release(s->cache, len);
        return false;
    }
    pthread_mutex_lock(&s->mu);
    for (size_t i = 0; s->arrived + i < sizeof(s->first) && i < len; ++i)
        s->first[s->arrived + i] = ((const char *)data)[i];
    s->arrived += len;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    return true;
}

static void *first_request(void *arg) {
    gd_cast_source_t *s = arg;
    gd_cast_get_t g = {.url = s->url, .allow_private = s->allow_private, .range = "0-1048575", .stop = &s->cancel,
               .head = first_head, .body = first_body, .user = s};
    bool ok = gd_cast_get(&g);
    int64_t size = atomic_load(&s->size);
    pthread_mutex_lock(&s->mu);
    if (ok && s->headed && s->ranges)
        ok = s->arrived == (uint64_t)(size < (int64_t)GD_CAST_BLOCK ? size : (int64_t)GD_CAST_BLOCK);
    else if (ok && s->headed && size < 0)
        atomic_store(&s->size, (long long)s->arrived);
    else if (ok && s->headed)
        ok = (uint64_t)size == s->arrived;
    s->failed = !ok || !s->headed;
    if (s->failed && !atomic_load(&s->cancel)) atomic_store(&s->failures, 3); /* one download only */
    s->done = true;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    return NULL;
}

/* Under s->mu: a short wait, false once stopped. */
static bool await(gd_cast_source_t *s, const atomic_bool *stop) {
    if ((stop && atomic_load(stop)) || atomic_load(&s->cancel)) return false;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_nsec += 100000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_nsec -= 1000000000L;
        ts.tv_sec++;
    }
    pthread_cond_timedwait(&s->cv, &s->mu, &ts);
    return true;
}

/* NULL unless it could be opened; *html when the address is a web page. */
static gd_cast_source_t *open_address(gd_cast_cache_t *cache, const char *url, bool allow_private,
                                      const atomic_bool *stop, bool *html, bool *child_private) {
    char host[256];
    *html = false;
    if (!gd_cast_url_ok(url, host, sizeof(host))) return NULL;
    gd_cast_source_t *s = source_new(cache);
    if (!s) return NULL;
    snprintf(s->url, sizeof(s->url), "%s", url);
    s->allow_private = allow_private;
    s->fd = gd_cast_tmpfile();
    s->threaded = s->fd >= 0 && pthread_create(&s->thread, NULL, first_request, s) == 0;
    bool ok = false;
    if (s->threaded) {
        pthread_mutex_lock(&s->mu);
        /* The headers, and enough to know a playlist; all of a first block with ranges. */
        while (!s->done && !(s->headed && !s->ranges && !s->html && s->arrived >= 7))
            if (!await(s, stop)) break;
        *html = s->headed && s->html;
        *child_private = s->child_private;
        s->playlist = s->arrived >= 7 && memcmp(s->first, "#EXTM3U", 7) == 0;
        if (s->playlist) s->type = "application/vnd.apple.mpegurl";
        ok = s->headed && !s->html && !(s->done && s->failed) && (s->done || !s->ranges);
        bool ranges = ok && s->ranges;
        pthread_mutex_unlock(&s->mu);
        if (ranges) { /* the first block goes to the others, the download file goes */
            pthread_join(s->thread, NULL);
            s->threaded = false;
            unsigned char *block = malloc(s->arrived ? s->arrived : 1);
            if (block && pread(s->fd, block, s->arrived, 0) == (ssize_t)s->arrived && !s->playlist)
                gd_cast_cache_put(cache, s->id, 0, block, s->arrived);
            free(block);
            gd_cast_cache_release(cache, s->arrived);
            close(s->fd);
            s->fd = -1;
        }
    }
    if (ok) return s;
    gd_cast_source_unref(s);
    return NULL;
}

gd_cast_source_t *gd_cast_source_open_part(gd_cast_cache_t *cache, const char *url, bool allow_private,
                                           const atomic_bool *stop) {
    bool html, child;
    return open_address(cache, url, allow_private, stop, &html, &child);
}

static gd_cast_source_t *fail(const char **reason, const char *why, char *err, size_t cap, const char *text) {
    if (reason) *reason = why;
    if (err && cap) snprintf(err, cap, "%s", text);
    return NULL;
}

/* Takes `fd` over, -1 included; `name` tells the type. */
static gd_cast_source_t *from_fd(gd_cast_cache_t *cache, int fd, const char *name, const char **reason, char *err,
                                 size_t cap) {
    struct stat st;
    char first[7] = "";
    if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (fd >= 0) close(fd);
        return fail(reason, "unavailable", err, cap, "This file cannot be opened.");
    }
    if (pread(fd, first, 7, 0) == 7 && memcmp(first, "#EXTM3U", 7) == 0) {
        close(fd);
        return fail(reason, "unavailable", err, cap, "A playlist file cannot be cast. Use its address.");
    }
    gd_cast_source_t *s = source_new(cache);
    if (!s) {
        close(fd);
        return fail(reason, "unavailable", err, cap, "Not enough memory.");
    }
    s->fd = fd;
    s->file = true;
    s->type = type_of(NULL, name);
    atomic_store(&s->size, (long long)st.st_size);
    return s;
}

static gd_cast_source_t *open_file(gd_cast_cache_t *cache, const char *path, const char **reason, char *err,
                                   size_t cap) {
    return from_fd(cache, open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC), path, reason, err, cap);
}

gd_cast_source_t *gd_cast_source_open_fd(gd_cast_cache_t *cache, int fd, const char *name) {
    const char *reason = NULL;
    char err[96];
    return from_fd(cache, fd, name, &reason, err, sizeof(err));
}

/* The one address yt-dlp finds in a web page. */
static bool from_page(const char *url, const atomic_bool *stop, char *out, size_t cap) {
    const char *const argv[] = {"yt-dlp", "--no-playlist", "--no-warnings", "-f", "b[ext=mp4]/b", "-g", "--",
                                url, NULL};
    char *text = NULL;
    size_t len = 0;
    int code = -1;
    if (tr_proc_capture_cancellable(argv, 30000, 64 * 1024, false, stop, &text, &len, &code) != 0) return false;
    bool ok = false;
    if (code == 0 && text) {
        size_t n = strcspn(text, "\r\n");
        char host[256];
        if (n > 0 && n < cap) {
            memcpy(out, text, n);
            out[n] = '\0';
            ok = gd_cast_url_ok(out, host, sizeof(host));
        }
    }
    free(text);
    return ok;
}

gd_cast_source_t *gd_cast_source_open(gd_cast_cache_t *cache, const char *what, const atomic_bool *stop,
                                      const char **reason, char *err, size_t err_cap) {
    if (reason) *reason = NULL;
    if (!cache || !what || !what[0]) return fail(reason, "unavailable", err, err_cap, "Nothing to cast.");
    if (!strstr(what, "://")) return open_file(cache, what, reason, err, err_cap);
    char host[256];
    if (!gd_cast_url_ok(what, host, sizeof(host)))
        return fail(reason, "unavailable", err, err_cap,
                    "Only http and https addresses without a name or password can be cast.");
    bool html = false, child = false;
    gd_cast_source_t *s = open_address(cache, what, gd_cast_url_private(what), stop, &html, &child);
    if (!s && html) {
        if (!tr_proc_find_in_path("yt-dlp"))
            return fail(reason, "unavailable", err, err_cap, GD_CAST_NOT_INSTALLED);
        char found[GD_CAST_URL_MAX];
        if (!from_page(what, stop, found, sizeof(found)))
            return fail(reason, "unavailable", err, err_cap, "No video was found on this page.");
        bool again = false, unused = false;
        s = open_address(cache, found, child, stop, &again, &unused);
    }
    if (!s) return fail(reason, "connection", err, err_cap, "This address cannot be reached.");
    return s;
}

uint64_t gd_cast_source_id(const gd_cast_source_t *s) { return s->id; }
int64_t gd_cast_source_size(const gd_cast_source_t *s) { return atomic_load(&s->size); }
const char *gd_cast_source_type(const gd_cast_source_t *s) { return s->type; }
bool gd_cast_source_playlist(const gd_cast_source_t *s) { return s->playlist; }
bool gd_cast_source_spooled(const gd_cast_source_t *s) { return !s->file && !s->ranges; }

const char *gd_cast_source_reason(const gd_cast_source_t *s) {
    return atomic_load(&s->failures) >= 3 ? "connection" : NULL;
}

bool gd_cast_source_reaches(const gd_cast_source_t *s, uint64_t offset) {
    if (!gd_cast_source_spooled(s) || offset == 0) return true;
    gd_cast_source_t *m = (gd_cast_source_t *)s;
    pthread_mutex_lock(&m->mu);
    bool ok = offset < m->arrived;
    pthread_mutex_unlock(&m->mu);
    return ok;
}

bool gd_cast_source_direct(gd_cast_source_t *s, uint64_t offset, void *buf, size_t len, const atomic_bool *stop,
                           ssize_t *out) {
    if (!s->file && s->ranges) return false;
    if (!s->file) {
        pthread_mutex_lock(&s->mu);
        while (offset >= s->arrived && !s->done)
            if (!await(s, stop)) break;
        uint64_t have = s->arrived;
        bool done = s->done, failed = s->failed;
        pthread_mutex_unlock(&s->mu);
        if (offset >= have) {
            *out = done && !failed ? 0 : -1;
            return true;
        }
        if (len > have - offset) len = (size_t)(have - offset);
    }
    ssize_t n;
    do {
        n = pread(s->fd, buf, len, (off_t)offset);
    } while (n < 0 && errno == EINTR);
    *out = n;
    return true;
}

typedef struct {
    unsigned char *buf;
    size_t len, cap;
    uint64_t offset;
} into_t;

static bool block_head(gd_cast_get_t *g) {
    into_t *in = g->user;
    return g->status == 206 && g->range_start == (long long)in->offset;
}

static bool into_body(gd_cast_get_t *g, const void *data, size_t len) {
    into_t *in = g->user;
    if (len > in->cap - in->len) return false;
    memcpy(in->buf + in->len, data, len);
    in->len += len;
    return true;
}

bool gd_cast_source_fetch(gd_cast_source_t *s, uint64_t offset, size_t len, void *buf, const atomic_bool *stop) {
    char range[64];
    snprintf(range, sizeof(range), "%llu-%llu", (unsigned long long)offset,
             (unsigned long long)(offset + len - 1));
    into_t in = {.buf = buf, .cap = len, .offset = offset};
    gd_cast_get_t g = {.url = s->url, .allow_private = s->allow_private, .range = range, .stop = &s->cancel,
               .stop2 = stop, .head = block_head, .body = into_body, .user = &in};
    bool ok = gd_cast_get(&g) && g.headed && in.len == len;
    note(s, ok, stop);
    return ok;
}

static bool text_head(gd_cast_get_t *g) { return g->status == 200; }

/* Grows as it comes, up to the limit of a playlist. */
static bool text_body(gd_cast_get_t *g, const void *data, size_t len) {
    into_t *in = g->user;
    if (len > GD_CAST_PLAYLIST_MAX - in->len) return false;
    if (in->len + len >= in->cap) {
        size_t cap = (in->len + len) * 2 + 1;
        unsigned char *p = realloc(in->buf, cap);
        if (!p) return false;
        in->buf = p;
        in->cap = cap;
    }
    memcpy(in->buf + in->len, data, len);
    in->len += len;
    return true;
}

char *gd_cast_source_text(gd_cast_source_t *s, const atomic_bool *stop, size_t *len, char *base,
                          bool *allow_private) {
    if (s->file) return NULL;
    into_t in = {0};
    gd_cast_get_t g = {.url = s->url, .allow_private = s->allow_private, .stop = &s->cancel, .stop2 = stop,
               .head = text_head, .body = text_body, .user = &in};
    bool ok = gd_cast_get(&g) && g.headed && in.len >= 7 && memcmp(in.buf, "#EXTM3U", 7) == 0;
    note(s, ok, stop);
    if (!ok) {
        free(in.buf);
        return NULL;
    }
    in.buf[in.len] = '\0';
    *len = in.len;
    snprintf(base, GD_CAST_URL_MAX, "%s", g.final_url);
    *allow_private = g.allow_private;
    return (char *)in.buf;
}
