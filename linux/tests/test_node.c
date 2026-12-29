/* The node (R7): engines on loopback, each with its services, and one raw peer that says what it
 * likes. */

#include "test_nearby_util.h"

#include "services/gd_node.h"
#include "services/gd_node_internal.h"
#include "services/gd_services.h"
#include "net/gd_dir.h"
#include "net/gd_dir_check.h"
#include "net/gd_net.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* Stubs for directory/net symbols unused in local node tests. */
gd_dir_t *gd_net_dir(gd_net_t *net) { (void)net; return NULL; }
bool gd_net_outside(gd_net_t *net, uint8_t ip[4], uint16_t *port) { (void)net; (void)ip; (void)port; return false; }
bool gd_dir_masters_known(const gd_dir_t *d) { (void)d; return false; }
gd_dir_status_t gd_dir_status(gd_dir_t *d) { (void)d; return GD_DIR_OFF; }
bool gd_dir_listen(gd_dir_t *d, gd_dir_msg_fn fn, void *user) { (void)d; (void)fn; (void)user; return false; }
bool gd_dir_send(gd_dir_t *d, const char *json, size_t len) { (void)d; (void)json; (void)len; return false; }
int gd_dir_check_master(gd_dir_t *d, int *a, int *m) { (void)d; (void)a; (void)m; return -1; }
int gd_dir_check_selftest(gd_dir_t *d, const char *e0, const char *e1, const char *e2, bool r[3]) {
    (void)d; (void)e0; (void)e1; (void)e2; (void)r; return -1;
}
size_t gd_dir_queue_room(gd_dir_t *d) { (void)d; return 0; }
int gd_dir_check_speed(gd_dir_t *d, double *m) { (void)d; (void)m; return -1; }

static void write_passing_check(const char *config_dir) {
    char ndir[300], path[320];
    snprintf(ndir, sizeof(ndir), "%s/ghostdesk/node", config_dir);
    (void)mkdir(config_dir, 0700);
    char gdir[280];
    snprintf(gdir, sizeof(gdir), "%s/ghostdesk", config_dir);
    (void)mkdir(gdir, 0700);
    (void)mkdir(ndir, 0700);
    snprintf(path, sizeof(path), "%s/check.json", ndir);
    FILE *f = fopen(path, "w");
    assert(f);
    fprintf(f,
            "{\"at\":%lld,\"ip\":\"203.0.113.10\",\"wan\":true,\"tier\":\"full\",\"items\":["
            "{\"id\":\"disk\",\"ok\":true,\"value\":\"120 MB/s\"},"
            "{\"id\":\"memory\",\"ok\":true,\"value\":\"4096 MiB\"},"
            "{\"id\":\"metered\",\"ok\":true,\"value\":\"no\"},"
            "{\"id\":\"master\",\"ok\":true,\"value\":\"10/10, 20 ms\"},"
            "{\"id\":\"uplink\",\"ok\":true,\"value\":\"50.0 Mbit/s\"},"
            "{\"id\":\"program\",\"ok\":true,\"value\":\"ready, 4 CPUs\"},"
            "{\"id\":\"ports\",\"ok\":true,\"value\":\"3/3 open\"}]}",
            (long long)time(NULL) * 1000);
    assert(fclose(f) == 0);
}

typedef struct {
    const char *name;
    char config[256], id[33];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
    atomic_int puts, shown, done, kept;
    char seen[8][GD_NODE_JOB_LEN + 1];
} side_t;

static void job_id(char out[GD_NODE_JOB_LEN + 1], int i) { snprintf(out, GD_NODE_JOB_LEN + 1, "%08x%056x", i + 1, 0); }

/* ---- the services' view ---- */

static void on_devices(void *user) { gd_services_changed(atomic_load(&((side_t *)user)->services)); }

static bool receive(void *user, const char *from, const char *job, const uint8_t *data, size_t len) {
    side_t *s = user;
    (void)from;
    assert(len == 100000 && data[len - 1] == 'x');
    atomic_fetch_add(&s->puts, 1);
    int i = 0;
    while (i < atomic_load(&s->shown) && strcmp(s->seen[i], job) != 0) ++i;
    if (i == atomic_load(&s->shown)) {
        snprintf(s->seen[i], sizeof(s->seen[i]), "%s", job);
        atomic_fetch_add(&s->shown, 1);
    }
    return true;
}

