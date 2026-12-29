/* Self-test measurements over the directory master connection (contracts R17, R18). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir_check.h"
#include "gd_net.h"

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHK_WAIT_MS 20000
#define CHK_PING_COUNT 10
#define CHK_PING_GAP_MS 100
#define CHK_PING_TIMEOUT_MS 900
#define CHK_PING_TOTAL_MS 10000
#define CHK_SPEED_PARTS 32
#define CHK_SPEED_PART_BYTES 32768u
#define CHK_WS_ROOM_MIN (64u * 1024u)
/* The master's limits for one connection (R17), with a second to spare. */
#define CHK_SPEED_EVERY_MS 601000
#define CHK_SELFTEST_EVERY_MS 61000

typedef enum { CHK_IDLE = 0, CHK_PING, CHK_SELFTEST, CHK_SPEED } chk_kind_t;
typedef enum { SPD_REQ = 0, SPD_WAIT_GO, SPD_SEND, SPD_WAIT_RES } spd_ph_t;

struct gd_dir_check {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    chk_kind_t kind;
    bool done;
    int rc; /* 0 ok, -1 err */
    char id[17];

    /* ping */
    int pings_sent;
    bool ping_waiting;
    int64_t ping_start_ms, ping_sent_ms, ping_next_ms;
    int rtts[CHK_PING_COUNT];
    int answered;
    int median_ms;

    /* selftest */
    char eps[3][64];
    bool st_sent;
    bool reached[3];

    /* speed */
    spd_ph_t spd_ph;
    int parts_sent;
    int speed_ms;
    uint8_t *speed_buf;

    /* of this connection: 0 is never */
    int64_t speed_at_ms, selftest_at_ms;
    double mbit; /* of the last speed test, 0: it failed */
};

static gd_dir_check_t *chk_ensure(gd_dir_t *d) {
    pthread_mutex_lock(&d->mu);
    if (!d->check) {
        gd_dir_check_t *c = calloc(1, sizeof(*c));
        if (c) {
            pthread_mutex_init(&c->mu, NULL);
            pthread_cond_init(&c->cond, NULL);
            d->check = c;
        }
    }
    gd_dir_check_t *c = d->check;
    pthread_mutex_unlock(&d->mu);
    return c;
}

static size_t ws_room(gd_dir_t *d) {
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&d->test_mode, memory_order_acquire)) return 512u * 1024u;
#endif
    return d->ws ? gd_net_ws_room(d->ws) : 0;
}

static void random_id16(char out[17]) {
    uint8_t b[8];
    if (RAND_bytes(b, sizeof(b)) != 1) {
        for (size_t i = 0; i < sizeof(b); ++i) b[i] = (uint8_t)(i * 37 + 13);
    }
    for (size_t i = 0; i < sizeof(b); ++i) snprintf(out + i * 2, 3, "%02x", b[i]);
}

static int cmp_int(const void *a, const void *b) {
    return (*(const int *)a > *(const int *)b) - (*(const int *)a < *(const int *)b);
}

static void finish_locked(gd_dir_check_t *c, int rc) {
    c->done = true; c->rc = rc; c->kind = CHK_IDLE;
    pthread_cond_broadcast(&c->cond);
}

static int wait_done_locked(gd_dir_check_t *c, int timeout_ms) {
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += timeout_ms / 1000;
    dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec += 1; dl.tv_nsec -= 1000000000L; }
    while (!c->done) {
        if (pthread_cond_timedwait(&c->cond, &c->mu, &dl) != 0) {
            c->kind = CHK_IDLE;
            return -1;
        }
    }
    return c->rc;
}

