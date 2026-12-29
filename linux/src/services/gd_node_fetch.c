/* Kept jobs that a master asks for (contract R19, `fetch`). A job is larger than what the connection
 * takes at once, so its parts follow as there is room. */
#include "gd_node_internal.h"
#include "net/gd_dir.h"

#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOM_KEPT 8 /* messages: for challenges, probes and the heartbeat in between */

static bool send_fetched(gd_dir_t *d, const char *job, int64_t req, const node_fetch_t *f) {
    size_t chunk = f ? f->len - f->off : 0;
    if (chunk > GD_NODE_FETCH_CHUNK) chunk = GD_NODE_FETCH_CHUNK;
    char *b64 = f ? malloc(4 * ((chunk + 2) / 3) + 1) : NULL;
    if (f && !b64) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, chunk * 2 + 192);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "fetched");
    tr_jb_kv_str(&jb, "job", job);
    tr_jb_kv_int(&jb, "req", req);
    if (f) {
        EVP_EncodeBlock((unsigned char *)b64, f->data + f->off, (int)chunk);
        tr_jb_kv_uint(&jb, "n", f->part);
        tr_jb_kv_str(&jb, "data", b64);
        tr_jb_kv_bool(&jb, "last", f->off + chunk == f->len);
    } else {
        tr_jb_kv_bool(&jb, "gone", true);
    }
    tr_jb_obj_end(&jb);
    free(b64);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool sent = json && gd_dir_send(d, json, len);
    free(json);
    return sent;
}

void gd_node_fetch_pump(gd_node_t *n, gd_dir_t *d) {
    bool more = d != NULL;
    while (more) { /* a part of each in turn, so that none waits for a long one */
        more = false;
        for (size_t i = 0; i < NODE_FETCHES; ++i) {
            node_fetch_t *f = &n->fetches[i];
            if (!f->data) continue;
            if (gd_dir_queue_room(d) <= ROOM_KEPT || !send_fetched(d, f->job, f->req, f)) return;
            f->off += f->len - f->off > GD_NODE_FETCH_CHUNK ? GD_NODE_FETCH_CHUNK : f->len - f->off;
            ++f->part;
            if (f->off < f->len) {
                more = true;
            } else {
                free(f->data);
                *f = (node_fetch_t){0};
            }
        }
    }
}

void gd_node_fetch_start(gd_node_t *n, gd_dir_t *d, const tr_jv_t *msg) {
    const char *job = tr_jv_str(tr_jv_get(msg, "job"), "");
    int64_t req = tr_jv_i64(tr_jv_get(msg, "req"), 0);
    if (!d || !gd_node_job_valid(job)) return;
    pthread_mutex_lock(&n->mu);
    node_fetch_t *f = NULL;
    for (size_t i = 0; !f && i < NODE_FETCHES; ++i) {
        if (!n->fetches[i].data) f = &n->fetches[i];
    }
    if (f) {
        *f = (node_fetch_t){.req = req};
        snprintf(f->job, sizeof(f->job), "%s", job);
        f->data = gd_node_store_get(n->store, job, &f->len);
        if (f->data && !f->len) free(f->data), f->data = NULL;
    }
    /* Unknown here, or too much at once: the master asks the next holder. */
    if (!f || !f->data) (void)send_fetched(d, job, req, NULL);
    else gd_node_fetch_pump(n, d);
    pthread_mutex_unlock(&n->mu);
}

void gd_node_fetch_clear(gd_node_t *n) {
    for (size_t i = 0; i < NODE_FETCHES; ++i) {
        free(n->fetches[i].data);
        n->fetches[i] = (node_fetch_t){0};
    }
}
