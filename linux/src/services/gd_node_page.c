#include "gd_node_internal.h"

#include <stdio.h>
#include <string.h>

/* The node as the local hub page sees it: `services.node` and the calls `node/...`. */

void gd_node_state(void *self, tr_jb_t *jb) {
    gd_node_t *n = self;
    pthread_mutex_lock(&n->mu);
    gd_node_job_t **jobs;
    size_t count = gd_node_store_list(n->store, &jobs), mine = 0;
    for (size_t i = 0; i < count; ++i) mine += jobs[i]->rel == TR_NEARBY_OWN;
    gd_node_done_t *done;
    tr_jb_kv_bool(jb, "on", n->on);
    tr_jb_kv_int(jb, "limit", n->limit);
    tr_jb_kv_uint(jb, "used", gd_node_store_used(n->store));
    tr_jb_kv_uint(jb, "jobs", count);
    tr_jb_kv_uint(jb, "mine", mine);
    tr_jb_kv_uint(jb, "done", gd_node_store_done_list(n->store, &done));
    tr_jb_kv_arr_begin(jb, "nodes");
    for (size_t i = 0; i < NODE_PEERS; ++i) {
        const node_peer_t *p = &n->peers[i];
        if (!p->id[0] || !p->node) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", p->id);
        tr_jb_kv_str(jb, "name", p->name);
        tr_jb_kv_bool(jb, "online", p->online);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    gd_node_log_json(&n->log, 0, jb);
    pthread_mutex_unlock(&n->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

int gd_node_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_node_t *n = self;
    if (strcmp(action, "log") == 0) {
        pthread_mutex_lock(&n->mu);
        tr_jb_obj_begin(out);
        gd_node_log_json(&n->log, tr_jv_i64(tr_jv_get(body, "before"), 0), out);
        tr_jb_obj_end(out);
        pthread_mutex_unlock(&n->mu);
        return 200;
    }
    if (strcmp(action, "set") == 0) {
        const tr_jv_t *on = tr_jv_get(body, "on"), *limit = tr_jv_get(body, "limit");
        int64_t mib = tr_jv_i64(limit, 0);
        if ((!on && !limit) || (on && !tr_jv_is_bool(on)) || (limit && mib != 50 && mib != 200 && mib != 1000)) {
            return fail(400, "Invalid request.", err, cap);
        }
        pthread_mutex_lock(&n->mu);
        bool ok = gd_node_set(n, on ? tr_jv_bool(on, false) : n->on, limit ? (int)mib : n->limit);
        pthread_mutex_unlock(&n->mu);
        if (!ok) return fail(503, "This setting could not be saved.", err, cap);
    } else if (strcmp(action, "clear") == 0) {
        pthread_mutex_lock(&n->mu);
        gd_node_job_t **jobs;
        for (size_t i = gd_node_store_list(n->store, &jobs); i-- > 0;) {
            if (jobs[i]->rel != TR_NEARBY_STRANGER) continue;
            gd_node_gone(n, jobs[i], "cleared");
            (void)gd_node_store_drop(n->store, jobs[i]->job);
        }
        pthread_mutex_unlock(&n->mu);
    } else {
        return fail(404, "Endpoint not implemented", err, cap);
    }
    pthread_mutex_lock(&n->mu);
    n->dirty = false;
    pthread_mutex_unlock(&n->mu);
    gd_services_changed(n->services);
    return 200;
}
