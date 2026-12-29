#include "gd_node_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What comes over a `node` channel: jobs, `done`, `have` and `get`. All with `mu` held. */

/* ---- jobs coming in ---- */

static bool valid_id(const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1];
    return tr_nearby_code(id, code);
}

static void answer(node_link_t *l, const char *type, const char *job, const char *why) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    tr_jb_kv_str(&jb, "job", job);
    if (why) tr_jb_kv_str(&jb, "why", why);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(l->ch, &jb);
}

void gd_node_drop_rx(node_link_t *l) {
    free(l->rx);
    free(l->rx_data);
    l->rx = NULL;
    l->rx_data = NULL;
    l->rx_got = 0;
}

void gd_node_take_put(node_link_t *l, const tr_jv_t *m) {
    gd_node_drop_rx(l);
    const char *job = tr_jv_str(tr_jv_get(m, "job"), "");
    const tr_jv_t *to = tr_jv_get(m, "to");
    int64_t now = gd_node_wall_ms(), till = tr_jv_i64(tr_jv_get(m, "till"), 0);
    int64_t size = tr_jv_i64(tr_jv_get(m, "size"), 0);
    size_t count = tr_jv_len(to);
    if (!gd_node_job_valid(job) || !count || count > GD_NODE_TO_MAX || till <= now / 1000 || size <= 0 ||
        size > GD_NODE_DATA_MAX) {
        return;
    }
    gd_node_job_t *j = calloc(1, sizeof(*j));
    for (size_t i = 0; j && i < count; ++i) {
        const char *id = tr_jv_str(tr_jv_at(to, i), "");
        if (!valid_id(id)) {
            free(j);
            return;
        }
        snprintf(j->to[j->to_count++], TR_NEARBY_ID_LEN + 1, "%s", id);
    }
    if (!j || !(l->rx_data = malloc((size_t)size))) {
        free(j);
        return;
    }
    snprintf(j->job, sizeof(j->job), "%s", job);
    j->till = till < now / 1000 + GD_NODE_KEEP_S ? till : now / 1000 + GD_NODE_KEEP_S;
    j->at = now;
    j->size = (size_t)size;
    j->rel = l->rel;
    snprintf(j->giver, sizeof(j->giver), "%s", l->giver);
    snprintf(j->from, sizeof(j->from), "%s", l->device);
    l->rx = j;
}

/* A job that is whole now: for us, done already, or one to keep. */
static void take_job(gd_node_t *n, node_link_t *l, const gd_node_job_t *j, const uint8_t *data) {
    const gd_node_done_t *d = gd_node_store_done_has(n->store, j->job, j->to, j->to_count);
    if (d) {
        gd_node_send_done_locked(l, d);
    } else if (!n->on) {
        answer(l, "no", j->job, "off");
    } else {
        bool had = gd_node_store_find(n->store, j->job) != NULL;
        gd_node_put_t put = gd_node_store_put(n->store, j, data, (uint64_t)n->limit << 20, gd_node_gone, n);
        if (put == GD_NODE_KEPT) {
            answer(l, "kept", j->job, NULL);
            if (!had) gd_node_log(&n->log, "kept", j->job, l->device, NULL, (int64_t)j->size);
            gd_node_traffic_job(n, "keep", l->device, j->to_count ? j->to[0] : "",
                                tr_nearby_channel_via_bluetooth(l->ch) ? "bluetooth" : "lan", "", j->size, 0, "waiting");
        } else if (put != GD_NODE_BAD) {
            const char *why = put == GD_NODE_FULL ? "full" : "limit";
            answer(l, "no", j->job, why);
            gd_node_log(&n->log, "refused", j->job, l->device, why, (int64_t)j->size);
            gd_node_traffic_job(n, "keep", l->device, j->to_count ? j->to[0] : "",
                                tr_nearby_channel_via_bluetooth(l->ch) ? "bluetooth" : "lan", "", j->size, 0, "refused");
        }
        n->dirty = true;
        gd_node_pump_all_locked(n);
    }
}

/* "end": the hook for a job of ours is called without the lock. */
void gd_node_take_end(gd_node_t *n, tr_nearby_channel_t *ch, node_link_t *l, const char *job) {
    if (!l->rx || l->rx_got != l->rx->size || strcmp(l->rx->job, job) != 0) return;
    gd_node_job_t *j = l->rx;
    uint8_t *data = l->rx_data;
    l->rx = NULL;
    l->rx_data = NULL;
    bool mine = false;
    for (size_t i = 0; i < j->to_count; ++i) mine = mine || strcmp(j->to[i], tr_nearby_id(n->n)) == 0;
    if (!mine) {
        take_job(n, l, j, data);
    } else if (!n->receive) {
        answer(l, "no", j->job, "off");
    } else {
        gd_node_receive_fn receive = n->receive;
        void *user = n->user;
        char from[TR_NEARBY_ID_LEN + 1];
        memcpy(from, l->device, sizeof(from));
        pthread_mutex_unlock(&n->mu);
        bool taken = receive(user, from, j->job, data, j->size);
        pthread_mutex_lock(&n->mu);
        gd_node_done_t d;
        /* Not taken: said as a refusal, so that no node forgets the job for a broken copy. */
        if (!taken && l->ch == ch) answer(l, "no", j->job, "limit");
        if (taken && l->ch == ch && gd_node_done_make(&n->n->identity, j->job, gd_node_wall_ms() / 1000, &d)) {
            if (gd_node_store_done_add(n->store, &d)) gd_node_store_done_save(n->store);
            if (gd_node_store_drop(n->store, j->job)) {
                gd_node_log(&n->log, "done", j->job, NULL, NULL, (int64_t)j->size);
            }
            gd_node_send_done_locked(l, &d);
            n->dirty = true;
            gd_node_pump_all_locked(n);
        }
    }
    free(j);
    free(data);
}

