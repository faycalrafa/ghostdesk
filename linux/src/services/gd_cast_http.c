#include "services/gd_cast_http.h"

#include "services/gd_cast_hls.h"
#include "tailhttp/tailhttp_internal.h" /* to stream: tailhttp answers only whole bodies */

#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>

#define HEADERS "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
#define PLAYLIST "application/vnd.apple.mpegurl"
#define CHUNK 65536u

typedef struct {
    bool used;
    char token[GD_CAST_TOKEN_LEN + 1];
    char ip[INET_ADDRSTRLEN];
    unsigned serial; /* tells a later receiver in the same place apart */
    int fd[GD_CAST_REQUESTS]; /* sockets being answered, -1 for none */
} receiver_t;

struct gd_cast_http {
    tailhttp_server_t *server;
    gd_cast_cache_t *cache;
    gd_cast_source_t *source;
    gd_cast_hls_t *hls;
    gd_cast_http_ops_t ops;
    atomic_bool stop, drm;
    pthread_mutex_t mu;
    unsigned serial;
    receiver_t receiver[GD_CAST_RECEIVERS];
};

/* One request that was let in. */
typedef struct {
    gd_cast_http_t *h;
    tailhttp_conn_t *conn;
    const tailhttp_req_t *req;
    unsigned index, serial;
    char token[GD_CAST_TOKEN_LEN + 1];
} ask_t;

static void say(tailhttp_conn_t *conn, int status, const char *text, const char *extra) {
    char headers[256];
    snprintf(headers, sizeof(headers), HEADERS "%s", extra ? extra : "");
    tailhttp_send_bytes(conn, status, "text/plain; charset=utf-8", text, strlen(text), headers);
}

static bool still_here(const ask_t *a) {
    pthread_mutex_lock(&a->h->mu);
    const receiver_t *r = &a->h->receiver[a->index];
    bool ok = r->used && r->serial == a->serial;
    pthread_mutex_unlock(&a->h->mu);
    return ok && !atomic_load(&a->h->stop);
}

