/* Sealed job giving and taking through a master server (contract R19). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir_jobs.h"

#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOB_LEN 64
#define DATA_MAX 1200000u
#define PART_MAX 32768u
#define NODES_MAX 3
#define TO_MAX 64
#define GIVE_Q_MAX 8
#define TAKEN_MAX 256
#define TAKE_Q_MAX 64
#define TAKE_TRIES_MAX 3
#define WS_ROOM_MIN (64u * 1024u)
#define GO_WAIT_MS 10000
#define KEPT_WAIT_MS 60000

typedef struct {
    char job[JOB_LEN + 1], to[TO_MAX][TR_NEARBY_ID_LEN + 1];
    size_t to_count, len;
    int64_t till_s;
    uint8_t *data;
} give_req_t;

typedef enum { GIVE_IDLE = 0, GIVE_WAIT_GO, GIVE_SENDING, GIVE_WAIT_KEPT } give_phase_t;

typedef struct { char job[JOB_LEN + 1]; size_t size; int tries; bool failed_conn; } take_ent_t;

struct gd_dir_jobs {
    gd_net_mail_fn mail_fn; /* guarded by d->mu */
    gd_dir_kept_fn kept_fn;
    gd_net_done_fn done_fn;
    void *hook_user;
    give_req_t gives[GIVE_Q_MAX];
    size_t give_head, give_tail, give_count;

    give_phase_t give_ph; /* owned by dir_main */
    give_req_t active;
    size_t active_sent, active_next_n, active_nodes, active_replies;
    int64_t give_deadline_ms;

    char taken[TAKEN_MAX][JOB_LEN + 1];
    size_t taken_next, taken_count, take_q_count;
    take_ent_t take_q[TAKE_Q_MAX];
    bool take_active;
    char take_job[JOB_LEN + 1];
    size_t take_expected, take_got, take_cap, take_next_n;
    uint8_t *take_buf;
};

static bool job_hex_ok(const char *s) {
    return s && strlen(s) == JOB_LEN && strspn(s, "0123456789abcdef") == JOB_LEN;
}

static gd_dir_jobs_t *jobs_ensure(gd_dir_t *d) {
    pthread_mutex_lock(&d->mu);
    if (!d->jobs) d->jobs = calloc(1, sizeof(*d->jobs));
    gd_dir_jobs_t *j = d->jobs;
    pthread_mutex_unlock(&d->mu);
    return j;
}

static size_t ws_room(gd_dir_t *d) {
#ifdef TR_NEARBY_TEST_HOOKS
    if (atomic_load_explicit(&d->test_mode, memory_order_acquire)) return 512u * 1024u;
#endif
    return d->ws ? gd_net_ws_room(d->ws) : 0;
}

static bool b64_decode(const char *in, uint8_t *out, size_t cap, size_t *out_len) {
    size_t slen = in ? strlen(in) : 0;
    if (!in || slen % 4 != 0) return false;
    if (!slen) { *out_len = 0; return true; }
    size_t pad = (in[slen - 1] == '=') + (in[slen - 2] == '=');
    size_t max_bytes = (slen / 4) * 3;
    uint8_t *tmp = max_bytes - pad <= cap ? malloc(max_bytes + 4) : NULL;
    if (!tmp) return false;
    int got = EVP_DecodeBlock(tmp, (const unsigned char *)in, (int)slen);
    bool ok = got >= 0 && (size_t)got >= pad && (size_t)got - pad <= cap;
    if (ok && (*out_len = (size_t)got - pad)) memcpy(out, tmp, *out_len);
    free(tmp);
    return ok;
}

static size_t pick_nodes(gd_dir_t *d, char nodes[NODES_MAX][33]) {
    gd_dir_node_t caches[GD_DIR_MAX_NODES];
    size_t n = gd_dir_caches(d, caches), out = 0;
    for (size_t i = 0; i < n && out < NODES_MAX; ++i) {
        if (strcmp(caches[i].id, d->n->identity.id) != 0) snprintf(nodes[out++], 33, "%s", caches[i].id);
    }
    return out;
}

