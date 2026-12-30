#include "tr_host_internal.h"
#include "tr_host_nearby_internal.h"
#include "tr_host_hub.h"
#include "tr_host_still.h"
#include "host/tr_ota.h"
#include "nearby/tr_nearby_identity.h"
#include "nearby/tr_nearby_text.h"
#include "nearby/tr_nearby_wire.h"
#include "nearby/tr_person.h"
#include "services/gd_transfer_log.h"
#include "transfer/tr_transfer_internal.h"
#include "tr_settings.h"
#include "tr_tailscale.h"
#include "util/gd_stop_watch.h"

#include <arpa/inet.h>
#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* ---- the person ---- */

/* Weak: tests that fake the nearby engine have no person. */
#pragma weak tr_nearby_set_person
#pragma weak tr_nearby_person_of
#pragma weak gd_transfer_log_nearby

static pthread_mutex_t g_person_mu = PTHREAD_MUTEX_INITIALIZER;
static tr_nearby_account_t g_account; /* the one the person key belongs to */
static bool g_has_account;

static tr_person_t *person_of(struct tr_host_nearby *h) {
    pthread_mutex_lock(&h->mu);
    tr_nearby_t *n = h->n;
    pthread_mutex_unlock(&h->mu);
    return n && tr_nearby_person_of ? tr_nearby_person_of(n) : NULL;
}

static void forget_account(void) {
    pthread_mutex_lock(&g_person_mu);
    OPENSSL_cleanse(&g_account, sizeof(g_account));
    g_has_account = false;
    pthread_mutex_unlock(&g_person_mu);
}

/* A new key when the account is another one or gone, and a card that names the paired devices. */
static void sync_person(struct tr_host_nearby *h) {
    tr_person_t *p = person_of(h);
    if (!p) return;
    pthread_mutex_lock(&g_person_mu);
    tr_nearby_account_t now = {0};
    bool has = tr_nearby_trust_account(h->trust, &now);
    if (g_has_account && (!has || strcmp(now.user, g_account.user) != 0 || strcmp(now.secret, g_account.secret) != 0)) {
        (void)tr_person_renew(p);
    }
    g_has_account = has;
    g_account = now;
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    char ids[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count = tr_nearby_trust_list(h->trust, paired);
    for (size_t i = 0; i < count; ++i) memcpy(ids[i], paired[i].id, sizeof(ids[i]));
    (void)tr_person_refresh(p, has ? now.user : tr_nearby_name(h->n), (const char (*)[TR_NEARBY_ID_LEN + 1])ids, count);
    OPENSSL_cleanse(&now, sizeof(now));
    pthread_mutex_unlock(&g_person_mu);
}

/* The key follows; tr_host_nearby_on_unpaired() then puts the devices that are still paired on the card. */
static void on_unpaired(void *user, const char *device_id, tr_nearby_parted_t why) {
    struct tr_host_nearby *h = user;
    sync_person(h);
    tr_person_t *p = person_of(h);
    if (p) (void)tr_person_parted(p, device_id, why);
    tr_host_nearby_on_unpaired(user, device_id);
}

/* Paired, so also `Pair again`: the device is on the card again. */
static void on_pairing(void *user, const tr_nearby_pairing_t *pairing) {
    tr_person_t *p = pairing->state == TR_NEARBY_PAIR_PAIRED ? person_of(user) : NULL;
    if (p) (void)tr_person_allow(p, pairing->peer_id);
    tr_host_nearby_on_pairing(user, pairing);
}

/* ---- life cycle ---- */

static void on_change(void *user, const tr_nearby_transfer_t *t) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    /* One that goes on by itself is no news. */
    if (t->state != TR_NEARBY_PAUSED) tr_nearby_notify_change(h->notify, t);
    gd_services_t *services = h->services; /* outlives the engine, whose thread this is */
    pthread_mutex_unlock(&h->mu);
    if (gd_transfer_log_nearby) gd_transfer_log_nearby(services ? gd_services_transfers(services) : NULL, t);
}

/* Reading the list under the lock keeps an older one from replacing a newer one. */
void tr_host_nearby_refresh(struct tr_host_nearby *h) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    sync_person(h);
    pthread_mutex_lock(&h->mu);
    if (h->n && h->menu) {
        tr_nearby_menu_update(h->menu, devices, tr_nearby_devices(h->n, devices, TR_NEARBY_DEVICES_MAX));
    }
    gd_services_changed(h->services);
    pthread_mutex_unlock(&h->mu);
}

