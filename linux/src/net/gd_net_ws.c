/* The relays' WebSocket (RFC 6455) over OpenSSL, and names looked up off the net thread. Nothing
 * here blocks: the net thread polls the socket and calls gd_net_ws_step(). */

#define GD_NET_INTERNAL
#include "gd_net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define IN_CAP (LO_NOSTR_MSG_MAX + 16)
#define OUT_CAP (512 * 1024)
#define FIRST_RETRY_MS 5000
#define STEADY_MS 10000
#define AT_ONCE_MS 250
#define LONGEST_RETRY_MS (10 * 60 * 1000)
#define OPEN_MS 15000
#define PING_MS 60000
#define SILENT_MS 150000

/* ---- names ---- */

struct gd_net_name {
    char host[NET_URL_CAP];
    uint16_t port;
    struct sockaddr_in addr;
    atomic_int state; /* 0 pending, 1 found, -1 none */
    atomic_int refs;
};

void gd_net_name_drop(gd_net_name_t *name) {
    if (name && atomic_fetch_sub(&name->refs, 1) == 1) free(name);
}

static void *look_up(void *arg) {
    gd_net_name_t *name = arg;
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *list = NULL;
    int state = -1;
    if (getaddrinfo(name->host, NULL, &hints, &list) == 0 && list) {
        memcpy(&name->addr, list->ai_addr, sizeof(name->addr));
        name->addr.sin_port = htons(name->port);
        state = 1;
        freeaddrinfo(list);
    }
    atomic_store(&name->state, state);
    gd_net_name_drop(name);
    return NULL;
}

gd_net_name_t *gd_net_name_start(const char *host, uint16_t port) {
    gd_net_name_t *name = calloc(1, sizeof(*name));
    if (!name) return NULL;
    snprintf(name->host, sizeof(name->host), "%s", host);
    name->port = port;
    atomic_store(&name->refs, 2);
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&thread, &attr, look_up, name) != 0) {
        atomic_store(&name->state, -1);
        atomic_store(&name->refs, 1);
    }
    pthread_attr_destroy(&attr);
    return name;
}

int gd_net_name_get(gd_net_name_t *name, struct sockaddr_in *out) {
    int state = atomic_load(&name->state);
    if (state == 1) *out = name->addr;
    return state;
}

/* ---- the address ---- */

