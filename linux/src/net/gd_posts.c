/* Up to 2 further servers beside the directory source: login, `listen`, `post` and `posted` (R23). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_posts.h"

#include "gd_login.h"
#include "gd_net.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HANDSHAKE_MS 5000
#define PING_MS 20000
#define SILENT_MS 45000
#define RETRY_MS 30000
#define POST_Q 16

typedef struct {
    char *data;
    size_t len;
} post_buf_t;

typedef struct {
    gd_posts_t *owner;
    char id[33];
    char url[256];
    gd_net_ws_t *ws;
    bool open_seen, ready;
    gd_login_t login;
    int64_t began_ms, heard_ms, ping_ms, retry_ms;
    post_buf_t outq[POST_Q];
    size_t out_h, out_t;
#ifdef TR_NEARBY_TEST_HOOKS
    post_buf_t inq[POST_Q], sentq[POST_Q];
    size_t in_h, in_t, sent_h, sent_t;
#endif
} post_conn_t;

struct gd_posts {
    gd_servers_t *servers;
    const tr_nearby_identity_t *ident;
    gd_posts_data_fn on_posted;
    gd_posts_key_fn own_key;
    void *user;
    pthread_mutex_t mu;
    post_conn_t c[GD_POSTS_MAX];
    atomic_bool any_ready;
#ifdef TR_NEARBY_TEST_HOOKS
    atomic_bool test_mode;
#endif
};

static void q_free(post_buf_t *q, size_t *h, size_t *t) {
    while (*h != *t) {
        free(q[*h].data);
        q[*h] = (post_buf_t){0};
        *h = (*h + 1) % POST_Q;
    }
}

static bool q_push(post_buf_t *q, size_t *h, size_t *t, const char *data, size_t len) {
    size_t next = (*t + 1) % POST_Q;
    if (next == *h) return false;
    char *copy = malloc(len + 1);
    if (!copy) return false;
    memcpy(copy, data, len);
    copy[len] = '\0';
    q[*t] = (post_buf_t){.data = copy, .len = len};
    *t = next;
    return true;
}

static bool send_raw(post_conn_t *c, const char *json, size_t len) {
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&c->owner->test_mode, memory_order_acquire)) {
        pthread_mutex_lock(&c->owner->mu);
        bool ok = q_push(c->sentq, &c->sent_h, &c->sent_t, json, len);
        pthread_mutex_unlock(&c->owner->mu);
        return ok;
    }
#endif
    return c->ws && gd_net_ws_open(c->ws) && gd_net_ws_send(c->ws, json, len);
}

static void drop_conn(post_conn_t *c, int64_t retry_ms) {
    if (c->ws) gd_net_ws_free(c->ws);
    c->ws = NULL;
    if (c->ready && c->url[0]) gd_servers_on_down(c->owner->servers, c->url);
    c->open_seen = c->ready = false;
    c->retry_ms = retry_ms;
    c->url[0] = c->id[0] = '\0';
    pthread_mutex_lock(&c->owner->mu);
    q_free(c->outq, &c->out_h, &c->out_t);
    pthread_mutex_unlock(&c->owner->mu);
}

static void handle_msg(post_conn_t *c, const char *text, size_t len, int64_t now_ms) {
    gd_posts_t *p = c->owner;
    c->heard_ms = now_ms;
    tr_jv_t *v = tr_json_parse(text, len);
    const char *type = tr_jv_str(tr_jv_get(v, "type"), "");
    if (!tr_jv_is_obj(v) || !type[0]) {
        tr_json_free(v);
        return;
    }
    if (!c->ready) {
        char reply[1024];
        size_t rlen = 0;
        gd_login_event_t ev = gd_login_step(&c->login, p->ident, c->id, type, v, reply, sizeof(reply), &rlen);
        if (ev == GD_LOGIN_EV_SEND) {
            (void)send_raw(c, reply, rlen);
            char code[GD_SERVER_CODE_MAX + 1];
            if (c->login.state == GD_LOGIN_PROVE && gd_servers_code(p->servers, c->url, code) &&
                gd_login_build_enter(code, reply, sizeof(reply), &rlen)) {
                c->login.state = GD_LOGIN_ENTER;
                (void)send_raw(c, reply, rlen);
            }
        } else if (ev == GD_LOGIN_EV_WELCOME) {
            c->ready = true;
            c->ping_ms = now_ms + PING_MS;
            gd_servers_on_welcome(p->servers, c->url, c->login.role, c->login.region);
            uint8_t key[32];
            if (p->own_key && p->own_key(p->user, key) && gd_login_build_listen(key, reply, sizeof(reply), &rlen)) {
                (void)send_raw(c, reply, rlen);
            }
        } else if (ev == GD_LOGIN_EV_DENIED) {
            gd_servers_mark_private(p->servers, c->url, now_ms);
            drop_conn(c, now_ms + 5000);
        } else if (ev == GD_LOGIN_EV_ERROR) {
            drop_conn(c, now_ms + RETRY_MS);
        }
    } else if (strcmp(type, "posted") == 0 && p->on_posted) {
        uint8_t raw[4096];
        int n = gd_login_b64_decode(tr_jv_str(tr_jv_get(v, "data"), ""), raw, sizeof(raw));
        if (n > 0) p->on_posted(p->user, raw, (size_t)n);
    } else if (strcmp(type, "people") == 0 || strcmp(type, "invite") == 0 || strcmp(type, "error") == 0) {
        gd_servers_on_msg(p->servers, c->url, type, v, text, len);
    }
    tr_json_free(v);
}

static void on_ws(void *user, gd_net_ws_t *w, const char *text, size_t len) {
    post_conn_t *c = user;
    (void)w;
    int64_t now_ms = tr_nearby_now_ms();
    if (!text) {
        c->open_seen = true;
        c->began_ms = c->heard_ms = now_ms;
        gd_login_init(&c->login);
        char hello[64];
        size_t n = gd_login_hello(hello, sizeof(hello));
        if (n) (void)send_raw(c, hello, n);
        return;
    }
    handle_msg(c, text, len, now_ms);
}

gd_posts_t *gd_posts_new(gd_servers_t *servers, const tr_nearby_identity_t *ident,
                         gd_posts_data_fn on_posted, gd_posts_key_fn own_key, void *user) {
    gd_posts_t *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->servers = servers;
    p->ident = ident;
    p->on_posted = on_posted;
    p->own_key = own_key;
    p->user = user;
    pthread_mutex_init(&p->mu, NULL);
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) p->c[i].owner = p;
    return p;
}

void gd_posts_drop_all(gd_posts_t *p) {
    if (!p) return;
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) drop_conn(&p->c[i], 0);
    atomic_store_explicit(&p->any_ready, false, memory_order_release);
}

void gd_posts_free(gd_posts_t *p) {
    if (!p) return;
    gd_posts_drop_all(p);
#ifdef TR_NEARBY_TEST_HOOKS
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        q_free(p->c[i].inq, &p->c[i].in_h, &p->c[i].in_t);
        q_free(p->c[i].sentq, &p->c[i].sent_h, &p->c[i].sent_t);
    }
#endif
    pthread_mutex_destroy(&p->mu);
    free(p);
}

void gd_posts_poll(const gd_posts_t *p, struct pollfd out[GD_POSTS_MAX]) {
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        if (p && p->c[i].ws) gd_net_ws_poll(p->c[i].ws, &out[i]);
        else out[i] = (struct pollfd){.fd = -1};
    }
}

static bool already_used(const gd_posts_t *p, const char *source_url, const char *url) {
    if (source_url && strcmp(source_url, url) == 0) return true;
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        if (p->c[i].url[0] && strcmp(p->c[i].url, url) == 0) return true;
    }
    return false;
}

static void start_slot(post_conn_t *c, const gd_master_t *m, int64_t now_ms) {
    snprintf(c->id, sizeof(c->id), "%s", m->id);
    snprintf(c->url, sizeof(c->url), "%s", m->signal_url);
    c->began_ms = c->heard_ms = now_ms;
    c->ready = c->open_seen = false;
    gd_login_init(&c->login);
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&c->owner->test_mode, memory_order_acquire)) {
        char hello[64];
        size_t n = gd_login_hello(hello, sizeof(hello));
        if (n) (void)send_raw(c, hello, n);
        return;
    }
#endif
    c->ws = gd_net_ws_new(c->url, on_ws, c);
    if (!c->ws) drop_conn(c, now_ms + RETRY_MS);
}

void gd_posts_tick(gd_posts_t *p, const gd_masters_t *ordered, const char *source_url,
                   const short revents[GD_POSTS_MAX], int64_t now_ms) {
    if (!p) return;
    bool any = false;
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        post_conn_t *c = &p->c[i];
        if (c->url[0] && source_url && strcmp(c->url, source_url) == 0) {
            c->ready = false; /* the directory's own connection goes on: the server is not down */
            drop_conn(c, 0);
        }
