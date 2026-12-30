/* Chores behind the check and WAN node message handling (contracts R17, R18, R19). */

#include "test_nearby_util.h"

#include "net/gd_dir.h"
#include "net/gd_dir_check.h"
#include "net/gd_net.h"
#include "services/gd_node_internal.h"
#include "services/gd_services.h"

#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static pthread_mutex_t g_out_mu = PTHREAD_MUTEX_INITIALIZER;
static char *g_sent[64];
static size_t g_sent_n;
static gd_dir_msg_fn g_listen_fn;
static void *g_listen_user;
static atomic_int g_dir_status = GD_DIR_READY;
static int g_fake_dir;

static void clear_out(void) {
    pthread_mutex_lock(&g_out_mu);
    for (size_t i = 0; i < g_sent_n; ++i) free(g_sent[i]);
    g_sent_n = 0;
    pthread_mutex_unlock(&g_out_mu);
}

static size_t count_out(const char *needle) {
    size_t c = 0;
    pthread_mutex_lock(&g_out_mu);
    for (size_t i = 0; i < g_sent_n; ++i) {
        if (strstr(g_sent[i], needle)) ++c;
    }
    pthread_mutex_unlock(&g_out_mu);
    return c;
}

static bool has_out(const char *needle) { return count_out(needle) > 0; }

gd_net_t *gd_net_new(tr_nearby_t *n, tr_nearby_trust_t *t, void (*c)(void *), void *u) {
    (void)n; (void)t; (void)c; (void)u;
    return (gd_net_t *)&g_fake_dir;
}
void gd_net_free(gd_net_t *net) { (void)net; }
void gd_net_state(void *self, tr_jb_t *jb) { (void)self; (void)jb; }
int gd_net_action(void *self, const char *a, const tr_jv_t *b, tr_jb_t *o, char *e, size_t c) {
    (void)self; (void)a; (void)b; (void)o; (void)e; (void)c;
    return 404;
}
bool gd_net_on(gd_net_t *net) { (void)net; return true; }
bool gd_net_want(gd_net_t *net, const char *id) { (void)net; (void)id; return false; }
void gd_net_hooks(gd_net_t *net, gd_net_mail_fn m, gd_net_done_fn d, void *u) {
    (void)net; (void)m; (void)d; (void)u;
}
gd_dir_t *gd_net_dir(gd_net_t *net) { return net ? (gd_dir_t *)&g_fake_dir : NULL; }
bool gd_net_outside(gd_net_t *net, uint8_t ip[4], uint16_t *port) {
    (void)net; (void)ip; (void)port;
    return false;
}
bool gd_dir_masters_known(const gd_dir_t *d) { (void)d; return true; }
gd_dir_status_t gd_dir_status(gd_dir_t *d) { (void)d; return (gd_dir_status_t)atomic_load(&g_dir_status); }
bool gd_dir_listen(gd_dir_t *d, gd_dir_msg_fn fn, void *user) {
    (void)d;
    g_listen_fn = fn;
    g_listen_user = user;
    return true;
}
static atomic_int g_room = 31; /* what the connection still takes */
size_t gd_dir_queue_room(gd_dir_t *d) { (void)d; return (size_t)atomic_load(&g_room); }
bool gd_dir_send(gd_dir_t *d, const char *json, size_t len) {
    (void)d;
    pthread_mutex_lock(&g_out_mu);
    if (atomic_load(&g_room) > 0) atomic_fetch_sub(&g_room, 1);
    if (g_sent_n < 64) {
        g_sent[g_sent_n] = malloc(len + 1);
        assert(g_sent[g_sent_n]);
        memcpy(g_sent[g_sent_n], json, len);
        g_sent[g_sent_n][len] = '\0';
        ++g_sent_n;
    }
    pthread_mutex_unlock(&g_out_mu);
    return true;
}
int gd_dir_check_master(gd_dir_t *d, int *a, int *m) { (void)d; (void)a; (void)m; return -1; }
int gd_dir_check_selftest(gd_dir_t *d, const char *e0, const char *e1, const char *e2, bool r[3]) {
    (void)d; (void)e0; (void)e1; (void)e2; (void)r; return -1;
}
int gd_dir_check_speed(gd_dir_t *d, double *m) { (void)d; (void)m; return -1; }

typedef struct {
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_services_t *services;
} side_t;

