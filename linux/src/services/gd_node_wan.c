/* This computer as a master-listed cache/relay node (contracts R17, R18, R19). */
#include "gd_node_internal.h"
#include "net/gd_dir.h"
#include "net/gd_net.h"
#include "util/gd_edge.h"

#include <arpa/inet.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAN_HB_MS 15000
#define WAN_RX_TIMEOUT_MS 60000
#define WAN_CHAL_WAIT_MS 2500
#define WAN_CHAL_BLOCK_MAX 4096u
#define WAN_FETCH_CHUNK 32768u
#define WAN_HOLDING_BATCH 200u
#define WAN_RECHECK_WEEK_MS (7LL * 24 * 3600 * 1000)
#define WAN_RECHECK_IP_MS (10LL * 60 * 1000)
#define WAN_LEGACY_CHECK_MS (60LL * 1000)
#define EDGE_PORT_DEFAULT 3478
#define EDGE_PORT_MIN 49160
#define EDGE_PORT_MAX 49223
#define EDGE_DEATH_WINDOW_MS (10LL * 60 * 1000)

static bool is_hex(const char *s, size_t n) {
    if (!s || strlen(s) != n) return false;
    for (size_t i = 0; i < n; ++i)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
    return true;
}
static bool sha256_hex(const uint8_t *data, size_t len, char out[65]) {
    uint8_t digest[32]; unsigned int dlen = 0;
    if (EVP_Digest(data, len, digest, &dlen, EVP_sha256(), NULL) != 1 || dlen != 32) return false;
    for (size_t i = 0; i < 32; ++i) snprintf(out + i * 2, 3, "%02x", digest[i]);
    return true;
}
static char *b64_encode(const uint8_t *data, size_t len) {
    char *out = malloc(4 * ((len + 2) / 3) + 1);
    if (!out) return NULL;
    int got = EVP_EncodeBlock((unsigned char *)out, data, (int)len);
    if (got < 0) { free(out); return NULL; }
    out[got] = '\0'; return out;
}
static uint8_t *b64_decode(const char *in, size_t max_len, size_t *out_len) {
    size_t n = in ? strlen(in) : 0;
    if (!n || (n % 4) != 0) return NULL;
    size_t pad = (in[n - 1] == '=') + (n > 1 && in[n - 2] == '=');
    if ((n / 4) * 3 - pad > max_len) return NULL;
    uint8_t *out = malloc((n / 4) * 3 + 1);
    if (!out) return NULL;
    int got = EVP_DecodeBlock(out, (const unsigned char *)in, (int)n);
    if (got < 0 || (size_t)got < pad) { free(out); return NULL; }
    *out_len = (size_t)got - pad; return out;
}
static gd_dir_t *dir_of(gd_node_t *n) { gd_net_t *net = n ? gd_services_net(n->services) : NULL; return net ? gd_net_dir(net) : NULL; }
static void send_jb(gd_dir_t *d, tr_jb_t *jb) {
    size_t len = 0; char *json = tr_jb_take(jb, &len);
    if (d && json && len) (void)gd_dir_send(d, json, len);
    free(json);
}
static void send_msg(gd_dir_t *d, const char *type, const char *k1, const char *v1, const char *k2, const char *v2) {
    tr_jb_t jb; tr_jb_init(&jb, 160); tr_jb_obj_begin(&jb); tr_jb_kv_str(&jb, "type", type);
    if (k1 && v1) tr_jb_kv_str(&jb, k1, v1);
    if (k2 && v2 && v2[0]) tr_jb_kv_str(&jb, k2, v2);
    tr_jb_obj_end(&jb); send_jb(d, &jb);
}
static void send_chal_ok(gd_dir_t *d, const char *id, bool seen, bool has_sha, const char *sha) {
    tr_jb_t jb; tr_jb_init(&jb, 160); tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "challenge_ok"); tr_jb_kv_str(&jb, "id", id); tr_jb_kv_bool(&jb, "seen", seen);
    if (has_sha && sha[0]) tr_jb_kv_str(&jb, "sha", sha);
    tr_jb_obj_end(&jb); send_jb(d, &jb);
}
static void record_score(gd_node_t *n, bool pass, bool for_relay, bool for_cache) {
    n->wan_scores[n->wan_scores_idx] = pass ? 1 : 0; n->wan_scores_idx = (n->wan_scores_idx + 1) % 10;
    if (n->wan_scores_n < 10) ++n->wan_scores_n;
    unsigned sum = 0; for (size_t i = 0; i < n->wan_scores_n; ++i) sum += n->wan_scores[i];
    n->listed_score = (int)((sum * 100u) / n->wan_scores_n);
    if (pass && for_relay) n->listed_relay = true;
    if (pass && for_cache) n->listed_cache = true;
    n->dirty = true;
}
static void free_wan_rx(gd_node_t *n) {
    free(n->wan_rx); free(n->wan_rx_data);
    n->wan_rx = NULL; n->wan_rx_data = NULL; n->wan_rx_got = 0;
    n->wan_rx_next_n = 0; n->wan_rx_bad = false; n->wan_rx_reject[0] = '\0'; n->wan_rx_ms = 0;
}

