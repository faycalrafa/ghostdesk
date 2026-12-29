/* Directory client state JSON, public queues/listeners, getters and test hooks (R16). */
#define TR_NEARBY_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir.h"

#include <openssl/evp.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>

void gd_dir_wake(gd_dir_t *d) {
    if (d && d->wake_fd >= 0) (void)eventfd_write(d->wake_fd, 1);
}

void gd_dir_network_changed(gd_dir_t *d) {
    if (!d) return;
    atomic_store_explicit(&d->net_changed, true, memory_order_release);
    gd_dir_wake(d);
}

void gd_dir_queue_changed(gd_dir_t *d) {
    pthread_mutex_lock(&d->mu);
    d->dirty = true;
    pthread_mutex_unlock(&d->mu);
}

void gd_dir_flush_changed(struct gd_dir *d) {
    pthread_mutex_lock(&d->mu);
    bool dirty = d->dirty;
    d->dirty = false;
    pthread_mutex_unlock(&d->mu);
    if (dirty && d->changed) d->changed(d->user);
}

void gd_dir_set_status(struct gd_dir *d, gd_dir_status_t st) {
    pthread_mutex_lock(&d->mu);
    if (d->status != st) {
        d->status = st;
        d->dirty = true;
    }
    if (st != GD_DIR_READY) {
        d->source_id[0] = d->source_url[0] = d->source_region[0] = '\0';
        d->source_open = false;
    }
    pthread_mutex_unlock(&d->mu);
}

void gd_dir_send_prove(struct gd_dir *d, const char *nonce) {
    if (!nonce || strlen(nonce) != 64 || strspn(nonce, "0123456789abcdef") != 64) return;
    char list_id[33];
    pthread_mutex_lock(&d->mu);
    snprintf(list_id, sizeof(list_id), "%s", d->masters.m[d->cur_idx].id);
    pthread_mutex_unlock(&d->mu);
    /* Sign the id from our own list so no master can relay a proof to another. */
    char to_sign[160];
    int slen = snprintf(to_sign, sizeof(to_sign), "lightsout-master-v1\n%s\n%s", list_id, nonce);
    unsigned char *der = NULL, sig[128];
    int dlen = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(d->n->identity.cert), &der);
    size_t sig_len = sizeof(sig);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = slen > 0 && dlen == 91 && der[26] == 0x04 && md &&
              EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, d->n->identity.key) == 1 &&
              EVP_DigestSign(md, sig, &sig_len, (const unsigned char *)to_sign, (size_t)slen) == 1;
    EVP_MD_CTX_free(md);
    if (!ok) {
        OPENSSL_free(der);
        return;
    }
    char key_b64[128], sig_b64[200];
    EVP_EncodeBlock((unsigned char *)key_b64, der + 26, 65);
    EVP_EncodeBlock((unsigned char *)sig_b64, sig, (int)sig_len);
    OPENSSL_free(der);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "prove");
    tr_jb_kv_str(&jb, "device", d->n->identity.id);
    tr_jb_kv_str(&jb, "key", key_b64);
    tr_jb_kv_str(&jb, "sig", sig_b64);
    tr_jb_obj_end(&jb);
    size_t jlen = 0;
    char *json = tr_jb_take(&jb, &jlen);
    if (json && gd_dir_send_raw(d, json, jlen)) d->phase = DIR_PH_PROVE;
    free(json);
}

void gd_dir_handle_welcome(struct gd_dir *d, const tr_jv_t *v, int64_t now_ms, int64_t prefer_ms) {
    pthread_mutex_lock(&d->mu);
    size_t i = d->cur_idx;
    const gd_master_t *m = &d->masters.m[i];
    d->master_up[i] = true;
    snprintf(d->source_id, sizeof(d->source_id), "%s", m->id);
    snprintf(d->source_url, sizeof(d->source_url), "%s", m->signal_url);
    const char *reg = tr_jv_str(tr_jv_get(v, "region"), "");
    snprintf(d->source_region, sizeof(d->source_region), "%s", reg[0] ? reg : m->region);
    d->source_open = tr_jv_bool(tr_jv_get(v, "open"), false);
    d->status = GD_DIR_READY;
    d->dirty = true;
    pthread_mutex_unlock(&d->mu);
    d->phase = DIR_PH_READY;
    d->delay_ms = 0;
    d->ready_ms = now_ms;
    d->prefer_ms = now_ms + prefer_ms;
    gd_dir_send_directory(d);
}

