/* Directory client thread: master selection, proof handshake, failover and listeners (R16). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir.h"
#include "gd_dir_check.h"
#include "gd_dir_jobs.h"
#include "gd_dir_turn.h"
#include "gd_net.h"

#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#define HANDSHAKE_MS 5000
#define PING_EVERY_MS 20000
#define SILENT_MS 45000
#define STEADY_MS 60000
#define WS_FRAME_MAX 14
#define DIR_EVERY_MS 60000
#define RETRY_FIRST_MS 30000
#define RETRY_MAX_MS (10 * 60 * 1000)
#define FETCH_FAIL_MS (10 * 60 * 1000)
#define FETCH_OK_MS (24LL * 3600 * 1000)
#define FETCH_START_MS 60000

static int64_t prefer_wait_ms(void) {
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    const char *fast = getenv("GHOSTDESK_TEST_FAST");
    if (fast && strcmp(fast, "1") == 0) return 20000;
#endif
    return 10 * 60 * 1000;
}

static bool test_mode(gd_dir_t *d) {
#ifdef TR_NEARBY_TEST_HOOKS
    return atomic_load_explicit(&d->test_mode, memory_order_acquire);
#else
    (void)d;
    return false;
#endif
}

static bool test_build(void) {
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    return true;
#else
    return false;
#endif
}

bool gd_dir_send_raw(gd_dir_t *d, const char *json, size_t len) {
    if (!d || !json || len > GD_DIR_MSG_MAX) return false;
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&d->test_mode, memory_order_acquire)) {
        pthread_mutex_lock(&d->mu);
        bool ok = gd_dir_q_push(d->test_sent, &d->test_sent_head, &d->test_sent_tail, json, len);
        pthread_mutex_unlock(&d->mu);
        return ok;
    }
#endif
    return d->ws && gd_net_ws_open(d->ws) && gd_net_ws_send(d->ws, json, len);
}

static bool health_ok(const char *body, size_t len) {
    tr_jv_t *v = tr_json_parse(body, len);
    bool ok = tr_jv_is_obj(v) && strcmp(tr_jv_str(tr_jv_get(v, "status"), ""), "ok") == 0;
    tr_json_free(v);
    return ok;
}

static void drop_conn(gd_dir_t *d) {
    if (d->ws) gd_net_ws_free(d->ws);
    if (d->health) gd_get_drop(d->health);
    if (d->prefer_get) gd_get_drop(d->prefer_get);
    d->ws = NULL;
    d->health = d->prefer_get = NULL;
    d->ws_open_seen = false;
    pthread_mutex_lock(&d->mu);
    gd_dir_q_free(d->outq, &d->out_head, &d->out_tail); /* it was for the connection that ended */
    pthread_mutex_unlock(&d->mu);
    gd_dir_probe_clear(d);
    gd_dir_jobs_reset(d);
    gd_dir_check_reset(d);
    gd_dir_turn_reset(d);
}

static void wait_retry(gd_dir_t *d, int64_t now_ms) {
    d->delay_ms = d->delay_ms ? d->delay_ms * 2 : RETRY_FIRST_MS;
    if (d->delay_ms > RETRY_MAX_MS) d->delay_ms = RETRY_MAX_MS;
    d->retry_ms = now_ms + d->delay_ms;
    d->phase = DIR_PH_WAIT;
}

static void start_master(gd_dir_t *d, size_t idx, int64_t now_ms) {
    drop_conn(d);
    pthread_mutex_lock(&d->mu);
    d->cur_idx = idx;
    char api[256];
    snprintf(api, sizeof(api), "%s", d->masters.m[idx].api_url);
    pthread_mutex_unlock(&d->mu);
    d->phase_ms = d->heard_ms = now_ms;
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&d->test_mode, memory_order_acquire)) {
        d->phase = DIR_PH_HELLO;
        static const char hello[] = "{\"type\":\"hello\",\"v\":1}";
        (void)gd_dir_send_raw(d, hello, sizeof(hello) - 1);
        return;
    }
