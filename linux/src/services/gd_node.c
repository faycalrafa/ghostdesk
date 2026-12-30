#include "gd_node_internal.h"

#include "tr_settings.h"

#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The service `node` (R7): the switch, who is let in, what comes over a channel, and `done`. */

#define SERVICE "node"
#define QUIET_MS 15000

int64_t gd_node_wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- the switch ---- */

void gd_node_gone(void *user, const gd_node_job_t *job, const char *why) {
    gd_node_t *n = user;
    bool full = strcmp(why, "expired") != 0;
    gd_node_log(&n->log, "expired", job->job, NULL, full ? why : NULL, (int64_t)job->size);
    n->dirty = true;
}

static void utc_ym(int64_t wall_ms, char out[8]) {
    time_t secs = (time_t)(wall_ms / 1000);
    struct tm t;
    gmtime_r(&secs, &t);
    snprintf(out, 8, "%04d-%02d", t.tm_year + 1900, t.tm_mon + 1);
}

void gd_node_usage_roll(gd_node_t *n) {
    char cur[8];
    utc_ym(gd_node_wall_ms(), cur);
    if (strcmp(n->month_ym, cur) != 0) {
        memcpy(n->month_ym, cur, sizeof(n->month_ym));
        n->month_bytes = 0;
    }
}

void gd_node_usage_save(const char *dir, const char *ym, uint64_t bytes) {
    if (!dir || !dir[0] || !ym || !ym[0]) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "month", ym);
    tr_jb_kv_uint(&jb, "bytes", bytes);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len), path[1024];
    snprintf(path, sizeof(path), "%s/usage.json", dir);
    if (json) (void)tr_settings_write_atomic_0600(path, json, len);
    free(json);
}

static void load_usage(gd_node_t *n) {
    char cur[8], path[1024], text[256];
    utc_ym(gd_node_wall_ms(), cur);
    memcpy(n->month_ym, cur, sizeof(n->month_ym));
    n->month_bytes = 0;
    n->month_save_ms = tr_nearby_now_ms();
    snprintf(path, sizeof(path), "%s/usage.json", n->dir);
    FILE *f = fopen(path, "r");
    size_t len = f ? fread(text, 1, sizeof(text), f) : 0;
    if (f) fclose(f);
    tr_jv_t *v = len ? tr_json_parse(text, len) : NULL;
    if (tr_jv_i64(tr_jv_get(v, "v"), 0) == 1 &&
        strcmp(tr_jv_str(tr_jv_get(v, "month"), ""), cur) == 0) {
        int64_t b = tr_jv_i64(tr_jv_get(v, "bytes"), 0);
        if (b > 0) n->month_bytes = (uint64_t)b;
    }
    tr_json_free(v);
}

bool gd_node_set(gd_node_t *n, bool on, bool relay, int limit, int month_gb) {
    tr_jb_t jb;
    tr_jb_init(&jb, 112);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "on", on);
    tr_jb_kv_bool(&jb, "relay", relay);
    tr_jb_kv_int(&jb, "limit", limit);
    tr_jb_kv_int(&jb, "monthGb", month_gb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len), path[1024];
    snprintf(path, sizeof(path), "%s/node.json", n->dir);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    if (!ok) return false;
    if (on != n->on) {
        gd_node_log(&n->log, on ? "on" : "off", NULL, NULL, NULL, -1);
        for (size_t i = 0; i < NODE_PEERS; ++i) n->peers[i].greeted = false, n->peers[i].next_ms = 0;
        tr_reach_set_node(n->n, on);
    }
    if (on != n->on || relay != n->relay) n->wan_reg_dirty = true;
    n->on = on;
    n->relay = relay;
    n->limit = limit;
    n->month_gb = month_gb;
    n->dirty = true;
    return true;
}