static void handle_store(gd_node_t *n, const tr_jv_t *msg) {
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), ""), *giver = tr_jv_str(tr_jv_get(msg, "giver"), "");
    const tr_jv_t *to = tr_jv_get(msg, "to");
    int64_t size = tr_jv_i64(tr_jv_get(msg, "size"), 0), till = tr_jv_i64(tr_jv_get(msg, "till"), 0);
    size_t to_n = tr_jv_len(to);
    bool valid = gd_node_job_valid(job) && is_hex(giver, 32) && tr_jv_is_arr(to) &&
                 to_n >= 1 && to_n <= GD_NODE_TO_MAX && size >= 1 && size <= (int64_t)GD_NODE_DATA_MAX && till > 0;
    for (size_t i = 0; valid && i < to_n; ++i) valid = is_hex(tr_jv_str(tr_jv_at(to, i), ""), TR_NEARBY_ID_LEN);
    pthread_mutex_lock(&n->mu);
    free_wan_rx(n);
    if (valid && (n->wan_rx = calloc(1, sizeof(*n->wan_rx)))) {
        int64_t now_s = gd_node_wall_ms() / 1000;
        snprintf(n->wan_rx->job, sizeof(n->wan_rx->job), "%s", job);
        snprintf(n->wan_rx->giver, sizeof(n->wan_rx->giver), "%s", giver);
        n->wan_rx->to_count = to_n;
        for (size_t i = 0; i < to_n; ++i) snprintf(n->wan_rx->to[i], sizeof(n->wan_rx->to[i]), "%s", tr_jv_str(tr_jv_at(to, i), ""));
        n->wan_rx->till = till > now_s + GD_NODE_KEEP_S ? now_s + GD_NODE_KEEP_S : till;
        n->wan_rx->at = gd_node_wall_ms(); n->wan_rx->size = (size_t)size;
        n->wan_rx->rel = TR_NEARBY_STRANGER; n->wan_rx_ms = tr_nearby_now_ms();
        if (!n->on) snprintf(n->wan_rx_reject, sizeof(n->wan_rx_reject), "off");
        else if (!(n->wan_rx_data = malloc((size_t)size))) n->wan_rx_bad = true;
    }
    pthread_mutex_unlock(&n->mu);
}
static void handle_store_part(gd_node_t *n, const tr_jv_t *msg) {
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), ""), *data = tr_jv_str(tr_jv_get(msg, "data"), "");
    int64_t idx = tr_jv_i64(tr_jv_get(msg, "n"), -1);
    pthread_mutex_lock(&n->mu);
    if (n->wan_rx && strcmp(n->wan_rx->job, job) == 0 && !n->wan_rx_reject[0] && !n->wan_rx_bad) {
        size_t len = 0; uint8_t *dec = b64_decode(data, WAN_FETCH_CHUNK, &len);
        if (!dec || idx != n->wan_rx_next_n || len == 0 || len > n->wan_rx->size - n->wan_rx_got) n->wan_rx_bad = true;
        else { memcpy(n->wan_rx_data + n->wan_rx_got, dec, len); n->wan_rx_got += len; ++n->wan_rx_next_n; n->wan_rx_ms = tr_nearby_now_ms(); }
        free(dec);
    }
    pthread_mutex_unlock(&n->mu);
}

