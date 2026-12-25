#include "host/tr_host_internal.h"
#include "host/tr_ota.h"
#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_menu.h"
#include "nearby/tr_nearby_notify.h"
#include "nearby/tr_nearby_wire.h"
#include "tr_tailscale.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The host's part of nearby sharing, with everything around it replaced. */

static tr_nearby_config_t g_cfg;
static int g_looks, g_status;
static const atomic_bool *g_stop;
static char g_nearby; /* stands for the instance */

tr_nearby_t *tr_nearby_start(const tr_nearby_config_t *cfg) {
    g_cfg = *cfg;
    return (tr_nearby_t *)(void *)&g_nearby;
}
void tr_nearby_stop(tr_nearby_t *n) { (void)n; }
void tr_nearby_looking(tr_nearby_t *n) { (void)n, g_looks++; }
size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap) { return (void)n, (void)out, (void)cap, 0; }
size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap) { return (void)n, (void)out, (void)cap, 0; }
bool tr_nearby_visible(tr_nearby_t *n) { return (void)n, true; }
void tr_nearby_set_visible(tr_nearby_t *n, bool visible) { (void)n, (void)visible; }
const char *tr_nearby_id(const tr_nearby_t *n) { return (void)n, "0123456789abcdef0123456789abcdef"; }
const char *tr_nearby_name(const tr_nearby_t *n) { return (void)n, "here"; }
bool tr_nearby_answer(tr_nearby_t *n, const char *id, bool accept) { return (void)n, (void)id, accept; }
bool tr_nearby_cancel(tr_nearby_t *n, const char *id) { return (void)n, (void)id, true; }
bool tr_nearby_send(tr_nearby_t *n, const char *id, const char *const *paths, size_t count, char out[17], char *err, size_t cap) {
    return (void)n, (void)id, (void)paths, (void)count, (void)out, (void)err, (void)cap, false;
}

tr_nearby_notify_t *tr_nearby_notify_start(const char *d, void (*answer)(void *, const char *, bool), void *user) {
    return (void)d, (void)answer, (void)user, NULL;
}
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
    (void)conn, (void)json, (void)len, (void)extra;
    return g_status = status;
}
int tailhttp_send_error(tailhttp_conn_t *conn, int status, const char *message, const char *extra, bool close_conn) {
    (void)conn, (void)message, (void)extra, (void)close_conn;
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

int main(void) {
    assert(setenv("XDG_CONFIG_HOME", "/nonexistent", 1) == 0);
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

    tr_host_nearby_stop(host);
    pthread_mutex_destroy(&host->mu);
    free(host);
    puts("test_host_nearby: ok");
    return 0;
}