static void on_devices(void *user) { tr_host_nearby_refresh(user); }
static tr_nearby_menu_t *start_menu(tr_host_t *host) {
    char self[PATH_MAX], ota[PATH_MAX] = "";
    ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (len <= 0) return NULL;
    self[len] = '\0';
    (void)gd_ota_base_dir(ota, sizeof(ota));
    return tr_nearby_menu_start(self, ota, host->http ? tailhttp_port(host->http) : host->cfg.port);
}

static void on_answer(void *user, const char *transfer_id, bool accept) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    if (h->n) (void)tr_nearby_answer(h->n, transfer_id, accept);
    pthread_mutex_unlock(&h->mu);
}

static void on_cancel(void *user, const char *transfer_id) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    if (h->n) (void)tr_nearby_cancel(h->n, transfer_id);
    pthread_mutex_unlock(&h->mu);
}

static bool ipv4(const char *text, uint32_t *out) {
    return inet_pton(AF_INET, text, out) == 1;
}

/* The devices worth asking: online, and with a GhostDesk that shares files. */
static bool on_tailnet(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop) {
    (void)user;
    tr_ts_status_t *ts = malloc(sizeof(*ts));
    bool ok = ts && tr_tailscale_query_cancellable(ts, 0, stop) == 0 && ipv4(ts->ipv4, &out->own);
    for (size_t i = 0; ok && i < ts->peer_count && out->count < TR_NEARBY_TAILNET_PEERS_MAX; ++i) {
        const tr_ts_peer_t *p = &ts->peers[i];
        bool is_phone = strcasecmp(p->os, "android") == 0;
        uint32_t addr;
        if (!p->online || (!is_phone && strcasecmp(p->os, "linux") != 0) || !ipv4(p->ipv4, &addr) ||
            addr == out->own) {
            continue;
        }
        out->peers[out->count].addr = addr;
        out->peers[out->count++].is_phone = is_phone;
    }
    free(ts);
    return ok;
}

/* A session does not say which device it came from: any one keeps a direct network up. */
static bool screen_watched(void *user) {
    tr_host_t *host = user;
    bool watched = false;
    pthread_mutex_lock(&host->mu);
    for (size_t i = 0; i < TR_MAX_SESSIONS && !watched; ++i) watched = host->sessions[i] && host->sessions[i]->in_use;
    pthread_mutex_unlock(&host->mu);
    return watched;
}

static const char *still(void *user, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height) {
    return tr_host_still(user, png, len, width, height);
}