/* ---- done coming in ---- */

/* The receivers of a job held or given here, or NULL. */
static const gd_node_job_t *known(gd_node_t *n, const char *job) {
    const gd_node_job_t *j = gd_node_store_find(n->store, job);
    for (size_t i = 0; !j && i < NODE_GIVES; ++i) {
        if (n->gives[i].data && strcmp(n->gives[i].head.job, job) == 0) j = &n->gives[i].head;
    }
    return j;
}

/* Returns how many jobs ended, for the hook. */
size_t gd_node_take_done(gd_node_t *n, node_link_t *l, const tr_jv_t *list, node_ended_t *ended) {
    size_t count = 0;
    bool news = false;
    for (size_t i = 0; i < tr_jv_len(list) && i < 200; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        gd_node_done_t d = {.at = tr_jv_i64(tr_jv_get(v, "at"), 0), .seen = gd_node_wall_ms() / 1000};
        snprintf(d.job, sizeof(d.job), "%s", tr_jv_str(tr_jv_get(v, "job"), ""));
        const char *by = tr_jv_str(tr_jv_get(v, "by"), "");
        const char *key = tr_jv_str(tr_jv_get(v, "key"), ""), *sig = tr_jv_str(tr_jv_get(v, "sig"), "");
        if (!valid_id(by) || strlen(key) >= sizeof(d.key) || strlen(sig) >= sizeof(d.sig)) continue;
        snprintf(d.by, sizeof(d.by), "%s", by);
        snprintf(d.key, sizeof(d.key), "%s", key);
        snprintf(d.sig, sizeof(d.sig), "%s", sig);
        if (!gd_node_done_check(&d)) continue;
        bool sent = strcmp(l->tx, d.job) == 0;
        if (sent) l->tx[0] = '\0';
        const gd_node_job_t *j = known(n, d.job);
        bool counts = false;
        for (size_t k = 0; j && k < j->to_count; ++k) counts = counts || strcmp(j->to[k], d.by) == 0;
        if (j && !counts) continue; /* not one of its receivers */
        if (counts && j->from[0] && strcmp(j->from, l->device) != 0) memcpy(d.gdev, j->from, sizeof(d.gdev));
        bool added = gd_node_store_done_add(n->store, &d);
        news = added || news;
        /* Emit newly learned done entries even when unknown locally so a restarted sender marks delivered. */
        if (!counts && (j || !added)) continue;
        memcpy(ended[count].job, d.job, sizeof(d.job));
        memcpy(ended[count++].by, d.by, sizeof(d.by));
        if (gd_node_store_find(n->store, d.job)) {
            bool delivered = sent && strcmp(d.by, l->device) == 0;
            gd_node_log(&n->log, delivered ? "delivered" : "done", d.job, d.by, NULL, (int64_t)j->size);
            gd_node_traffic_job(n, "deliver", j->from[0] ? j->from : j->giver, d.by,
                                tr_nearby_channel_via_bluetooth(l->ch) ? "bluetooth" : "lan", "", 0, j->size,
                                delivered ? "delivered" : "ended");
            (void)gd_node_store_drop(n->store, d.job);
        }
        for (size_t k = 0; k < NODE_GIVES; ++k) {
            if (!n->gives[k].data || strcmp(n->gives[k].head.job, d.job) != 0) continue;
            free(n->gives[k].data);
            n->gives[k].data = NULL;
        }
    }
    if (news) {
        gd_node_store_done_save(n->store);
        n->dirty = true;
    }
    return count;
}

/* "have": what we know is done is told; jobs are not copied between nodes. */
size_t gd_node_take_have(gd_node_t *n, node_link_t *l, const tr_jv_t *m, node_ended_t *ended) {
    size_t count = gd_node_take_done(n, l, tr_jv_get(m, "done"), ended);
    const tr_jv_t *jobs = tr_jv_get(m, "jobs");
    for (size_t i = 0; n->on && i < tr_jv_len(jobs) && i < 200; ++i) {
        const tr_jv_t *v = tr_jv_at(jobs, i), *to = tr_jv_get(v, "to");
        const char *job = tr_jv_str(tr_jv_get(v, "job"), "");
        if (!gd_node_job_valid(job) || gd_node_store_find(n->store, job)) continue;
        const gd_node_done_t *d = NULL;
        for (size_t k = 0; !d && k < tr_jv_len(to) && k < GD_NODE_TO_MAX; ++k) {
            char one[1][TR_NEARBY_ID_LEN + 1];
            snprintf(one[0], sizeof(one[0]), "%s", tr_jv_str(tr_jv_at(to, k), ""));
            d = gd_node_store_done_has(n->store, job, (const char (*)[TR_NEARBY_ID_LEN + 1])one, 1);
        }
        if (d) gd_node_send_done_locked(l, d);
    }
    return count;
}

void gd_node_take_get(gd_node_t *n, node_link_t *l, const char *job) {
    (void)n, (void)l, (void)job;
}
