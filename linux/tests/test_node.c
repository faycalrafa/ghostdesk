/* The node (R7): engines on loopback, each with its services, and one raw peer that says what it
 * likes. */

#include "test_nearby_util.h"

#include "services/gd_node.h"
#include "services/gd_services.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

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

/* Given to A, on B and C after `have`, delivered once by B, dropped by A and C. */
static void test_passing_on(void) {
    fresh(&g_a, "a", true);
    fresh(&g_b, "b", true);
    fresh(&g_c, "c", true);
    fresh(&g_r, "r", false);
    give(&g_a, 0, &g_r);
    assert(number(&g_a, "jobs") == 1 && number(&g_a, "mine") == 1 && number(&g_a, "used") == 100000);
    meet(&g_a, &g_b);
    meet(&g_a, &g_c);
    WAIT(number(&g_b, "jobs") == 1 && number(&g_c, "jobs") == 1);
    WAIT(atomic_load(&g_a.kept) >= 1);
    meet(&g_b, &g_r);
    WAIT(number(&g_a, "jobs") == 0 && number(&g_b, "jobs") == 0 && number(&g_c, "jobs") == 0);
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

static int g_gone;
static void gone(void *user, const gd_node_job_t *j, const char *why) {
    (void)user, (void)j, (void)why;
    g_gone++;
}

static gd_node_put_t put(gd_node_store_t *s, int i, int rel, const char *giver, size_t size, uint64_t limit) {
    static uint8_t data[GD_NODE_DATA_MAX];
    gd_node_job_t j = {.till = time(NULL) + 100, .at = i, .size = size, .to_count = 1, .rel = rel};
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
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_node: ok");
    return 0;
}