static void destroy(struct tr_host_nearby *h) {
    pthread_mutex_lock(&h->mu);
    tr_nearby_notify_t *notify = h->notify;
    tr_nearby_menu_t *menu = h->menu;
    h->notify = NULL;
    h->menu = NULL;
    pthread_mutex_unlock(&h->mu);
    /* First the notifications, which may still answer; what stopping the
     * transfers reports after that goes nowhere. */
    gd_stop_watch_at("notifications");
    tr_nearby_notify_stop(notify);
    tr_nearby_menu_stop(menu);
    tr_person_t *person = person_of(h);
    gd_stop_watch_at("nearby engine");
    tr_nearby_stop(h->n);
    gd_stop_watch_at("services");
    gd_services_free(h->services); /* after the engine: no callback of theirs is left */
    tr_person_close(person);
    forget_account();
    tr_nearby_trust_close(h->trust);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

bool tr_host_nearby_busy(tr_host_t *host) {
    pthread_mutex_lock(&host->mu);
    struct tr_host_nearby *h = host->nearby;
    pthread_mutex_unlock(&host->mu);
    if (!h) return false;
    tr_nearby_transfer_t list[TR_NEARBY_TRANSFERS_MAX];
    size_t count = tr_nearby_transfers(h->n, list, TR_NEARBY_TRANSFERS_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (list[i].state == TR_NEARBY_WAITING || list[i].state == TR_NEARBY_ACTIVE) return true;
    }
    tr_nearby_access_t access[TR_NEARBY_ACCESS_MAX];
    count = tr_nearby_accesses(h->n, access, TR_NEARBY_ACCESS_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (access[i].state == TR_NEARBY_ACCESS_WAITING) return true;
    }
    return false;
}

void tr_host_nearby_start(tr_host_t *host) {
    /* In direct mode nothing on this computer could list, answer or hide it. */
    if (host->cfg.direct_mode) return;
    char dir[PATH_MAX], key[PATH_MAX], downloads[PATH_MAX], name[128], err[128] = "";
    struct tr_host_nearby *h = calloc(1, sizeof(*h));
    /* Without it, nobody would know whether this device should be hidden. */
    if (!h || !tr_settings_config_dir(dir, sizeof(dir)) || !(h->trust = tr_nearby_trust_open(dir))) {
        fprintf(stderr, "[nearby] unavailable: no settings folder\n");
        free(h);
        return;
    }
    h->host = host;
    pthread_mutex_init(&h->mu, NULL);
    snprintf(key, sizeof(key), "%s/nearby-key.pem", dir);
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", downloads, sizeof(downloads));
    pthread_mutex_lock(&host->mu);
    snprintf(name, sizeof(name), "%s", host->hostname);
    pthread_mutex_unlock(&host->mu);

    const tr_nearby_notify_actions_t actions = {.answer = on_answer,
                                                .cancel = on_cancel,
                                                .access_answer = tr_host_nearby_on_access_answer,
                                                .unpair = tr_host_nearby_on_unpair,
                                                .stranger = tr_host_nearby_on_stranger,
                                                .prompt_answer = tr_host_nearby_on_prompt_answer,
                                                .user = h};
    h->notify = tr_nearby_notify_start(downloads, &actions);
    tr_nearby_config_t cfg = {
        .identity_path = key,
        .display_name = name,
        .port = TR_NEARBY_DEFAULT_PORT,
        .transfer = host->transfer,
        .discovery = true,
        .on_change = on_change,
        .on_devices = on_devices,
        .tailnet = on_tailnet,
        .trust = h->trust,
        .on_pairing = on_pairing,
        .on_passkey_pause = tr_host_nearby_on_passkey_pause,
        .on_unpaired = on_unpaired,
        .grant = tr_host_nearby_grant,
        .on_access = tr_host_nearby_on_access,
        .on_prompts = tr_host_nearby_on_prompts,
        .user = h,
        .err = err,
        .err_cap = sizeof(err),
    };
    tr_nearby_t *n = tr_nearby_start(&cfg);
    pthread_mutex_lock(&h->mu);
    h->n = n;
    pthread_mutex_unlock(&h->mu);
    if (!n) {
        fprintf(stderr, "[nearby] unavailable: %s\n", err[0] ? err : "out of memory");
        destroy(h);
        return;
    }
    if (tr_nearby_set_person) {
        tr_person_t *person = tr_person_open(dir, tr_nearby_id(n));
        if (person) tr_nearby_set_person(n, person);
        else fprintf(stderr, "[nearby] no person key: chat keeps to single devices\n");
        sync_person(h);
    }
    /* Right away: services must be registered before their first channel. */
    gd_services_t *services = gd_services_new(n, h->trust);
    gd_services_web_dir(services, host->web_dir);
    gd_services_screen_probe(services, screen_watched, host);
    gd_services_still(services, still, host);
    tr_host_hub_t *hub = services ? tr_host_hub_new() : NULL;
    pthread_mutex_lock(&h->mu);
    h->services = services;
    pthread_mutex_unlock(&h->mu);
    tr_nearby_menu_t *menu = start_menu(host);
    pthread_mutex_lock(&h->mu);
    h->menu = menu;
    pthread_mutex_unlock(&h->mu);
    on_devices(h);
    pthread_mutex_lock(&host->mu);
    host->nearby = h;
    host->hub = hub;
    pthread_mutex_unlock(&host->mu);
}

void tr_host_nearby_stop(tr_host_t *host) {
    pthread_mutex_lock(&host->mu);
    struct tr_host_nearby *h = host->nearby;
    host->nearby = NULL;
    tr_host_hub_t *hub = host->hub;
    host->hub = NULL;
    pthread_mutex_unlock(&host->mu);
    tr_host_hub_free(hub);
    if (h) destroy(h);
}

/* ---- routes ---- */

void tr_host_nearby_send_built(tailhttp_conn_t *conn, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    if (json) {
        tailhttp_send_json(conn, 200, json, len, NULL);
    } else {
        tailhttp_send_error(conn, 500, "Not enough memory.", NULL, false);
    }
    free(json);
}

void tr_host_nearby_send_ok(tailhttp_conn_t *conn) { tailhttp_send_json(conn, 200, "{}", 2, NULL); }

void tr_host_nearby_kv_code(tr_jb_t *jb, const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1] = "";
    (void)tr_nearby_code(id, code);
    tr_jb_kv_str(jb, "code", code);
}

