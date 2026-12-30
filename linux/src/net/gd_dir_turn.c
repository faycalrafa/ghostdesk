/* Relay TURN credentials requested from the master directory (contract R16). */
#define TR_NEARBY_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir_turn.h"
#include "gd_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TURN_SLOTS 2
#define TURN_REFRESH_MS (50LL * 60 * 1000)
#define TURN_MAX_TTL_MS (60LL * 60 * 1000)
#define TURN_ASK_WAIT_MS 4000
#define TURN_RATE_MAX 10
#define TURN_LIST_MS 5000 /* a list that is older is asked for again */
#define TURN_LIST_EVERY_MS 60000 /* as gd_dir.c asks by itself */
#define TURN_RATE_WIN_MS 60000

typedef struct {
    bool valid;
    char node_id[33];
    gd_turn_t info;
    int64_t at_ms, ttl_ms;
} turn_slot_t;

struct gd_dir_turn {
    bool want; /* guarded by d->mu */
    turn_slot_t slots[TURN_SLOTS];
    char asked_id[TURN_SLOTS][33]; /* owned by dir_main */
    int64_t asked_ms[TURN_SLOTS];
    int64_t sent_ms[TURN_RATE_MAX];
    size_t sent_n, sent_idx;
};

static gd_dir_turn_t *turn_ensure(gd_dir_t *d) {
    pthread_mutex_lock(&d->mu);
    if (!d->turn) d->turn = calloc(1, sizeof(*d->turn));
    gd_dir_turn_t *t = d->turn;
    pthread_mutex_unlock(&d->mu);
    return t;
}

void gd_dir_turn_free(gd_dir_turn_t *t) { free(t); }

void gd_dir_turn_reset(gd_dir_t *d) {
    gd_dir_turn_t *t = d ? d->turn : NULL;
    if (!t) return;
    memset(t->asked_id, 0, sizeof(t->asked_id));
    memset(t->asked_ms, 0, sizeof(t->asked_ms));
}

void gd_dir_turn_want(gd_dir_t *d) {
    if (!d) return;
    gd_dir_turn_t *t = turn_ensure(d);
    if (!t) return;
    pthread_mutex_lock(&d->mu);
    t->want = true;
    pthread_mutex_unlock(&d->mu);
    gd_dir_wake(d);
}

static bool valid_slot(const turn_slot_t *s, int64_t now_ms, int64_t max_age) {
    if (!s->valid || now_ms < s->at_ms) return false;
    int64_t limit = s->ttl_ms < max_age ? s->ttl_ms : max_age;
    return now_ms - s->at_ms < limit;
}

size_t gd_dir_turn(gd_dir_t *d, gd_turn_t out[TURN_SLOTS]) {
    if (!d || !out) return 0;
    int64_t now_ms = tr_nearby_now_ms();
    size_t count = 0;
    pthread_mutex_lock(&d->mu);
    const gd_dir_turn_t *t = d->turn;
    for (size_t i = 0; t && i < TURN_SLOTS; ++i) {
        if (valid_slot(&t->slots[i], now_ms, TURN_MAX_TTL_MS)) out[count++] = t->slots[i].info;
    }
    pthread_mutex_unlock(&d->mu);
    return count;
}

void gd_dir_turn_forget(gd_dir_t *d, const char *credential) {
    if (!d || !credential || !credential[0]) return;
    pthread_mutex_lock(&d->mu);
    gd_dir_turn_t *t = d->turn;
    for (size_t i = 0; t && i < TURN_SLOTS; ++i) {
        if (t->slots[i].valid && strcmp(t->slots[i].info.credential, credential) == 0) memset(&t->slots[i], 0, sizeof(t->slots[i]));
    }
    pthread_mutex_unlock(&d->mu);
}

static bool rate_allow(gd_dir_turn_t *t, int64_t now_ms) {
    if (t->sent_n == TURN_RATE_MAX && now_ms - t->sent_ms[t->sent_idx] < TURN_RATE_WIN_MS) return false;
    t->sent_ms[t->sent_idx] = now_ms;
    t->sent_idx = (t->sent_idx + 1) % TURN_RATE_MAX;
    if (t->sent_n < TURN_RATE_MAX) ++t->sent_n;
    return true;
}

