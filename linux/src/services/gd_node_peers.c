#include "gd_node_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What goes to each node and receiver: `have`, `reg`, the puts and `done`. */

#define PART_BYTES 48000
#define DONE_PART 120
#define DONE_FIRST 600 /* of the done, what a node gets that was told nothing yet */
#define TX_MS 30000

void gd_node_done_json(tr_jb_t *jb, const gd_node_done_t *d) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "job", d->job);
    tr_jb_kv_str(jb, "by", d->by);
    tr_jb_kv_str(jb, "key", d->key);
    tr_jb_kv_int(jb, "at", d->at);
    tr_jb_kv_str(jb, "sig", d->sig);
    tr_jb_obj_end(jb);
}

static void begin(tr_jb_t *jb, const char *type, const char *list) {
    tr_jb_init(jb, 1024);
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "t", type);
    if (list) tr_jb_kv_arr_begin(jb, list);
}

static void send_list(node_link_t *l, tr_jb_t *jb) {
    tr_jb_arr_end(jb);
    tr_jb_obj_end(jb);
    (void)tr_nearby_channel_json(l->ch, jb);
}

void gd_node_send_done_locked(node_link_t *l, const gd_node_done_t *d) {
    tr_jb_t jb;
    begin(&jb, "done", "list");
    gd_node_done_json(&jb, d);
    send_list(l, &jb);
}

/* What this node has that the other was not told. */
static void send_have(gd_node_t *n, node_link_t *l, uint64_t told) {
    gd_node_job_t **jobs;
    size_t count = gd_node_store_list(n->store, &jobs), at = 0;
    while (at < count) {
        tr_jb_t jb;
        begin(&jb, "have", "jobs");
        size_t bytes = 0, added = 0;
        for (; at < count && added < 200 && bytes < PART_BYTES; ++at) {
            const gd_node_job_t *j = jobs[at];
            if (j->rev <= told) continue;
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "job", j->job);
            tr_jb_kv_arr_begin(&jb, "to");
            for (size_t k = 0; k < j->to_count; ++k) tr_jb_str(&jb, j->to[k]);
            tr_jb_arr_end(&jb);
            tr_jb_kv_int(&jb, "till", j->till);
            tr_jb_kv_int(&jb, "size", (int64_t)j->size);
            tr_jb_obj_end(&jb);
            bytes += 160 + j->to_count * 36;
            added++;
        }
        if (added) send_list(l, &jb);
        else tr_jb_free(&jb);
    }
    gd_node_done_t *done;
    count = gd_node_store_done_list(n->store, &done);
    at = !told && count > DONE_FIRST ? count - DONE_FIRST : 0;
    while (at < count) {
        tr_jb_t jb;
        begin(&jb, "have", "done");
        size_t added = 0;
        for (; at < count && added < DONE_PART; ++at) {
            if (done[at].rev <= told) continue;
            gd_node_done_json(&jb, &done[at]);
            added++;
        }
        if (added) send_list(l, &jb);
        else tr_jb_free(&jb);
    }
}

/* ---- the registry ---- */

static void send_reg(gd_node_t *n, node_link_t *l) {
    tr_jb_t jb;
    begin(&jb, "reg", "list");
    int64_t now = tr_nearby_now_ms();
    for (size_t i = 0; i < NODE_SEEN_MAX; ++i) {
        const node_reg_t *e = &n->seen[i];
        if (!e->peer.id[0] || now - e->at_ms > NODE_REG_MS || strcmp(e->peer.id, l->device) == 0) continue;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", e->peer.id);
        tr_jb_kv_str(&jb, "name", e->peer.name);
        tr_jb_kv_str(&jb, "user", e->peer.user);
        tr_jb_kv_str(&jb, "type", e->peer.type);
        tr_jb_kv_int(&jb, "at", gd_node_wall_ms() / 1000 - (now - e->at_ms) / 1000);
        tr_jb_kv_arr_begin(&jb, "ep");
        if (e->ep[0]) tr_jb_str(&jb, e->ep);
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
    }
    send_list(l, &jb);
}