static void kv_via(tr_jb_t *jb, bool via_tailnet, bool via_direct, bool via_bluetooth, bool via_reach) {
    tr_jb_kv_str(jb, "via", via_tailnet     ? "tailscale"
                            : via_bluetooth ? "bluetooth"
                            : via_reach     ? "reach"
                            : via_direct    ? "direct"
                                            : "lan");
}

static void handle_list(struct tr_host_nearby *h, tailhttp_conn_t *conn) {
    tr_nearby_t *n = h->n;
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    tr_nearby_transfer_t transfers[TR_NEARBY_TRANSFERS_MAX];
    size_t device_count = tr_nearby_devices(n, devices, TR_NEARBY_DEVICES_MAX);
    size_t transfer_count = tr_nearby_transfers(n, transfers, TR_NEARBY_TRANSFERS_MAX);
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "visible", tr_nearby_visible(n));
    tr_jb_kv_str(&jb, "name", tr_nearby_name(n));
    tr_host_nearby_kv_code(&jb, tr_nearby_id(n));
    tr_host_nearby_list_access(h, &jb);
    tr_host_nearby_list_pairing(h, &jb);
    tr_jb_kv_arr_begin(&jb, "devices");
    for (size_t i = 0; i < device_count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", devices[i].id);
        tr_jb_kv_str(&jb, "name", devices[i].name);
        tr_jb_kv_str(&jb, "type", devices[i].type);
        tr_host_nearby_kv_code(&jb, devices[i].id);
        kv_via(&jb, devices[i].via_tailnet, devices[i].via_direct, devices[i].via_bluetooth, devices[i].via_reach);
        tr_jb_kv_str(&jb, "through", devices[i].through);
        tr_jb_kv_bool(&jb, "paired", tr_nearby_trust_find(h->trust, devices[i].id, NULL));
        tr_jb_kv_str(&jb, "user", devices[i].user);
        tr_jb_kv_str(&jb, "address", devices[i].address);
        tr_jb_kv_str(&jb, "tailnetAddress", devices[i].tailnet_address);
        tr_jb_kv_bool(&jb, "mismatch", devices[i].mismatch);
        tr_jb_kv_bool(&jb, "removed", devices[i].removed);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_kv_arr_begin(&jb, "transfers");
    for (size_t i = 0; i < transfer_count; ++i) {
        const tr_nearby_transfer_t *t = &transfers[i];
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", t->id);
        tr_jb_kv_bool(&jb, "incoming", t->incoming);
        tr_jb_kv_str(&jb, "name", t->peer_name);
        tr_jb_kv_str(&jb, "peerId", t->peer_id);
        tr_jb_kv_str(&jb, "user", t->user);
        tr_jb_kv_str(&jb, "type", t->peer_type);
        tr_host_nearby_kv_code(&jb, t->peer_id);
        kv_via(&jb, t->via_tailnet, t->via_direct, t->via_bluetooth, false);
        tr_jb_kv_str(&jb, "file", t->file);
        tr_jb_kv_uint(&jb, "count", t->count);
        tr_jb_kv_uint(&jb, "total", t->total);
        tr_jb_kv_uint(&jb, "done", t->done);
        tr_jb_kv_str(&jb, "state", tr_nearby_state_name(t->state));
        tr_jb_kv_str(&jb, "reason", t->reason);
        tr_jb_kv_str(&jb, "by", t->by);
        tr_jb_kv_uint(&jb, "speed", (uint64_t)t->speed);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_nearby_search_json(n, &jb);
    tr_jb_obj_end(&jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void handle_send(tr_nearby_t *n, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    const tr_jv_t *files = tr_jv_get(body, "files");
    size_t count = tr_jv_is_arr(files) ? tr_jv_len(files) : 0;
    const char *paths[TR_NEARBY_FILES_MAX];
    for (size_t i = 0; i < count && i < TR_NEARBY_FILES_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(files, i);
        paths[i] = tr_jv_str(v, "");
        /* A path cut short by a NUL would name another file. */
        if (paths[i][0] != '/' || strlen(paths[i]) != v->u.str.len) {
            tailhttp_send_error(conn, 400, "Every file needs a full path.", NULL, false);
            return;
        }
    }
    char transfer[17], err[320];
    if (!tr_nearby_send(n, id, paths, count, transfer, err, sizeof(err))) {
        tailhttp_send_error(conn, strcmp(err, TR_HOST_NEARBY_GONE) == 0 ? 404 : 400, err, NULL, false);
        return;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "transfer", transfer);
    tr_jb_obj_end(&jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void handle_action(struct tr_host_nearby *h, tailhttp_conn_t *conn, const char *action,
                          const tr_jv_t *body) {
    const char *transfer = tr_jv_str(tr_jv_get(body, "transfer"), "");
    const tr_jv_t *accept = tr_jv_get(body, "accept"), *visible = tr_jv_get(body, "visible");
    bool ok;
    if (strcmp(action, "answer") == 0 && tr_jv_is_bool(accept)) {
        ok = tr_nearby_answer(h->n, transfer, tr_jv_bool(accept, false));
    } else if (strcmp(action, "cancel") == 0) {
        ok = tr_nearby_cancel(h->n, transfer);
    } else if (strcmp(action, "pause") == 0 || strcmp(action, "resume") == 0) {
        ok = action[0] == 'p' ? tr_nearby_pause(h->n, transfer) : tr_nearby_resume(h->n, transfer);
    } else if (strcmp(action, "visible") == 0 && tr_jv_is_bool(visible)) {
        /* Showing a device that only paired ones may see does not show it to everybody. */
        bool show = tr_jv_bool(visible, true);
        if (show != tr_nearby_visible(h->n) &&
            !tr_nearby_set_who(h->n, show ? TR_NEARBY_WHO_EVERYONE : TR_NEARBY_WHO_NOBODY)) {
            tailhttp_send_error(conn, 500, "This setting could not be saved.", NULL, false);
            return;
        }
        ok = true;
    } else {
        tailhttp_send_error(conn, 400, "Invalid request.", NULL, false);
        return;
    }
    if (ok) {
        tr_host_nearby_send_ok(conn);
    } else {
        tailhttp_send_error(conn, 404, "That transfer has ended.", NULL, false);
    }
}

void tr_host_handle_nearby(tr_host_t *host, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                           bool allowed) {
    if (!allowed) {
        tailhttp_send_error(conn, 403, "Local access required.", NULL, false);
        return;
    }
    /* Requests end before tr_host_nearby_stop(), so `h` stays valid here. */
    pthread_mutex_lock(&host->mu);
    struct tr_host_nearby *h = host->nearby;
    pthread_mutex_unlock(&host->mu);
    if (!h) {
        tailhttp_send_error(conn, 503, "Nearby sharing is not available.", NULL, false);
        return;
    }
    const char *rest = req->path + strlen("/api/nearby");
    if (strcmp(req->method, "GET") == 0 && !rest[0]) {
        /* Whoever only follows a transfer does not look for devices. */
        if (strcmp(req->query, "follow=1") != 0) tr_nearby_looking(h->n);
        handle_list(h, conn);
        return;
    }
    if (strcmp(req->method, "POST") == 0 && strcmp(rest, "/scan") == 0) {
        tr_nearby_scan_now(h->n);
        tr_host_nearby_send_ok(conn);
        return;
    }
    static const char *const actions[] = {"send", "answer", "cancel", "pause", "resume", "visible"};
    for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i) {
        if (strcmp(req->method, "POST") != 0 || rest[0] != '/' || strcmp(rest + 1, actions[i]) != 0) {
            continue;
        }
        tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
        if (i == 0) {
            handle_send(h->n, conn, body);
        } else {
            handle_action(h, conn, actions[i], body);
        }
        tr_json_free(body);
        return;
    }
    if (strcmp(req->method, "POST") == 0 && rest[0] == '/' && tr_host_nearby_pair_route(h, conn, req, rest + 1)) {
        return;
    }
    tailhttp_send_error(conn, 404, "Endpoint not implemented", NULL, false);
}