static void handle_store_end(gd_node_t *n, const tr_jv_t *msg) {
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), "");
    bool bad = tr_jv_bool(tr_jv_get(msg, "bad"), false), kept = false, respond = false;
    char reply_why[16] = ""; gd_dir_t *d = dir_of(n);
    pthread_mutex_lock(&n->mu);
    if (n->wan_rx && strcmp(n->wan_rx->job, job) == 0) {
        if (!bad && n->wan_rx_reject[0]) { snprintf(reply_why, sizeof(reply_why), "%s", n->wan_rx_reject); respond = true; }
        else if (!bad && !n->wan_rx_bad && n->wan_rx_got == n->wan_rx->size && n->on) {
            gd_node_put_t r = gd_node_store_put(n->store, n->wan_rx, n->wan_rx_data, (uint64_t)n->limit << 20, gd_node_gone, n);
            if (r == GD_NODE_KEPT) {
                gd_node_log(&n->log, "kept", job, NULL, NULL, (int64_t)n->wan_rx->size);
                gd_node_traffic_job(n, "keep", n->wan_rx->giver, n->wan_rx->to_count ? n->wan_rx->to[0] : "", "master", "", n->wan_rx->size, 0, "waiting");
                n->dirty = true; gd_node_pump_all_locked(n); kept = respond = true;
            } else if (r == GD_NODE_FULL || r == GD_NODE_LIMIT) {
                const char *why = r == GD_NODE_FULL ? "full" : "limit";
                gd_node_log(&n->log, "refused", job, NULL, why, (int64_t)n->wan_rx->size);
                gd_node_traffic_job(n, "keep", n->wan_rx->giver, n->wan_rx->to_count ? n->wan_rx->to[0] : "", "master", "", n->wan_rx->size, 0, "refused");
                snprintf(reply_why, sizeof(reply_why), "%s", why); n->dirty = true; respond = true;
            }
        }
        free_wan_rx(n);
    }
    pthread_mutex_unlock(&n->mu);
    if (respond) send_msg(d, kept ? "stored" : "store_no", "job", job, kept ? NULL : "why", reply_why);
}
static void handle_fetch(gd_node_t *n, const tr_jv_t *msg) {
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), "");
    int64_t req = tr_jv_i64(tr_jv_get(msg, "req"), 0);
    if (!gd_node_job_valid(job)) return;
    gd_dir_t *d = dir_of(n); size_t len = 0;
    pthread_mutex_lock(&n->mu);
    uint8_t *data = gd_node_store_get(n->store, job, &len);
    pthread_mutex_unlock(&n->mu);
    if (!data || !len) {
        free(data); tr_jb_t jb; tr_jb_init(&jb, 160); tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "fetched"); tr_jb_kv_str(&jb, "job", job);
        tr_jb_kv_int(&jb, "req", req); tr_jb_kv_bool(&jb, "gone", true); tr_jb_obj_end(&jb);
        send_jb(d, &jb); return;
    }
    for (size_t off = 0, part = 0; off < len; ++part) {
        size_t chunk = len - off > WAN_FETCH_CHUNK ? WAN_FETCH_CHUNK : len - off;
        char *b64 = b64_encode(data + off, chunk);
        if (b64) {
            tr_jb_t jb; tr_jb_init(&jb, strlen(b64) + 192); tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "type", "fetched"); tr_jb_kv_str(&jb, "job", job); tr_jb_kv_int(&jb, "req", req);
            tr_jb_kv_uint(&jb, "n", part); tr_jb_kv_str(&jb, "data", b64); tr_jb_kv_bool(&jb, "last", off + chunk == len);
            tr_jb_obj_end(&jb); send_jb(d, &jb); free(b64);
        }
        off += chunk;
    }
    free(data);
}

