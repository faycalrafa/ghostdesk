#include "host/tr_host_internal.h"
#include "host/tr_host_nearby_internal.h"
#include "host/tr_host_still.h"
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
static const char *g_answered; /* what was done last to a request to control */
static char g_revoked[64];    /* who was revoked last: a device id, or "all" */
static int g_grants;
static tr_nearby_notify_actions_t g_actions;
static int g_notified, g_pauses, g_access_notified;
static size_t g_waiting, g_prompts_notified; /* requests of services for the owner */
static int g_prompts_calls;

#define PEER "00000000000000000000000000000001"
#define OTHER "00000000000000000000000000000002"
#define SECRET "s3cret-pass"
#define ACCESS "00000000000000ee"

tr_nearby_t *tr_nearby_start(const tr_nearby_config_t *cfg) {
    g_cfg = *cfg;
    return (tr_nearby_t *)(void *)&g_nearby;
}
void tr_nearby_stop(tr_nearby_t *n) { (void)n; }
void tr_nearby_looking(tr_nearby_t *n) { (void)n, g_looks++; }
void tr_nearby_scan_now(tr_nearby_t *n) { (void)n; }
void tr_nearby_search_json(tr_nearby_t *n, tr_jb_t *jb) { (void)n, (void)jb; }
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
bool tr_nearby_pair_account(tr_nearby_t *n, const char *id, char out[17], char *err, size_t cap) {
    (void)n;
    snprintf(out, 17, ACCESS);
    bool ok = strcmp(id, PEER) == 0;
    if (!ok) snprintf(err, cap, "That device is no longer nearby.");
    return ok;
}
bool tr_nearby_set_account(tr_nearby_t *n, const tr_nearby_account_t *account) {
    (void)n;
    return tr_nearby_trust_set_account(g_cfg.trust, account);
}
bool tr_nearby_unpair(tr_nearby_t *n, const char *id) {
    (void)n;
    if (!tr_nearby_trust_block(g_cfg.trust, id)) return false;
    g_cfg.on_unpaired(g_cfg.user, id, TR_NEARBY_PARTED_HERE);
    return true;
}
bool tr_nearby_connect(tr_nearby_t *n, const char *id, char out[17], char *err, size_t cap) {
    (void)n;
    snprintf(out, 17, ACCESS);
    bool ok = strcmp(id, OTHER) == 0;
    if (!ok) snprintf(err, cap, "Only a computer can be controlled.");
    return ok;
}
bool tr_nearby_access_answer(tr_nearby_t *n, const char *id, bool accept) {
    (void)n;
    g_answered = accept ? "yes" : "no";
    return strcmp(id, ACCESS) == 0;
}
bool tr_nearby_access_cancel(tr_nearby_t *n, const char *id) {
    (void)n;
    g_answered = "cancelled";
    return strcmp(id, ACCESS) == 0;
}
size_t tr_nearby_accesses(tr_nearby_t *n, tr_nearby_access_t *out, size_t cap) {
    (void)n, (void)cap;
    if (!g_answered) return 0;
    out[0] = (tr_nearby_access_t){.id = ACCESS, .peer_id = OTHER, .name = "Bob", .user = "karim", .type = "desktop",
                                  .incoming = true, .state = TR_NEARBY_ACCESS_WAITING};
    return 1;
}
bool tr_nearby_device_at(tr_nearby_t *n, const char *ip, char out[33]) {
    (void)n;
    snprintf(out, 33, "%s", PEER);
    return strcmp(ip, "192.168.1.9") == 0;
}
bool tr_nearby_access_url_ok(const char *url) { return strstr(url, ".ts.net") != NULL; }
bool tr_nearby_pairing(tr_nearby_t *n, tr_nearby_pairing_t *out) {
    (void)n;
    *out = (tr_nearby_pairing_t){.id = ACCESS, .peer_id = OTHER, .peer_name = "Bob", .peer_type = "desktop",
                                 .incoming = true, .state = TR_NEARBY_PAIR_PAIRED};
    return g_notified > 0;
}
bool tr_host_access_grant(tr_host_t *host, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out) {
    (void)host, (void)ask;
    g_grants++;
    *out = (tr_nearby_access_grant_t){.port = 17581, .url = "https://here.example"};
    return true;
}
void tr_host_access_revoke(tr_host_t *host, const char *device_id) {
    (void)host;
    snprintf(g_revoked, sizeof(g_revoked), "%s", device_id ? device_id : "all");
}
void tr_nearby_notify_access(tr_nearby_notify_t *n, const tr_nearby_access_t *a) { (void)n, (void)a, g_access_notified++; }
size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap) { return (void)n, (void)out, (void)cap, 0; }
bool tr_nearby_visible(tr_nearby_t *n) { return (void)n, g_visible; }
const char *tr_nearby_id(const tr_nearby_t *n) { return (void)n, "0123456789abcdef0123456789abcdef"; }
const char *tr_nearby_name(const tr_nearby_t *n) { return (void)n, "here"; }
bool tr_nearby_answer(tr_nearby_t *n, const char *id, bool accept) { return (void)n, (void)id, accept; }
bool tr_nearby_cancel(tr_nearby_t *n, const char *id) { return (void)n, (void)id, true; }
bool tr_nearby_pause(tr_nearby_t *n, const char *id) { return (void)n, (void)id, true; }
bool tr_nearby_resume(tr_nearby_t *n, const char *id) { return (void)n, (void)id, true; }
bool tr_nearby_send(tr_nearby_t *n, const char *id, const char *const *paths, size_t count, char out[17], char *err, size_t cap) {
    return (void)n, (void)id, (void)paths, (void)count, (void)out, (void)err, (void)cap, false;
}

