/* The code that finds a person (R13): making ours, and finding whom one names. Also the friend code
 * that a phone shows (R5), pasted here. */

#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_net.h"

#include "MiniQr.h"
#include "nearby/tr_invite.h"
#include "nearby/tr_nearby_text.h"
#include "nearby/tr_reach.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define OPEN_MS 18000   /* all of the search */
#define HELLO_MS 3000   /* an own network or Tailscale */
#define ANSWER_MS 5000  /* "friends" after asking with a token */
#define STEP_MS 100
#define ADD_PREFIX "lightsout://add?"

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static void nap(void) {
    const struct timespec ts = {.tv_nsec = STEP_MS * 1000000L};
    nanosleep(&ts, NULL);
}

/* Addresses of an own network or of Tailscale; the rest is the public Internet. */
static bool near_by(const tr_invite_ep_t *ep, uint32_t *addr) {
    memcpy(addr, ep->ip, 4);
    return ep->port && (tr_nearby_in_tailnet_range(*addr) || tr_nearby_ip_allowed(*addr));
}

/* ---- ours ---- */

/* Our networks and Tailscale, then the public address. */
static void own_addresses(struct gd_net *net, tr_invite_t *v) {
    tr_nearby_hello_t own = {0};
    tr_nearby_mesh_fill_hello(net->n, "", &own);
    const uint16_t port = tr_nearby_open_port(net->n);
    for (size_t i = 0; i < own.ip_count && v->ep_count < TR_INVITE_EP_MAX; ++i) {
        tr_invite_ep_t *ep = &v->ep[v->ep_count];
        if (inet_pton(AF_INET, own.ips[i], ep->ip) != 1) continue;
        ep->port = port;
        v->ep_count++;
    }
    lo_addr_t outside;
    pthread_mutex_lock(&net->mu);
    if (v->ep_count < TR_INVITE_EP_MAX && net->active && lo_net_outside(net->lo, &outside)) {
        tr_invite_ep_t *ep = &v->ep[v->ep_count++];
        memcpy(ep->ip, outside.ip, 4);
        ep->port = outside.port;
    }
    pthread_mutex_unlock(&net->mu);
}

static void own_nodes(struct gd_net *net, tr_invite_t *v) {
    tr_reach_peer_t peers[16];
    const size_t count = tr_reach_peers(net->n, peers, 16);
    pthread_mutex_lock(&net->mu);
    for (size_t i = 0; i < count && v->node_count < TR_INVITE_NODE_MAX; ++i) {
        if (!peers[i].node) continue;
        snprintf(v->node[v->node_count].id, sizeof(v->node[0].id), "%s", peers[i].id);
        const net_target_t *t = gd_net_target_by_id(net, peers[i].id);
        for (int k = 0; t && t->has_record && k < t->ep_count; ++k) {
            uint32_t addr;
            tr_invite_ep_t ep = {.port = t->ep[k].port};
            memcpy(ep.ip, t->ep[k].ip, 4);
            if (near_by(&ep, &addr)) continue;
            v->node[v->node_count].ep = ep;
            break;
        }
        v->node_count++;
    }
    pthread_mutex_unlock(&net->mu);
}