static void give_clear(gd_dir_jobs_t *j) {
    free(j->active.data);
    memset(&j->active, 0, sizeof(j->active));
    j->active_sent = j->active_next_n = j->active_nodes = j->active_replies = 0;
    j->give_deadline_ms = 0;
    j->give_ph = GIVE_IDLE;
}

static void take_clear(gd_dir_jobs_t *j) {
    free(j->take_buf);
    j->take_buf = NULL;
    j->take_job[0] = '\0';
    j->take_active = false;
    j->take_expected = j->take_got = j->take_cap = j->take_next_n = 0;
}

void gd_dir_jobs_free(gd_dir_jobs_t *j) {
    if (!j) return;
    give_clear(j);
    take_clear(j);
    for (size_t i = 0; i < GIVE_Q_MAX; ++i) free(j->gives[i].data);
    free(j);
}

void gd_dir_jobs_reset(gd_dir_t *d) {
    gd_dir_jobs_t *j = d ? d->jobs : NULL;
    if (!j) return;
    pthread_mutex_lock(&d->mu);
    for (size_t i = 0; i < GIVE_Q_MAX; ++i) { free(j->gives[i].data); memset(&j->gives[i], 0, sizeof(j->gives[i])); }
    j->give_head = j->give_tail = j->give_count = 0;
    pthread_mutex_unlock(&d->mu);
    give_clear(j);
    take_clear(j);
    for (size_t i = 0; i < j->take_q_count; ++i) j->take_q[i].failed_conn = false;
}

bool gd_dir_give(gd_dir_t *d, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count,
                 int64_t till_s, const uint8_t *data, size_t len) {
    char nodes[NODES_MAX][33];
    if (!d || !job_hex_ok(job) || !to || !count || count > TO_MAX || !data || !len || len > DATA_MAX ||
        !pick_nodes(d, nodes)) return false;
    gd_dir_jobs_t *j = jobs_ensure(d);
    uint8_t *copy = j ? malloc(len) : NULL;
    if (!copy) return false;
    memcpy(copy, data, len);
    pthread_mutex_lock(&d->mu);
    if (j->give_count >= GIVE_Q_MAX) { pthread_mutex_unlock(&d->mu); free(copy); return false; }
    give_req_t *r = &j->gives[j->give_tail];
    *r = (give_req_t){.to_count = count, .till_s = till_s, .data = copy, .len = len};
    memcpy(r->job, job, JOB_LEN + 1);
    for (size_t i = 0; i < count; ++i) snprintf(r->to[i], sizeof(r->to[i]), "%s", to[i]);
    j->give_tail = (j->give_tail + 1) % GIVE_Q_MAX;
    ++j->give_count;
    pthread_mutex_unlock(&d->mu);
    gd_dir_wake(d);
    return true;
}

void gd_dir_jobs_hooks(gd_dir_t *d, gd_net_mail_fn mail, gd_dir_kept_fn kept, gd_net_done_fn done, void *user) {
    gd_dir_jobs_t *j = d ? jobs_ensure(d) : NULL;
    if (!j) return;
    pthread_mutex_lock(&d->mu);
    j->mail_fn = mail; j->kept_fn = kept; j->done_fn = done; j->hook_user = user;
    pthread_mutex_unlock(&d->mu);
}