static void send_holding(gd_node_t *n, gd_dir_t *d) {
    pthread_mutex_lock(&n->mu);
    gd_node_job_t **jobs = NULL;
    size_t count = n->on ? gd_node_store_list(n->store, &jobs) : 0;
    for (size_t i = 0; i < count; i += WAN_HOLDING_BATCH) {
        tr_jb_t jb; tr_jb_init(&jb, 1024); tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "holding"); tr_jb_kv_arr_begin(&jb, "jobs");
        for (size_t k = i; k < count && k < i + WAN_HOLDING_BATCH; ++k) {
            const gd_node_job_t *j = jobs[k];
            tr_jb_obj_begin(&jb); tr_jb_kv_str(&jb, "job", j->job); tr_jb_kv_arr_begin(&jb, "to");
            for (size_t t = 0; t < j->to_count; ++t) tr_jb_str(&jb, j->to[t]);
            tr_jb_arr_end(&jb); tr_jb_kv_int(&jb, "till", j->till);
            tr_jb_kv_uint(&jb, "size", j->size); tr_jb_kv_str(&jb, "giver", j->giver); tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb); tr_jb_obj_end(&jb);
        pthread_mutex_unlock(&n->mu); send_jb(d, &jb); pthread_mutex_lock(&n->mu);
        if (!n->on) break;
        count = gd_node_store_list(n->store, &jobs);
    }
    pthread_mutex_unlock(&n->mu);
}
static void handle_challenge(gd_node_t *n, const tr_jv_t *msg) {
    const char *id = tr_jv_str(tr_jv_get(msg, "id"), ""), *txn = tr_jv_str(tr_jv_get(msg, "txn"), "");
    const char *store_b64 = tr_jv_str(tr_jv_get(msg, "store"), ""), *recall = tr_jv_str(tr_jv_get(msg, "recall"), "");
    if (!is_hex(id, 16)) return;
    char sha[65] = ""; bool has_sha = false, wait_edge = false, sha_pass = false;
    pthread_mutex_lock(&n->mu);
    if (recall[0] && n->chal_block && strcmp(n->chal_block_id, recall) == 0)
        has_sha = sha_pass = sha256_hex(n->chal_block, n->chal_block_len, sha);
    if (store_b64[0]) {
        size_t slen = 0; uint8_t *blk = b64_decode(store_b64, WAN_CHAL_BLOCK_MAX, &slen);
        if (blk && slen > 0) {
            free(n->chal_block); n->chal_block = blk; n->chal_block_len = slen;
            snprintf(n->chal_block_id, sizeof(n->chal_block_id), "%s", id);
        } else free(blk);
    }
    if (txn[0] && is_hex(txn, 24) && n->edge && n->edge_ready) {
        char cmd[96]; int clen = snprintf(cmd, sizeof(cmd), "{\"t\":\"expect\",\"txn\":\"%s\"}", txn);
        if (clen > 0 && gd_edge_say(n->edge, cmd, (size_t)clen)) {
            n->chal_active = wait_edge = true; n->chal_seen = false; n->chal_has_sha = has_sha;
            snprintf(n->chal_id, sizeof(n->chal_id), "%s", id);
            snprintf(n->chal_txn, sizeof(n->chal_txn), "%s", txn);
            snprintf(n->chal_sha, sizeof(n->chal_sha), "%s", sha);
            n->chal_deadline_ms = tr_nearby_now_ms() + WAN_CHAL_WAIT_MS;
        }
    }
    if (!wait_edge && sha_pass) record_score(n, true, false, true);
    pthread_mutex_unlock(&n->mu);
    if (!wait_edge) send_chal_ok(dir_of(n), id, false, has_sha, sha);
}
static void edge_cb(void *user, const char *type, const tr_jv_t *msg) {
    gd_node_t *n = user; bool reply = false, has_sha = false; char id[17] = "", sha[65] = "";
    pthread_mutex_lock(&n->mu);
    if (strcmp(type, "ready") == 0) {
        n->edge_port = (uint16_t)tr_jv_i64(tr_jv_get(msg, "port"), 0);
        n->edge_ready = n->edge_port > 0; n->edge_delay_ms = 0; n->wan_reg_dirty = true;
    } else if (strcmp(type, "stats") == 0) {
        n->edge_allocs = (int)tr_jv_i64(tr_jv_get(msg, "allocations"), 0);
        gd_node_traffic_stats(n, msg);
    } else if (strcmp(type, "seen") == 0) {
        if (n->chal_active && strcmp(tr_jv_str(tr_jv_get(msg, "txn"), ""), n->chal_txn) == 0) {
            n->chal_active = false; reply = true; has_sha = n->chal_has_sha;
            memcpy(id, n->chal_id, sizeof(id)); memcpy(sha, n->chal_sha, sizeof(sha));
            record_score(n, true, true, has_sha);
        }
    } else if (strcmp(type, "failed") == 0 || strcmp(type, "ended") == 0) n->edge_died = true;
    pthread_mutex_unlock(&n->mu);
    if (reply) send_chal_ok(dir_of(n), id, true, has_sha, sha);
}
void gd_node_wan_on_msg(void *user, const char *type, const tr_jv_t *msg, const char *raw, size_t len) {
    gd_node_t *n = user; (void)raw; (void)len;
    if (!n || !type) return;
    if (strcmp(type, "probe") == 0) {
        tr_jb_t jb; tr_jb_init(&jb, 96); tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "type", "probe_ok"); tr_jb_kv_int(&jb, "n", tr_jv_i64(tr_jv_get(msg, "n"), 0));
        tr_jb_kv_int(&jb, "from", tr_jv_i64(tr_jv_get(msg, "from"), 0)); tr_jb_obj_end(&jb); send_jb(dir_of(n), &jb);
    } else if (strcmp(type, "challenge") == 0) handle_challenge(n, msg);
    else if (strcmp(type, "store") == 0) handle_store(n, msg);
    else if (strcmp(type, "store_part") == 0) handle_store_part(n, msg);
    else if (strcmp(type, "store_end") == 0) handle_store_end(n, msg);
    else if (strcmp(type, "fetch") == 0) handle_fetch(n, msg);
    else if (strcmp(type, "drop") == 0) {
        const char *job = tr_jv_str(tr_jv_get(msg, "job"), "");
        if (!gd_node_job_valid(job)) return;
        pthread_mutex_lock(&n->mu); if (gd_node_store_drop(n->store, job)) n->dirty = true; pthread_mutex_unlock(&n->mu);
    } else if (strcmp(type, "registered") == 0) {
        pthread_mutex_lock(&n->mu); n->wan_registered = true; n->wan_hb_ms = tr_nearby_now_ms(); pthread_mutex_unlock(&n->mu);
        send_holding(n, dir_of(n));
    } else if (strcmp(type, "evicted") == 0) {
        const char *cls = tr_jv_str(tr_jv_get(msg, "class"), "");
        int64_t retry_s = tr_jv_i64(tr_jv_get(msg, "retry_after"), 600);
        int64_t until = gd_node_wall_ms() + (retry_s > 0 ? retry_s * 1000 : 0);
        pthread_mutex_lock(&n->mu);
        if (strcmp(cls, "relay") == 0) { n->listed_relay = false; n->wan_evicted_relay_ms = until; }
        else if (strcmp(cls, "cache") == 0) { n->listed_cache = false; n->wan_evicted_cache_ms = until; }
        n->dirty = true; pthread_mutex_unlock(&n->mu); (void)gd_node_check_run(n);
    }
}