int gd_net_code(struct gd_net *net, tr_jb_t *out, char *err, size_t cap) {
    if (!tr_nearby_open_port(net->n)) return fail(409, "This device is hidden, so a code cannot reach it.", err, cap);
    tr_invite_t v = {.at = (int64_t)time(NULL)};
    snprintf(v.id, sizeof(v.id), "%s", tr_nearby_id(net->n));
    tr_nearby_own_user(net->n, v.user);
    char name[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(tr_nearby_name(net->n), name, sizeof(name));
    size_t len = strlen(name);
    if (len >= sizeof(v.name)) {
        len = sizeof(v.name) - 1;
        while (len > 0 && ((unsigned char)name[len] & 0xC0) == 0x80) len--;
    }
    memcpy(v.name, name, len);
    own_addresses(net, &v);
    own_nodes(net, &v);
    char text[TR_INVITE_TEXT_MAX + 1];
    uint8_t code[MINIQR_BUF_LEN];
    if (!tr_invite_text(&v, text) || !miniqr_encode((const uint8_t *)text, strlen(text), code)) {
        return fail(500, "No code could be made.", err, cap);
    }
    tr_jb_obj_begin(out);
    tr_jb_kv_str(out, "text", text);
    tr_jb_kv_arr_begin(out, "rows");
    const int size = miniqr_getSize(code);
    for (int y = 0; y < size; ++y) {
        char row[MINIQR_MAX_SIZE + 1] = "";
        for (int x = 0; x < size; ++x) row[x] = miniqr_getModule(code, x, y) ? '1' : '0';
        tr_jb_str(out, row);
    }
    tr_jb_arr_end(out);
    tr_jb_obj_end(out);
    return 200;
}

/* ---- theirs ---- */

static bool listed(struct gd_net *net, const char *id, char name[64], char user[64]) {
    tr_nearby_target_t to;
    char type[8];
    return tr_nearby_target(net->n, id, &to, name, type, user);
}

/* Waits until the hello that was asked for put the device on the list. */
static bool heard(struct gd_net *net, const char *id, int64_t end) {
    char name[64], user[64];
    bool there = listed(net, id, name, user);
    while (!there && tr_nearby_now_ms() < end) {
        nap();
        there = listed(net, id, name, user);
    }
    return there;
}

/* Whom a code names, checked against who we are. 200, or the status with `err`. */
static int check(struct gd_net *net, const char *id, char *err, size_t cap) {
    if (strcmp(id, tr_nearby_id(net->n)) == 0) return fail(409, "This is your own code.", err, cap);
    if (tr_nearby_trusts(net->n, id)) return fail(409, "That is already one of your devices.", err, cap);
    if (!tr_nearby_open_port(net->n)) return fail(409, "This device is hidden, so a code cannot reach it.", err, cap);
    return 200;
}

static int unreachable(const char *who, char *err, size_t cap) {
    char shown[TR_NEARBY_DISPLAY_CAP] = "";
    tr_nearby_display_name(who, shown, sizeof(shown));
    snprintf(err, cap, "%s cannot be reached now.", shown[0] ? shown : "This device");
    return 404;
}

static void found(struct gd_net *net, tr_jb_t *out, const char *id, const char *name, const char *user) {
    tr_jb_kv_obj_begin(out, "found");
    tr_jb_kv_str(out, "id", id);
    tr_jb_kv_str(out, "name", name[0] ? name : user);
    tr_jb_kv_str(out, "user", user);
    tr_jb_kv_str(out, "relation", tr_nearby_is_friend(net->n, id) ? "friend" : "stranger");
    tr_jb_obj_end(out);
}

/* The search of R6, with what the code says as the first record. True when the id proved itself. */
static bool search(struct gd_net *net, const tr_invite_t *v, const char *user, int64_t end) {
    lo_record_t first = {0};
    snprintf(first.id, sizeof(first.id), "%s", v->id);
    for (size_t i = 0; i < v->ep_count && first.ep_count < LO_EP_MAX; ++i) {
        uint32_t addr;
        if (!v->ep[i].port || near_by(&v->ep[i], &addr)) continue;
        memcpy(first.ep[first.ep_count].ip, v->ep[i].ip, 4);
        first.ep[first.ep_count++].port = v->ep[i].port;
    }
    for (size_t i = 0; i < v->node_count && i < 2; ++i) {
        snprintf(first.node[first.node_count++].id, sizeof(first.node[0].id), "%s", v->node[i].id);
    }
    char code[17];
    snprintf(code, sizeof(code), "%.16s", v->id);
    pthread_mutex_lock(&net->mu);
    net_target_t *t = gd_net_target_search(net, user, code, &first);
    gd_net_wake(net);
    while (t && t->used && t->found <= 0 && tr_nearby_now_ms() < end) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += STEP_MS * 1000000L;
        ts.tv_sec += ts.tv_nsec / 1000000000;
        ts.tv_nsec %= 1000000000;
        (void)pthread_cond_timedwait(&net->cond, &net->mu, &ts);
    }
    const bool ok = t && t->used && t->found > 0 && strcmp(t->id, v->id) == 0;
    pthread_mutex_unlock(&net->mu);
    return ok;
}

static int open_person(struct gd_net *net, const tr_invite_t *v, tr_jb_t *out, char *err, size_t cap) {
    const int status = check(net, v->id, err, cap);
    if (status != 200) return status;
    const int64_t start = tr_nearby_now_ms();
    char name[64] = "", user[64] = "", clean[TR_NEARBY_USER_CAP] = "";
    bool there = listed(net, v->id, name, user), asked = false;
    for (size_t i = 0; !there && i < v->ep_count; ++i) {
        uint32_t addr;
        if (!near_by(&v->ep[i], &addr)) continue;
        tr_nearby_mesh_invite(net->n, addr, v->ep[i].port);
        asked = true;
    }
    if (!there && asked) there = heard(net, v->id, start + HELLO_MS);
    if (!there && gd_net_on(net) && tr_nearby_user_clean(v->user, clean)) {
        there = search(net, v, clean, start + OPEN_MS);
    }
    if (!there) return unreachable(v->user[0] ? v->user : v->name, err, cap);
    if (!listed(net, v->id, name, user)) {
        snprintf(name, sizeof(name), "%s", v->name);
        snprintf(user, sizeof(user), "%s", v->user);
    }
    tr_jb_obj_begin(out);
    found(net, out, v->id, name, user);
    tr_jb_obj_end(out);
    return 200;
}

