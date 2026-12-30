#include "gd_node_internal.h"

#include <stdio.h>
#include <string.h>

/* The node as the local hub page sees it: `services.node` and the calls `node/...`. */

static bool check_item_ok(const gd_check_result_t *r, const char *id) {
    for (size_t i = 0; i < r->count && i < GD_CHECK_ITEMS; ++i) {
        if (strcmp(r->items[i].id, id) == 0) return r->items[i].ok;
    }
    return false;
}

bool gd_node_chore_allowed(const gd_check_result_t *r, bool relay) {
    if (!r) return false;
    return relay ? r->tier == GD_TIER_FULL : (r->tier == GD_TIER_CACHE || r->tier == GD_TIER_FULL);
}

const char *gd_node_chore_fail_id(const gd_check_result_t *r, bool relay) {
    static const char *const base[] = {"disk", "memory", "metered"};
    for (size_t i = 0; i < 3; ++i) {
        if (!check_item_ok(r, base[i])) return base[i];
    }
    if (r->wan) {
        if (!check_item_ok(r, "master")) return "master";
        if (!check_item_ok(r, "uplink") || r->mbit < (relay ? 8.0 : 1.0)) return "uplink";
    }
    if (relay) {
        if (!check_item_ok(r, "program")) return "program";
        if (!check_item_ok(r, "ports")) return "ports";
    }
    return "disk";
}

const char *gd_node_reason_text(const char *id) {
    if (!id) return "the check did not pass";
    if (strcmp(id, "disk") == 0) return "not enough free or fast storage";
    if (strcmp(id, "memory") == 0) return "not enough free memory";
    if (strcmp(id, "metered") == 0) return "the connection is metered";
    if (strcmp(id, "master") == 0) return "no steady connection to a master";
    if (strcmp(id, "uplink") == 0) return "the upload is too slow";
    if (strcmp(id, "program") == 0) return "the relay program is missing";
    if (strcmp(id, "ports") == 0) return "the router lets nothing in";
    return "the check did not pass";
}