#endif
    char url[300];
    snprintf(url, sizeof(url), "%s/healthz", api);
    d->health = gd_get_start(url);
    d->phase = DIR_PH_HEALTH;
}

static void maybe_fetch(gd_dir_t *d, int64_t now_ms, bool failed_round) {
    if (test_build() || d->fetch) return;
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&d->test_mode, memory_order_acquire)) return;
#endif
    if (failed_round ? (d->fetch_ms && now_ms - d->fetch_ms < FETCH_FAIL_MS) : (now_ms < d->fetch_next_ms)) return;
    d->fetch_ms = now_ms;
    d->fetch_next_ms = now_ms + FETCH_OK_MS;
    d->fetch = gd_get_start(GD_DIR_FETCH_URL);
}

static void next_master(gd_dir_t *d, int64_t now_ms) {
    drop_conn(d);
    pthread_mutex_lock(&d->mu);
    if (d->cur_idx < GD_MASTERS_MAX) d->master_up[d->cur_idx] = false;
    size_t next = d->cur_idx + 1, count = d->masters.count;
    pthread_mutex_unlock(&d->mu);
    if (next < count) {
        gd_dir_set_status(d, GD_DIR_LOOKING);
        start_master(d, next, now_ms);
        return;
    }
    gd_dir_set_status(d, GD_DIR_NONE);
    maybe_fetch(d, now_ms, true);
    wait_retry(d, now_ms);
}

/* The connection ended: the search starts from the top (R16). One that ended soon after its welcome
 * counts as a failure, so that a master that is up only halfway is not asked again and again. */
static void lost_master(gd_dir_t *d, int64_t now_ms) {
    if (d->phase != DIR_PH_READY || !d->cur_idx || now_ms - d->ready_ms < STEADY_MS) {
        next_master(d, now_ms);
        return;
    }
    pthread_mutex_lock(&d->mu);
    d->master_up[d->cur_idx] = false;
    pthread_mutex_unlock(&d->mu);
    gd_dir_set_status(d, GD_DIR_LOOKING);
    start_master(d, 0, now_ms);
}

static void handle_msg(gd_dir_t *d, const char *text, size_t len, int64_t now_ms) {
    d->heard_ms = now_ms;
    tr_jv_t *v = tr_json_parse(text, len);
    const char *type = tr_jv_str(tr_jv_get(v, "type"), "");
    if (!tr_jv_is_obj(v) || !type[0]) {
        tr_json_free(v);
        return;
    }
    if (strcmp(type, "nonce") == 0 && d->phase == DIR_PH_HELLO) {
        gd_dir_send_prove(d, tr_jv_str(tr_jv_get(v, "nonce"), ""));
    } else if (strcmp(type, "welcome") == 0 && d->phase == DIR_PH_PROVE) {
        gd_dir_handle_welcome(d, v, now_ms, prefer_wait_ms());
        d->ping_ms = now_ms + PING_EVERY_MS;
        d->dir_req_ms = now_ms + DIR_EVERY_MS;
    } else if (strcmp(type, "error") == 0 && (d->phase == DIR_PH_HELLO || d->phase == DIR_PH_PROVE)) {
        next_master(d, now_ms);
    } else if (strcmp(type, "pong") == 0) {
        (void)gd_dir_check_msg(d, type, v, now_ms);
    } else if (strcmp(type, "directory") == 0 && d->phase == DIR_PH_READY) {
        gd_dir_on_directory(d, v, now_ms);
    } else if (strcmp(type, "probe_ok") == 0 && d->phase == DIR_PH_READY) {
        gd_dir_on_probe_ok(d, v, now_ms);
    } else if (d->phase == DIR_PH_READY && gd_dir_jobs_msg(d, type, v, now_ms)) {
        /* handled by gd_dir_jobs */
    } else if (d->phase == DIR_PH_READY && gd_dir_check_msg(d, type, v, now_ms)) {
        /* handled by gd_dir_check */
    } else if (d->phase == DIR_PH_READY && gd_dir_turn_msg(d, type, v, now_ms)) {
        /* handled by gd_dir_turn */
    } else {
        gd_dir_listener_t list[GD_DIR_LISTENERS];
        pthread_mutex_lock(&d->mu);
        size_t count = d->listener_count;
        memcpy(list, d->listeners, count * sizeof(list[0]));
        pthread_mutex_unlock(&d->mu);
        for (size_t i = 0; i < count; ++i) list[i].fn(list[i].user, type, v, text, len);
    }
    tr_json_free(v);
}