static void start_side(side_t *s, const char *name) {
    memset(s, 0, sizeof(*s));
    snprintf(s->config, sizeof(s->config), "%s", in_root(name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = name, .transfer = g_transfer,
                              .trust = s->trust};
    assert((s->n = tr_nearby_start(&cfg)));
    assert((s->services = gd_services_new(s->n, s->trust)));
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(s->services);
    tr_nearby_trust_close(s->trust);
}

static int node_act(side_t *s, const char *action, const char *json, char *err, size_t cap) {
    err[0] = '\0';
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t out;
    tr_jb_init(&out, 64);
    int st = gd_services_action(s->services, "node", action, body, &out, err, cap);
    tr_jb_free(&out);
    tr_json_free(body);
    return st;
}

static void save_check(const char *config_dir, gd_check_tier_t tier, const char *fail_id, double mbit) {
    char gdir[300], ndir[320];
    snprintf(gdir, sizeof(gdir), "%s/ghostdesk", config_dir);
    snprintf(ndir, sizeof(ndir), "%s/node", gdir);
    (void)mkdir(gdir, 0700);
    (void)mkdir(ndir, 0700);
    gd_check_result_t r = {
        .at_ms = gd_node_wall_ms(),
        .ip = "203.0.113.10",
        .wan = true,
        .tier = tier,
        .mbit = mbit,
        .count = GD_CHECK_ITEMS,
        .items = {
            {.id = "disk", .ok = true, .value = "120 MB/s"},
            {.id = "memory", .ok = true, .value = "4096 MiB"},
            {.id = "metered", .ok = true, .value = "no"},
            {.id = "master", .ok = true, .value = "10/10, 20 ms"},
            {.id = "uplink", .ok = true, .value = "50.0 Mbit/s"},
            {.id = "program", .ok = true, .value = "ready, 4 CPUs"},
            {.id = "ports", .ok = true, .value = "3/3 open"},
        },
    };
    for (size_t i = 0; i < GD_CHECK_ITEMS; ++i) {
        if (fail_id && strcmp(r.items[i].id, fail_id) == 0) r.items[i].ok = false;
    }
    assert(gd_node_check_save(ndir, &r));
}

static void feed_wan(const char *json) {
    tr_jv_t *v = tr_json_parse(json, strlen(json));
    assert(v && g_listen_fn);
    g_listen_fn(g_listen_user, tr_jv_str(tr_jv_get(v, "type"), ""), v, json, strlen(json));
    tr_json_free(v);
}

static void b64_of(const uint8_t *src, size_t len, char *out) {
    int got = EVP_EncodeBlock((unsigned char *)out, src, (int)len);
    assert(got >= 0);
    out[got] = '\0';
}

static void test_gate_and_reasons(void) {
    side_t s;
    char err[256];
    start_side(&s, "nochk");
    assert(node_act(&s, "set", "{\"on\":true}", err, sizeof(err)) == 409);
    assert(strcmp(err, "Check this computer first.") == 0);
    assert(node_act(&s, "set", "{\"relay\":true}", err, sizeof(err)) == 409);
    assert(strcmp(err, "Check this computer first.") == 0);
    stop_side(&s);

    const struct { const char *id; bool relay; double mbit; gd_check_tier_t tier; const char *want; } cases[] = {
        {"disk", false, 50.0, GD_TIER_NONE, "This computer cannot keep messages: not enough free or fast storage."},
        {"memory", false, 50.0, GD_TIER_NONE, "This computer cannot keep messages: not enough free memory."},
        {"metered", false, 50.0, GD_TIER_NONE, "This computer cannot keep messages: the connection is metered."},
        {"master", false, 50.0, GD_TIER_NONE, "This computer cannot keep messages: no steady connection to a master."},
        {"uplink", false, 0.5, GD_TIER_NONE, "This computer cannot keep messages: the upload is too slow."},
        {"uplink", true, 4.0, GD_TIER_CACHE, "This computer cannot relay: the upload is too slow."},
        {"program", true, 50.0, GD_TIER_CACHE, "This computer cannot relay: the relay program is missing."},
        {"ports", true, 50.0, GD_TIER_CACHE, "This computer cannot relay: the router lets nothing in."},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char name[32];
        snprintf(name, sizeof(name), "r%zu", i);
        snprintf(s.config, sizeof(s.config), "%s", in_root(name));
        save_check(s.config, cases[i].tier, cases[i].id, cases[i].mbit);
        start_side(&s, name);
        const char *cmd = cases[i].relay ? "{\"relay\":true}" : "{\"on\":true}";
        assert(node_act(&s, "set", cmd, err, sizeof(err)) == 409);
        assert(strcmp(err, cases[i].want) == 0);
        stop_side(&s);
    }
}

static void test_unfit_and_state(void) {
    side_t s;
    char err[256];
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", in_root("unfit"));
    save_check(dir, GD_TIER_FULL, NULL, 50.0);
    start_side(&s, "unfit");
    assert(node_act(&s, "set", "{\"on\":true,\"relay\":true}", err, sizeof(err)) == 200);
    gd_node_t *n = gd_services_node(s.services);
    assert(n->on && n->relay);

    /* Simulate a failing re-check. */
    pthread_mutex_lock(&n->mu);
    n->check.tier = GD_TIER_NONE;
    n->check.items[0].ok = false; /* disk */
    n->check.at_ms = gd_node_wall_ms() + 1;
    gd_node_wan_apply_check(n);
    pthread_mutex_unlock(&n->mu);
    assert(!n->on && !n->relay);

    /* State includes chores, check, listed, and log includes unfit. */
    tr_jb_t jb;
    tr_jb_init(&jb, 2048);
    gd_services_state(s.services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert(json && strstr(json, "\"chores\"") && strstr(json, "\"check\"") && strstr(json, "\"listed\""));
    assert(strstr(json, "\"ev\":\"unfit\"") && strstr(json, "\"why\":\"disk\""));
    free(json);
    /* Turning off always works. */
    assert(node_act(&s, "set", "{\"on\":false,\"relay\":false}", err, sizeof(err)) == 200);
    /* Manual check rate-limit: first call starts or returns 200, second within 60s returns 429. */
    int st1 = node_act(&s, "check", "{}", err, sizeof(err));
    assert(st1 == 200);
    int st2 = node_act(&s, "check", "{}", err, sizeof(err));
    assert(st2 == 409 || st2 == 429);
    WAIT(!gd_node_check_running(n));
    assert(node_act(&s, "check", "{}", err, sizeof(err)) == 429);
    stop_side(&s);
}

static void test_wan_messages(void) {
    side_t s;
    char err[256];
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", in_root("wan"));
    save_check(dir, GD_TIER_FULL, NULL, 50.0);
    start_side(&s, "wan");
    assert(node_act(&s, "set", "{\"on\":true}", err, sizeof(err)) == 200);
    gd_node_wan_attach(gd_services_node(s.services));
    assert(g_listen_fn != NULL);
    clear_out();

    /* Probe -> probe_ok. */
    feed_wan("{\"type\":\"probe\",\"n\":7,\"from\":42}");
    assert(has_out("\"probe_ok\"") && has_out("\"n\":7") && has_out("\"from\":42"));

    /* Fetch unknown job -> gone:true. */
    char unk[65];
    snprintf(unk, sizeof(unk), "%064x", 0x99);
    char msg[256];
    snprintf(msg, sizeof(msg), "{\"type\":\"fetch\",\"job\":\"%s\",\"req\":3}", unk);
    feed_wan(msg);
    assert(has_out("\"gone\":true") && has_out("\"req\":3"));

    /* Store 5 MiB from one giver, then 1 byte more -> store_no limit. */
    const char *giver = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const char *to = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    int64_t till = (int64_t)time(NULL) + 3600;
    static uint8_t chunk[32768];
    static char b64[48000];
    memset(chunk, 0x42, sizeof(chunk));
    b64_of(chunk, sizeof(chunk), b64);
    for (int j = 0; j < 5; ++j) {
        char jid[65];
        snprintf(jid, sizeof(jid), "%08x%056x", j + 1, 0);
        snprintf(msg, sizeof(msg),
                 "{\"type\":\"store\",\"job\":\"%s\",\"to\":[\"%s\"],\"till\":%lld,\"size\":%u,\"giver\":\"%s\"}",
                 jid, to, (long long)till, 1024u * 1024u, giver);
        feed_wan(msg);
        for (int p = 0; p < 32; ++p) {
            char *part = malloc(strlen(b64) + 256);
            assert(part);
            snprintf(part, strlen(b64) + 256,
                     "{\"type\":\"store_part\",\"job\":\"%s\",\"n\":%d,\"data\":\"%s\"}", jid, p, b64);
            feed_wan(part);
            free(part);
        }
        snprintf(msg, sizeof(msg), "{\"type\":\"store_end\",\"job\":\"%s\"}", jid);
        feed_wan(msg);
    }
    assert(count_out("\"stored\"") == 5);
    /* One more byte from the same giver. */
    char jid6[65];
    snprintf(jid6, sizeof(jid6), "%08x%056x", 6, 0);
    snprintf(msg, sizeof(msg),
             "{\"type\":\"store\",\"job\":\"%s\",\"to\":[\"%s\"],\"till\":%lld,\"size\":1,\"giver\":\"%s\"}",
             jid6, to, (long long)till, giver);
    feed_wan(msg);
    feed_wan("{\"type\":\"store_part\",\"job\":\"0000000600000000000000000000000000000000000000000000000000000000\",\"n\":0,\"data\":\"YQ==\"}");
    snprintf(msg, sizeof(msg), "{\"type\":\"store_end\",\"job\":\"%s\"}", jid6);
    feed_wan(msg);
    assert(has_out("\"store_no\"") && has_out("\"limit\""));

    /* A job of 1 MiB goes out whole, in order, although the connection takes only a few parts at once. */
    clear_out();
    atomic_store(&g_room, 12);
    snprintf(msg, sizeof(msg), "{\"type\":\"fetch\",\"job\":\"%08x%056x\",\"req\":9}", 1, 0);
    feed_wan(msg);
    assert(count_out("\"fetched\"") == 4 && !has_out("\"last\":true"));
    for (int i = 0; i < 400 && !has_out("\"last\":true"); ++i) {
        atomic_store(&g_room, 12);
        usleep(20000);
    }
    atomic_store(&g_room, 31);
    assert(count_out("\"fetched\"") == 32 && count_out("\"last\":true") == 1);
    for (size_t p = 0, seen = 0; p < g_sent_n; ++p) {
        char want[24];
        snprintf(want, sizeof(want), "\"n\":%zu,", seen);
        if (strstr(g_sent[p], "\"fetched\"")) assert(strstr(g_sent[p], want)), ++seen;
    }

    /* Malformed messages are ignored safely. */
    clear_out();
    feed_wan("{\"type\":\"store\",\"job\":\"../bad\",\"to\":[\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"],\"till\":9999999999,\"size\":1,\"giver\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}");
    feed_wan("{\"type\":\"store_part\",\"job\":\"../bad\",\"n\":0,\"data\":\"YQ==\"}");
    feed_wan("{\"type\":\"store_end\",\"job\":\"../bad\"}");
    feed_wan("{\"type\":\"challenge\",\"id\":\"bad\"}");
    feed_wan("{\"type\":\"drop\",\"job\":\"../bad\"}");
    assert(count_out("\"stored\"") == 0);

    /* Registered sends holding with the 5 kept jobs. */
    atomic_store(&g_room, 31);
    feed_wan("{\"type\":\"registered\",\"node_id\":\"x\",\"state\":\"pending\"}");
    assert(has_out("\"holding\""));

    /* Cache challenge store then recall returns matching sha. */
    uint8_t blk[16] = "0123456789abcdef";
    char blk_b64[32];
    b64_of(blk, sizeof(blk), blk_b64);
    snprintf(msg, sizeof(msg), "{\"type\":\"challenge\",\"id\":\"0000000000000001\",\"store\":\"%s\"}", blk_b64);
    feed_wan(msg);
    feed_wan("{\"type\":\"challenge\",\"id\":\"0000000000000002\",\"recall\":\"0000000000000001\"}");
    assert(has_out("\"challenge_ok\"") && has_out("\"sha\""));

    /* Evicted clears listed. */
    feed_wan("{\"type\":\"evicted\",\"class\":\"cache\",\"reason\":\"score\",\"retry_after\":600}");
    gd_node_t *n = gd_services_node(s.services);
    WAIT(!gd_node_check_running(n));
    assert(!n->listed_cache);

    stop_side(&s);
}

static void test_month_and_usage(void) {
    side_t s;
    char err[256], dir[256], upath[320];
    snprintf(dir, sizeof(dir), "%s", in_root("month"));
    save_check(dir, GD_TIER_FULL, NULL, 50.0);
    start_side(&s, "month");
    gd_node_t *n = gd_services_node(s.services);
    assert(n->month_gb == 200 && n->month_bytes == 0);
    assert(node_act(&s, "set", "{\"monthGb\":100}", err, sizeof(err)) == 400);
    assert(node_act(&s, "set", "{\"monthGb\":500}", err, sizeof(err)) == 200);
    assert(n->month_gb == 500);
    pthread_mutex_lock(&n->mu);
    n->month_bytes = 987654321ULL;
    pthread_mutex_unlock(&n->mu);

    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s.services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert(json && strstr(json, "\"monthGb\":500") && strstr(json, "\"monthUsed\":987654321"));
    free(json);
    stop_side(&s);

    /* usage.json persisted on stop and reloaded on start. */
    snprintf(upath, sizeof(upath), "%s/ghostdesk/node/usage.json", dir);
    FILE *f = fopen(upath, "r");
    assert(f);
    char buf[256];
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[nr] = '\0';
    assert(strstr(buf, "\"v\":1") && strstr(buf, "\"bytes\":987654321"));

    start_side(&s, "month");
    n = gd_services_node(s.services);
    assert(n->month_gb == 500 && n->month_bytes == 987654321ULL);
    stop_side(&s);

    /* Old UTC month rolls usage back to 0. */
    f = fopen(upath, "w");
    assert(f);
    fputs("{\"v\":1,\"month\":\"2000-01\",\"bytes\":12345}", f);
    assert(fclose(f) == 0);
    start_side(&s, "month");
    n = gd_services_node(s.services);
    assert(n->month_bytes == 0);
    stop_side(&s);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-node-wan-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    test_gate_and_reasons();
    test_unfit_and_state();
    test_wan_messages();
    test_month_and_usage();
    clear_out();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_node_wan: ok");
    return 0;
}