#ifdef TR_NEARBY_TEST_HOOKS
        if (atomic_load_explicit(&p->test_mode, memory_order_acquire)) {
            for (;;) {
                pthread_mutex_lock(&p->mu);
                post_buf_t b = {0};
                if (c->in_h != c->in_t) {
                    b = c->inq[c->in_h];
                    c->inq[c->in_h] = (post_buf_t){0};
                    c->in_h = (c->in_h + 1) % POST_Q;
                }
                pthread_mutex_unlock(&p->mu);
                if (!b.data) break;
                handle_msg(c, b.data, b.len, now_ms);
                free(b.data);
            }
        }
#endif
        if (c->ws) {
            gd_net_ws_step(c->ws, revents ? revents[i] : 0, now_ms);
            if (c->open_seen && !gd_net_ws_open(c->ws)) drop_conn(c, now_ms + RETRY_MS);
        }
        if (c->url[0] && !c->ready && now_ms - c->began_ms >= HANDSHAKE_MS) drop_conn(c, now_ms + RETRY_MS);
        if (c->ready) {
            if (now_ms - c->heard_ms >= SILENT_MS) {
                drop_conn(c, now_ms + RETRY_MS);
                continue;
            }
            if (now_ms >= c->ping_ms) {
                c->ping_ms = now_ms + PING_MS;
                (void)send_raw(c, "{\"type\":\"ping\"}", 15);
            }
            char cmd[16384];
            size_t clen = 0;
            if (gd_servers_take_people_set(p->servers, c->url, now_ms, cmd, sizeof(cmd), &clen)) {
                (void)send_raw(c, cmd, clen);
            }
            for (;;) {
                pthread_mutex_lock(&p->mu);
                post_buf_t b = {0};
                if (c->out_h != c->out_t) {
                    b = c->outq[c->out_h];
                    c->outq[c->out_h] = (post_buf_t){0};
                    c->out_h = (c->out_h + 1) % POST_Q;
                }
                pthread_mutex_unlock(&p->mu);
                if (!b.data) break;
                (void)send_raw(c, b.data, b.len);
                free(b.data);
            }
            any = true;
        } else if (!c->url[0] && ordered && now_ms >= c->retry_ms) {
            for (size_t k = 0; k < ordered->count; ++k) {
                const gd_master_t *m = &ordered->m[k];
                if (gd_servers_is_private(p->servers, m->signal_url, now_ms)) continue;
                if (already_used(p, source_url, m->signal_url)) continue;
                start_slot(c, m, now_ms);
                break;
            }
        }
    }
    atomic_store_explicit(&p->any_ready, any, memory_order_release);
}