static void on_ws_msg(void *user, struct gd_net_ws *w, const char *text, size_t len) {
    gd_dir_t *d = user;
    (void)w;
    int64_t now_ms = tr_nearby_now_ms();
    if (!text) {
        d->ws_open_seen = true;
        d->phase = DIR_PH_HELLO;
        d->phase_ms = d->heard_ms = now_ms;
        static const char hello[] = "{\"type\":\"hello\",\"v\":1}";
        (void)gd_dir_send_raw(d, hello, sizeof(hello) - 1);
        return;
    }
    handle_msg(d, text, len, now_ms);
}

static void poll_fetch(gd_dir_t *d) {
    if (!d->fetch) return;
    char body[GD_MASTERS_FILE_MAX + 1];
    size_t len = 0;
    int rc = gd_get_done(d->fetch, body, &len);
    if (!rc) return;
    gd_get_drop(d->fetch);
    d->fetch = NULL;
    if (rc == 200 && gd_masters_keep(body, len)) {
        pthread_mutex_lock(&d->mu);
        if (gd_masters_parse(body, len, 2, &d->masters)) d->dirty = true;
        pthread_mutex_unlock(&d->mu);
    }
}

static void flush_outq(gd_dir_t *d) {
    for (;;) {
        pthread_mutex_lock(&d->mu);
        gd_dir_buf_t b = {0};
        size_t next = d->out_head != d->out_tail ? d->outq[d->out_head].len + WS_FRAME_MAX : 0;
        if (next && (test_mode(d) || (d->ws && gd_net_ws_room(d->ws) >= next))) {
            b = d->outq[d->out_head];
            d->outq[d->out_head] = (gd_dir_buf_t){0};
            d->out_head = (d->out_head + 1) % GD_DIR_OUTQ;
        }
        pthread_mutex_unlock(&d->mu);
        if (!b.data) break;
        (void)gd_dir_send_raw(d, b.data, b.len);
        free(b.data);
    }
}

static void tick_ready(gd_dir_t *d, int64_t now_ms) {
    if (now_ms - d->heard_ms >= SILENT_MS) {
        lost_master(d, now_ms);
        return;
    }
    if (now_ms >= d->ping_ms) {
        d->ping_ms = now_ms + PING_EVERY_MS;
        (void)gd_dir_send_raw(d, "{\"type\":\"ping\"}", 15);
    }
    if (now_ms >= d->dir_req_ms) {
        d->dir_req_ms = now_ms + DIR_EVERY_MS;
        gd_dir_send_directory(d);
    }
    gd_dir_probe_tick(d, now_ms);
    maybe_fetch(d, now_ms, false);
    if (d->prefer_get) {
        char body[GD_MASTERS_FILE_MAX + 1];
        size_t len = 0;
        int rc = gd_get_done(d->prefer_get, body, &len);
        if (rc) {
            gd_get_drop(d->prefer_get);
            d->prefer_get = NULL;
            if (rc == 200 && health_ok(body, len)) {
                start_master(d, d->prefer_idx, now_ms);
                return;
            }
            if (++d->prefer_idx < d->cur_idx) {
                char url[300];
                snprintf(url, sizeof(url), "%s/healthz", d->masters.m[d->prefer_idx].api_url);
                d->prefer_get = gd_get_start(url);
            }
        }
    } else if (d->cur_idx > 0 && now_ms >= d->prefer_ms && !test_mode(d)) {
        d->prefer_ms = now_ms + prefer_wait_ms();
        d->prefer_idx = 0;
        char url[300];
        snprintf(url, sizeof(url), "%s/healthz", d->masters.m[0].api_url);
        d->prefer_get = gd_get_start(url);
    }
}