size_t tr_nearby_prompts(tr_nearby_t *n, tr_nearby_prompt_t *out, size_t cap) {
    (void)n, (void)cap;
    if (g_waiting) out[0] = (tr_nearby_prompt_t){.id = ACCESS, .service = "chat", .peer_id = OTHER, .name = "Bob"};
    return g_waiting;
}
bool tr_nearby_prompt_answer(tr_nearby_t *n, const char *id, bool accept) {
    (void)n;
    g_answered = accept ? "yes" : "no";
    return strcmp(id, ACCESS) == 0;
}
void tr_nearby_notify_prompts(tr_nearby_notify_t *n, const tr_nearby_prompt_t *list, size_t count) {
    (void)n;
    assert(!count || strcmp(list[0].id, ACCESS) == 0);
    g_prompts_notified = count;
    g_prompts_calls++;
}
tr_nearby_friends_t *tr_nearby_friends_of(tr_nearby_t *n) { return (void)n, NULL; }
size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]) {
    return (void)f, (void)out, 0;
}
bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *id, tr_nearby_friend_t *out) {
    return (void)f, (void)id, (void)out, false;
}
bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *id, bool remote) {
    return (void)f, (void)id, (void)remote, false;
}
bool tr_nearby_friend_ask(tr_nearby_t *n, const char *id, char out[17], char *err, size_t cap) {
    return (void)n, (void)id, (void)out, (void)err, (void)cap, false;
}
bool tr_nearby_friend_end(tr_nearby_t *n, const char *id) { return (void)n, (void)id, false; }
void tr_nearby_friends_list_free(tr_nearby_friend_t *list, size_t count) { (void)list, (void)count; }
size_t tr_nearby_friends_requests(tr_nearby_friends_t *f, tr_nearby_friend_list_t of,
                                  tr_nearby_friend_t out[TR_NEARBY_REQUESTS_MAX]) {
    return (void)f, (void)of, (void)out, 0;
}
bool tr_nearby_friends_request_find(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key,
                                    tr_nearby_friend_t *out) {
    return of == TR_NEARBY_FRIENDS && tr_nearby_friends_find(f, key, out);
}
void tr_nearby_friends_on_change(tr_nearby_friends_t *f, void (*fn)(void *user), void *user) { (void)f, (void)fn, (void)user; }
void tr_nearby_friends_flush(tr_nearby_t *n) { (void)n; }
bool tr_nearby_friend_accept(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
bool tr_nearby_friend_refuse(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
bool tr_nearby_friend_cancel(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
bool tr_host_is_local_request(const tr_host_t *host, const tailhttp_req_t *req, bool is_direct_req) {
    return (void)host, (void)req, (void)is_direct_req, false;
}
const char *tr_host_still(tr_host_t *host, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height) {
    (void)host, (void)png, (void)len, (void)width, (void)height;
    return "unavailable"; /* no screen is read here */
}
bool tr_host_generate_random_hex(char *out, size_t nbytes) { return (void)out, (void)nbytes, false; }
uint64_t tr_host_now_ms(void) { return 1000; }
int tailhttp_send_bytes(tailhttp_conn_t *conn, int status, const char *type, const void *data, size_t len,
                        const char *extra) {
    return (void)conn, (void)type, (void)data, (void)len, (void)extra, status;
}
int tailhttp_serve_static(tailhttp_conn_t *conn, const char *dir, const char *path) {
    return (void)conn, (void)dir, (void)path, 0;
}
const char *tailhttp_header(const tailhttp_req_t *req, const char *name) { return (void)req, (void)name, NULL; }
bool tailhttp_cookie(const tailhttp_req_t *req, const char *name, char *out, size_t cap) {
    return (void)req, (void)name, (void)out, (void)cap, false;
}
bool tailhttp_query_param(const tailhttp_req_t *req, const char *key, char *out, size_t cap) {
    return (void)req, (void)key, (void)out, (void)cap, false;
}
bool tailhttp_const_time_eq(const char *a, const char *b) { return strcmp(a, b) == 0; }

/* A request of a service reaches the hub and the notifications, which may answer it. */
static void test_prompts(tr_host_t *host) {
    struct tr_host_nearby *h = host->nearby;
    assert(h->services && host->hub && g_cfg.on_prompts);
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    g_waiting = 1;
    g_cfg.on_prompts(g_cfg.user);
    assert(g_prompts_calls == 1 && g_prompts_notified == 1);
    gd_services_state(h->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert(json && strstr(json, "\"version\":") && strstr(json, "\"prompts\":[{\"id\":\"" ACCESS "\""));
    free(json);
    g_actions.prompt_answer(g_actions.user, ACCESS, true);
    assert(strcmp(g_answered, "yes") == 0);
    g_waiting = 0;
    g_cfg.on_prompts(g_cfg.user);
    assert(g_prompts_calls == 2 && g_prompts_notified == 0);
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

static void test_account(tr_host_t *host) {
    static const char *const actions[] = {"pair", "unpair", "who", "account", "connect", "access-answer",
                                          "access-cancel"};
    for (size_t i = 0; i < 7; ++i) {
        assert(post_as(host, actions[i], "{\"user\":null,\"who\":\"nobody\"}", false) == 403);
        assert(post(host, actions[i], "no JSON " SECRET) >= 400 || i == 6);
    }
    g_answered = NULL; /* the last one asked to cancel nothing */
    assert(post(host, "pair-answer", "") == 404 && post(host, "passkey", "") == 404);
    assert(listed(host, "\"account\":null,\"suggestedUser\":\"") && strstr(g_sent, "\"setupDone\":false,\"access\":[]"));
    assert(strstr(g_sent, "\"who\":\"everyone\",\"pairedDevices\":[],\"pairing\":null"));
    assert(!strstr(g_sent, "\"passkey\""));

    assert(post(host, "account", "{\"later\":true}") == 200 && listed(host, "\"setupDone\":true"));
    assert(post(host, "account", "{}") == 400 && post(host, "account", "{\"user\":\"karim\"}") == 400);
    assert(post(host, "account", "{\"user\":\"karim\",\"passkey\":5}") == 400);
    assert(post(host, "account", "{\"user\":\"karim\",\"passkey\":\"" SECRET "\\u0000x\"}") == 400);
    assert(post(host, "account", "{\"user\":\"k\",\"passkey\":\"" SECRET "\"}") == 400);
    assert(post(host, "account", "{\"user\":\"karim\",\"passkey\":\"short\"}") == 400 &&
           strcmp(g_sent, "A passkey needs 8 to 64 characters.") == 0);
    assert(!g_revoked[0] && listed(host, "\"account\":null"));
    assert(post(host, "account", "{\"user\":\" Karim \",\"passkey\":\"" SECRET "\"}") == 200);
    assert(strcmp(g_revoked, "all") == 0);
    assert(listed(host, "\"account\":{\"user\":\"Karim\"},\"suggestedUser\":\"Karim\""));

    assert(post(host, "pair", "{\"id\":\"" PEER "\"}") == 200);
    assert(strcmp(g_sent, "{\"pairing\":\"" ACCESS "\"}") == 0);
    assert(post(host, "pair", "{\"id\":\"" OTHER "\"}") == 404);
    assert(post(host, "connect", "{\"id\":\"" OTHER "\"}") == 200 && strcmp(g_sent, "{\"access\":\"" ACCESS "\"}") == 0);
    assert(post(host, "connect", "{\"id\":\"" PEER "\"}") == 400);
    assert(post(host, "access-answer", "{\"access\":\"" ACCESS "\"}") == 400 && !g_answered);
    assert(post(host, "access-answer", "{\"access\":\"" ACCESS "\",\"accept\":true}") == 200);
    assert(post(host, "access-answer", "{\"access\":\"x\",\"accept\":false}") == 404);
    assert(post(host, "access-cancel", "{\"access\":\"" ACCESS "\"}") == 200);
    assert(post(host, "access-cancel", "{}") == 404);
    assert(listed(host, "\"access\":[{\"id\":\"" ACCESS "\",\"peerId\":\"" OTHER "\"") &&
           strstr(g_sent, "\"user\":\"karim\",\"type\":\"desktop\",\"incoming\":true,\"state\":\"waiting\""));

    /* Removing is for good, ends what the device was let do, and "Pair again" undoes it. */
    tr_nearby_paired_t d = {.id = PEER, .name = "Mum", .type = "phone", .user = "Karim", .since = 7};
    assert(tr_nearby_trust_add(g_cfg.trust, &d));
    assert(listed(host, "\"pairedDevices\":[{\"id\":\"" PEER "\"") && strstr(g_sent, "\"since\":7}]"));
    assert(strstr(g_sent, "\"paired\":true,\"user\":\"\",\"address\":\"\",\"tailnetAddress\":\"\",\"mismatch\":false,"
                          "\"removed\":false}"));
    g_revoked[0] = '\0';
    assert(post(host, "unpair", "{\"id\":\"" PEER "\"}") == 200 && listed(host, "\"pairedDevices\":[]"));
    assert(strcmp(g_revoked, PEER) == 0 && tr_nearby_trust_removed(g_cfg.trust, PEER));
    assert(post(host, "unpair", "{\"id\":\"" PEER "\"}") == 404);
    assert(post(host, "pair", "{\"id\":\"" PEER "\"}") == 200 && !tr_nearby_trust_removed(g_cfg.trust, PEER));
    assert(tr_nearby_trust_add(g_cfg.trust, &d) && g_actions.unpair(g_actions.user, PEER));
    assert(!g_actions.stranger(g_actions.user, PEER, "other"));
    assert(g_actions.stranger(g_actions.user, OTHER, "karim"));

    g_actions.access_answer(g_actions.user, ACCESS, false);
    assert(strcmp(g_answered, "no") == 0);
    tr_nearby_pairing_t p = {.state = TR_NEARBY_PAIR_PAIRED};
    g_cfg.on_pairing(g_cfg.user, &p);
    assert(g_notified == 1);
    tr_nearby_access_t a = {.incoming = true};
    g_cfg.on_access(g_cfg.user, &a);
    assert(g_access_notified == 1);
    g_cfg.on_passkey_pause(g_cfg.user);
    assert(g_pauses == 1);
    /* An address that the other side would refuse is left out, not the whole permission. */
    tr_nearby_access_ask_t ask = {0};
    tr_nearby_access_grant_t grant;
    assert(g_cfg.grant(g_cfg.user, &ask, &grant) && g_grants == 1 && grant.port == 17581 && !grant.url[0]);
    char at[33];
    tr_host_nearby_device_at(host->nearby, "192.168.1.9", at);
    assert(strcmp(at, PEER) == 0);
    tr_host_nearby_device_at(host->nearby, "192.168.1.8", at);
    assert(!at[0]);
    tr_host_nearby_device_at(NULL, "192.168.1.9", at);
    assert(!at[0]);

    assert(post(host, "account", "{\"user\":null}") == 200 && listed(host, "\"account\":null"));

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

    test_account(host);
    test_prompts(host);
    tr_host_nearby_stop(host);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    assert(system(cmd) == 0);
    pthread_mutex_destroy(&host->mu);
    free(host);
    puts("test_host_nearby: ok");
    return 0;
}