/* The entry of `id`, else a free one, else the oldest. */
node_reg_t *gd_node_slot(node_reg_t *list, size_t count, const char *id) {
    node_reg_t *spare = &list[0];
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].peer.id, id) == 0) return &list[i];
        if (list[i].at_ms < spare->at_ms) spare = &list[i];
    }
    return spare;
}

void gd_node_take_reg_locked(gd_node_t *n, const tr_jv_t *list) {
    for (size_t i = 0; i < tr_jv_len(list) && i < 128; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        const char *id = tr_jv_str(tr_jv_get(v, "id"), "");
        char code[TR_NEARBY_CODE_LEN + 1];
        if (!tr_nearby_code(id, code) || strcmp(id, tr_nearby_id(n->n)) == 0) continue;
        node_reg_t *e = gd_node_slot(n->reg, NODE_REG_MAX, id);
        *e = (node_reg_t){.at_ms = tr_nearby_now_ms()};
        snprintf(e->peer.id, sizeof(e->peer.id), "%s", id);
        snprintf(e->peer.name, sizeof(e->peer.name), "%s", tr_jv_str(tr_jv_get(v, "name"), ""));
        snprintf(e->peer.user, sizeof(e->peer.user), "%s", tr_jv_str(tr_jv_get(v, "user"), ""));
        snprintf(e->peer.type, sizeof(e->peer.type), "%s", tr_jv_str(tr_jv_get(v, "type"), ""));
    }
}

/* ---- puts ---- */

/* One `put` at a time on each channel. */
static void send_put(node_link_t *l, const gd_node_job_t *j, const uint8_t *data) {
    tr_jb_t jb;
    begin(&jb, "put", NULL);
    tr_jb_kv_str(&jb, "job", j->job);
    tr_jb_kv_arr_begin(&jb, "to");
    for (size_t k = 0; k < j->to_count; ++k) tr_jb_str(&jb, j->to[k]);
    tr_jb_arr_end(&jb);
    tr_jb_kv_int(&jb, "till", j->till);
    tr_jb_kv_int(&jb, "size", (int64_t)j->size);
    tr_jb_obj_end(&jb);
    bool ok = tr_nearby_channel_json(l->ch, &jb);
    for (size_t at = 0; ok && at < j->size; at += NODE_CHUNK) {
        ok = tr_nearby_channel_send(l->ch, NODE_DATA, data + at, j->size - at < NODE_CHUNK ? j->size - at : NODE_CHUNK,
                                    false);
    }
    begin(&jb, "end", NULL);
    tr_jb_kv_str(&jb, "job", j->job);
    tr_jb_obj_end(&jb);
    if (ok) ok = tr_nearby_channel_json(l->ch, &jb);
    else tr_jb_free(&jb);
    if (!ok) return;
    snprintf(l->tx, sizeof(l->tx), "%s", j->job);
    l->tx_ms = tr_nearby_now_ms();
}

static bool put_stored(gd_node_t *n, node_link_t *l, const gd_node_job_t *j) {
    size_t len = 0;
    uint8_t *data = gd_node_store_get(n->store, j->job, &len);
    if (data) send_put(l, j, data);
    free(data);
    return data != NULL;
}

/* "I am delivering this": the other nodes wait 30 s. */
static void claim(gd_node_t *n, const node_link_t *but, const char *job) {
    for (size_t i = 0; i < NODE_LINKS; ++i) {
        node_link_t *l = &n->links[i];
        if (!l->ch || !l->node || strcmp(l->device, but->device) == 0) continue;
        tr_jb_t jb;
        begin(&jb, "claim", NULL);
        tr_jb_kv_str(&jb, "job", job);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(l->ch, &jb);
    }
}

/* A job held for this device that may be sent now. */
gd_node_job_t *gd_node_for_device(gd_node_t *n, const char *device) {
    gd_node_job_t **jobs;
    size_t count = gd_node_store_list(n->store, &jobs);
    int64_t now = tr_nearby_now_ms();
    for (size_t i = 0; i < count; ++i) {
        if (jobs[i]->claimed_ms > now || (jobs[i]->tried_ms && now - jobs[i]->tried_ms < NODE_RETRY_MS)) continue;
        for (size_t k = 0; k < jobs[i]->to_count; ++k) {
            if (strcmp(jobs[i]->to[k], device) == 0) return jobs[i];
        }
    }
    return NULL;
}