void gd_node_wan_done(gd_node_t *n, const char *job, const char *by) {
    gd_node_done_t copy = {0}; bool found = false; gd_dir_t *d = dir_of(n);
    pthread_mutex_lock(&n->mu);
    if (n->wan_registered && d) {
        gd_node_done_t *list = NULL; size_t count = gd_node_store_done_list(n->store, &list);
        for (size_t i = 0; i < count; ++i)
            if (strcmp(list[i].job, job) == 0 && strcmp(list[i].by, by) == 0) { copy = list[i]; found = true; break; }
    }
    pthread_mutex_unlock(&n->mu);
    if (!found) return;
    tr_jb_t jb; tr_jb_init(&jb, 384); tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "job_done"); tr_jb_kv_obj_begin(&jb, "done");
    tr_jb_kv_str(&jb, "job", copy.job); tr_jb_kv_str(&jb, "by", copy.by);
    tr_jb_kv_str(&jb, "key", copy.key); tr_jb_kv_int(&jb, "at", copy.at);
    tr_jb_kv_str(&jb, "sig", copy.sig); tr_jb_obj_end(&jb); tr_jb_obj_end(&jb); send_jb(d, &jb);
}

void gd_node_wan_apply_check(gd_node_t *n) {
    if (!n->check_done) return;
    n->wan_applied_check_at = n->check.at_ms;
    bool next_on = n->on, next_relay = n->relay;
    if (n->on && !gd_node_chore_allowed(&n->check, false)) {
        gd_node_log(&n->log, "unfit", NULL, NULL, gd_node_chore_fail_id(&n->check, false), -1); next_on = next_relay = false;
    } else if (n->relay && !gd_node_chore_allowed(&n->check, true)) {
        gd_node_log(&n->log, "unfit", NULL, NULL, gd_node_chore_fail_id(&n->check, true), -1); next_relay = false;
    }
    if (next_on != n->on || next_relay != n->relay) (void)gd_node_set(n, next_on, next_relay, n->limit);
    n->wan_reg_dirty = true;
}