static void start_give(gd_dir_t *d, gd_dir_jobs_t *j, int64_t now_ms) {
    char nodes[NODES_MAX][33];
    size_t n_nodes = pick_nodes(d, nodes);
    if (!n_nodes) { give_clear(j); return; }
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "job_put"); tr_jb_kv_str(&jb, "job", j->active.job);
    tr_jb_kv_arr_begin(&jb, "to");
    for (size_t i = 0; i < j->active.to_count; ++i) tr_jb_str(&jb, j->active.to[i]);
    tr_jb_arr_end(&jb);
    tr_jb_kv_int(&jb, "till", j->active.till_s); tr_jb_kv_uint(&jb, "size", j->active.len);
    tr_jb_kv_arr_begin(&jb, "nodes");
    for (size_t i = 0; i < n_nodes; ++i) tr_jb_str(&jb, nodes[i]);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t jlen = 0;
    char *json = tr_jb_take(&jb, &jlen);
    if (json && gd_dir_send_raw(d, json, jlen)) {
        j->active_nodes = n_nodes; j->active_replies = j->active_sent = j->active_next_n = 0;
        j->give_deadline_ms = now_ms + GO_WAIT_MS; j->give_ph = GIVE_WAIT_GO;
    } else give_clear(j);
    free(json);
}

static void send_parts(gd_dir_t *d, gd_dir_jobs_t *j, int64_t now_ms) {
    while (j->give_ph == GIVE_SENDING && ws_room(d) > WS_ROOM_MIN) {
        if (j->active_sent >= j->active.len) {
            char end_msg[128];
            int n = snprintf(end_msg, sizeof(end_msg), "{\"type\":\"job_end\",\"job\":\"%s\"}", j->active.job);
            if (n > 0 && gd_dir_send_raw(d, end_msg, (size_t)n)) {
                j->give_ph = GIVE_WAIT_KEPT;
                j->give_deadline_ms = now_ms + KEPT_WAIT_MS;
            }
            break;
        }
        size_t chunk = j->active.len - j->active_sent;
        if (chunk > PART_MAX) chunk = PART_MAX;
        char *b64 = malloc(((chunk + 2) / 3) * 4 + 4);
        if (!b64) break;
        EVP_EncodeBlock((unsigned char *)b64, j->active.data + j->active_sent, (int)chunk);
        tr_jb_t jb;
        tr_jb_init(&jb, chunk * 2 + 192);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "job_part"); tr_jb_kv_str(&jb, "job", j->active.job);
        tr_jb_kv_uint(&jb, "n", j->active_next_n); tr_jb_kv_str(&jb, "data", b64);
        tr_jb_obj_end(&jb);
        free(b64);
        size_t jlen = 0;
        char *json = tr_jb_take(&jb, &jlen);
        bool sent = json && gd_dir_send_raw(d, json, jlen);
        free(json);
        if (!sent) break;
        j->active_sent += chunk; ++j->active_next_n;
    }
}

static bool was_taken(const gd_dir_jobs_t *j, const char *job) {
    for (size_t i = 0; i < j->taken_count; ++i) if (strcmp(j->taken[i], job) == 0) return true;
    return false;
}

static void take_q_remove(gd_dir_jobs_t *j, const char *job) {
    for (size_t i = 0; i < j->take_q_count; ++i) {
        if (strcmp(j->take_q[i].job, job) != 0) continue;
        memmove(&j->take_q[i], &j->take_q[i + 1], (j->take_q_count - i - 1) * sizeof(j->take_q[0]));
        --j->take_q_count;
        return;
    }
}

static void start_next_take(gd_dir_t *d, gd_dir_jobs_t *j) {
    if (j->take_active) return;
    for (size_t i = 0; i < j->take_q_count; ++i) {
        take_ent_t *e = &j->take_q[i];
        if (e->failed_conn || e->tries >= TAKE_TRIES_MAX) continue;
        char req[128];
        int n = snprintf(req, sizeof(req), "{\"type\":\"job_get\",\"job\":\"%s\"}", e->job);
        if (n > 0 && gd_dir_send_raw(d, req, (size_t)n)) {
            j->take_active = true; memcpy(j->take_job, e->job, JOB_LEN + 1);
            j->take_expected = e->size; j->take_got = j->take_next_n = 0;
        }
        return;
    }
}