void gd_dir_check_free(gd_dir_check_t *c) {
    if (!c) return;
    free(c->speed_buf);
    pthread_cond_destroy(&c->cond);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

void gd_dir_check_reset(gd_dir_t *d) {
    gd_dir_check_t *c = d ? d->check : NULL;
    if (!c) return;
    pthread_mutex_lock(&c->mu);
    if (c->kind != CHK_IDLE) finish_locked(c, -1);
    c->speed_at_ms = c->selftest_at_ms = 0;
    c->mbit = 0;
    pthread_mutex_unlock(&c->mu);
}

bool gd_dir_check_active(gd_dir_t *d) {
    gd_dir_check_t *c = d ? d->check : NULL;
    if (!c) return false;
    pthread_mutex_lock(&c->mu);
    bool act = c->kind != CHK_IDLE;
    pthread_mutex_unlock(&c->mu);
    return act;
}

static void tick_ping(gd_dir_t *d, gd_dir_check_t *c, int64_t now_ms) {
    if (!c->ping_start_ms) c->ping_start_ms = now_ms;
    if (c->ping_waiting && now_ms - c->ping_sent_ms >= CHK_PING_TIMEOUT_MS) {
        c->ping_waiting = false;
    }
    if (now_ms - c->ping_start_ms >= CHK_PING_TOTAL_MS || (c->pings_sent >= CHK_PING_COUNT && !c->ping_waiting)) {
        if (c->answered > 0) {
            int tmp[CHK_PING_COUNT];
            memcpy(tmp, c->rtts, (size_t)c->answered * sizeof(int));
            qsort(tmp, (size_t)c->answered, sizeof(int), cmp_int);
            c->median_ms = tmp[c->answered / 2];
        } else {
            c->median_ms = -1;
        }
        finish_locked(c, 0);
        return;
    }
    if (c->pings_sent < CHK_PING_COUNT && !c->ping_waiting && now_ms >= c->ping_next_ms) {
        c->ping_sent_ms = now_ms;
        c->ping_next_ms = now_ms + CHK_PING_GAP_MS;
        c->ping_waiting = true;
        ++c->pings_sent;
        pthread_mutex_unlock(&c->mu);
        (void)gd_dir_send_raw(d, "{\"type\":\"ping\"}", 15);
        pthread_mutex_lock(&c->mu);
    }
}

static void send_speed_parts(gd_dir_t *d, gd_dir_check_t *c) {
    if (!c->speed_buf) {
        c->speed_buf = malloc(CHK_SPEED_PART_BYTES);
        if (!c->speed_buf) { finish_locked(c, -1); return; }
        if (RAND_bytes(c->speed_buf, (int)CHK_SPEED_PART_BYTES) != 1) {
            for (size_t i = 0; i < CHK_SPEED_PART_BYTES; ++i) c->speed_buf[i] = (uint8_t)(i * 131u + 17u);
        }
    }
    char id[17];
    memcpy(id, c->id, sizeof(id));
    while (c->kind == CHK_SPEED && c->spd_ph == SPD_SEND && c->parts_sent < CHK_SPEED_PARTS &&
           ws_room(d) > CHK_WS_ROOM_MIN) {
        char *b64 = malloc(((CHK_SPEED_PART_BYTES + 2) / 3) * 4 + 4);
        if (!b64) { finish_locked(c, -1); return; }
        EVP_EncodeBlock((unsigned char *)b64, c->speed_buf, (int)CHK_SPEED_PART_BYTES);
        tr_jb_t jb;
        tr_jb_init(&jb, CHK_SPEED_PART_BYTES * 2 + 128);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "speed_part");
        tr_jb_kv_str(&jb, "id", id);
        tr_jb_kv_str(&jb, "data", b64);
        tr_jb_obj_end(&jb);
        free(b64);
        size_t jlen = 0;
        char *json = tr_jb_take(&jb, &jlen);
        pthread_mutex_unlock(&c->mu);
        bool sent = json && gd_dir_send_raw(d, json, jlen);
        pthread_mutex_lock(&c->mu);
        free(json);
        if (!sent) break;
        ++c->parts_sent;
    }
    if (c->kind == CHK_SPEED && c->spd_ph == SPD_SEND && c->parts_sent >= CHK_SPEED_PARTS) {
        c->spd_ph = SPD_WAIT_RES;
    }
}