void gd_node_wan_attach(gd_node_t *n) {
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    gd_dir_t *d = !n->wan_listening ? dir_of(n) : NULL;
    if (d && gd_dir_listen(d, gd_node_wan_on_msg, n)) n->wan_listening = true;
    pthread_mutex_unlock(&n->mu);
}
static void record_edge_death(gd_node_t *n, int64_t now) {
    n->edge_deaths[n->edge_death_idx] = now; n->edge_death_idx = (n->edge_death_idx + 1) % 3;
    int recent = 0;
    for (int i = 0; i < 3; ++i)
        if (n->edge_deaths[i] > 0 && now - n->edge_deaths[i] <= EDGE_DEATH_WINDOW_MS) ++recent;
    if (recent >= 3) {
        gd_node_log(&n->log, "unfit", NULL, NULL, "program", -1); (void)gd_node_set(n, n->on, false, n->limit);
    } else {
        n->edge_delay_ms = n->edge_delay_ms ? n->edge_delay_ms * 2 : 5000;
        if (n->edge_delay_ms > 300000) n->edge_delay_ms = 300000;
        n->edge_retry_ms = now + n->edge_delay_ms;
    }
}
static void manage_edge(gd_node_t *n, const char *cur_ip, bool has_ip, int64_t now) {
    gd_edge_t *to_stop = NULL; gd_edge_conf_t conf = {0}; bool start = false;
    pthread_mutex_lock(&n->mu);
    bool ip_changed = n->edge && has_ip && n->edge_ip[0] && strcmp(cur_ip, n->edge_ip) != 0;
    if (n->edge && (n->edge_died || !n->relay || ip_changed)) {
        to_stop = n->edge; n->edge = NULL; n->edge_ready = false; n->edge_port = 0;
        explicit_bzero(n->edge_secret, sizeof(n->edge_secret)); n->wan_reg_dirty = true;
        if (n->edge_died && n->relay) record_edge_death(n, now);
        else if (!n->relay) { n->edge_delay_ms = 0; n->edge_retry_ms = 0; memset(n->edge_deaths, 0, sizeof(n->edge_deaths)); }
        n->edge_died = false;
    }
    if (n->relay && !n->edge && has_ip && now >= n->edge_retry_ms) {
        const char *prog = gd_edge_program(); uint8_t rnd[32];
        if (prog && RAND_bytes(rnd, sizeof(rnd)) == 1) {
            conf = (gd_edge_conf_t){.program = prog, .port = EDGE_PORT_DEFAULT, .min_port = EDGE_PORT_MIN, .max_port = EDGE_PORT_MAX};
            snprintf(conf.ip, sizeof(conf.ip), "%s", cur_ip);
            for (size_t i = 0; i < 32; ++i) snprintf(conf.secret + i * 2, 3, "%02x", rnd[i]);
            memcpy(n->edge_secret, conf.secret, sizeof(n->edge_secret));
            snprintf(n->edge_ip, sizeof(n->edge_ip), "%s", cur_ip); start = true;
        }
    }
    pthread_mutex_unlock(&n->mu);
    if (to_stop) gd_edge_stop(to_stop);
    if (!start) return;
    gd_edge_t *child = gd_edge_start(&conf, edge_cb, n);
    explicit_bzero(conf.secret, sizeof(conf.secret));
    bool stop_extra = false;
    pthread_mutex_lock(&n->mu);
    if (child && n->relay && !n->edge) n->edge = child;
    else { explicit_bzero(n->edge_secret, sizeof(n->edge_secret)); stop_extra = (child != NULL); if (!child && n->relay) record_edge_death(n, now); }
    pthread_mutex_unlock(&n->mu);
    if (stop_extra) gd_edge_stop(child);
}
void gd_node_wan_stop(gd_node_t *n) {
    gd_edge_t *edge = n->edge; n->edge = NULL; explicit_bzero(n->edge_secret, sizeof(n->edge_secret));
    if (edge) gd_edge_stop(edge);
    free(n->chal_block); n->chal_block = NULL; free_wan_rx(n); gd_node_traffic_free(n);
}

