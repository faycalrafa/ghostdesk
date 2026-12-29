/* Self-check runner, tier logic and node/check.json persistence (contract R18). */
#include "gd_node_check.h"
#include "gd_node_internal.h"
#include "net/gd_dir.h"
#include "net/gd_dir_check.h"
#include "net/gd_net.h"
#include "tr_settings.h"
#include "util/gd_edge.h"

#include <arpa/inet.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EDGE_PORT_DEFAULT 3478
#define EDGE_PORT_MIN 49160
#define EDGE_PORT_MAX 49223
#define EDGE_WAIT_MS 3000

const char *gd_check_tier_name(gd_check_tier_t tier) {
    if (tier == GD_TIER_FULL) return "full";
    if (tier == GD_TIER_CACHE) return "cache";
    return "none";
}

static bool item_ok(const gd_check_item_t *items, size_t count, const char *id) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(items[i].id, id) == 0) return items[i].ok;
    }
    return false;
}

gd_check_tier_t gd_node_check_tier(const gd_check_item_t *items, size_t count, bool masters_known, double mbit) {
    bool base = items && item_ok(items, count, "disk") && item_ok(items, count, "memory") &&
                item_ok(items, count, "metered");
    if (!base) return GD_TIER_NONE;
    if (!masters_known) return GD_TIER_CACHE;
    bool cache = item_ok(items, count, "master") && item_ok(items, count, "uplink") && mbit >= 1.0;
    if (!cache) return GD_TIER_NONE;
    bool relay = item_ok(items, count, "program") && item_ok(items, count, "ports") && mbit >= 8.0;
    return relay ? GD_TIER_FULL : GD_TIER_CACHE;
}

static bool check_path(const char *node_dir, char out[1024]) {
    int n = node_dir && node_dir[0] ? snprintf(out, 1024, "%s/check.json", node_dir) : -1;
    return n > 0 && (size_t)n < 1024;
}

bool gd_node_check_save(const char *node_dir, const gd_check_result_t *res) {
    char path[1024];
    if (!res || !check_path(node_dir, path)) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "at", res->at_ms); tr_jb_kv_str(&jb, "ip", res->ip);
    tr_jb_kv_bool(&jb, "wan", res->wan); tr_jb_kv_str(&jb, "tier", gd_check_tier_name(res->tier));
    tr_jb_kv_arr_begin(&jb, "items");
    for (size_t i = 0; i < res->count && i < GD_CHECK_ITEMS; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", res->items[i].id);
        tr_jb_kv_bool(&jb, "ok", res->items[i].ok);
        tr_jb_kv_str(&jb, "value", res->items[i].value);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

bool gd_node_check_load(const char *node_dir, gd_check_result_t *out) {
    char path[1024], buf[4096];
    if (!out || !check_path(node_dir, path)) return false;
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t len = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[len] = '\0';
    tr_jv_t *v = len ? tr_json_parse(buf, len) : NULL;
    const tr_jv_t *items = tr_jv_get(v, "items");
    const tr_jv_t *at = tr_jv_get(v, "at"), *ip = tr_jv_get(v, "ip"), *wan = tr_jv_get(v, "wan");
    const char *tier = tr_jv_str(tr_jv_get(v, "tier"), NULL);
    bool ok = tr_jv_is_obj(v) && tr_jv_is_int(at) && tr_jv_is_str(ip) && tr_jv_is_bool(wan) && tier &&
              tr_jv_is_arr(items) && tr_jv_len(items) == GD_CHECK_ITEMS;
    if (ok) {
        if (strcmp(tier, "full") == 0) out->tier = GD_TIER_FULL;
        else if (strcmp(tier, "cache") == 0) out->tier = GD_TIER_CACHE;
        else if (strcmp(tier, "none") == 0) out->tier = GD_TIER_NONE;
        else ok = false;
    }
    if (ok) {
        out->at_ms = tr_jv_i64(at, 0);
        snprintf(out->ip, sizeof(out->ip), "%s", tr_jv_str(ip, ""));
        out->wan = tr_jv_bool(wan, false);
        out->count = GD_CHECK_ITEMS;
        for (size_t i = 0; i < GD_CHECK_ITEMS; ++i) {
            const tr_jv_t *it = tr_jv_at(items, i);
            const tr_jv_t *id = tr_jv_get(it, "id"), *okv = tr_jv_get(it, "ok"), *val = tr_jv_get(it, "value");
            if (!tr_jv_is_obj(it) || !tr_jv_is_str(id) || !tr_jv_is_bool(okv) || !tr_jv_is_str(val)) {
                ok = false;
                break;
            }
            snprintf(out->items[i].id, sizeof(out->items[i].id), "%s", tr_jv_str(id, ""));
            out->items[i].ok = tr_jv_bool(okv, false);
            snprintf(out->items[i].value, sizeof(out->items[i].value), "%s", tr_jv_str(val, ""));
            if (strcmp(out->items[i].id, "uplink") == 0) out->mbit = strtod(out->items[i].value, NULL);
        }
    }
    tr_json_free(v);
    if (!ok) memset(out, 0, sizeof(*out));
    return ok;
}

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    bool ready, failed, ended, opened;
    uint16_t port, extra[2];
} edge_probe_t;