static bool split_url(const char *url, char host[NET_URL_CAP], uint16_t *port, const char **path) {
    if (strncmp(url, "wss://", 6) != 0 || strlen(url) >= NET_URL_CAP) return false;
    const char *p = url + 6;
    size_t len = strcspn(p, ":/");
    if (!len || strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") < len) return false;
    memcpy(host, p, len);
    host[len] = '\0';
    p += len;
    long number = 443;
    if (*p == ':') {
        char *end = NULL;
        number = strtol(p + 1, &end, 10);
        if (end == p + 1 || number < 1 || number > 65535) return false;
        p = end;
    }
    if (*p && *p != '/') return false;
    for (const char *c = p; *c; ++c) {
        if ((unsigned char)*c <= 0x20 || (unsigned char)*c >= 0x7F) return false;
    }
    *port = (uint16_t)number;
    *path = *p ? p : "/";
    return true;
}

bool gd_net_relay_url(const char *url) {
    char host[NET_URL_CAP];
    uint16_t port;
    const char *path;
    return url && split_url(url, host, &port, &path);
}

/* ---- the socket ---- */

enum { WS_WAIT, WS_NAME, WS_CONNECT, WS_TLS, WS_UPGRADE, WS_OPEN };

struct gd_net_ws {
    char url[NET_URL_CAP], host[NET_URL_CAP];
    uint16_t port;
    const char *path; /* into url */
    gd_net_ws_fn fn;
    gd_net_ws_data_fn data_fn;
    void *user;
    int state, fd;
    gd_net_name_t *name;
    SSL_CTX *ctx;
    SSL *ssl;
    bool want_write; /* of the handshake */
    uint8_t message_op;
    int64_t retry_ms, delay_ms, began_ms, heard_ms, ping_ms;
    char accept[32];
    uint8_t *in, *out, *message;
    size_t in_len, out_len, message_len;
};

static gd_net_ws_t *ws_alloc(const char *url, gd_net_ws_fn fn, gd_net_ws_data_fn data_fn, void *user) {
    gd_net_ws_t *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    snprintf(w->url, sizeof(w->url), "%s", url);
    w->fn = fn;
    w->data_fn = data_fn;
    w->user = user;
    w->fd = -1;
    w->in = malloc(IN_CAP);
    w->out = malloc(OUT_CAP);
    w->message = malloc(LO_NOSTR_MSG_MAX + 1);
    w->ctx = SSL_CTX_new(TLS_client_method());
    if (!w->in || !w->out || !w->message || !w->ctx || !split_url(w->url, w->host, &w->port, &w->path) ||
        SSL_CTX_set_default_verify_paths(w->ctx) != 1) {
        gd_net_ws_free(w);
        return NULL;
    }
    SSL_CTX_set_verify(w->ctx, SSL_VERIFY_PEER, NULL);
    SSL_CTX_set_mode(w->ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    (void)SSL_CTX_set_min_proto_version(w->ctx, TLS1_2_VERSION);
    return w;
}

gd_net_ws_t *gd_net_ws_new(const char *url, gd_net_ws_fn fn, void *user) { return ws_alloc(url, fn, NULL, user); }

gd_net_ws_t *gd_net_ws_new_data(const char *url, gd_net_ws_data_fn fn, void *user) {
    return ws_alloc(url, NULL, fn, user);
}

static void close_now(gd_net_ws_t *w) {
    if (w->ssl) SSL_free(w->ssl);
    w->ssl = NULL;
    if (w->fd >= 0) close(w->fd);
    w->fd = -1;
    gd_net_name_drop(w->name);
    w->name = NULL;
    w->in_len = w->out_len = w->message_len = 0;
    w->message_op = 0;
    w->state = WS_WAIT;
    ERR_clear_error();
}

static void failed(gd_net_ws_t *w, int64_t now_ms) {
    /* One that worked is tried again at once: a router that lost its table breaks it, not the relay. */
    const bool worked = w->state == WS_OPEN && now_ms - w->began_ms >= STEADY_MS;
    close_now(w);
    if (worked) {
        w->retry_ms = now_ms + AT_ONCE_MS + now_ms % AT_ONCE_MS; /* not all of them together */
        return;
    }
    w->delay_ms = w->delay_ms ? w->delay_ms * 2 : FIRST_RETRY_MS;
    if (w->delay_ms > LONGEST_RETRY_MS) w->delay_ms = LONGEST_RETRY_MS;
    w->retry_ms = now_ms + w->delay_ms;
}

void gd_net_ws_free(gd_net_ws_t *w) {
    if (!w) return;
    close_now(w);
    SSL_CTX_free(w->ctx);
    free(w->in);
    free(w->out);
    free(w->message);
    free(w);
}

void gd_net_ws_again(gd_net_ws_t *w) {
    close_now(w);
    w->delay_ms = 0;
    w->retry_ms = 0;
}

void gd_net_ws_check(gd_net_ws_t *w) { w->ping_ms = INT64_MIN / 2; }

bool gd_net_ws_open(const gd_net_ws_t *w) { return w->state == WS_OPEN; }

void gd_net_ws_poll(const gd_net_ws_t *w, struct pollfd *p) {
    *p = (struct pollfd){.fd = w->fd, .events = POLLIN};
    if (w->state == WS_CONNECT || w->want_write || w->out_len) p->events |= POLLOUT;
    if (w->state == WS_CONNECT) p->events = POLLOUT;
}

/* One masked frame into the out buffer. */
static bool put_frame(gd_net_ws_t *w, uint8_t opcode, const uint8_t *data, size_t len) {
    if (len > OUT_CAP - 14 || w->out_len > OUT_CAP - 14 - len) return false;
    uint8_t *p = w->out + w->out_len, mask[4];
    if (RAND_bytes(mask, sizeof(mask)) != 1) return false;
    size_t at = 0;
    p[at++] = (uint8_t)(0x80 | opcode);
    if (len < 126) {
        p[at++] = (uint8_t)(0x80 | len);
    } else if (len <= 0xFFFF) {
        p[at++] = 0x80 | 126;
        p[at++] = (uint8_t)(len >> 8);
        p[at++] = (uint8_t)len;
    } else {
        p[at++] = 0x80 | 127;
        for (int i = 7; i >= 0; --i) p[at++] = (uint8_t)((uint64_t)len >> (8 * i));
    }
    memcpy(p + at, mask, 4);
    at += 4;
    for (size_t i = 0; i < len; ++i) p[at + i] = data[i] ^ mask[i & 3];
    w->out_len += at + len;
    return true;
}

bool gd_net_ws_send(gd_net_ws_t *w, const char *text, size_t len) {
    return w->state == WS_OPEN && put_frame(w, 1, (const uint8_t *)text, len);
}

bool gd_net_ws_send_data(gd_net_ws_t *w, const uint8_t *data, size_t len) {
    return w && w->state == WS_OPEN && put_frame(w, 2, data, len);
}

size_t gd_net_ws_room(const gd_net_ws_t *w) {
    return w && w->state == WS_OPEN && w->out_len < OUT_CAP ? OUT_CAP - w->out_len : 0;
}

static bool start_upgrade(gd_net_ws_t *w) {
    uint8_t raw[16], sha[20];
    char key[32], joined[96], request[1024];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return false;
    EVP_EncodeBlock((uint8_t *)key, raw, sizeof(raw));
    int n = snprintf(joined, sizeof(joined), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    if (EVP_Digest(joined, (size_t)n, sha, NULL, EVP_sha1(), NULL) != 1) return false;
    EVP_EncodeBlock((uint8_t *)w->accept, sha, sizeof(sha));
    n = snprintf(request, sizeof(request),
                 "GET %s HTTP/1.1\r\nHost: %s:%u\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n",
                 w->path, w->host, (unsigned)w->port, key);
    if (n <= 0 || (size_t)n >= sizeof(request)) return false;
    memcpy(w->out, request, (size_t)n);
    w->out_len = (size_t)n;
    return true;
}

/* The answer to the upgrade: 101 and the right accept value. */
static int upgraded(gd_net_ws_t *w) {
    w->in[w->in_len] = '\0';
    char *end = strstr((char *)w->in, "\r\n\r\n");
    if (!end) return w->in_len > 4096 ? -1 : 0;
    *end = '\0';
    const char *accept = strcasestr((char *)w->in, "\r\nSec-WebSocket-Accept:");
    if (strncmp((char *)w->in, "HTTP/1.1 101", 12) != 0 || !accept) return -1;
    accept += strlen("\r\nSec-WebSocket-Accept:");
    while (*accept == ' ') ++accept;
    if (strncmp(accept, w->accept, strlen(w->accept)) != 0) return -1;
    size_t head = (size_t)(end + 4 - (char *)w->in);
    w->in_len -= head;
    memmove(w->in, w->in + head, w->in_len);
    return 1;
}

/* Takes whole frames; false ends the connection. */
static bool take_frames(gd_net_ws_t *w) {
    size_t at = 0;
    while (w->in_len - at >= 2) {
        const uint8_t *p = w->in + at;
        size_t head = 2, have = w->in_len - at;
        uint64_t len = p[1] & 0x7F;
        if (p[1] & 0x80 || p[0] & 0x70) return false; /* a server does not mask */
        if (len == 126) head = 4;
        else if (len == 127) head = 10;
        if (have < head) break;
        if (head > 2) {
            len = 0;
            for (size_t i = 2; i < head; ++i) len = len << 8 | p[i];
        }
        if (len > LO_NOSTR_MSG_MAX) return false;
        if (have < head + len) break;
        uint8_t opcode = p[0] & 0x0F;
        const uint8_t *body = p + head;
        if (opcode == 8) return false;
        if (opcode == 9) {
            if (len > 125 || !put_frame(w, 10, body, (size_t)len)) return false;
        } else if (opcode <= 2) {
            if (opcode == 2 && !w->data_fn) return false;
            if (opcode == 0 ? !w->message_op : w->message_op != 0) return false;
            if (opcode) w->message_op = opcode;
            if (w->message_len + len > LO_NOSTR_MSG_MAX) return false;
            memcpy(w->message + w->message_len, body, (size_t)len);
            w->message_len += (size_t)len;
            if (p[0] & 0x80) {
                if (w->message_op == 1) w->message[w->message_len] = '\0';
                if (w->data_fn) w->data_fn(w->user, w, w->message_op, w->message, w->message_len);
                else w->fn(w->user, w, (const char *)w->message, w->message_len);
                w->message_len = 0;
                w->message_op = 0;
            }
        }
        at += head + (size_t)len;
    }
    w->in_len -= at;
    memmove(w->in, w->in + at, w->in_len);
    return true;
}

static void begin_tls(gd_net_ws_t *w, int64_t now_ms) {
    struct in_addr ip;
    bool numeric = inet_pton(AF_INET, w->host, &ip) == 1;
    w->ssl = SSL_new(w->ctx);
    bool ok = w->ssl && SSL_set_fd(w->ssl, w->fd) == 1 &&
              (numeric ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(w->ssl), w->host) == 1
                       : SSL_set1_host(w->ssl, w->host) == 1 && SSL_set_tlsext_host_name(w->ssl, w->host) == 1);
    if (!ok) {
        failed(w, now_ms);
        return;
    }
    SSL_set_connect_state(w->ssl);
    w->state = WS_TLS;
    w->want_write = true;
}

/* False: the connection is over. */
static bool move_bytes(gd_net_ws_t *w, int64_t now_ms) {
    while (w->out_len) {
        ERR_clear_error();
        int n = SSL_write(w->ssl, w->out, (int)w->out_len);
        if (n <= 0) {
            int e = SSL_get_error(w->ssl, n);
            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) return false;
            break;
        }
        w->out_len -= (size_t)n;
        memmove(w->out, w->out + n, w->out_len);
    }
    for (int round = 0; round < 64 && w->in_len < IN_CAP - 1; ++round) {
        ERR_clear_error();
        int n = SSL_read(w->ssl, w->in + w->in_len, (int)(IN_CAP - 1 - w->in_len));
        if (n <= 0) {
            int e = SSL_get_error(w->ssl, n);
            return e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE;
        }
        w->in_len += (size_t)n;
        w->heard_ms = now_ms;
        if (w->state == WS_UPGRADE) {
            int got = upgraded(w);
            if (got < 0) return false;
            if (!got) continue;
            w->state = WS_OPEN;
            w->delay_ms = 0;
            w->ping_ms = now_ms;
            if (w->data_fn) w->data_fn(w->user, w, 0, NULL, 0);
            else w->fn(w->user, w, NULL, 0);
        }
        if (w->state == WS_OPEN && !take_frames(w)) return false;
    }
    return true;
}

void gd_net_ws_step(gd_net_ws_t *w, short revents, int64_t now_ms) {
    if (w->state == WS_WAIT) {
        if (now_ms < w->retry_ms) return;
        w->began_ms = w->heard_ms = now_ms;
        w->name = gd_net_name_start(w->host, w->port);
        if (w->name) w->state = WS_NAME;
        else failed(w, now_ms);
        return;
    }
    if (w->state != WS_OPEN && now_ms - w->began_ms > OPEN_MS) {
        failed(w, now_ms);
        return;
    }
    if (w->state == WS_NAME) {
        struct sockaddr_in addr;
        int got = gd_net_name_get(w->name, &addr);
        if (!got) return;
        gd_net_name_drop(w->name);
        w->name = NULL;
        w->fd = got > 0 ? socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0) : -1;
        if (w->fd < 0 || (connect(w->fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 && errno != EINPROGRESS)) {
            failed(w, now_ms);
            return;
        }
        w->state = WS_CONNECT;
        return;
    }
    if (w->state == WS_CONNECT) {
        if (!revents) return;
        int error = 0;
        socklen_t size = sizeof(error);
        if (getsockopt(w->fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error) failed(w, now_ms);
        else begin_tls(w, now_ms);
        return;
    }
    if (w->state == WS_TLS) {
        ERR_clear_error();
        int rc = SSL_do_handshake(w->ssl);
        if (rc == 1) {
            w->want_write = false;
            if (start_upgrade(w)) w->state = WS_UPGRADE;
            else failed(w, now_ms);
            return;
        }
        int e = SSL_get_error(w->ssl, rc);
        w->want_write = e == SSL_ERROR_WANT_WRITE;
        if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) failed(w, now_ms);
        return;
    }
    if (w->state == WS_OPEN && now_ms - w->ping_ms >= PING_MS) {
        w->ping_ms = now_ms;
        (void)put_frame(w, 9, (const uint8_t *)"", 0);
    }
    if (now_ms - w->heard_ms > SILENT_MS || !move_bytes(w, now_ms)) failed(w, now_ms);
}