void gd_node_wan_tick(gd_node_t *n) {
    gd_node_wan_attach(n);
    gd_net_t *net = gd_services_net(n->services); gd_dir_t *d = net ? gd_net_dir(net) : NULL;
    uint8_t ip4[4] = {0}; uint16_t ext_port = 0;
    bool has_ip = net && gd_net_outside(net, ip4, &ext_port);
    char cur_ip[64] = "", chal_id[17] = "", chal_sha[65] = "";
    if (has_ip) (void)inet_ntop(AF_INET, ip4, cur_ip, sizeof(cur_ip));
    int64_t now = tr_nearby_now_ms(), wall = gd_node_wall_ms();
    bool run_check = false, chal_timeout = false, chal_has_sha = false, send_out = false;
    tr_jb_t out; tr_jb_init(&out, 256);
    pthread_mutex_lock(&n->mu);
    if (n->check_done && n->check.at_ms != n->wan_applied_check_at) gd_node_wan_apply_check(n);
    if (n->check_auto_pending && !n->check_done && !n->check_running && now - n->start_ms >= WAN_LEGACY_CHECK_MS) {
        n->check_auto_pending = false; run_check = true;
    } else if (n->check_done && !n->check_running && (n->on || n->relay) && wall - n->check.at_ms >= WAN_RECHECK_WEEK_MS) {
        run_check = true;
    } else if (has_ip && n->check_done && !n->check_running && n->check.ip[0] && strcmp(cur_ip, n->check.ip) != 0) {
        if (!n->wan_ip_change_ms || strcmp(n->wan_ip_seen, cur_ip) != 0) {
            n->wan_ip_change_ms = now; snprintf(n->wan_ip_seen, sizeof(n->wan_ip_seen), "%s", cur_ip);
        } else if (now - n->wan_ip_change_ms >= WAN_RECHECK_IP_MS) { n->wan_ip_change_ms = 0; run_check = true; }
    } else n->wan_ip_change_ms = 0;
    if (n->chal_active && now >= n->chal_deadline_ms) {
        n->chal_active = false; chal_timeout = true; chal_has_sha = n->chal_has_sha;
        memcpy(chal_id, n->chal_id, sizeof(chal_id)); memcpy(chal_sha, n->chal_sha, sizeof(chal_sha));
    }
    if (n->wan_rx && now - n->wan_rx_ms >= WAN_RX_TIMEOUT_MS) free_wan_rx(n);
    pthread_mutex_unlock(&n->mu);
    if (run_check) (void)gd_node_check_run(n);
    if (chal_timeout) send_chal_ok(d, chal_id, false, chal_has_sha, chal_sha);
    manage_edge(n, cur_ip, has_ip, now);
    pthread_mutex_lock(&n->mu);
    if (d && gd_dir_status(d) == GD_DIR_READY) {
        bool wc = n->on && n->check_done && n->check.wan && wall >= n->wan_evicted_cache_ms;
        bool wr = n->relay && n->check_done && n->check.wan && n->edge && n->edge_ready && has_ip && wall >= n->wan_evicted_relay_ms;
        if ((wc || wr) && (!n->wan_registered || n->wan_reg_dirty)) {
            tr_jb_obj_begin(&out); tr_jb_kv_str(&out, "type", "register"); tr_jb_kv_str(&out, "node_id", tr_nearby_id(n->n));
            if (wr) { char ep[96]; snprintf(ep, sizeof(ep), "%s:%u", cur_ip, (unsigned)n->edge_port); tr_jb_kv_str(&out, "endpoint", ep); tr_jb_kv_str(&out, "turn_secret", n->edge_secret); }
            tr_jb_kv_arr_begin(&out, "capabilities"); if (wr) { tr_jb_str(&out, "stun"); tr_jb_str(&out, "turn"); } if (wc) tr_jb_str(&out, "cache_node");
            tr_jb_arr_end(&out); tr_jb_kv_int(&out, "active_allocations", n->edge_allocs); tr_jb_obj_end(&out);
            n->wan_reg_dirty = false; n->wan_hb_ms = now; send_out = true;
        } else if (!(wc || wr) && n->wan_registered) {
            tr_jb_obj_begin(&out); tr_jb_kv_str(&out, "type", "unregister"); tr_jb_kv_str(&out, "node_id", tr_nearby_id(n->n)); tr_jb_obj_end(&out);
            n->wan_registered = false; n->listed_relay = n->listed_cache = false; send_out = true;
        } else if (n->wan_registered && now - n->wan_hb_ms >= WAN_HB_MS) {
            tr_jb_obj_begin(&out); tr_jb_kv_str(&out, "type", "heartbeat"); tr_jb_kv_str(&out, "node_id", tr_nearby_id(n->n));
            tr_jb_kv_int(&out, "active_allocations", n->edge_allocs); tr_jb_obj_end(&out); n->wan_hb_ms = now; send_out = true;
        }
    } else { n->wan_registered = false; n->wan_reg_dirty = true; }
    pthread_mutex_unlock(&n->mu);
    if (send_out) send_jb(d, &out); else tr_jb_free(&out);
}