static void take_fail(gd_dir_t *d, gd_dir_jobs_t *j, bool remove_now) {
    char job[JOB_LEN + 1];
    memcpy(job, j->take_job, sizeof(job));
    take_clear(j);
    if (remove_now) { take_q_remove(j, job); }
    else for (size_t i = 0; i < j->take_q_count; ++i) {
        if (strcmp(j->take_q[i].job, job) != 0) continue;
        j->take_q[i].failed_conn = true;
        if (++j->take_q[i].tries >= TAKE_TRIES_MAX) take_q_remove(j, job);
        break;
    }
    start_next_take(d, j);
}

static void on_jobs_list(gd_dir_t *d, gd_dir_jobs_t *j, const tr_jv_t *msg) {
    const tr_jv_t *list = tr_jv_get(msg, "list");
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *it = tr_jv_at(list, i);
        const char *job = tr_jv_str(tr_jv_get(it, "job"), "");
        int64_t sz = tr_jv_i64(tr_jv_get(it, "size"), 0);
        if (!job_hex_ok(job) || sz < 0 || (uint64_t)sz > DATA_MAX || was_taken(j, job)) continue;
        if (j->take_active && strcmp(j->take_job, job) == 0) continue;
        bool seen = false;
        for (size_t k = 0; k < j->take_q_count; ++k) seen |= strcmp(j->take_q[k].job, job) == 0;
        if (!seen && j->take_q_count < TAKE_Q_MAX) {
            j->take_q[j->take_q_count] = (take_ent_t){.size = (size_t)sz};
            memcpy(j->take_q[j->take_q_count++].job, job, JOB_LEN + 1);
        }
    }
    start_next_take(d, j);
}

static void on_job_data(gd_dir_t *d, gd_dir_jobs_t *j, const tr_jv_t *msg) {
    if (!j->take_active || strcmp(tr_jv_str(tr_jv_get(msg, "job"), ""), j->take_job) != 0) return;
    if (tr_jv_bool(tr_jv_get(msg, "gone"), false)) { take_fail(d, j, true); return; }
    const tr_jv_t *nv = tr_jv_get(msg, "n"), *dv = tr_jv_get(msg, "data");
    uint8_t part[PART_MAX];
    size_t plen = 0;
    if (!tr_jv_is_int(nv) || tr_jv_i64(nv, -1) != (int64_t)j->take_next_n || !tr_jv_is_str(dv) ||
        !b64_decode(tr_jv_str(dv, NULL), part, sizeof(part), &plen) || j->take_got + plen > DATA_MAX ||
        (j->take_expected > 0 && j->take_got + plen > j->take_expected)) { take_fail(d, j, false); return; }
    if (j->take_got + plen > j->take_cap) {
        size_t cap = j->take_cap ? j->take_cap * 2 : (j->take_expected ? j->take_expected : 65536);
        while (cap < j->take_got + plen) cap *= 2;
        uint8_t *nb = realloc(j->take_buf, cap > DATA_MAX ? DATA_MAX : cap);
        if (!nb) { take_fail(d, j, false); return; }
        j->take_buf = nb;
        j->take_cap = cap > DATA_MAX ? DATA_MAX : cap;
    }
    if (plen) memcpy(j->take_buf + j->take_got, part, plen);
    j->take_got += plen;
    ++j->take_next_n;
    if (!tr_jv_bool(tr_jv_get(msg, "last"), false)) return;
    if (j->take_expected > 0 && j->take_got != j->take_expected) { take_fail(d, j, false); return; }
    pthread_mutex_lock(&d->mu);
    gd_net_mail_fn mail_fn = j->mail_fn;
    void *huser = j->hook_user;
    pthread_mutex_unlock(&d->mu);
    char writers[GD_NET_WRITERS_MAX][TR_NEARBY_ID_LEN + 1];
    size_t wcount = 0;
    tr_jb_t done_jb;
    tr_jb_init(&done_jb, 512);
    bool ok = mail_fn && mail_fn(huser, j->take_job, j->take_buf, j->take_got, writers, &wcount, &done_jb);
    char *done_json = tr_jb_take(&done_jb, NULL);
    if (!ok) { free(done_json); take_fail(d, j, false); return; }
    if (!was_taken(j, j->take_job)) {
        memcpy(j->taken[j->taken_next], j->take_job, JOB_LEN + 1);
        j->taken_next = (j->taken_next + 1) % TAKEN_MAX;
        if (j->taken_count < TAKEN_MAX) ++j->taken_count;
    }
    take_q_remove(j, j->take_job);
    if (done_json && done_json[0] == '{') {
        size_t dlen = strlen(done_json);
        char *out = malloc(dlen + 32);
        int n = out ? snprintf(out, dlen + 32, "{\"type\":\"job_done\",\"done\":%s}", done_json) : -1;
        if (n > 0) (void)gd_dir_send_raw(d, out, (size_t)n);
        free(out);
    }
    free(done_json);
    take_clear(j);
    start_next_take(d, j);
}