static void step_test_in(gd_dir_t *d, int64_t now_ms) {
#ifdef TR_NEARBY_TEST_HOOKS
    if (!atomic_load_explicit(&d->test_mode, memory_order_acquire)) return;
    for (;;) {
        pthread_mutex_lock(&d->mu);
        bool drop = d->test_drop;
        d->test_drop = false;
        gd_dir_buf_t b = {0};
        if (!drop && d->test_in_head != d->test_in_tail) {
            b = d->test_in[d->test_in_head];
            d->test_in[d->test_in_head] = (gd_dir_buf_t){0};
            d->test_in_head = (d->test_in_head + 1) % GD_DIR_OUTQ;
        }
        pthread_mutex_unlock(&d->mu);
        if (drop) {
            next_master(d, now_ms);
            break;
        }
        if (!b.data) break;
        handle_msg(d, b.data, b.len, now_ms);
        free(b.data);
    }
#else
    (void)d;
    (void)now_ms;
#endif
}

static void step_dir(gd_dir_t *d, short ws_revents, int64_t now_ms) {
    if (!gd_net_on(d->net)) {
        drop_conn(d);
        if (d->fetch) gd_get_drop(d->fetch);
        d->fetch = NULL;
        d->phase = DIR_PH_IDLE;
        d->delay_ms = 0;
        pthread_mutex_lock(&d->mu);
        gd_dir_q_free(d->outq, &d->out_head, &d->out_tail);
        pthread_mutex_unlock(&d->mu);
        gd_dir_list_reset(d);
        gd_dir_set_status(d, GD_DIR_OFF);
        return;
    }
    if (atomic_exchange_explicit(&d->net_changed, false, memory_order_acq_rel)) {
        if (d->phase == DIR_PH_READY) gd_dir_send_directory(d);
        else if (d->phase == DIR_PH_WAIT || d->phase == DIR_PH_IDLE) {
            d->delay_ms = 0;
            d->phase = DIR_PH_IDLE;
        }
    }
    step_test_in(d, now_ms);
    poll_fetch(d);
    if (d->phase == DIR_PH_IDLE) {
        pthread_mutex_lock(&d->mu);
        gd_masters_load(&d->masters);
        size_t count = d->masters.count;
        pthread_mutex_unlock(&d->mu);
        if (!d->fetch_next_ms) d->fetch_next_ms = now_ms + FETCH_START_MS;
        if (!count) {
            gd_dir_set_status(d, GD_DIR_NONE);
            maybe_fetch(d, now_ms, true);
            wait_retry(d, now_ms);
        } else {
            gd_dir_set_status(d, GD_DIR_LOOKING);
            start_master(d, 0, now_ms);
        }
    } else if (d->phase == DIR_PH_WAIT && now_ms >= d->retry_ms) {
        d->phase = DIR_PH_IDLE;
    } else if (d->phase == DIR_PH_HEALTH && d->health) {
        char body[GD_MASTERS_FILE_MAX + 1];
        size_t len = 0;
        int rc = gd_get_done(d->health, body, &len);
        if (rc) {
            gd_get_drop(d->health);
            d->health = NULL;
            if (rc == 200 && health_ok(body, len)) {
                char url[256];
                pthread_mutex_lock(&d->mu);
                snprintf(url, sizeof(url), "%s", d->masters.m[d->cur_idx].signal_url);
                pthread_mutex_unlock(&d->mu);
                d->ws = gd_net_ws_new(url, on_ws_msg, d);
                d->phase = DIR_PH_WS;
                d->phase_ms = now_ms;
                if (!d->ws) next_master(d, now_ms);
            } else {
                next_master(d, now_ms);
            }
        }
    }
    if (d->ws) {
        gd_net_ws_step(d->ws, ws_revents, now_ms);
        if (d->ws_open_seen && !gd_net_ws_open(d->ws)) lost_master(d, now_ms);
    }
    if ((d->phase == DIR_PH_WS || d->phase == DIR_PH_HELLO || d->phase == DIR_PH_PROVE) &&
        now_ms - d->phase_ms >= HANDSHAKE_MS) next_master(d, now_ms);
    if (d->phase == DIR_PH_READY) {
        flush_outq(d);
        tick_ready(d, now_ms);
    }
}