static bool send_whole(int fd, const void *data, size_t len) {
    const char *p = data;
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static bool digits(const char **p, uint64_t *out) {
    const char *s = *p;
    uint64_t v = 0;
    while (*s >= '0' && *s <= '9' && v < (1ull << 56)) v = v * 10 + (uint64_t)(*s++ - '0');
    if (s == *p || (*s >= '0' && *s <= '9')) return false;
    *p = s;
    *out = v;
    return true;
}

/* One "bytes=" range within `size`. */
static bool range_of(const char *header, uint64_t size, uint64_t *from, uint64_t *to) {
    if (strncmp(header, "bytes=", 6) != 0) return false;
    const char *p = header + 6;
    uint64_t a = 0, b = size ? size - 1 : 0;
    if (*p == '-') {
        ++p;
        uint64_t last;
        if (!digits(&p, &last) || *p || !last || !size) return false;
        a = last < size ? size - last : 0;
    } else {
        if (!digits(&p, &a) || *p++ != '-') return false;
        if (*p) {
            uint64_t end;
            if (!digits(&p, &end) || *p || end < a) return false;
            if (end < b) b = end;
        }
        if (a >= size) return false;
    }
    *from = a;
    *to = b;
    return true;
}

/* False when the bytes could not be had. */
static bool stream(const ask_t *a, gd_cast_source_t *source) {
    int64_t size = gd_cast_source_size(source);
    const char *range = tailhttp_header(a->req, "Range");
    uint64_t from = 0, to = size > 0 ? (uint64_t)size - 1 : 0;
    char extra[128] = "";
    int status = 200;
    if (range && !(size < 0 && strcmp(range, "bytes=0-") == 0)) {
        if (size < 0 || !range_of(range, (uint64_t)size, &from, &to) || !gd_cast_source_reaches(source, from)) {
            if (size >= 0) snprintf(extra, sizeof(extra), "Content-Range: bytes */%lld\r\n", (long long)size);
            say(a->conn, 416, "range", extra);
            return true;
        }
        status = 206;
        snprintf(extra, sizeof(extra), "Content-Range: bytes %llu-%llu/%lld\r\n", (unsigned long long)from,
                 (unsigned long long)to, (long long)size);
    }
    uint64_t left = size < 0 ? UINT64_MAX : size == 0 ? 0 : to - from + 1;
    unsigned char *buf = malloc(CHUNK);
    ssize_t n = 0;
    if (buf && left && !a->conn->is_head)
        n = gd_cast_cache_read(a->h->cache, source, from, buf, left < CHUNK ? (size_t)left : CHUNK, &a->h->stop);
    if (!buf || n < 0) {
        free(buf);
        say(a->conn, 503, "connection", NULL);
        return false;
    }
    char length[48] = "", head[512];
    if (size >= 0) snprintf(length, sizeof(length), "Content-Length: %llu\r\n", (unsigned long long)left);
    int len = snprintf(head, sizeof(head),
                       "HTTP/1.1 %d %s\r\nContent-Type: %s\r\n%s%sAccept-Ranges: bytes\r\n"
                       "X-Content-Type-Options: nosniff\r\n" HEADERS "Connection: close\r\n\r\n",
                       status, status == 206 ? "Partial Content" : "OK", gd_cast_source_type(source), length,
                       extra);
    a->conn->response_sent = true;
    a->conn->keep_alive = false;
    bool sent = send_whole(a->conn->fd, head, (size_t)len);
    bool ok = true;
    while (sent && n > 0) {
        if (!send_whole(a->conn->fd, buf, (size_t)n)) break;
        from += (uint64_t)n;
        left -= (uint64_t)n;
        if (!left || !still_here(a)) break;
        n = gd_cast_cache_read(a->h->cache, source, from, buf, left < CHUNK ? (size_t)left : CHUNK, &a->h->stop);
        ok = n >= 0 || atomic_load(&a->h->stop);
    }
    free(buf);
    return ok;
}

static bool playlist(const ask_t *a, gd_cast_source_t *source) {
    size_t len = 0, out_len = 0;
    char base[GD_CAST_URL_MAX], prefix[GD_CAST_TOKEN_LEN + 8];
    bool allow_private = false;
    char *text = gd_cast_source_text(source, &a->h->stop, &len, base, &allow_private);
    if (!text) {
        say(a->conn, 503, "connection", NULL);
        return false;
    }
    if (gd_cast_hls_drm(text)) {
        atomic_store(&a->h->drm, true);
        free(text);
        say(a->conn, 403, "drm", NULL);
        return true;
    }
    snprintf(prefix, sizeof(prefix), "/c/%s/r/", a->token);
    char *out = gd_cast_hls_rewrite(a->h->hls, text, base, allow_private, prefix, &out_len);
    free(text);
    if (out) tailhttp_send_bytes(a->conn, 200, PLAYLIST, out, out_len, HEADERS);
    else say(a->conn, 503, "connection", NULL);
    free(out);
    return true;
}

static void media(const ask_t *a, const char *part) {
    gd_cast_http_t *h = a->h;
    uint64_t n = 0;
    if (part && (!digits(&part, &n) || *part)) {
        say(a->conn, 404, "not found", NULL);
        return;
    }
    if (gd_cast_http_reason(h)) {
        say(a->conn, 503, gd_cast_http_reason(h), NULL);
        return;
    }
    gd_cast_source_t *source = h->source;
    if (n || part) {
        bool known;
        source = gd_cast_hls_part(h->hls, n, &h->stop, &known);
        if (!source) {
            say(a->conn, known ? 503 : 404, known ? "connection" : "not found", NULL);
            return;
        }
    }
    bool ok = gd_cast_source_playlist(source) ? playlist(a, source) : stream(a, source);
    if (part) {
        if (!atomic_load(&h->stop)) gd_cast_hls_note(h->hls, n, ok);
        gd_cast_source_unref(source);
    }
}

typedef struct {
    char buf[GD_CAST_STATE_MAX + 1];
    size_t len;
} state_t;

static bool state_chunk(const uint8_t *data, size_t len, void *user) {
    state_t *s = user;
    if (len > GD_CAST_STATE_MAX - s->len) return false;
    memcpy(s->buf + s->len, data, len);
    s->len += len;
    return true;
}

static void state(const ask_t *a) {
    const char *origin = tailhttp_header(a->req, "Origin");
    const char *host = tailhttp_header(a->req, "Host");
    char expected[128];
    int n = host ? snprintf(expected, sizeof(expected), "http://%s", host) : -1;
    /* A browser names the page it posts from; only our own page may. */
    if (!origin || n < 0 || (size_t)n >= sizeof(expected) || strcmp(origin, expected) != 0) {
        say(a->conn, 403, "origin", NULL);
        return;
    }
    state_t s = {.len = 0};
    if (a->req->content_length > GD_CAST_STATE_MAX || tailhttp_stream_body(a->conn, state_chunk, &s) != 0) {
        say(a->conn, 413, "too large", NULL);
        return;
    }
    s.buf[s.len] = '\0';
    if (a->h->ops.state) a->h->ops.state(a->h->ops.user, a->index, s.buf, s.len);
    tailhttp_send_bytes(a->conn, 204, "text/plain", NULL, 0, HEADERS);
}

static void route(const ask_t *a, const char *rest) {
    static const struct {
        const char *name, *type;
    } assets[] = {{"", "text/html; charset=utf-8"},
                  {"cast.css", "text/css; charset=utf-8"},
                  {"cast.js", "application/javascript; charset=utf-8"},
                  {"hls.light.min.js", "application/javascript; charset=utf-8"},
                  {"ghost.js", "application/javascript; charset=utf-8"},
                  {"ghost.css", "text/css; charset=utf-8"}};
    bool get = strcmp(a->req->method, "GET") == 0 || strcmp(a->req->method, "HEAD") == 0;
    if (strcmp(rest, "state") == 0) {
        if (strcmp(a->req->method, "POST") == 0) state(a);
        else say(a->conn, 405, "method", NULL);
        return;
    }
    if (!get) {
        say(a->conn, 405, "method", NULL);
        return;
    }
    if (strcmp(rest, "media") == 0) {
        media(a, NULL);
    } else if (strncmp(rest, "r/", 2) == 0) {
        media(a, rest + 2);
    } else if (strcmp(rest, "clock") == 0) {
        char json[512];
        size_t len = a->h->ops.clock ? a->h->ops.clock(a->h->ops.user, a->index, json, sizeof(json)) : 0;
        if (len && len <= sizeof(json))
            tailhttp_send_bytes(a->conn, 200, "application/json; charset=utf-8", json, len, HEADERS);
        else say(a->conn, 404, "not found", NULL);
    } else {
        for (size_t i = 0; i < sizeof(assets) / sizeof(assets[0]); ++i) {
            const void *data = NULL;
            size_t len = 0;
            if (strcmp(rest, assets[i].name) == 0 && a->h->ops.asset &&
                a->h->ops.asset(a->h->ops.user, rest, &data, &len)) {
                tailhttp_send_bytes(a->conn, 200, assets[i].type, data, len, HEADERS);
                return;
            }
        }
        say(a->conn, 404, "not found", NULL);
    }
}

static void on_request(tailhttp_conn_t *conn, const tailhttp_req_t *req, void *user) {
    gd_cast_http_t *h = user;
    ask_t a = {.h = h, .conn = conn, .req = req};
    if (strncmp(req->path, "/c/", 3) != 0) {
        say(conn, 404, "not found", NULL);
        return;
    }
    const char *token = req->path + 3;
    if (strcspn(token, "/") != GD_CAST_TOKEN_LEN || token[GD_CAST_TOKEN_LEN] != '/') {
        say(conn, 403, "forbidden", NULL);
        return;
    }
    memcpy(a.token, token, GD_CAST_TOKEN_LEN);
    int slot = -1;
    receiver_t *found = NULL;
    pthread_mutex_lock(&h->mu);
    for (unsigned i = 0; i < GD_CAST_RECEIVERS; ++i) {
        /* Every place is compared, so the time says nothing about the token. */
        bool same = tailhttp_const_time_eq(a.token, h->receiver[i].token);
        if (same && h->receiver[i].used && strcmp(req->peer_ip, h->receiver[i].ip) == 0) {
            found = &h->receiver[i];
            a.index = i;
            a.serial = found->serial;
        }
    }
    /* Once stopping, what is being sent was cut already: nothing new starts. */
    if (atomic_load(&h->stop)) found = NULL;
    for (int i = 0; found && i < GD_CAST_REQUESTS; ++i) {
        if (found->fd[i] >= 0) continue;
        found->fd[i] = conn->fd;
        slot = i;
        break;
    }
    pthread_mutex_unlock(&h->mu);
    if (slot < 0) {
        say(conn, found ? 503 : 403, found ? "busy" : "forbidden", NULL);
        return;
    }
    route(&a, token + GD_CAST_TOKEN_LEN + 1);
    pthread_mutex_lock(&h->mu);
    if (found->serial == a.serial && found->fd[slot] == conn->fd) {
        found->fd[slot] = -1;
    }
    pthread_mutex_unlock(&h->mu);
}

/* No body is read before the token was checked. */
static bool no_buffering(const tailhttp_req_t *req, void *user) {
    (void)req, (void)user;
    return true;
}

gd_cast_http_t *gd_cast_http_new(gd_cast_cache_t *cache, gd_cast_source_t *source, const gd_cast_http_ops_t *ops) {
    if (!cache || !source || !ops) return NULL;
    gd_cast_http_t *h = calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->cache = cache;
    h->source = gd_cast_source_ref(source);
    h->ops = *ops;
    h->hls = gd_cast_hls_new(cache);
    pthread_mutex_init(&h->mu, NULL);
    tailhttp_config_t cfg = {.bind_addr = "0.0.0.0", .port = 0, .on_request = on_request,
                             .is_streaming = no_buffering, .userdata = h};
    h->server = tailhttp_create(&cfg);
    if (!h->hls || !h->server || tailhttp_start(h->server) != 0) {
        gd_cast_http_free(h);
        return NULL;
    }
    return h;
}

/* Under h->mu: ends what is being sent to a receiver. */
static void cut(receiver_t *r) {
    for (int i = 0; i < GD_CAST_REQUESTS; ++i)
        if (r->fd[i] >= 0) shutdown(r->fd[i], SHUT_RDWR);
}

void gd_cast_http_free(gd_cast_http_t *h) {
    if (!h) return;
    atomic_store(&h->stop, true);
    pthread_mutex_lock(&h->mu);
    for (unsigned i = 0; i < GD_CAST_RECEIVERS; ++i)
        if (h->receiver[i].used) cut(&h->receiver[i]);
    pthread_mutex_unlock(&h->mu);
    tailhttp_destroy(h->server);
    gd_cast_hls_free(h->hls);
    gd_cast_source_unref(h->source);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

uint16_t gd_cast_http_port(const gd_cast_http_t *h) { return tailhttp_port(h->server); }

bool gd_cast_http_add(gd_cast_http_t *h, uint32_t addr, char token[GD_CAST_TOKEN_LEN + 1], unsigned *receiver) {
    unsigned char random[GD_CAST_TOKEN_LEN / 2];
    char ip[INET_ADDRSTRLEN];
    if (getrandom(random, sizeof(random), 0) != (ssize_t)sizeof(random) ||
        !inet_ntop(AF_INET, &addr, ip, sizeof(ip)))
        return false;
    for (size_t i = 0; i < sizeof(random); ++i) snprintf(token + 2 * i, 3, "%02x", random[i]);
    bool added = false;
    pthread_mutex_lock(&h->mu);
    for (unsigned i = 0; i < GD_CAST_RECEIVERS && !added; ++i) {
        receiver_t *r = &h->receiver[i];
        if (r->used) continue;
        *r = (receiver_t){.used = true, .serial = ++h->serial, .fd = {-1, -1, -1, -1}};
        memcpy(r->token, token, GD_CAST_TOKEN_LEN + 1);
        memcpy(r->ip, ip, sizeof(ip));
        if (receiver) *receiver = i;
        added = true;
    }
    pthread_mutex_unlock(&h->mu);
    return added;
}

bool gd_cast_http_bind(gd_cast_http_t *h, unsigned receiver, uint32_t addr) {
    char ip[INET_ADDRSTRLEN];
    if (receiver >= GD_CAST_RECEIVERS || !addr || !inet_ntop(AF_INET, &addr, ip, sizeof(ip))) return false;
    pthread_mutex_lock(&h->mu);
    receiver_t *r = &h->receiver[receiver];
    bool ok = r->used && strcmp(r->ip, "0.0.0.0") == 0; /* once */
    if (ok) memcpy(r->ip, ip, sizeof(ip));
    pthread_mutex_unlock(&h->mu);
    return ok;
}

void gd_cast_http_remove(gd_cast_http_t *h, unsigned receiver) {
    if (receiver >= GD_CAST_RECEIVERS) return;
    pthread_mutex_lock(&h->mu);
    receiver_t *r = &h->receiver[receiver];
    if (r->used) {
        cut(r);
        r->used = false;
        explicit_bzero(r->token, sizeof(r->token));
    }
    pthread_mutex_unlock(&h->mu);
}

const char *gd_cast_http_reason(gd_cast_http_t *h) {
    if (atomic_load(&h->drm)) return "drm";
    if (gd_cast_source_reason(h->source) || gd_cast_hls_dead(h->hls)) return "connection";
    return NULL;
}