static void load_settings(gd_node_t *n) {
    char path[1024], text[256];
    snprintf(path, sizeof(path), "%s/node.json", n->dir);
    FILE *f = fopen(path, "r");
    size_t len = f ? fread(text, 1, sizeof(text), f) : 0;
    if (f) fclose(f);
    tr_jv_t *v = len ? tr_json_parse(text, len) : NULL;
    int limit = (int)tr_jv_i64(tr_jv_get(v, "limit"), 200);
    int month_gb = (int)tr_jv_i64(tr_jv_get(v, "monthGb"), 200);
    n->on = tr_jv_bool(tr_jv_get(v, "on"), false);
    n->relay = tr_jv_bool(tr_jv_get(v, "relay"), false);
    n->limit = limit == 50 || limit == 1000 ? limit : 200;
    n->month_gb = month_gb == 50 || month_gb == 500 ? month_gb : 200;
    tr_json_free(v);
}

/* ---- the service ---- */

static node_link_t *link_of(gd_node_t *n, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < NODE_LINKS; ++i) {
        if (n->links[i].ch == ch) return &n->links[i];
    }
    return NULL;
}

static void args_text(gd_node_t *n, char out[32]) {
    pthread_mutex_lock(&n->mu);
    snprintf(out, 32, "{\"v\":1,\"node\":%s}", n->on ? "true" : "false");
    pthread_mutex_unlock(&n->mu);
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **reply) {
    gd_node_t *n = user;
    if (tr_jv_i64(tr_jv_get(ask->args, "v"), 0) != 1) {
        *reason = "invalid";
    } else if (n->n->trust && tr_nearby_trust_who(n->n->trust) == TR_NEARBY_WHO_NOBODY) {
        *reason = "hidden";
    } else {
        char args[32];
        args_text(n, args);
        *reply = strdup(args);
        return TR_NEARBY_LET_IN;
    }
    return TR_NEARBY_TURN_AWAY;
}