static void on_kept(void *user, const char *job, const char *device) {
    (void)job, (void)device;
    atomic_fetch_add(&((side_t *)user)->kept, 1);
}

static void on_done(void *user, const char *job, const char *device) {
    (void)job, (void)device;
    atomic_fetch_add(&((side_t *)user)->done, 1);
}

static void start_side(side_t *s) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    write_passing_check(s->config);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    snprintf(s->id, sizeof(s->id), "%s", tr_nearby_id(s->n));
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services && gd_services_node(s->services));
    gd_node_hooks(gd_services_node(s->services), receive, on_kept, on_done, s);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
}

static void meet(const side_t *a, const side_t *b) {
    introduce(a->n, b->n);
    introduce(b->n, a->n);
}

static int node_act(side_t *s, const char *action, const char *json) {
    char err[320] = "";
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "node", action, body, &out, err, sizeof(err));
    tr_jb_free(&out);
    tr_json_free(body);
    return status;
}

/* "node" of the state; the caller frees the whole tree. */
static const tr_jv_t *node_state(side_t *s, tr_jv_t **root) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert((*root = tr_json_parse(json, strlen(json))));
    free(json);
    return tr_jv_get(tr_jv_get(*root, "services"), "node");
}

static int64_t number(side_t *s, const char *key) {
    tr_jv_t *root;
    int64_t v = tr_jv_i64(tr_jv_get(node_state(s, &root), key), -1);
    tr_json_free(root);
    return v;
}

static size_t logged(side_t *s, const char *ev, int job) {
    char id[GD_NODE_JOB_LEN + 1];
    job_id(id, job);
    id[8] = '\0';
    tr_jv_t *root;
    const tr_jv_t *log = tr_jv_get(node_state(s, &root), "log");
    size_t count = 0;
    for (size_t i = 0; i < tr_jv_len(log); ++i) {
        const tr_jv_t *e = tr_jv_at(log, i);
        count += strcmp(tr_jv_str(tr_jv_get(e, "ev"), ""), ev) == 0 &&
                 strcmp(tr_jv_str(tr_jv_get(e, "job"), ""), id) == 0;
    }
    tr_json_free(root);
    return count;
}

static void give(side_t *s, int job, const side_t *to) {
    static uint8_t data[100000];
    memset(data, 'x', sizeof(data));
    char id[GD_NODE_JOB_LEN + 1], ids[1][33];
    job_id(id, job);
    memcpy(ids[0], to->id, 33);
    assert(gd_node_give(gd_services_node(s->services), id, (const char (*)[33])ids, 1, time(NULL) + 3600, data,
                        sizeof(data)));
}

#include "test_node_raw.h"

/* ---- the tests ---- */

static side_t g_a, g_b, g_c, g_r;

static void fresh(side_t *s, const char *name, bool on) {
    memset(s, 0, sizeof(*s));
    s->name = name;
    start_side(s);
    if (on) assert(node_act(s, "set", "{\"on\":true}") == 200);
}

/* Given to A (a node), B and C get it as gives (D gets none), delivered once by B, dropped by A and C. */
static void test_passing_on(void) {
    side_t d;
    fresh(&g_a, "a", true);
    fresh(&g_b, "b", true);
    fresh(&g_c, "c", true);
    fresh(&d, "n4", true);
    fresh(&g_r, "r", false);
    give(&g_a, 0, &g_r);
    assert(number(&g_a, "jobs") == 1 && number(&g_a, "mine") == 1 && number(&g_a, "used") == 100000);
    meet(&g_a, &g_b);
    meet(&g_a, &g_c);
    WAIT(number(&g_b, "jobs") == 1 && number(&g_c, "jobs") == 1);
    WAIT(atomic_load(&g_a.kept) >= 1);
    meet(&g_a, &d);
    usleep(1200 * 1000); /* two node ticks: D must not receive a fourth copy */
    assert(number(&d, "jobs") == 0);
    meet(&g_b, &g_r);
    WAIT(number(&g_a, "jobs") == 0 && number(&g_b, "jobs") == 0 && number(&g_c, "jobs") == 0);
    assert(number(&d, "jobs") == 0);
    assert(atomic_load(&g_r.puts) == 1 && atomic_load(&g_r.shown) == 1);
    assert(logged(&g_b, "delivered", 0) == 1 && logged(&g_b, "done", 0) == 0);
    assert(logged(&g_a, "done", 0) == 1 && logged(&g_c, "done", 0) == 1);
    assert(atomic_load(&g_a.done) == 1);
    /* A node that is off learns of the others and gives them what it has. */
    assert(node_act(&g_a, "set", "{\"on\":false}") == 200);
    give(&g_a, 1, &g_c);
    WAIT(atomic_load(&g_c.puts) == 1);
    WAIT(atomic_load(&g_a.done) == 2);
    assert(number(&g_a, "jobs") == 0);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    stop_side(&d);
    stop_side(&g_r);
}