void gd_dir_check_tick(gd_dir_t *d, int64_t now_ms) {
    gd_dir_check_t *c = d ? d->check : NULL;
    if (!c) return;
    pthread_mutex_lock(&c->mu);
    if (c->kind == CHK_IDLE) { pthread_mutex_unlock(&c->mu); return; }
    if (d->phase != DIR_PH_READY) {
        finish_locked(c, -1);
        pthread_mutex_unlock(&c->mu);
        return;
    }
    if (c->kind == CHK_PING) {
        tick_ping(d, c, now_ms);
    } else if (c->kind == CHK_SELFTEST && !c->st_sent) {
        c->st_sent = true;
        tr_jb_t jb;
        tr_jb_init(&jb, 256);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "selftest");
        tr_jb_kv_str(&jb, "id", c->id);
        tr_jb_kv_arr_begin(&jb, "endpoints");
        for (int i = 0; i < 3; ++i) tr_jb_str(&jb, c->eps[i]);
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
        size_t jlen = 0;
        char *json = tr_jb_take(&jb, &jlen);
        pthread_mutex_unlock(&c->mu);
        bool sent = json && gd_dir_send_raw(d, json, jlen);
        free(json);
        pthread_mutex_lock(&c->mu);
        if (!sent && c->kind == CHK_SELFTEST) finish_locked(c, -1);
    } else if (c->kind == CHK_SPEED) {
        if (c->spd_ph == SPD_REQ) {
            char msg[96];
            int n = snprintf(msg, sizeof(msg), "{\"type\":\"speed\",\"id\":\"%s\"}", c->id);
            c->spd_ph = SPD_WAIT_GO;
            pthread_mutex_unlock(&c->mu);
            bool sent = n > 0 && gd_dir_send_raw(d, msg, (size_t)n);
            pthread_mutex_lock(&c->mu);
            if (!sent && c->kind == CHK_SPEED) finish_locked(c, -1);
        } else if (c->spd_ph == SPD_SEND) {
            send_speed_parts(d, c);
        }
    }
    pthread_mutex_unlock(&c->mu);
}

bool gd_dir_check_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms) {
    gd_dir_check_t *c = d ? d->check : NULL;
    if (!c || !type) return false;
    bool handled = false;
    pthread_mutex_lock(&c->mu);
    if (strcmp(type, "pong") == 0) {
        if (c->kind == CHK_PING && c->ping_waiting) {
            int64_t rtt = now_ms - c->ping_sent_ms;
            if (rtt < 0) rtt = 0;
            if (c->answered < CHK_PING_COUNT) c->rtts[c->answered++] = (int)rtt;
            c->ping_waiting = false;
        }
    } else if (strcmp(type, "selftest") == 0) {
        const char *id = tr_jv_str(tr_jv_get(msg, "id"), "");
        const tr_jv_t *arr = tr_jv_get(msg, "reached");
        if (c->kind == CHK_SELFTEST && strcmp(id, c->id) == 0 && tr_jv_len(arr) == 3) {
            for (int i = 0; i < 3; ++i) c->reached[i] = tr_jv_bool(tr_jv_at(arr, (size_t)i), false);
            finish_locked(c, 0);
            handled = true;
        }
    } else if (strcmp(type, "speed_go") == 0) {
        const char *id = tr_jv_str(tr_jv_get(msg, "id"), "");
        if (c->kind == CHK_SPEED && c->spd_ph == SPD_WAIT_GO && strcmp(id, c->id) == 0) {
            c->spd_ph = SPD_SEND;
            send_speed_parts(d, c);
            handled = true;
        }
    } else if (strcmp(type, "speed") == 0) {
        const char *id = tr_jv_str(tr_jv_get(msg, "id"), "");
        const tr_jv_t *msv = tr_jv_get(msg, "ms");
        if (c->kind == CHK_SPEED && strcmp(id, c->id) == 0 && tr_jv_is_int(msv)) {
            c->speed_ms = (int)tr_jv_i64(msv, -1);
            finish_locked(c, c->speed_ms > 0 ? 0 : -1);
            handled = true;
        }
    }
    pthread_mutex_unlock(&c->mu);
    return handled;
}

