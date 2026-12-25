#include "host/tr_host_internal.h"
#include "host/tr_ota.h"
#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_menu.h"
#include "nearby/tr_nearby_notify.h"
#include "nearby/tr_nearby_wire.h"
#include "tr_json.h"
#include "tr_tailscale.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The host's part of nearby sharing, with everything around it replaced. */

static tr_nearby_config_t g_cfg;
static int g_looks, g_status;
static const atomic_bool *g_stop;
static char g_nearby; /* stands for the instance */
static char g_sent[8192];
static bool g_visible = true;
static const char *g_answered; /* what was done last to a pairing */
static char g_passkey[64];
static tr_nearby_notify_actions_t g_actions;
static int g_notified, g_pauses;

#define PEER "00000000000000000000000000000001"
#define OTHER "00000000000000000000000000000002"
#define SECRET "s3cret-pass"

tr_nearby_t *tr_nearby_start(const tr_nearby_config_t *cfg) {
    g_cfg = *cfg;
    return (tr_nearby_t *)(void *)&g_nearby;
}
void tr_nearby_stop(tr_nearby_t *n) { (void)n; }
void tr_nearby_looking(tr_nearby_t *n) { (void)n, g_looks++; }
size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap) {
    assert(n && cap >= 2);
    out[0] = (tr_nearby_device_t){.id = PEER, .name = "Mum", .type = "phone"};
    out[1] = (tr_nearby_device_t){.id = OTHER, .name = "Bob", .type = "desktop"};
    return 2;
}
bool tr_nearby_set_who(tr_nearby_t *n, tr_nearby_who_t who) {
    g_visible = who != TR_NEARBY_WHO_NOBODY;
    return n && tr_nearby_trust_set_who(g_cfg.trust, who);
}
const char *tr_nearby_passkey_problem(const char *passkey) { return strlen(passkey) < 6 ? "Too short." : NULL; }
bool tr_nearby_pair(tr_nearby_t *n, const char *id, const char *passkey, char out[17], char *err, size_t cap) {
    (void)n;
    snprintf(g_passkey, sizeof(g_passkey), "%s", passkey ? passkey : "");
    snprintf(out, 17, "00000000000000ee");
    bool ok = strcmp(id, PEER) == 0;
    if (!ok) snprintf(err, cap, "That device is no longer nearby.");
    return ok;
}
bool tr_nearby_pair_answer(tr_nearby_t *n, const char *id, bool match) {
    (void)n;
    g_answered = match ? "yes" : "no";
    return strcmp(id, "00000000000000ee") == 0;
}
bool tr_nearby_pair_cancel(tr_nearby_t *n, const char *id) {
    (void)n;
    g_answered = "cancelled";
    return strcmp(id, "00000000000000cc") == 0; /* has no number yet */
}
bool tr_nearby_pairing(tr_nearby_t *n, tr_nearby_pairing_t *out) {
    (void)n;
    *out = (tr_nearby_pairing_t){.id = "00000000000000ee", .peer_id = OTHER, .peer_name = "Bob", .peer_type = "desktop",
                                 .incoming = true, .state = TR_NEARBY_PAIR_COMPARE, .number = "012 345"};
    return g_answered != NULL;
}
size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap) { return (void)n, (void)out, (void)cap, 0; }
bool tr_nearby_visible(tr_nearby_t *n) { return (void)n, g_visible; }
const char *tr_nearby_id(const tr_nearby_t *n) { return (void)n, "0123456789abcdef0123456789abcdef"; }
const char *tr_nearby_name(const tr_nearby_t *n) { return (void)n, "here"; }
bool tr_nearby_answer(tr_nearby_t *n, const char *id, bool accept) { return (void)n, (void)id, accept; }
bool tr_nearby_cancel(tr_nearby_t *n, const char *id) { return (void)n, (void)id, true; }
bool tr_nearby_send(tr_nearby_t *n, const char *id, const char *const *paths, size_t count, char out[17], char *err, size_t cap) {
    return (void)n, (void)id, (void)paths, (void)count, (void)out, (void)err, (void)cap, false;
}