/* Two nodes that do not know each other see the receiver: two puts, shown once. */
static void test_two_nodes(void) {
    fresh(&g_a, "d", true);
    fresh(&g_b, "e", true);
    fresh(&g_r, "f", false);
    give(&g_a, 2, &g_r);
    give(&g_b, 2, &g_r);
    meet(&g_a, &g_r);
    meet(&g_b, &g_r);
    WAIT(atomic_load(&g_r.puts) == 2);
    assert(atomic_load(&g_r.shown) == 1);
    WAIT(number(&g_a, "jobs") == 0 && number(&g_b, "jobs") == 0);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_r);
}

static tr_nearby_channel_t *_Atomic g_get_ch;
static atomic_int g_get_seen;

static void get_open(void *u, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *a, const tr_jv_t *args) {
    (void)u, (void)a, (void)args;
    atomic_store(&g_get_ch, tr_nearby_channel_ref(c));
}

static void get_packet(void *u, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)u, (void)c, (void)kind, (void)data, (void)len;
    atomic_fetch_add(&g_get_seen, 1);
}

static void test_raw(void) {
    fresh(&g_a, "g", true);
    side_t x = {.name = "x"};
    char key[300];
    snprintf(key, sizeof(key), "%s/x-key", g_root);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = "x", .transfer = g_transfer};
    assert((x.n = tr_nearby_start(&cfg)));
    const tr_nearby_service_t service = {.name = "node", .judge = raw_judge, .on_open = raw_open,
                                         .on_packet = raw_packet, .on_close = raw_shut};
    assert(tr_nearby_service_add(x.n, &service));
    snprintf(x.id, sizeof(x.id), "%s", tr_nearby_id(x.n));
    meet(&g_a, &x);
    char id[17], err[96];
    assert(tr_nearby_channel_open(x.n, g_a.id, "node", "{\"v\":1,\"node\":false}", NULL, id, err, sizeof(err)));
    WAIT(atomic_load(&g_raw));
    char job[GD_NODE_JOB_LEN + 1], other[GD_NODE_JOB_LEN + 1];
    /* A job id that would leave the folder is refused. */
    snprintf(job, sizeof(job), "../../%058d", 0);
    raw_put(job, x.id, NULL);
    const char *receiver = "0123456789abcdef0123456789abcdef";
    job_id(job, 10);
    raw_put(job, receiver, "\"kept\"");
    assert(number(&g_a, "jobs") == 1);
    /* A raw `get` from a node is answered with nothing (no copies between nodes). */
    side_t y = {.name = "y"};
    char ykey[300], get_msg[128];
    snprintf(ykey, sizeof(ykey), "%s/y-key", g_root);
    tr_nearby_config_t ycfg = {.identity_path = ykey, .display_name = "y", .transfer = g_transfer};
    assert((y.n = tr_nearby_start(&ycfg)));
    const tr_nearby_service_t ysvc = {.name = "node", .judge = raw_judge, .on_open = get_open,
                                      .on_packet = get_packet, .on_close = raw_shut};
    assert(tr_nearby_service_add(y.n, &ysvc));
    meet(&g_a, &y);
    assert(tr_nearby_channel_open(y.n, g_a.id, "node", "{\"v\":1,\"node\":true}", NULL, id, err, sizeof(err)));
    WAIT(atomic_load(&g_get_ch));
    usleep(300 * 1000);
    int get_before = atomic_load(&g_get_seen);
    snprintf(get_msg, sizeof(get_msg), "{\"t\":\"get\",\"job\":\"%s\"}", job);
    assert(tr_nearby_channel_send(atomic_load(&g_get_ch), TR_NEARBY_PACKET_JSON, get_msg, strlen(get_msg), false));
    usleep(300 * 1000);
    assert(atomic_load(&g_get_seen) == get_before);
    tr_nearby_channel_unref(atomic_exchange(&g_get_ch, NULL));
    tr_nearby_stop(y.n);
    /* A forged done: by a receiver that did not sign it, and signed by one that is none. */
    gd_node_done_t d;
    assert(gd_node_done_make(&x.n->identity, job, time(NULL), &d) && gd_node_done_check(&d));
    raw_done(&d);
    snprintf(d.by, sizeof(d.by), "%s", receiver);
    assert(!gd_node_done_check(&d));
    raw_done(&d);
    /* One stranger: 20 jobs. */
    for (int i = 11; i < 30; ++i) {
        job_id(other, i);
        raw_put(other, receiver, "\"kept\"");
    }
    job_id(other, 30);
    raw_put(other, receiver, "\"limit\"");
    assert(number(&g_a, "jobs") == 20 && logged(&g_a, "refused", 30) == 1);
    /* Off: nothing for others. */
    assert(node_act(&g_a, "set", "{\"on\":false,\"limit\":50}") == 200);
    job_id(other, 31);
    raw_put(other, receiver, "\"off\"");
    assert(node_act(&g_a, "set", "{\"limit\":60}") == 400);
    assert(node_act(&g_a, "set", "{\"on\":true}") == 200);
    assert(node_act(&g_a, "clear", "{}") == 200);
    assert(number(&g_a, "jobs") == 0 && logged(&g_a, "expired", 10) == 1);
    /* The receiver's own done ends a job. */
    job_id(other, 32);
    raw_put(other, x.id, "\"kept\"");
    assert(gd_node_done_make(&x.n->identity, other, time(NULL), &d));
    raw_done(&d);
    WAIT(number(&g_a, "jobs") == 0);
    assert(logged(&g_a, "delivered", 32) == 1);
    raw_put(other, x.id, "\"done\""); /* and a put of it again is answered with that */
    tr_nearby_channel_unref(atomic_exchange(&g_raw, NULL));
    tr_nearby_stop(x.n);
    stop_side(&g_a);
}