void gd_dir_jobs_tick(gd_dir_t *d, int64_t now_ms) {
    gd_dir_jobs_t *j = d && d->phase == DIR_PH_READY ? d->jobs : NULL;
    if (!j) return;
    if ((j->give_ph == GIVE_WAIT_GO || j->give_ph == GIVE_WAIT_KEPT) && now_ms >= j->give_deadline_ms) give_clear(j);
    if (j->give_ph == GIVE_IDLE) {
        pthread_mutex_lock(&d->mu);
        bool popped = j->give_count > 0;
        if (popped) {
            j->active = j->gives[j->give_head];
            memset(&j->gives[j->give_head], 0, sizeof(j->gives[0]));
            j->give_head = (j->give_head + 1) % GIVE_Q_MAX; --j->give_count;
        }
        pthread_mutex_unlock(&d->mu);
        if (popped) start_give(d, j, now_ms);
    }
    if (j->give_ph == GIVE_SENDING) send_parts(d, j, now_ms);
    start_next_take(d, j);
}

bool gd_dir_jobs_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms) {
    gd_dir_jobs_t *j = d ? d->jobs : NULL;
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), "");
    if (strcmp(type, "job_go") == 0) {
        if (j && j->give_ph == GIVE_WAIT_GO && strcmp(job, j->active.job) == 0) {
            j->give_ph = GIVE_SENDING; send_parts(d, j, now_ms);
        }
        return true;
    }
    if (strcmp(type, "job_kept") == 0) {
        if (j && j->give_ph == GIVE_WAIT_KEPT && strcmp(job, j->active.job) == 0) {
            char done_id[JOB_LEN + 1];
            memcpy(done_id, j->active.job, sizeof(done_id));
            give_clear(j);
            pthread_mutex_lock(&d->mu);
            gd_dir_kept_fn kept_fn = j->kept_fn; void *huser = j->hook_user;
            pthread_mutex_unlock(&d->mu);
            if (kept_fn) kept_fn(huser, done_id);
        }
        return true;
    }
    if (strcmp(type, "job_no") == 0) {
        if (j && (j->give_ph == GIVE_WAIT_GO || j->give_ph == GIVE_WAIT_KEPT) && strcmp(job, j->active.job) == 0) {
            const char *why = tr_jv_str(tr_jv_get(msg, "why"), "");
            if (j->give_ph == GIVE_WAIT_GO || strcmp(why, "done") == 0 || ++j->active_replies >= j->active_nodes)
                give_clear(j);
        }
        return true;
    }
    if (strcmp(type, "job_done") == 0) {
        const tr_jv_t *dv = tr_jv_get(msg, "done");
        if (j && tr_jv_is_obj(dv)) {
            pthread_mutex_lock(&d->mu);
            gd_net_done_fn done_fn = j->done_fn; void *huser = j->hook_user;
            pthread_mutex_unlock(&d->mu);
            if (done_fn) done_fn(huser, dv);
        }
        return true;
    }
    if (strcmp(type, "jobs") == 0) { if (j) on_jobs_list(d, j, msg); return true; }
    if (strcmp(type, "job_data") == 0) { if (j) on_job_data(d, j, msg); return true; }
    return false;
}