tr_nearby_notify_t *tr_nearby_notify_start(const char *d, const tr_nearby_notify_actions_t *actions) {
    return (void)d, g_actions = *actions, NULL;
}
void tr_nearby_notify_pairing(tr_nearby_notify_t *n, const tr_nearby_pairing_t *p) { (void)n, (void)p, g_notified++; }
void tr_nearby_notify_pause(tr_nearby_notify_t *n) { (void)n, g_pauses++; }
void tr_nearby_notify_stop(tr_nearby_notify_t *n) { (void)n; }
void tr_nearby_notify_change(tr_nearby_notify_t *n, const tr_nearby_transfer_t *t) { (void)n, (void)t; }
tr_nearby_menu_t *tr_nearby_menu_start(const char *self, const char *ota, uint16_t port) {
    return (void)self, (void)ota, (void)port, NULL;
}
void tr_nearby_menu_stop(tr_nearby_menu_t *m) { (void)m; }
void tr_nearby_menu_update(tr_nearby_menu_t *m, const tr_nearby_device_t *d, size_t count) { (void)m, (void)d, (void)count; }
void tr_transfer_resolve_user_dir(const char *env, const char *subdir, char *out, size_t cap) {
    (void)env, (void)subdir;
    snprintf(out, cap, "/nonexistent");
}
bool gd_ota_base_dir(char *out, size_t cap) { return (void)out, (void)cap, false; }
uint16_t tailhttp_port(const tailhttp_server_t *srv) { return (void)srv, 7442; }
int tailhttp_send_json(tailhttp_conn_t *conn, int status, const char *json, size_t len, const char *extra) {
    (void)conn, (void)extra;
    snprintf(g_sent, sizeof(g_sent), "%.*s", (int)len, json);
    return g_status = status;
}
int tailhttp_send_error(tailhttp_conn_t *conn, int status, const char *message, const char *extra, bool close_conn) {
    (void)conn, (void)extra, (void)close_conn;
    snprintf(g_sent, sizeof(g_sent), "%s", message);
    return g_status = status;
}

static void add(tr_ts_status_t *ts, const char *ip, const char *os, bool online) {
    tr_ts_peer_t *p = &ts->peers[ts->peer_count++];
    *p = (tr_ts_peer_t){.online = online};
    snprintf(p->ipv4, sizeof(p->ipv4), "%s", ip);
    snprintf(p->os, sizeof(p->os), "%s", os);
}

int tr_tailscale_query_cancellable(tr_ts_status_t *out, uint16_t port, const atomic_bool *stop) {
    (void)port;
    g_stop = stop;
    memset(out, 0, sizeof(*out));
    snprintf(out->ipv4, sizeof(out->ipv4), "100.64.0.1");
    add(out, "100.64.0.2", "linux", true);
    add(out, "100.64.0.3", "android", true);
    add(out, "100.64.0.4", "linux", false);
    add(out, "100.64.0.5", "windows", true);
    add(out, "", "linux", true);
    return 0;
}

static int get(tr_host_t *host, const char *query) {
    tailhttp_req_t *req = calloc(1, sizeof(*req));
    assert(req);
    snprintf(req->method, sizeof(req->method), "GET");
    snprintf(req->path, sizeof(req->path), "/api/nearby");
    snprintf(req->query, sizeof(req->query), "%s", query);
    g_status = 0;
    tr_host_handle_nearby(host, NULL, req, true);
    free(req);
    return g_status;
}