static tr_jv_t *node_traffic_json(side_t *s) {
    char err[320] = ""; tr_jv_t *body = tr_json_parse("{}", 2); tr_jb_t out; tr_jb_init(&out, 1024);
    assert(gd_services_action(s->services, "node", "traffic", body, &out, err, sizeof(err)) == 200);
    char *json = tr_jb_take(&out, NULL); tr_jv_t *v = tr_json_parse(json, strlen(json));
    free(json); tr_json_free(body); return v;
}
static bool has_row(const tr_jv_t *tr, const char *kind, const char *st, const char *pname, const char *link) {
    const tr_jv_t *rows = tr_jv_get(tr, "rows");
    for (size_t i = 0; i < tr_jv_len(rows); ++i) {
        const tr_jv_t *r = tr_jv_at(rows, i);
        if (strcmp(tr_jv_str(tr_jv_get(r, "kind"), ""), kind) != 0) continue;
        if (strcmp(tr_jv_str(tr_jv_get(r, "status"), ""), st) != 0) continue;
        if (strcmp(tr_jv_str(tr_jv_get(tr_jv_get(r, "peer"), "name"), ""), pname) != 0) continue;
        if (strcmp(tr_jv_str(tr_jv_get(r, "link"), ""), link) != 0) continue;
        return true;
    }
    return false;
}
static void test_traffic(void) {
    fresh(&g_a, "ta", true); fresh(&g_b, "tb", false); meet(&g_a, &g_b);
    assert(node_act(&g_a, "set", "{\"on\":false}") == 200);
    tr_jv_t *tr = node_traffic_json(&g_a);
    assert(tr_jv_len(tr_jv_get(tr, "rows")) == 0 && tr_jv_i64(tr_jv_get(tr_jv_get(tr, "rate"), "in"), -1) == 0);
    tr_json_free(tr);
    assert(node_act(&g_a, "set", "{\"on\":true}") == 200);
    gd_node_t *nd = gd_services_node(g_a.services);
    pthread_mutex_lock(&nd->mu);
    gd_node_job_t j = {.till = time(NULL) + 3600, .at = gd_node_wall_ms(), .size = 1234, .to_count = 1, .rel = TR_NEARBY_STRANGER};
    job_id(j.job, 50); snprintf(j.from, sizeof(j.from), "%s", g_b.id); snprintf(j.giver, sizeof(j.giver), "%s", g_b.id);
    snprintf(j.to[0], sizeof(j.to[0]), "0123456789abcdef0123456789abcdef");
    assert(gd_node_store_put(nd->store, &j, (const uint8_t *)"data", (uint64_t)nd->limit << 20, gd_node_gone, nd) == GD_NODE_KEPT);
    gd_node_traffic_job(nd, "keep", g_b.id, j.to[0], "lan", "", 1234, 0, "waiting");
    gd_node_traffic_job(nd, "keep", g_b.id, j.to[0], "lan", "", 500, 0, "refused");
    gd_node_traffic_job(nd, "deliver", g_b.id, j.to[0], "lan", "", 0, 1234, "delivered");
    char kp[17], sj[512]; snprintf(kp, sizeof(kp), "%.16s", g_b.id);
    snprintf(sj, sizeof(sj), "{\"t\":\"stats\",\"allocations\":2,\"in\":2048,\"out\":1024,\"flows\":["
             "{\"id\":1,\"user\":\"%s\",\"client\":\"198.51.100.7:50000\",\"peer\":\"203.0.113.8:40000\",\"in\":1000,\"out\":500,\"age\":2,\"idle\":0},"
             "{\"id\":2,\"user\":\"deadbeef00112233\",\"client\":\"198.51.100.9:51000\",\"peer\":\"203.0.113.10:41000\",\"in\":1048,\"out\":524,\"age\":1,\"idle\":0}]}", kp);
    tr_jv_t *st = tr_json_parse(sj, strlen(sj)); gd_node_traffic_stats(nd, st); tr_json_free(st);
    pthread_mutex_unlock(&nd->mu);
    tr = node_traffic_json(&g_a);
    assert(has_row(tr, "keep", "waiting", "tb", "") && has_row(tr, "keep", "refused", "tb", ""));
    assert(has_row(tr, "deliver", "delivered", "tb", ""));
    assert(has_row(tr, "relay", "active", "tb", "198.51.100.7:50000") && has_row(tr, "relay", "active", "", "198.51.100.9:51000"));
    tr_json_free(tr);
    char lp[320], buf[65536]; snprintf(lp, sizeof(lp), "%s/ghostdesk/node/node.log", g_a.config);
    FILE *f = fopen(lp, "r"); size_t nr = f ? fread(buf, 1, sizeof(buf) - 1, f) : 0; if (f) fclose(f); buf[nr] = '\0';
    assert(!strstr(buf, "198.51.100.7") && !strstr(buf, "198.51.100.9") && !strstr(buf, "203.0.113.8"));
    tr_jb_t sjb; tr_jb_init(&sjb, 1024); gd_services_state(g_a.services, &sjb); char *sjson = tr_jb_take(&sjb, NULL);
    assert(!strstr(sjson, "198.51.100.7") && !strstr(sjson, "198.51.100.9") && !strstr(sjson, "203.0.113.8"));
    free(sjson); stop_side(&g_a); stop_side(&g_b);
}