void gd_dir_q_free(gd_dir_buf_t *q, size_t *head, size_t *tail) {
    while (*head != *tail) {
        free(q[*head].data);
        q[*head] = (gd_dir_buf_t){0};
        *head = (*head + 1) % GD_DIR_OUTQ;
    }
}

bool gd_dir_q_push(gd_dir_buf_t *q, size_t *head, size_t *tail, const char *data, size_t len) {
    size_t next = (*tail + 1) % GD_DIR_OUTQ;
    if (next == *head) return false;
    char *copy = malloc(len + 1);
    if (!copy) return false;
    if (len) memcpy(copy, data, len);
    copy[len] = '\0';
    q[*tail] = (gd_dir_buf_t){.data = copy, .len = len};
    *tail = next;
    return true;
}

bool gd_dir_send(gd_dir_t *d, const char *json, size_t len) {
    if (!d || !json || !len || len > GD_DIR_MSG_MAX) return false;
    pthread_mutex_lock(&d->mu);
    bool ok = d->status == GD_DIR_READY && gd_dir_q_push(d->outq, &d->out_head, &d->out_tail, json, len);
    pthread_mutex_unlock(&d->mu);
    if (ok) gd_dir_wake(d);
    return ok;
}

size_t gd_dir_queue_room(gd_dir_t *d) {
    if (!d) return 0;
    pthread_mutex_lock(&d->mu);
    size_t used = (d->out_tail + GD_DIR_OUTQ - d->out_head) % GD_DIR_OUTQ;
    size_t room = d->status == GD_DIR_READY ? GD_DIR_OUTQ - 1 - used : 0;
    pthread_mutex_unlock(&d->mu);
    return room;
}

bool gd_dir_listen(gd_dir_t *d, gd_dir_msg_fn fn, void *user) {
    if (!d || !fn) return false;
    pthread_mutex_lock(&d->mu);
    bool ok = d->listener_count < GD_DIR_LISTENERS;
    if (ok) d->listeners[d->listener_count++] = (gd_dir_listener_t){.fn = fn, .user = user};
    pthread_mutex_unlock(&d->mu);
    return ok;
}

static void emit_node(tr_jb_t *jb, const gd_dir_node_t *n) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", n->id);
    tr_jb_kv_str(jb, "endpoint", n->endpoint);
    tr_jb_kv_str(jb, "region", n->region);
    tr_jb_kv_arr_begin(jb, "caps");
    if (n->caps & GD_DIR_CAP_STUN) tr_jb_str(jb, "stun");
    if (n->caps & GD_DIR_CAP_TURN) tr_jb_str(jb, "turn");
    if (n->caps & GD_DIR_CAP_CACHE) tr_jb_str(jb, "cache_node");
    tr_jb_arr_end(jb);
    tr_jb_key(jb, "rtt");
    if (n->rtt >= 0) tr_jb_int(jb, n->rtt);
    else tr_jb_null(jb);
    tr_jb_kv_uint(jb, "load", n->load);
    tr_jb_kv_int(jb, "score", n->score);
    tr_jb_obj_end(jb);
}