int gd_dir_check_master(gd_dir_t *d, int *answered_out, int *median_ms_out) {
    if (!d || gd_dir_status(d) != GD_DIR_READY) return -1;
    gd_dir_check_t *c = chk_ensure(d);
    if (!c) return -1;
    pthread_mutex_lock(&c->mu);
    if (c->kind != CHK_IDLE) { pthread_mutex_unlock(&c->mu); return -1; }
    c->kind = CHK_PING; c->done = false; c->rc = -1;
    c->pings_sent = c->answered = 0; c->ping_waiting = false;
    c->ping_start_ms = c->ping_sent_ms = c->ping_next_ms = 0; c->median_ms = -1;
    pthread_mutex_unlock(&c->mu);
    gd_dir_wake(d);
    pthread_mutex_lock(&c->mu);
    int rc = wait_done_locked(c, CHK_WAIT_MS);
    int ans = c->answered, med = c->median_ms;
    pthread_mutex_unlock(&c->mu);
    if (rc < 0) return -1;
    if (answered_out) *answered_out = ans;
    if (median_ms_out) *median_ms_out = med;
    return (ans >= 9 && med >= 0 && med <= 300) ? 1 : 0;
}

/* Waits until the master takes the next `selftest`; false when the engine stops first. */
static bool selftest_turn(gd_dir_t *d, gd_dir_check_t *c) {
    for (;;) {
        pthread_mutex_lock(&c->mu);
        int64_t left = c->selftest_at_ms ? c->selftest_at_ms + CHK_SELFTEST_EVERY_MS - tr_nearby_now_ms() : 0;
        pthread_mutex_unlock(&c->mu);
        if (left <= 0) return true;
        struct pollfd p = {.fd = d->n->stop_fd, .events = POLLIN};
        if (poll(&p, 1, left > 1000 ? 1000 : (int)left) > 0) return false;
    }
}

int gd_dir_check_selftest(gd_dir_t *d, const char *ep0, const char *ep1, const char *ep2, bool reached[3]) {
    if (!d || !ep0 || !ep1 || !ep2 || !reached || gd_dir_status(d) != GD_DIR_READY) return -1;
    gd_dir_check_t *c = chk_ensure(d);
    if (!c || !selftest_turn(d, c)) return -1;
    pthread_mutex_lock(&c->mu);
    if (c->kind != CHK_IDLE) { pthread_mutex_unlock(&c->mu); return -1; }
    c->selftest_at_ms = tr_nearby_now_ms();
    c->kind = CHK_SELFTEST; c->done = false; c->rc = -1; c->st_sent = false;
    random_id16(c->id);
    snprintf(c->eps[0], sizeof(c->eps[0]), "%s", ep0);
    snprintf(c->eps[1], sizeof(c->eps[1]), "%s", ep1);
    snprintf(c->eps[2], sizeof(c->eps[2]), "%s", ep2);
    memset(c->reached, 0, sizeof(c->reached));
    pthread_mutex_unlock(&c->mu);
    gd_dir_wake(d);
    pthread_mutex_lock(&c->mu);
    int rc = wait_done_locked(c, CHK_WAIT_MS);
    if (rc == 0) memcpy(reached, c->reached, sizeof(c->reached));
    pthread_mutex_unlock(&c->mu);
    return rc;
}

int gd_dir_check_speed(gd_dir_t *d, double *mbit_out) {
    if (!d || !mbit_out || gd_dir_status(d) != GD_DIR_READY) return -1;
    gd_dir_check_t *c = chk_ensure(d);
    if (!c) return -1;
    pthread_mutex_lock(&c->mu);
    if (c->kind != CHK_IDLE) { pthread_mutex_unlock(&c->mu); return -1; }
    int64_t now_ms = tr_nearby_now_ms();
    if (c->mbit > 0 && now_ms - c->speed_at_ms < CHK_SPEED_EVERY_MS) { /* the master would refuse another */
        *mbit_out = c->mbit;
        pthread_mutex_unlock(&c->mu);
        return 0;
    }
    c->speed_at_ms = now_ms;
    c->mbit = 0;
    c->kind = CHK_SPEED; c->done = false; c->rc = -1;
    c->spd_ph = SPD_REQ; c->parts_sent = 0; c->speed_ms = -1;
    random_id16(c->id);
    pthread_mutex_unlock(&c->mu);
    gd_dir_wake(d);
    pthread_mutex_lock(&c->mu);
    int rc = wait_done_locked(c, CHK_WAIT_MS);
    if (rc == 0 && c->speed_ms > 0) *mbit_out = c->mbit = 8388.608 / (double)c->speed_ms;
    else rc = -1;
    pthread_mutex_unlock(&c->mu);
    return rc;
}