/* The value of `key` in the query of a "lightsout://add" text, still percent-encoded. */
static bool param(const char *query, const char *key, char *out, size_t cap) {
    const size_t len = strlen(key);
    for (const char *at = query; at; at = strchr(at, '&'), at = at ? at + 1 : NULL) {
        if (strncmp(at, key, len) != 0 || at[len] != '=') continue;
        const size_t value = strcspn(at + len + 1, "&");
        if (value >= cap) return false;
        memcpy(out, at + len + 1, value);
        out[value] = '\0';
        return true;
    }
    return false;
}

static bool hex32(const char *s) { return strlen(s) == 32 && strspn(s, "0123456789abcdef") == 32; }

/* The friend code of a phone: hello to its addresses, then ask with its token. */
static int open_add(struct gd_net *net, const char *query, tr_jb_t *out, char *err, size_t cap) {
    static const char not_code[] = "This is not a Lightsout code.";
    static const char damaged[] = "This code is not complete. Copy it again.";
    char v[4], kind[4], id[33], token[33], addresses[TR_INVITE_TEXT_MAX + 1];
    if (!param(query, "v", v, sizeof(v)) || strcmp(v, "1") != 0) return fail(400, not_code, err, cap);
    if (!param(query, "k", kind, sizeof(kind))) return fail(400, damaged, err, cap);
    if (!strcmp(kind, "d")) {
        return fail(409, "This code puts a phone into an account. Scan it with the phone.", err, cap);
    }
    if (strcmp(kind, "f") != 0 || !param(query, "id", id, sizeof(id)) || !hex32(id) ||
        !param(query, "t", token, sizeof(token)) || !hex32(token) ||
        !param(query, "a", addresses, sizeof(addresses))) {
        return fail(400, damaged, err, cap);
    }
    int status = check(net, id, err, cap);
    if (status != 200) return status;
    const int64_t start = tr_nearby_now_ms();
    char name[64] = "", user[64] = "";
    bool there = listed(net, id, name, user);
    char *save = NULL;
    for (char *a = strtok_r(addresses, ",", &save); !there && a; a = strtok_r(NULL, ",", &save)) {
        char *colon = strchr(a, ':');
        if (!colon) return fail(400, damaged, err, cap);
        *colon = '\0';
        const long port = strtol(colon + 1, NULL, 10);
        struct in_addr in;
        if (inet_pton(AF_INET, a, &in) == 1 && port > 0 && port <= 65535) {
            tr_nearby_mesh_invite(net->n, in.s_addr, (uint16_t)port);
        }
    }
    if (!there) there = heard(net, id, start + HELLO_MS);
    if (!there || !listed(net, id, name, user)) return unreachable("", err, cap);
    char channel[17], why[200] = "";
    if (!tr_nearby_friend_ask_code(net->n, id, token, channel, why, sizeof(why))) {
        return fail(409, why[0] ? why : "The request could not be sent.", err, cap);
    }
    const int64_t end = tr_nearby_now_ms() + ANSWER_MS;
    while (!tr_nearby_is_friend(net->n, id) && tr_nearby_now_ms() < end) nap();
    tr_jb_obj_begin(out);
    tr_jb_kv_bool(out, "friends", tr_nearby_is_friend(net->n, id));
    found(net, out, id, name, user);
    tr_jb_obj_end(out);
    return 200;
}

int gd_net_open(struct gd_net *net, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    char text[1024];
    if (!tr_invite_compact(tr_jv_str(tr_jv_get(body, "text"), ""), text, sizeof(text))) {
        return fail(400, "This is not a Lightsout code.", err, cap);
    }
    if (strncmp(text, ADD_PREFIX, strlen(ADD_PREFIX)) == 0) {
        return open_add(net, text + strlen(ADD_PREFIX), out, err, cap);
    }
    if (strncmp(text, TR_INVITE_PREFIX, strlen(TR_INVITE_PREFIX)) != 0) {
        return fail(400, "This is not a Lightsout code.", err, cap);
    }
    tr_invite_t v;
    if (!tr_invite_parse(text, &v)) return fail(400, "This code is not complete. Copy it again.", err, cap);
    return open_person(net, &v, out, err, cap);
}