bool gd_posts_send(gd_posts_t *p, const uint8_t to[32], const uint8_t *data, size_t len) {
    if (!p || !to || !data || !len || len > 4096) return false;
    char msg[6000];
    size_t mlen = 0;
    if (!gd_login_build_post(to, data, len, msg, sizeof(msg), &mlen)) return false;
    bool sent = false;
    pthread_mutex_lock(&p->mu);
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        if (p->c[i].ready && q_push(p->c[i].outq, &p->c[i].out_h, &p->c[i].out_t, msg, mlen)) sent = true;
    }
    pthread_mutex_unlock(&p->mu);
    return sent;
}

bool gd_posts_send_to(gd_posts_t *p, const char *signal_url, const char *json, size_t len) {
    if (!p || !signal_url || !json || !len) return false;
    bool sent = false;
    pthread_mutex_lock(&p->mu);
    for (size_t i = 0; i < GD_POSTS_MAX; ++i) {
        if (p->c[i].ready && strcmp(p->c[i].url, signal_url) == 0) {
            sent = q_push(p->c[i].outq, &p->c[i].out_h, &p->c[i].out_t, json, len);
            break;
        }
    }
    pthread_mutex_unlock(&p->mu);
    return sent;
}

bool gd_posts_any_open(const gd_posts_t *p) {
    return p && atomic_load_explicit(&p->any_ready, memory_order_acquire);
}

#ifdef TR_NEARBY_TEST_HOOKS
void gd_posts_test_enable(gd_posts_t *p) {
    if (p) atomic_store_explicit(&p->test_mode, true, memory_order_release);
}
void gd_posts_test_feed(gd_posts_t *p, size_t slot, const char *json, size_t len) {
    if (!p || slot >= GD_POSTS_MAX || !json) return;
    pthread_mutex_lock(&p->mu);
    (void)q_push(p->c[slot].inq, &p->c[slot].in_h, &p->c[slot].in_t, json, len);
    pthread_mutex_unlock(&p->mu);
}
size_t gd_posts_test_sent(gd_posts_t *p, size_t slot, char *out, size_t cap) {
    if (!p || slot >= GD_POSTS_MAX || !out || !cap) return 0;
    pthread_mutex_lock(&p->mu);
    post_conn_t *c = &p->c[slot];
    size_t len = 0;
    if (c->sent_h != c->sent_t) {
        post_buf_t b = c->sentq[c->sent_h];
        c->sentq[c->sent_h] = (post_buf_t){0};
        c->sent_h = (c->sent_h + 1) % POST_Q;
        len = b.len < cap - 1 ? b.len : cap - 1;
        memcpy(out, b.data, len);
        out[len] = '\0';
        free(b.data);
    }
    pthread_mutex_unlock(&p->mu);
    return len;
}
#endif