/* The body must not be left behind when it may hold a passkey. */
static int post_as(tr_host_t *host, const char *action, const char *json, bool allowed) {
    tailhttp_req_t *req = calloc(1, sizeof(*req));
    assert(req);
    snprintf(req->method, sizeof(req->method), "POST");
    snprintf(req->path, sizeof(req->path), "/api/nearby/%s", action);
    req->body = strdup(json);
    req->body_len = strlen(json);
    g_status = 0;
    tr_host_handle_nearby(host, NULL, req, allowed);
    if (allowed) for (size_t i = 0; i < req->body_len; ++i) assert(req->body[i] == '\0');
    assert(!strstr(g_sent, SECRET));
    free(req->body);
    free(req);
    return g_status;
}
static int post(tr_host_t *host, const char *action, const char *json) { return post_as(host, action, json, true); }

static bool listed(tr_host_t *host, const char *text) {
    assert(get(host, "follow=1") == 200);
    return strstr(g_sent, text) != NULL;
}

static void test_pairing(tr_host_t *host) {
    static const char *const actions[] = {"pair", "pair-answer", "unpair", "who", "passkey"};
    for (size_t i = 0; i < 5; ++i) {
        assert(post_as(host, actions[i], "{\"passkey\":null,\"who\":\"nobody\"}", false) == 403);
        if (i < 4) assert(post(host, actions[i], "no JSON " SECRET) >= 400);
    }
    assert(listed(host, "\"who\":\"everyone\",\"passkey\":false,\"pairedDevices\":[],\"pairing\":null"));

    assert(post(host, "pair", "{\"id\":\"" PEER "\"}") == 200 && !g_passkey[0]);
    assert(strcmp(g_sent, "{\"pairing\":\"00000000000000ee\"}") == 0);
    assert(post(host, "pair", "{\"id\":\"" PEER "\",\"passkey\":\"" SECRET "\"}") == 200 && strcmp(g_passkey, SECRET) == 0);
    assert(post(host, "pair", "{\"id\":\"" OTHER "\"}") == 404);
    assert(post(host, "pair", "{\"id\":\"" PEER "\",\"passkey\":5}") == 400);
    assert(post(host, "pair", "{\"id\":\"" PEER "\",\"passkey\":\"" SECRET "\\u0000x\"}") == 400);

    assert(post(host, "pair-answer", "{\"pairing\":\"00000000000000ee\"}") == 400 && !g_answered);
    assert(post(host, "pair-answer", "{\"pairing\":\"00000000000000ee\",\"accept\":true}") == 200);
    assert(strcmp(g_answered, "yes") == 0);
    assert(post(host, "pair-answer", "{\"pairing\":\"00000000000000cc\",\"accept\":true}") == 404);
    assert(post(host, "pair-answer", "{\"pairing\":\"00000000000000cc\",\"accept\":false}") == 200);
    assert(strcmp(g_answered, "cancelled") == 0);
    assert(listed(host, "\"pairing\":{\"id\":\"00000000000000ee\",\"peerId\":\"" OTHER "\",\"code\":\"0000-0000-0000-0000\","
                        "\"name\":\"Bob\",\"type\":\"desktop\",\"incoming\":true,\"state\":\"compare\",\"number\":\"012 345\",\"reason\":\"\"}"));

    tr_nearby_paired_t d = {.id = PEER, .name = "Mum", .type = "phone", .since = 7};
    assert(tr_nearby_trust_add(g_cfg.trust, &d));
    assert(listed(host, "\"pairedDevices\":[{\"id\":\"" PEER "\"") && strstr(g_sent, "\"since\":7}]"));
    assert(strstr(g_sent, "\"name\":\"Mum\",\"type\":\"phone\",\"code\":\"0000-0000-0000-0000\",\"via\":\"lan\",\"paired\":true}"));
    assert(strstr(g_sent, "\"paired\":false}"));
    assert(post(host, "unpair", "{\"id\":\"" PEER "\"}") == 200 && listed(host, "\"pairedDevices\":[]"));
    assert(post(host, "unpair", "{\"id\":\"" PEER "\"}") == 404);
    assert(tr_nearby_trust_add(g_cfg.trust, &d));
    assert(!g_actions.unpair(g_actions.user, PEER)); /* no passkey is set */
    assert(listed(host, "\"pairedDevices\":[]"));
    g_actions.pair_answer(g_actions.user, "00000000000000ee", true);
    assert(strcmp(g_answered, "yes") == 0);
    tr_nearby_pairing_t p = {.state = TR_NEARBY_PAIR_PAIRED};
    g_cfg.on_pairing(g_cfg.user, &p);
    assert(g_notified == 1);

    assert(post(host, "passkey", "{}") == 400 && post(host, "passkey", "{\"passkey\":\"abc\"}") == 400);
    assert(post(host, "passkey", "{\"passkey\":\"123456\"}") == 400 && strcmp(g_sent, "This passkey is too easy to guess.") == 0);
    assert(post(host, "pair", "{\"id\":\"" PEER "\",\"passkey\":\"123456\"}") == 200); /* somebody may have it already */
    assert(post(host, "passkey", "{\"passkey\":\"" SECRET "\"}") == 200 && listed(host, "\"passkey\":true"));
    assert(tr_nearby_trust_add(g_cfg.trust, &d) && g_actions.unpair(g_actions.user, PEER));
    assert(!g_actions.unpair(g_actions.user, PEER)); /* gone already */
    g_cfg.on_passkey_pause(g_cfg.user);
    assert(g_pauses == 1);
    assert(post(host, "passkey", "{\"passkey\":null}") == 200 && listed(host, "\"passkey\":false"));

    /* The old switch goes on working, and never opens a device to more people by accident. */
    assert(post(host, "who", "{\"who\":\"all\"}") == 400);
    assert(post(host, "who", "{\"who\":\"paired\"}") == 200 && listed(host, "\"who\":\"paired\""));
    tailhttp_req_t *req = calloc(1, sizeof(*req));
    assert(req);
    snprintf(req->method, sizeof(req->method), "POST");
    snprintf(req->path, sizeof(req->path), "/api/nearby/visible");
    static char on[] = "{\"visible\":true}", off[] = "{\"visible\":false}";
    const struct { char *json; const char *who; } steps[] = {
        {on, "\"who\":\"paired\""}, {off, "\"who\":\"nobody\""}, {on, "\"who\":\"everyone\""}};
    for (size_t i = 0; i < 3; ++i) {
        req->body = steps[i].json;
        req->body_len = strlen(steps[i].json);
        tr_host_handle_nearby(host, NULL, req, true);
        assert(g_status == 200 && listed(host, steps[i].who));
    }
    free(req);
    assert(post(host, "nothing", "") == 404);
}