static void on_edge_msg(void *user, const char *type, const tr_jv_t *msg) {
    edge_probe_t *p = user;
    pthread_mutex_lock(&p->mu);
    if (strcmp(type, "ready") == 0) {
        p->port = (uint16_t)tr_jv_i64(tr_jv_get(msg, "port"), 0);
        p->ready = p->port > 0;
    } else if (strcmp(type, "failed") == 0) {
        p->failed = true;
    } else if (strcmp(type, "ended") == 0) {
        p->ended = true;
    } else if (strcmp(type, "opened") == 0) {
        const tr_jv_t *arr = tr_jv_get(msg, "ports");
        if (tr_jv_len(arr) == 2) {
            p->extra[0] = (uint16_t)tr_jv_i64(tr_jv_at(arr, 0), 0);
            p->extra[1] = (uint16_t)tr_jv_i64(tr_jv_at(arr, 1), 0);
            p->opened = p->extra[0] > 0 && p->extra[1] > 0;
        }
    }
    pthread_cond_broadcast(&p->cond);
    pthread_mutex_unlock(&p->mu);
}

static bool wait_probe(edge_probe_t *p, bool want_open) {
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += EDGE_WAIT_MS / 1000;
    pthread_mutex_lock(&p->mu);
    while (!(want_open ? p->opened : p->ready) && !p->failed && !p->ended) {
        if (pthread_cond_timedwait(&p->cond, &p->mu, &dl) != 0) break;
    }
    bool ok = want_open ? p->opened : p->ready;
    pthread_mutex_unlock(&p->mu);
    return ok;
}

static void random_secret(char out[65]) {
    uint8_t b[32];
    if (RAND_bytes(b, sizeof(b)) != 1) {
        for (size_t i = 0; i < sizeof(b); ++i) b[i] = (uint8_t)(i * 17u + 3u);
    }
    for (size_t i = 0; i < sizeof(b); ++i) snprintf(out + i * 2, 3, "%02x", b[i]);
}

static void store_item(gd_node_t *n, gd_check_result_t *res, size_t idx, const gd_check_item_t *it) {
    res->items[idx] = *it;
    res->count = idx + 1;
    pthread_mutex_lock(&n->mu);
    n->check_items[idx] = *it;
    n->check_count = idx + 1;
    n->dirty = true;
    pthread_mutex_unlock(&n->mu);
    gd_services_changed(n->services);
}

static void check_ports(gd_dir_t *ddir, const char *ip, const uint16_t ports[3], gd_check_item_t *it) {
    char ep[3][96];
    for (size_t i = 0; i < 3; ++i) snprintf(ep[i], sizeof(ep[i]), "%s:%u", ip, ports[i]);
    bool reached[3] = {false, false, false};
    if (gd_dir_check_selftest(ddir, ep[0], ep[1], ep[2], reached) != 0) {
        snprintf(it->value, sizeof(it->value), "no answer");
        return;
    }
    int got = reached[0] + reached[1] + reached[2];
    it->ok = got == 3;
    snprintf(it->value, sizeof(it->value), "%d/3 open", got);
}