static void check_state_json(const gd_node_t *n, tr_jb_t *jb) {
    const char *st = n->check_running ? "running" : n->check_done ? "done" : "none";
    const gd_check_item_t *items = n->check_running ? n->check_items : n->check.items;
    size_t count = n->check_running ? n->check_count : (n->check_done ? n->check.count : 0);
    tr_jb_kv_obj_begin(jb, "check");
    tr_jb_kv_str(jb, "state", st);
    tr_jb_kv_int(jb, "at", n->check_done ? n->check.at_ms : 0);
    tr_jb_kv_str(jb, "tier", n->check_done ? gd_check_tier_name(n->check.tier) : "none");
    tr_jb_kv_bool(jb, "wan", n->check_done && n->check.wan);
    tr_jb_kv_arr_begin(jb, "items");
    for (size_t i = 0; i < count && i < GD_CHECK_ITEMS; ++i) {
        if (!items[i].id[0]) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", items[i].id);
        tr_jb_kv_bool(jb, "ok", items[i].ok);
        tr_jb_kv_str(jb, "value", items[i].value);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_obj_end(jb);
}

void gd_node_state(void *self, tr_jb_t *jb) {
    gd_node_t *n = self;
    pthread_mutex_lock(&n->mu);
    gd_node_job_t **jobs;
    size_t count = gd_node_store_list(n->store, &jobs), mine = 0;
    for (size_t i = 0; i < count; ++i) mine += jobs[i]->rel == TR_NEARBY_OWN;
    gd_node_done_t *done;
    bool cache_ok = n->check_done && gd_node_chore_allowed(&n->check, false);
    bool relay_ok = n->check_done && gd_node_chore_allowed(&n->check, true);
    gd_node_usage_roll(n);
    tr_jb_kv_bool(jb, "on", n->on);
    tr_jb_kv_int(jb, "limit", n->limit);
    tr_jb_kv_int(jb, "monthGb", n->month_gb);
    tr_jb_kv_uint(jb, "monthUsed", n->month_bytes);
    tr_jb_kv_uint(jb, "used", gd_node_store_used(n->store));
    tr_jb_kv_uint(jb, "jobs", count);
    tr_jb_kv_uint(jb, "mine", mine);
    tr_jb_kv_uint(jb, "done", gd_node_store_done_list(n->store, &done));
    tr_jb_kv_obj_begin(jb, "chores");
    tr_jb_kv_obj_begin(jb, "cache");
    tr_jb_kv_bool(jb, "on", n->on);
    tr_jb_kv_bool(jb, "allowed", cache_ok);
    tr_jb_obj_end(jb);
    tr_jb_kv_obj_begin(jb, "relay");
    tr_jb_kv_bool(jb, "on", n->relay);
    tr_jb_kv_bool(jb, "allowed", relay_ok);
    tr_jb_obj_end(jb);
    tr_jb_obj_end(jb);
    check_state_json(n, jb);
    tr_jb_kv_obj_begin(jb, "listed");
    tr_jb_kv_bool(jb, "relay", n->listed_relay);
    tr_jb_kv_bool(jb, "cache", n->listed_cache);
    if (n->listed_score >= 0) tr_jb_kv_int(jb, "score", n->listed_score);
    else { tr_jb_key(jb, "score"); tr_jb_null(jb); }
    tr_jb_obj_end(jb);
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

static int check_chore_gate(const gd_node_t *n, bool relay, char *err, size_t cap) {
    if (!n->check_done) return fail(409, "Check this computer first.", err, cap);
    if (gd_node_chore_allowed(&n->check, relay)) return 0;
    const char *why = gd_node_reason_text(gd_node_chore_fail_id(&n->check, relay));
    snprintf(err, cap, relay ? "This computer cannot relay: %s." : "This computer cannot keep messages: %s.", why);
    return 409;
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
    if (strcmp(action, "traffic") == 0) {
        gd_node_traffic_json(n, out);
        return 200;
    }
    if (strcmp(action, "check") == 0) {
        int64_t now = tr_nearby_now_ms(), prev = 0;
        pthread_mutex_lock(&n->mu);
        if (n->check_running) {
            pthread_mutex_unlock(&n->mu);
            return fail(409, "A check is running.", err, cap);
        }
        if (n->check_manual_ms > 0 && now - n->check_manual_ms < 60000) {
            pthread_mutex_unlock(&n->mu);
            return fail(429, "Wait a minute before the next check.", err, cap);
        }
        prev = n->check_manual_ms;
        n->check_manual_ms = now;
        pthread_mutex_unlock(&n->mu);
        if (!gd_node_check_run(n)) {
            pthread_mutex_lock(&n->mu);
            n->check_manual_ms = prev;
            pthread_mutex_unlock(&n->mu);
            return fail(409, "A check is running.", err, cap);
        }
        tr_jb_obj_begin(out);
        tr_jb_obj_end(out);
        return 200;
    }
    if (strcmp(action, "set") == 0) {
        const tr_jv_t *on = tr_jv_get(body, "on"), *relay = tr_jv_get(body, "relay"),
                      *limit = tr_jv_get(body, "limit"), *month_gb = tr_jv_get(body, "monthGb");
        int64_t mib = tr_jv_i64(limit, 0);
        int64_t mgb = tr_jv_i64(month_gb, 0);
        if ((!on && !relay && !limit && !month_gb) || (on && !tr_jv_is_bool(on)) || (relay && !tr_jv_is_bool(relay)) ||
            (limit && mib != 50 && mib != 200 && mib != 1000) ||
            (month_gb && mgb != 50 && mgb != 200 && mgb != 500)) {
            return fail(400, "Invalid request.", err, cap);
        }
        pthread_mutex_lock(&n->mu);
        bool next_on = on ? tr_jv_bool(on, false) : n->on;
        bool next_relay = relay ? tr_jv_bool(relay, false) : n->relay;
        int gate = 0;
        if (next_on && !n->on) gate = check_chore_gate(n, false, err, cap);
        if (!gate && next_relay && !n->relay) gate = check_chore_gate(n, true, err, cap);
        if (gate) {
            pthread_mutex_unlock(&n->mu);
            return gate;
        }
        bool ok = gd_node_set(n, next_on, next_relay, limit ? (int)mib : n->limit, month_gb ? (int)mgb : n->month_gb);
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