/* A job given to nodes that waits for this one; NULL: none. */
node_give_t *gd_node_give_for(gd_node_t *n, const char *device, bool **sent) {
    for (size_t i = 0; i < NODE_GIVES; ++i) {
        node_give_t *g = &n->gives[i];
        for (size_t k = 0; g->data && k < NODE_GIVE_NODES; ++k) {
            if (g->sent[k] || strcmp(g->asked[k], device) != 0) continue;
            *sent = &g->sent[k];
            return g;
        }
    }
    return NULL;
}

/* At most 3 nodes for each job given: own ones first, then friends', then others. */
void gd_node_assign_gives(gd_node_t *n) {
    for (size_t i = 0; i < NODE_GIVES; ++i) {
        node_give_t *g = &n->gives[i];
        if (g->data && g->head.till <= gd_node_wall_ms() / 1000) {
            free(g->data);
            g->data = NULL;
        }
        for (int rank = TR_NEARBY_OWN; g->data && rank >= TR_NEARBY_STRANGER; --rank) {
            for (size_t p = 0; p < NODE_PEERS; ++p) {
                const node_peer_t *peer = &n->peers[p];
                if (!peer->id[0] || !peer->node || !peer->online || peer->rank != rank) continue;
                size_t k = 0;
                while (k < NODE_GIVE_NODES && g->asked[k][0] && strcmp(g->asked[k], peer->id) != 0) ++k;
                if (k < NODE_GIVE_NODES && !g->asked[k][0]) memcpy(g->asked[k], peer->id, sizeof(g->asked[k]));
            }
        }
    }
}

void gd_node_pump_locked(gd_node_t *n, node_link_t *l) {
    node_peer_t *p = NULL;
    for (size_t i = 0; i < NODE_PEERS && !p; ++i) {
        if (strcmp(n->peers[i].id, l->device) == 0) p = &n->peers[i];
    }
    /* Who gave us a job hears that it is done. */
    gd_node_done_t *done;
    size_t count = gd_node_store_done_list(n->store, &done);
    bool told_giver = false;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(done[i].gdev, l->device) != 0) continue;
        gd_node_send_done_locked(l, &done[i]);
        done[i].gdev[0] = '\0';
        told_giver = true;
    }
    if (told_giver) gd_node_store_done_save(n->store);
    if (n->on && l->node && p && p->told < gd_node_store_rev(n->store)) {
        uint64_t rev = gd_node_store_rev(n->store);
        send_have(n, l, p->told);
        p->told = rev;
    }
    if (n->on && l->node && !l->registered) {
        send_reg(n, l);
        l->registered = true;
    }
    if (l->tx[0] && tr_nearby_now_ms() - l->tx_ms < TX_MS) return;
    l->tx[0] = '\0';
    while (l->want_count) {
        const gd_node_job_t *j = gd_node_store_find(n->store, l->want[0]);
        memmove(l->want, l->want + 1, --l->want_count * sizeof(l->want[0]));
        if (n->on && j && put_stored(n, l, j)) return;
    }
    gd_node_job_t *j = n->on ? gd_node_for_device(n, l->device) : NULL;
    if (j) {
        j->tried_ms = tr_nearby_now_ms();
        claim(n, l, j->job);
        (void)put_stored(n, l, j);
        return;
    }
    gd_node_assign_gives(n);
    bool *sent = NULL;
    node_give_t *g = l->node ? gd_node_give_for(n, l->device, &sent) : NULL;
    if (g) {
        *sent = true;
        send_put(l, &g->head, g->data);
    }
}

void gd_node_pump_all_locked(gd_node_t *n) {
    for (size_t i = 0; i < NODE_LINKS; ++i) {
        if (n->links[i].ch) gd_node_pump_locked(n, &n->links[i]);
    }
}