static node_peer_t *peer_of(gd_node_t *n, const char *id, bool add) {
    node_peer_t *spare = NULL;
    for (size_t i = 0; i < NODE_PEERS; ++i) {
        if (strcmp(n->peers[i].id, id) == 0) return &n->peers[i];
        if (!spare && !n->peers[i].id[0]) spare = &n->peers[i];
    }
    if (!add || !spare) return NULL;
    *spare = (node_peer_t){.online = true};
    snprintf(spare->id, sizeof(spare->id), "%s", id);
    return spare;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_node_t *n = user;
    bool incoming = tr_nearby_channel_incoming(ch);
    const tr_jv_t *theirs = incoming ? ask->args : answer_args;
    tr_nearby_friend_t f = {0};
    bool carded = ask->relation != TR_NEARBY_STRANGER &&
                  tr_nearby_friends_find(tr_nearby_friends_of(n->n), ask->id, &f) && f.person[0];
    pthread_mutex_lock(&n->mu);
    node_link_t *l = link_of(n, NULL);
    node_peer_t *p = peer_of(n, ask->id, true);
    if (!l) {
        pthread_mutex_unlock(&n->mu);
        tr_nearby_channel_close(ch, "limit");
        return;
    }
    *l = (node_link_t){.ch = tr_nearby_channel_ref(ch), .rel = (int)ask->relation,
                       .node = tr_jv_bool(tr_jv_get(theirs, "node"), false)};
    snprintf(l->device, sizeof(l->device), "%s", ask->id);
    snprintf(l->giver, sizeof(l->giver), "%s", carded ? f.person : ask->id);
    if (p) {
        if (l->node && !p->node) gd_node_log(&n->log, "node", NULL, p->id, NULL, -1), n->dirty = true;
        if (!l->node && p->node) gd_node_log(&n->log, "lost", NULL, p->id, NULL, -1), n->dirty = true;
        p->node = l->node;
        p->greeted = true;
        p->opening = false;
        p->rank = (int)ask->relation;
        p->delay_ms = 0;
        snprintf(p->name, sizeof(p->name), "%s", ask->name);
    }
    gd_node_pump_locked(n, l);
    pthread_mutex_unlock(&n->mu);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_node_t *n = user;
    tr_jv_t *m = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    const char *type = tr_jv_str(tr_jv_get(m, "t"), ""), *job = tr_jv_str(tr_jv_get(m, "job"), "");
    node_ended_t *ended = calloc(200, sizeof(*ended));
    size_t count = 0;
    char kept[GD_NODE_JOB_LEN + 1] = "", device[TR_NEARBY_ID_LEN + 1] = "";
    pthread_mutex_lock(&n->mu);
    node_link_t *l = link_of(n, ch);
    if (l && ended) {
        memcpy(device, l->device, sizeof(device));
        if (kind == NODE_DATA) {
            if (l->rx && len <= l->rx->size - l->rx_got) {
                memcpy(l->rx_data + l->rx_got, data, len);
                l->rx_got += len;
            }
        } else if (strcmp(type, "put") == 0) {
            gd_node_take_put(l, m);
        } else if (strcmp(type, "end") == 0) {
            gd_node_take_end(n, ch, l, job);
        } else if (strcmp(type, "kept") == 0 || strcmp(type, "no") == 0) {
            if (strcmp(l->tx, job) == 0 && job[0]) {
                if (type[0] == 'k') memcpy(kept, l->tx, sizeof(kept));
                l->tx[0] = '\0';
                gd_node_pump_locked(n, l);
            }
        } else if (strcmp(type, "done") == 0) {
            count = gd_node_take_done(n, l, tr_jv_get(m, "list"), ended);
            gd_node_pump_all_locked(n);
        } else if (strcmp(type, "have") == 0) {
            count = gd_node_take_have(n, l, m, ended);
            gd_node_pump_all_locked(n);
        } else if (strcmp(type, "get") == 0) {
            gd_node_take_get(n, l, job);
        } else if (strcmp(type, "claim") == 0) {
            gd_node_job_t *j = gd_node_store_find(n->store, job);
            if (j) j->claimed_ms = tr_nearby_now_ms() + NODE_CLAIM_MS;
        } else if (strcmp(type, "reg") == 0 && l->node) {
            gd_node_take_reg_locked(n, tr_jv_get(m, "list"));
        }
    }
    gd_node_event_fn on_kept = n->kept, on_done = n->done;
    void *hook_user = n->user;
    bool dirty = n->dirty;
    n->dirty = false;
    pthread_mutex_unlock(&n->mu);
    if (kept[0] && on_kept) on_kept(hook_user, kept, device);
    for (size_t i = 0; on_done && i < count; ++i) on_done(hook_user, ended[i].job, ended[i].by);
    for (size_t i = 0; i < count; ++i) gd_node_wan_done(n, ended[i].job, ended[i].by);
    if (dirty) gd_services_changed(n->services);
    free(ended);
    tr_json_free(m);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_node_t *n = user;
    pthread_mutex_lock(&n->mu);
    node_link_t *l = link_of(n, ch);
    node_peer_t *p = peer_of(n, tr_nearby_channel_device(ch), false);
    if (p && !tr_nearby_channel_incoming(ch)) {
        p->opening = false;
        if (!l) { /* it did not open: 5, 10, 20 ... 300 s */
            p->delay_ms = p->delay_ms ? p->delay_ms * 2 : 5000;
            if (p->delay_ms > 300000) p->delay_ms = 300000;
            p->next_ms = tr_nearby_now_ms() + p->delay_ms;
        } else if (strcmp(reason, "quiet") != 0) {
            p->next_ms = tr_nearby_now_ms() + 5000;
        }
    }
    if (l) {
        gd_node_drop_rx(l);
        tr_nearby_channel_unref(l->ch);
        *l = (node_link_t){0};
    }
    pthread_mutex_unlock(&n->mu);
}

static void stop(void *self) {
    gd_node_t *n = self;
    gd_node_wan_stop(n);
    for (size_t i = 0; i < NODE_LINKS; ++i) { /* none is left once the engine stopped */
        gd_node_drop_rx(&n->links[i]);
        if (n->links[i].ch) tr_nearby_channel_unref(n->links[i].ch);
    }
    for (size_t i = 0; i < NODE_GIVES; ++i) free(n->gives[i].data);
    gd_node_store_close(n->store);
    gd_node_log_close(&n->log);
    free(n->reg);
    pthread_mutex_destroy(&n->mu);
    free(n);
}