void gd_dir_turn_tick(gd_dir_t *d, int64_t now_ms) {
    gd_dir_turn_t *t = d && d->phase == DIR_PH_READY ? d->turn : NULL;
    if (!t) return;
    pthread_mutex_lock(&d->mu);
    bool want = t->want;
    t->want = false;
    pthread_mutex_unlock(&d->mu);
    if (!want) return;
    if (d->dir_req_ms - now_ms < TURN_LIST_EVERY_MS - TURN_LIST_MS) d->dir_req_ms = now_ms; /* who is there now? */
    gd_dir_node_t relays[GD_DIR_MAX_NODES];
    size_t all = gd_dir_relays(d, relays), rn = 0;
    for (size_t i = 0; i < all; ++i) {
        if (relays[i].caps & GD_DIR_CAP_TURN) relays[rn++] = relays[i]; /* one with STUN alone carries no call */
    }
    for (size_t i = 0; i < rn && i < TURN_SLOTS; ++i) {
        const char *id = relays[i].id;
        if (!id[0]) continue;
        bool fresh = false, pending = false;
        pthread_mutex_lock(&d->mu);
        for (size_t k = 0; k < TURN_SLOTS; ++k) {
            if (strcmp(t->slots[k].node_id, id) == 0 && valid_slot(&t->slots[k], now_ms, TURN_REFRESH_MS)) fresh = true;
        }
        pthread_mutex_unlock(&d->mu);
        if (fresh) continue;
        for (size_t k = 0; k < TURN_SLOTS; ++k) {
            if (strcmp(t->asked_id[k], id) == 0 && now_ms - t->asked_ms[k] < TURN_ASK_WAIT_MS) pending = true;
        }
        if (pending || !rate_allow(t, now_ms)) continue;
        size_t slot = i;
        for (size_t k = 0; k < TURN_SLOTS; ++k) {
            if (!t->asked_id[k][0] || now_ms - t->asked_ms[k] >= TURN_ASK_WAIT_MS) {
                slot = k;
                break;
            }
        }
        snprintf(t->asked_id[slot], sizeof(t->asked_id[slot]), "%s", id);
        t->asked_ms[slot] = now_ms;
        tr_jb_t jb;
        tr_jb_init(&jb, 128);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "turn");
        tr_jb_kv_str(&jb, "node_id", id);
        tr_jb_obj_end(&jb);
        size_t len = 0;
        char *json = tr_jb_take(&jb, &len);
        if (json && len) (void)gd_dir_send_raw(d, json, len);
        free(json);
    }
}

bool gd_dir_turn_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms) {
    if (!type || strcmp(type, "turn") != 0) return false;
    gd_dir_turn_t *t = d ? d->turn : NULL;
    if (!t) return true;
    const char *nid = tr_jv_str(tr_jv_get(msg, "node_id"), "");
    const char *urls = tr_jv_str(tr_jv_get(msg, "urls"), "");
    const char *user = tr_jv_str(tr_jv_get(msg, "username"), "");
    const char *cred = tr_jv_str(tr_jv_get(msg, "credential"), "");
    const char *wss = tr_jv_str(tr_jv_get(msg, "wss"), "");
    int64_t ttl = tr_jv_i64(tr_jv_get(msg, "ttl"), 3600);
    int asked = -1;
    for (int i = 0; i < TURN_SLOTS; ++i) {
        if (t->asked_id[i][0] && strcmp(t->asked_id[i], nid) == 0) asked = i;
    }
    if (asked < 0) return true; /* ignore credentials for a node that was not asked for */
    t->asked_id[asked][0] = '\0';
    t->asked_ms[asked] = 0;
    if (strncmp(urls, "turn:", 5) != 0 || !user[0] || !cred[0] || ttl <= 0 ||
        strlen(urls) >= sizeof(t->slots[0].info.urls) ||
        strlen(user) >= sizeof(t->slots[0].info.username) ||
        strlen(cred) >= sizeof(t->slots[0].info.credential)) {
        return true;
    }
    int64_t ttl_ms = ttl * 1000LL;
    if (ttl_ms > TURN_MAX_TTL_MS) ttl_ms = TURN_MAX_TTL_MS;
    pthread_mutex_lock(&d->mu);
    int target = asked;
    for (int i = 0; i < TURN_SLOTS; ++i) {
        if (strcmp(t->slots[i].node_id, nid) == 0) target = i;
    }
    turn_slot_t *s = &t->slots[target];
    s->valid = true;
    snprintf(s->node_id, sizeof(s->node_id), "%s", nid);
    snprintf(s->info.urls, sizeof(s->info.urls), "%s", urls);
    snprintf(s->info.username, sizeof(s->info.username), "%s", user);
    snprintf(s->info.credential, sizeof(s->info.credential), "%s", cred);
    if (wss[0] && gd_net_relay_url(wss) && strlen(wss) < sizeof(s->info.wss)) {
        snprintf(s->info.wss, sizeof(s->info.wss), "%s", wss);
    } else {
        s->info.wss[0] = '\0';
    }
    s->at_ms = now_ms;
    s->ttl_ms = ttl_ms;
    pthread_mutex_unlock(&d->mu);
    return true;
}