int main(void) {
    char dir[] = "/tmp/tr-host-nearby-XXXXXX", cmd[64];
    assert(mkdtemp(dir) && setenv("XDG_CONFIG_HOME", dir, 1) == 0);
    snprintf(cmd, sizeof(cmd), "%s/ghostdesk", dir);
    assert(mkdir(cmd, 0700) == 0);
    tr_host_t *host = calloc(1, sizeof(*host));
    assert(host && pthread_mutex_init(&host->mu, NULL) == 0);
    tr_host_nearby_start(host);

    /* Following a transfer must not make this computer ask every device again and again. */
    assert(get(host, "follow=1") == 200 && g_looks == 0);
    assert(get(host, "") == 200 && g_looks == 1);

    /* Whom to ask, and that the question can be given up */
    static atomic_bool stop;
    tr_nearby_tailnet_t net = {0};
    assert(g_cfg.tailnet(g_cfg.user, &net, &stop) && g_stop == &stop);
    assert(net.own == inet_addr("100.64.0.1") && net.count == 2);
    assert(net.peers[0].addr == inet_addr("100.64.0.2") && !net.peers[0].is_phone);
    assert(net.peers[1].addr == inet_addr("100.64.0.3") && net.peers[1].is_phone);

    test_pairing(host);
    tr_host_nearby_stop(host);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    assert(system(cmd) == 0);
    pthread_mutex_destroy(&host->mu);
    free(host);
    puts("test_host_nearby: ok");
    return 0;
}