void gd_dir_state(gd_dir_t *d, tr_jb_t *jb) {
    static const char *const names[] = {"off", "looking", "ready", "none"};
    tr_jb_kv_obj_begin(jb, "directory");
    if (!d) {
        tr_jb_kv_str(jb, "state", "off");
        tr_jb_key(jb, "source");
        tr_jb_null(jb);
        tr_jb_kv_arr_begin(jb, "masters");
        tr_jb_arr_end(jb);
        tr_jb_kv_arr_begin(jb, "relays");
        tr_jb_arr_end(jb);
        tr_jb_kv_arr_begin(jb, "caches");
        tr_jb_arr_end(jb);
        tr_jb_kv_int(jb, "at", 0);
        tr_jb_obj_end(jb);
        return;
    }
    pthread_mutex_lock(&d->mu);
    tr_jb_kv_str(jb, "state", names[d->status]);
    tr_jb_key(jb, "source");
    if (d->status == GD_DIR_READY && d->source_id[0]) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", d->source_id);
        tr_jb_kv_str(jb, "url", d->source_url);
        tr_jb_kv_str(jb, "region", d->source_region);
        tr_jb_obj_end(jb);
    } else {
        tr_jb_null(jb);
    }
    tr_jb_kv_arr_begin(jb, "masters");
    for (size_t i = 0; i < d->masters.count; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", d->masters.m[i].id);
        tr_jb_kv_str(jb, "region", d->masters.m[i].region);
        tr_jb_kv_int(jb, "tier", d->masters.m[i].tier);
        tr_jb_kv_bool(jb, "up", d->master_up[i]);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "relays");
    for (size_t i = 0; i < d->relay_count; ++i) emit_node(jb, &d->relays[i]);
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "caches");
    for (size_t i = 0; i < d->cache_count; ++i) emit_node(jb, &d->caches[i]);
    tr_jb_arr_end(jb);
    tr_jb_kv_int(jb, "at", d->dir_at_ms);
    pthread_mutex_unlock(&d->mu);
    tr_jb_obj_end(jb);
}

gd_dir_status_t gd_dir_status(gd_dir_t *d) {
    if (!d) return GD_DIR_OFF;
    pthread_mutex_lock(&d->mu);
    gd_dir_status_t st = d->status;
    pthread_mutex_unlock(&d->mu);
    return st;
}

static size_t copy_answered(const gd_dir_node_t *src, size_t n, gd_dir_node_t out[GD_DIR_MAX_NODES]) {
    size_t count = 0;
    for (size_t i = 0; i < n && count < GD_DIR_MAX_NODES; ++i) {
        if (src[i].rtt >= 0) out[count++] = src[i];
    }
    return count;
}

size_t gd_dir_relays(gd_dir_t *d, gd_dir_node_t out[GD_DIR_MAX_NODES]) {
    if (!d || !out) return 0;
    pthread_mutex_lock(&d->mu);
    size_t count = copy_answered(d->relays, d->relay_count, out);
    pthread_mutex_unlock(&d->mu);
    return count;
}

size_t gd_dir_caches(gd_dir_t *d, gd_dir_node_t out[GD_DIR_MAX_NODES]) {
    if (!d || !out) return 0;
    pthread_mutex_lock(&d->mu);
    size_t count = copy_answered(d->caches, d->cache_count, out);
    pthread_mutex_unlock(&d->mu);
    return count;
}

bool gd_dir_source(gd_dir_t *d, char id[33], char region[33]) {
    if (!d) return false;
    pthread_mutex_lock(&d->mu);
    bool ok = d->status == GD_DIR_READY && d->source_id[0];
    if (ok) {
        if (id) snprintf(id, 33, "%s", d->source_id);
        if (region) snprintf(region, 33, "%s", d->source_region);
    }
    pthread_mutex_unlock(&d->mu);
    return ok;
}

#ifdef TR_NEARBY_TEST_HOOKS
void gd_dir_test_enable(gd_dir_t *d) {
    if (!d) return;
    atomic_store_explicit(&d->test_mode, true, memory_order_release);
    gd_dir_wake(d);
}

void gd_dir_test_feed(gd_dir_t *d, const char *json, size_t len) {
    if (!d) return;
    pthread_mutex_lock(&d->mu);
    if (!json) d->test_drop = true;
    else (void)gd_dir_q_push(d->test_in, &d->test_in_head, &d->test_in_tail, json, len);
    pthread_mutex_unlock(&d->mu);
    gd_dir_wake(d);
}

size_t gd_dir_test_sent(gd_dir_t *d, char *out, size_t cap) {
    if (!d || !out || !cap) return 0;
    pthread_mutex_lock(&d->mu);
    size_t len = 0;
    if (d->test_sent_head != d->test_sent_tail) {
        gd_dir_buf_t b = d->test_sent[d->test_sent_head];
        d->test_sent[d->test_sent_head] = (gd_dir_buf_t){0};
        d->test_sent_head = (d->test_sent_head + 1) % GD_DIR_OUTQ;
        len = b.len < cap - 1 ? b.len : cap - 1;
        memcpy(out, b.data, len);
        out[len] = '\0';
        free(b.data);
    }
    pthread_mutex_unlock(&d->mu);
    return len;
}
#endif