gd_node_t *gd_node_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_node_t *n = calloc(1, sizeof(*n));
    char config[640];
    if (!n || !trust || !tr_settings_config_dir(config, sizeof(config))) {
        free(n);
        return NULL;
    }
    n->services = s;
    n->n = gd_services_nearby(s);
    pthread_mutex_init(&n->mu, NULL);
    (void)mkdir(config, 0700); /* the store makes its own folder in it */
    snprintf(n->dir, sizeof(n->dir), "%s/node", config);
    n->reg = calloc(NODE_REG_MAX, sizeof(*n->reg));
    snprintf(n->log.dir, sizeof(n->log.dir), "%s", n->dir);
    n->store = gd_node_store_open(n->dir, gd_node_wall_ms() / 1000, gd_node_gone, n);
    gd_node_log_close(&n->log); /* what expired just now is in the file */
    gd_node_log_open(&n->log, n->dir);
    load_settings(n);
    load_usage(n);
    n->listed_score = -1;
    n->start_ms = tr_nearby_now_ms();
    n->check_done = gd_node_check_load(n->dir, &n->check);
    n->wan_applied_check_at = n->check_done ? n->check.at_ms : 0;
    n->check_auto_pending = n->on && !n->check_done;
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_node_state, .action = gd_node_action, .stop = stop};
    if (!n->store || !n->reg || !gd_services_add(s, &ops, n)) {
        stop(n);
        return NULL;
    }
    return n;
}

void gd_node_serve(gd_node_t *n) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = n,
                                         .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(n->n, &service)) {
        fprintf(stderr, "Node: the service could not be added\n");
        return;
    }
    tr_reach_set_node(n->n, n->on);
    gd_node_wan_attach(n);
    if (!tr_nearby_spawn(n->n, gd_node_tick, n)) fprintf(stderr, "Node: no thread\n");
}

void gd_node_hooks(gd_node_t *n, gd_node_receive_fn receive, gd_node_event_fn kept, gd_node_event_fn done,
                   void *user) {
    pthread_mutex_lock(&n->mu);
    n->receive = receive;
    n->kept = kept;
    n->done = done;
    n->user = user;
    pthread_mutex_unlock(&n->mu);
}

#ifdef TR_NEARBY_TEST_HOOKS
bool gd_node_test_receive(gd_node_t *n, const char *job, const uint8_t *data, size_t len) {
    pthread_mutex_lock(&n->mu);
    gd_node_receive_fn receive = n->receive;
    void *user = n->user;
    pthread_mutex_unlock(&n->mu);
    return receive && receive(user, "", job, data, len);
}
#endif

bool gd_node_give(gd_node_t *n, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count,
                  int64_t till_s, const uint8_t *data, size_t len) {
    if (!n || !gd_node_job_valid(job) || !count || count > GD_NODE_TO_MAX || !len || len > GD_NODE_DATA_MAX) {
        return false;
    }
    gd_node_job_t head = {.till = till_s, .at = gd_node_wall_ms(), .size = len, .to_count = count,
                          .rel = TR_NEARBY_OWN};
    snprintf(head.job, sizeof(head.job), "%s", job);
    snprintf(head.giver, sizeof(head.giver), "%s", tr_nearby_id(n->n));
    for (size_t i = 0; i < count; ++i) snprintf(head.to[i], sizeof(head.to[i]), "%s", to[i]);
    bool stored = false, queued = false;
    pthread_mutex_lock(&n->mu);
    if (n->on) {
        stored = gd_node_store_put(n->store, &head, data, (uint64_t)n->limit << 20, gd_node_gone, n) == GD_NODE_KEPT;
        if (stored) gd_node_log(&n->log, "kept", job, NULL, NULL, (int64_t)len), n->dirty = true;
    }
    for (size_t i = 0; !queued && i < NODE_GIVES; ++i) {
        node_give_t *g = &n->gives[i];
        if (g->data && strcmp(g->head.job, job) != 0) continue;
        uint8_t *copy = malloc(len);
        if (!copy) break;
        memcpy(copy, data, len);
        free(g->data);
        *g = (node_give_t){.head = head, .data = copy};
        if (stored) {
            snprintf(g->asked[0], sizeof(g->asked[0]), "%s", head.giver);
            g->sent[0] = true;
        }
        queued = true;
    }
    bool ok = stored || queued;
    if (ok) gd_node_pump_all_locked(n);
    pthread_mutex_unlock(&n->mu);
    return ok;
}