static void *dir_main(void *arg) {
    gd_dir_t *d = arg;
    tr_nearby_t *engine = d->n;
    for (;;) {
        struct pollfd p[4] = {{.fd = engine->stop_fd, .events = POLLIN},
                              {.fd = d->wake_fd, .events = POLLIN},
                              {.fd = d->udp, .events = POLLIN},
                              {.fd = -1}};
        if (d->ws) gd_net_ws_poll(d->ws, &p[3]);
        gd_dir_flush_changed(d);
        (void)poll(p, 4, gd_dir_check_active(d) ? 20 : 200);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(d->wake_fd, &drained);
        }
        int64_t now_ms = tr_nearby_now_ms();
        if (p[2].revents) gd_dir_udp_read(d, now_ms);
        step_dir(d, p[3].revents, now_ms);
        gd_dir_jobs_tick(d, now_ms);
        gd_dir_check_tick(d, now_ms);
        gd_dir_turn_tick(d, now_ms);
    }
    drop_conn(d);
    gd_dir_jobs_free(d->jobs);
    d->jobs = NULL;
    gd_dir_check_free(d->check);
    d->check = NULL;
    gd_dir_turn_free(d->turn);
    d->turn = NULL;
    if (d->fetch) gd_get_drop(d->fetch);
    d->fetch = NULL;
    tr_nearby_worker_done(engine);
    return NULL;
}

gd_dir_t *gd_dir_new(gd_net_t *net, tr_nearby_t *n, void (*changed)(void *user), void *user) {
    gd_dir_t *d = net && n ? calloc(1, sizeof(*d)) : NULL;
    if (!d) return NULL;
    d->net = net;
    d->n = n;
    d->changed = changed;
    d->user = user;
    d->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    d->udp = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    if (d->wake_fd < 0 || d->udp < 0 || bind(d->udp, (struct sockaddr *)&a, sizeof(a)) != 0) {
        if (d->wake_fd >= 0) close(d->wake_fd);
        if (d->udp >= 0) close(d->udp);
        free(d);
        return NULL;
    }
    pthread_mutex_init(&d->mu, NULL);
    gd_masters_load(&d->masters);
    gd_dir_place_load(d);
    if (!tr_nearby_spawn(n, dir_main, d)) fprintf(stderr, "Directory: no thread\n");
    return d;
}

void gd_dir_free(gd_dir_t *d) {
    if (!d) return;
    drop_conn(d);
    gd_dir_jobs_free(d->jobs);
    d->jobs = NULL;
    gd_dir_check_free(d->check);
    d->check = NULL;
    gd_dir_turn_free(d->turn);
    d->turn = NULL;
    if (d->fetch) gd_get_drop(d->fetch);
    gd_dir_q_free(d->outq, &d->out_head, &d->out_tail);
#ifdef TR_NEARBY_TEST_HOOKS
    gd_dir_q_free(d->test_in, &d->test_in_head, &d->test_in_tail);
    gd_dir_q_free(d->test_sent, &d->test_sent_head, &d->test_sent_tail);
#endif
    if (d->wake_fd >= 0) close(d->wake_fd);
    if (d->udp >= 0) close(d->udp);
    pthread_mutex_destroy(&d->mu);
    free(d);
}

bool gd_dir_masters_known(const gd_dir_t *d) {
    if (!d) return false;
    pthread_mutex_lock((pthread_mutex_t *)&d->mu);
    bool known = d->masters.count > 0;
    pthread_mutex_unlock((pthread_mutex_t *)&d->mu);
    return known;
}