/* The relay that runs already holds the port, so it is the one to ask. 0: none runs; -1: it is not
 * ready; 1: ready, but it opened no ports; 2: `open` has its port and two more. */
static int ports_of_running(gd_node_t *n, uint16_t open[3]) {
    static const char cmd[] = "{\"t\":\"open\",\"n\":2}";
    bool asked = false;
    int state = 0;
    for (int64_t end = tr_nearby_now_ms() + EDGE_WAIT_MS; state != 2 && tr_nearby_now_ms() < end;) {
        pthread_mutex_lock(&n->mu);
        if (!n->edge) {
            state = 0;
        } else if (!n->edge_ready) {
            state = -1;
        } else {
            state = 1;
            if (!asked) {
                n->edge_extra[0] = n->edge_extra[1] = 0;
                asked = gd_edge_say(n->edge, cmd, sizeof(cmd) - 1);
            }
            open[0] = n->edge_port;
            open[1] = n->edge_extra[0];
            open[2] = n->edge_extra[1];
            if (asked && open[1] && open[2]) state = 2;
        }
        pthread_mutex_unlock(&n->mu);
        if (!state) break;
        if (state != 2) usleep(20000);
    }
    return state;
}

static void check_program_and_ports(gd_node_t *n, gd_dir_t *ddir, const char *ip, bool has_ip,
                                    gd_check_item_t *prog_it, gd_check_item_t *port_it) {
    *prog_it = (gd_check_item_t){.id = "program", .ok = false};
    *port_it = (gd_check_item_t){.id = "ports", .ok = false};
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    const char *prog = gd_edge_program();
    if (!prog) {
        snprintf(prog_it->value, sizeof(prog_it->value), "missing");
        snprintf(port_it->value, sizeof(port_it->value), "no program");
        return;
    }
    if (cpus < 2) {
        snprintf(prog_it->value, sizeof(prog_it->value), "%ld CPU", cpus > 0 ? cpus : 1);
        snprintf(port_it->value, sizeof(port_it->value), "skipped");
        return;
    }
    if (!has_ip) {
        snprintf(prog_it->value, sizeof(prog_it->value), "present, %ld CPUs", cpus);
        prog_it->ok = true;
        snprintf(port_it->value, sizeof(port_it->value), "no public address");
        return;
    }
    uint16_t open[3];
    int running = ports_of_running(n, open);
    if (running) {
        prog_it->ok = running > 0;
        if (prog_it->ok) snprintf(prog_it->value, sizeof(prog_it->value), "ready, %ld CPUs", cpus);
        else snprintf(prog_it->value, sizeof(prog_it->value), "did not start");
        if (running == 2) check_ports(ddir, ip, open, port_it);
        else snprintf(port_it->value, sizeof(port_it->value), running > 0 ? "no extra ports" : "no program");
        return;
    }
    edge_probe_t probe = {0};
    pthread_mutex_init(&probe.mu, NULL);
    pthread_cond_init(&probe.cond, NULL);
    gd_edge_conf_t conf = {.program = prog, .port = EDGE_PORT_DEFAULT,
                           .min_port = EDGE_PORT_MIN, .max_port = EDGE_PORT_MAX};
    snprintf(conf.ip, sizeof(conf.ip), "%s", ip);
    random_secret(conf.secret);
    gd_edge_t *child = gd_edge_start(&conf, on_edge_msg, &probe);
    explicit_bzero(conf.secret, sizeof(conf.secret));
    if (!child || !wait_probe(&probe, false)) {
        snprintf(prog_it->value, sizeof(prog_it->value), "did not start");
        snprintf(port_it->value, sizeof(port_it->value), "no program");
    } else {
        prog_it->ok = true;
        snprintf(prog_it->value, sizeof(prog_it->value), "ready, %ld CPUs", cpus);
        static const char open_cmd[] = "{\"t\":\"open\",\"n\":2}";
        if (!gd_edge_say(child, open_cmd, sizeof(open_cmd) - 1) || !wait_probe(&probe, true)) {
            snprintf(port_it->value, sizeof(port_it->value), "no extra ports");
        } else {
            check_ports(ddir, ip, (const uint16_t[3]){probe.port, probe.extra[0], probe.extra[1]}, port_it);
        }
    }
    if (child) gd_edge_stop(child);
    pthread_cond_destroy(&probe.cond);
    pthread_mutex_destroy(&probe.mu);
}