static int g_gone;
static void gone(void *user, const gd_node_job_t *j, const char *why) {
    (void)user, (void)j, (void)why;
    g_gone++;
}

static gd_node_put_t put(gd_node_store_t *s, int i, int rel, const char *giver, size_t size, uint64_t limit) {
    static uint8_t data[GD_NODE_DATA_MAX];
    gd_node_job_t j = {.till = time(NULL) + 100, .at = (int64_t)time(NULL) * 1000 + i, .size = size, .to_count = 1,
                       .rel = rel};
    job_id(j.job, i);
    memcpy(j.to[0], "0123456789abcdef0123456789abcdef", 33);
    snprintf(j.giver, sizeof(j.giver), "%032x", giver[0]);
    return gd_node_store_put(s, &j, data, limit, gone, NULL);
}

static void test_store(void) {
    const char *dir = in_root("store");
    gd_node_store_t *s = gd_node_store_open(dir, time(NULL), gone, NULL);
    assert(s);
    assert(put(s, 1, TR_NEARBY_STRANGER, "s", 1000, 3000) == GD_NODE_KEPT);
    assert(put(s, 2, TR_NEARBY_FRIEND, "f", 1000, 3000) == GD_NODE_KEPT);
    assert(put(s, 3, TR_NEARBY_OWN, "o", 1000, 3000) == GD_NODE_KEPT);
    /* Full: the stranger's goes, the friend's stays, and no stranger takes its place. */
    assert(put(s, 4, TR_NEARBY_OWN, "o", 1000, 3000) == GD_NODE_KEPT && g_gone == 1);
    assert(put(s, 5, TR_NEARBY_STRANGER, "s", 1000, 3000) == GD_NODE_FULL && g_gone == 1);
    char job[GD_NODE_JOB_LEN + 1];
    job_id(job, 1);
    assert(!gd_node_store_find(s, job));
    job_id(job, 2);
    assert(gd_node_store_find(s, job));
    gd_node_job_t bad = {.to_count = 1, .size = 1, .till = time(NULL) + 100};
    snprintf(bad.job, sizeof(bad.job), "../%061d", 0);
    assert(gd_node_store_put(s, &bad, (const uint8_t *)"x", 3000, gone, NULL) == GD_NODE_BAD);
    gd_node_done_t d = {.seen = time(NULL)};
    job_id(d.job, 9);
    memcpy(d.by, "0123456789abcdef0123456789abcdef", 33);
    assert(gd_node_store_done_add(s, &d) && !gd_node_store_done_add(s, &d));
    gd_node_store_done_save(s);
    gd_node_store_close(s);
    s = gd_node_store_open(dir, time(NULL), gone, NULL);
    gd_node_job_t **list;
    gd_node_done_t *done;
    size_t len = 0;
    assert(gd_node_store_list(s, &list) == 3 && gd_node_store_used(s) == 3000);
    assert(gd_node_store_done_list(s, &done) == 1);
    uint8_t *data = gd_node_store_get(s, job, &len);
    assert(data && len == 1000);
    free(data);
    gd_node_store_close(s);
    g_gone = 0;
    s = gd_node_store_open(dir, time(NULL) + 1000, gone, NULL);
    assert(g_gone == 3 && gd_node_store_list(s, &list) == 0);
    gd_node_store_close(s);
    /* Own giver: 5 MiB total, then one byte more is GD_NODE_LIMIT. */
    const char *qdir = in_root("store-quota");
    gd_node_store_t *qs = gd_node_store_open(qdir, time(NULL), gone, NULL);
    assert(qs);
    uint64_t big = 50u * 1024 * 1024;
    for (int i = 0; i < 5; ++i) assert(put(qs, 100 + i, TR_NEARBY_OWN, "q", 1024 * 1024, big) == GD_NODE_KEPT);
    assert(put(qs, 105, TR_NEARBY_OWN, "q", 1, big) == GD_NODE_LIMIT);
    gd_node_store_close(qs);
    /* A file with till in 7 days is loaded with at / 1000 + 48 h. */
    const char *cdir = in_root("store-cap");
    int64_t now_s = time(NULL);
    gd_node_store_t *cs = gd_node_store_open(cdir, now_s, gone, NULL);
    assert(cs);
    gd_node_job_t far = {.till = now_s + 7 * 24 * 3600, .at = now_s * 1000, .size = 4, .to_count = 1,
                         .rel = TR_NEARBY_OWN};
    job_id(far.job, 200);
    memcpy(far.to[0], "0123456789abcdef0123456789abcdef", 33);
    snprintf(far.giver, sizeof(far.giver), "%032x", 'c');
    assert(gd_node_store_put(cs, &far, (const uint8_t *)"test", 10000, gone, NULL) == GD_NODE_KEPT);
    gd_node_store_close(cs);
    cs = gd_node_store_open(cdir, now_s, gone, NULL);
    gd_node_job_t *loaded = gd_node_store_find(cs, far.job);
    assert(loaded && loaded->till == now_s + GD_NODE_KEEP_S);
    gd_node_store_close(cs);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-node-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    test_store();
    test_passing_on();
    test_two_nodes();
    test_raw();
    test_traffic();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_node: ok");
    return 0;
}