static void *check_main(void *arg) {
    gd_node_t *n = arg;
    tr_nearby_t *engine = n->n;
    pthread_mutex_lock(&n->mu);
    char dir[768];
    snprintf(dir, sizeof(dir), "%s", n->dir);
    int limit = n->limit;
    pthread_mutex_unlock(&n->mu);

    gd_net_t *net = gd_services_net(n->services);
    gd_dir_t *ddir = net ? gd_net_dir(net) : NULL;
    bool masters_known = ddir && gd_dir_masters_known(ddir);
    uint8_t ip4[4] = {0};
    uint16_t ext_port = 0;
    bool has_ip = net && gd_net_outside(net, ip4, &ext_port);
    gd_check_result_t res = {.wan = masters_known};
    if (has_ip) (void)inet_ntop(AF_INET, ip4, res.ip, sizeof(res.ip));

    gd_check_item_t it;
    gd_node_measure_disk(dir, limit, &it); store_item(n, &res, 0, &it);
    gd_node_measure_memory(&it); store_item(n, &res, 1, &it);
    gd_node_measure_metered(&it); store_item(n, &res, 2, &it);

    it = (gd_check_item_t){.id = "master", .ok = false};
    if (!masters_known) {
        snprintf(it.value, sizeof(it.value), "no master");
    } else {
        int answered = 0, med = -1;
        int rc = gd_dir_check_master(ddir, &answered, &med);
        if (rc < 0) snprintf(it.value, sizeof(it.value), "no answer");
        else {
            it.ok = rc == 1;
            if (answered > 0) snprintf(it.value, sizeof(it.value), "%d/10, %d ms", answered, med);
            else snprintf(it.value, sizeof(it.value), "0/10");
        }
    }
    store_item(n, &res, 3, &it);

    it = (gd_check_item_t){.id = "uplink", .ok = false};
    double mbit = 0.0;
    if (!masters_known) {
        snprintf(it.value, sizeof(it.value), "no master");
    } else if (gd_dir_check_speed(ddir, &mbit) < 0) {
        snprintf(it.value, sizeof(it.value), "no answer");
    } else {
        it.ok = mbit >= 1.0;
        snprintf(it.value, sizeof(it.value), "%.1f Mbit/s", mbit);
    }
    res.mbit = mbit;
    store_item(n, &res, 4, &it);

    gd_check_item_t prog_it, port_it;
    check_program_and_ports(n, ddir, res.ip, has_ip, &prog_it, &port_it);
    store_item(n, &res, 5, &prog_it);
    store_item(n, &res, 6, &port_it);

    res.tier = gd_node_check_tier(res.items, GD_CHECK_ITEMS, masters_known, mbit);
    res.at_ms = gd_node_wall_ms();
    (void)gd_node_check_save(dir, &res);

    pthread_mutex_lock(&n->mu);
    n->check = res; n->check_done = true; n->check_running = false; n->dirty = true;
    pthread_mutex_unlock(&n->mu);
    gd_services_changed(n->services);
    tr_nearby_worker_done(engine);
    return NULL;
}

bool gd_node_check_run(gd_node_t *n) {
    if (!n) return false;
    pthread_mutex_lock(&n->mu);
    if (n->check_running) { pthread_mutex_unlock(&n->mu); return false; }
    n->check_running = true; n->check_count = 0;
    memset(n->check_items, 0, sizeof(n->check_items));
    n->dirty = true;
    pthread_mutex_unlock(&n->mu);
    if (!tr_nearby_spawn(n->n, check_main, n)) {
        pthread_mutex_lock(&n->mu);
        n->check_running = false;
        pthread_mutex_unlock(&n->mu);
        return false;
    }
    gd_services_changed(n->services);
    return true;
}

bool gd_node_check_running(gd_node_t *n) {
    if (!n) return false;
    pthread_mutex_lock(&n->mu);
    bool r = n->check_running;
    pthread_mutex_unlock(&n->mu);
    return r;
}
