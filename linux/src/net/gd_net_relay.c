/* TURN relay allocation, UDP/WSS fallback, permissions, limits and state (R24, R25). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_dir.h"
#include "gd_dir_turn.h"
#include "gd_net.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RELAY_IDLE_MS 60000
#define RELAY_CRED_ASK_MS 10000
#define RELAY_CRED_HURRY_MS 2000 /* while a link waits for a relay */
#define RELAY_RETRY_MS 2000
#define RELAY_RETRY_MAX_MS 16000
#define RELAY_FRESH_MS 8000
#define RELAY_REFUSED_MS 60000
#define RELAY_UDP_RETRY_MS (10LL * 60 * 1000)
#define RELAY_UDP_MISS_MAX 3
#define RELAY_WAY_WAIT_MS 1000

static bool addr_public_v4(const lo_addr_t *a) {
    if (!a || !a->port) return false;
    const uint8_t *p = a->ip;
    if (p[0] == 0 || p[0] == 10 || p[0] == 127 || p[0] >= 224) return false;
    if ((p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168)) return false;
    return !(p[0] == 169 && p[1] == 254) && !(p[0] == 100 && (p[1] & 0xc0) == 64);
}

static bool parse_turn_url(const char *url, lo_addr_t *out) {
    if (!url || strncmp(url, "turn:", 5) != 0) return false;
    char buf[128];
    snprintf(buf, sizeof(buf), "%s", url + 5);
    char *q = strchr(buf, '?');
    if (q) *q = '\0';
    uint16_t port = 3478;
    char *colon = strrchr(buf, ':');
    if (colon) {
        *colon = '\0';
        long p = strtol(colon + 1, NULL, 10);
        if (p < 1 || p > 65535) return false;
        port = (uint16_t)p;
    }
    struct in_addr ip;
    if (inet_pton(AF_INET, buf, &ip) != 1) return false;
    memset(out, 0, sizeof(*out));
    memcpy(out->ip, &ip, 4);
    out->port = port;
    return true;
}

static void tun_clear(net_relay_t *r) {
    if (r->tun_ws) gd_net_ws_free(r->tun_ws);
    r->tun_ws = NULL;
    r->tun_slot = 0;
    r->tun_open = false;
    r->tun_qn = 0;
}

static void tun_flush(net_relay_t *r) {
    if (!r->tun_ws || !r->tun_open) return;
    size_t i = 0;
    while (i < r->tun_qn) {
        (void)gd_net_ws_send_data(r->tun_ws, r->tun_q[i], r->tun_qlen[i]);
        ++i;
    }
    r->tun_qn = 0;
}

static void on_tunnel_data(void *user, gd_net_ws_t *w, uint8_t opcode, const uint8_t *data, size_t len) {
    struct gd_net *net = user;
    net_relay_t *r = &net->relay;
    if (w != r->tun_ws) return;
    if (opcode == 0) {
        r->tun_open = true;
        tun_flush(r);
        return;
    }
    if (opcode != 2 || !len || len > 1500 || !net->lo || !r->tun_slot) return;
    lo_net_tunnel_input(net->lo, r->tun_slot, data, len, tr_nearby_now_ms());
}

static void on_dir_msg(void *user, const char *type, const tr_jv_t *msg, const char *raw, size_t len) {
    (void)raw;
    (void)len;
    if (!type || strcmp(type, "limit") != 0) return;
    struct gd_net *net = user;
    const char *what = tr_jv_str(tr_jv_get(msg, "what"), "");
    if (strcmp(what, "month") != 0 && strcmp(what, "allocations") != 0 && strcmp(what, "server") != 0) return;
    int64_t till = tr_jv_i64(tr_jv_get(msg, "till"), 0);
    pthread_mutex_lock(&net->mu);
    net_relay_t *r = &net->relay;
    snprintf(r->why, sizeof(r->why), "%s", what);
    r->till = till;
    r->state = NET_RELAY_REFUSED;
    r->retry_ms = tr_nearby_now_ms() + RELAY_REFUSED_MS;
    if (r->slot) r->pending_drop = r->slot;
    net->news = true;
    pthread_mutex_unlock(&net->mu);
    gd_net_wake(net);
}

void gd_net_relay_init(struct gd_net *net) {
    if (net && net->dir) (void)gd_dir_listen(net->dir, on_dir_msg, net);
}

static void start_slot(struct gd_net *net, int slot, bool tunnel, int64_t now) {
    net_relay_t *r = &net->relay;
    int idx = slot - 1;
    if (idx < 0 || idx >= LO_RELAY_SLOTS || !r->have[idx] || !net->lo) return;
    tun_clear(r);
    r->cfg[idx].tunnel = tunnel;
    r->slot = slot;
    r->tunnel = tunnel;
    r->udp_unanswered = 0;
    r->pending_drop = 0;
    r->pending_tunnel = 0;
    if (r->state == NET_RELAY_READY) r->state = NET_RELAY_LOST; /* until this one answers */
    if (tunnel) {
        r->udp_retry_ms = now + RELAY_UDP_RETRY_MS;
        r->tun_slot = slot;
        r->tun_ws = gd_net_ws_new_data(r->wss[idx], on_tunnel_data, net);
        if (!r->tun_ws) {
            r->tun_slot = 0;
            r->tunnel = false;
            r->cfg[idx].tunnel = false;
            r->state = NET_RELAY_LOST;
            net->news = true;
            return;
        }
    }
    (void)lo_net_relay_set(net->lo, slot, &r->cfg[idx]);
    net->news = true;
}

static void put_cred(net_relay_t *r, int i, const gd_turn_t *t, const lo_addr_t *server) {
    r->cfg[i].server = *server;
    snprintf(r->cfg[i].user, sizeof(r->cfg[i].user), "%s", t->username);
    snprintf(r->cfg[i].pass, sizeof(r->cfg[i].pass), "%s", t->credential);
    snprintf(r->wss[i], sizeof(r->wss[i]), "%s", t->wss);
    r->have[i] = true;
}

/* This relay does not answer, or not to this credential. */
static void slot_failed(struct gd_net *net, int slot, int64_t now) {
    net_relay_t *r = &net->relay;
    r->pending_drop = slot;
    r->state = NET_RELAY_LOST;
    net->news = true;
    if (slot < 1 || slot > LO_RELAY_SLOTS) return;
    if (net->dir) gd_dir_turn_forget(net->dir, r->cfg[slot - 1].pass);
    r->have[slot - 1] = false;
    r->cred_ask_ms = 0;
    int64_t wait = (int64_t)RELAY_RETRY_MS << (r->fails < 3 ? r->fails : 3);
    if (r->fails < 3) ++r->fails;
    r->retry_ms = r->have[2 - slot] ? 0 : now + (wait < RELAY_RETRY_MAX_MS ? wait : RELAY_RETRY_MAX_MS);
}

static void refresh_creds(struct gd_net *net, int64_t now, bool has_link) {
    net_relay_t *r = &net->relay;
    gd_turn_t turns[LO_RELAY_SLOTS];
    size_t got = net->dir ? gd_dir_turn(net->dir, turns) : 0;
    bool taken[LO_RELAY_SLOTS] = {false};
    lo_addr_t srv[LO_RELAY_SLOTS];
    for (size_t k = 0; k < got; ++k) {
        taken[k] = !parse_turn_url(turns[k].urls, &srv[k]) || !turns[k].username[0] || !turns[k].credential[0];
    }
    /* A relay keeps its place: the list moves up when a credential ends, the slots must not. */
    for (int i = 0; i < LO_RELAY_SLOTS; ++i) {
        bool still = false;
        for (size_t k = 0; k < got && !still && r->have[i]; ++k) {
            if (taken[k] || memcmp(srv[k].ip, r->cfg[i].server.ip, 4) || srv[k].port != r->cfg[i].server.port) continue;
            put_cred(r, i, &turns[k], &srv[k]);
            still = taken[k] = true;
        }
        if (!still) r->have[i] = false;
    }
    for (size_t k = 0; k < got; ++k) {
        for (int i = 0; i < LO_RELAY_SLOTS && !taken[k]; ++i) {
            if (r->have[i] || i == r->slot - 1) continue;
            put_cred(r, i, &turns[k], &srv[k]);
            taken[k] = true;
        }
    }
    bool hurry = has_link && (r->slot == 0 || r->hunt);
    if ((got == 0 || (got < LO_RELAY_SLOTS && (hurry || r->fails || r->need_other))) && net->dir && now >= r->cred_ask_ms) {
        gd_dir_turn_want(net->dir);
        r->cred_ask_ms = now + (hurry ? RELAY_CRED_HURRY_MS : RELAY_CRED_ASK_MS);
    }
}

void gd_net_relay_stop(struct gd_net *net) {
    net_relay_t *r = &net->relay;
    tun_clear(r);
    if (net->lo) {
        lo_net_relay_drop(net->lo, 1);
        lo_net_relay_drop(net->lo, 2);
    }
    int64_t till = r->till;
    char why[sizeof(r->why)];
    memcpy(why, r->why, sizeof(why));
    int keep_state = r->state == NET_RELAY_REFUSED ? NET_RELAY_REFUSED : NET_RELAY_OFF;
    int64_t retry_ms = r->retry_ms;
    lo_wipe(r, sizeof(*r));
    r->state = keep_state;
    r->till = till;
    r->retry_ms = retry_ms;
    memcpy(r->why, why, sizeof(why));
    net->news = true;
}

void gd_net_relay_need(struct gd_net *net) {
    net_relay_t *r = &net->relay;
    r->last_use_ms = tr_nearby_now_ms();
    r->wanted = true;
}

void gd_net_relay_other(struct gd_net *net) {
    net_relay_t *r = &net->relay;
    r->last_use_ms = tr_nearby_now_ms();
    r->wanted = true;
    net->stun_ms = 0; /* our address may be another by now */
    /* One that has just come, or is on its way, is given its time. */
    if (r->slot && (!gd_net_relay_ready(net) || tr_nearby_now_ms() - r->ready_ms < RELAY_FRESH_MS)) return;
    r->need_other = r->slot != 0;
}

bool gd_net_relay_ready(const struct gd_net *net) {
    return net->lo && net->relay.slot > 0 && lo_net_relay_at(net->lo, net->relay.slot, NULL);
}

bool gd_net_relay_addr(const struct gd_net *net, lo_addr_t *out) {
    if (!net->lo || net->relay.slot <= 0) return false;
    lo_addr_t rel;
    if (!lo_net_relay_at(net->lo, net->relay.slot, &rel)) return false;
    rel.via = 0;
    *out = rel;
    return true;
}

bool gd_net_relay_wait(struct gd_net *net) {
    if (gd_net_relay_ready(net) || net->relay.state == NET_RELAY_REFUSED) return false;
    if (net->relay.slot > 0 || net->relay.have[0] || net->relay.have[1]) return true;
    if (!net->dir || gd_dir_status(net->dir) != GD_DIR_READY) return false;
    gd_dir_node_t nodes[GD_DIR_MAX_NODES];
    size_t n = gd_dir_relays(net->dir, nodes);
    for (size_t i = 0; i < n; ++i) {
        if (nodes[i].caps & GD_DIR_CAP_TURN) return true;
    }
    return false;
}

bool gd_net_relay_pending(const struct gd_net *net) {
    return net->relay.pending_drop != 0 || net->relay.pending_tunnel != 0;
}

void gd_net_relay_allow_eps(struct gd_net *net, const lo_addr_t *ep, size_t count) {
    if (!net->lo || !ep) return;
    bool local_ok = gd_net_test_servers() != NULL;
    for (size_t i = 0; i < count; ++i) {
        if (ep[i].via != 0 || !ep[i].port) continue;
        if (!local_ok && !addr_public_v4(&ep[i])) continue;
        lo_net_relay_allow(net->lo, &ep[i]);
    }
}

void gd_net_relay_net_changed(struct gd_net *net) {
    net_relay_t *r = &net->relay;
    r->udp_retry_ms = 0;
    r->udp_unanswered = 0;
    if (r->tunnel && r->slot > 0) r->pending_udp = r->slot;
    gd_net_link_moved(net);
}

void gd_net_relay_udp_out(struct gd_net *net, const lo_addr_t *to) {
    net_relay_t *r = &net->relay;
    if (!r->slot || r->tunnel || r->state == NET_RELAY_READY || !to) return;
    const lo_relay_t *c = &r->cfg[r->slot - 1];
    if (memcmp(to->ip, c->server.ip, 4) != 0 || to->port != c->server.port) return;
    if (++r->udp_unanswered >= RELAY_UDP_MISS_MAX && r->wss[r->slot - 1][0]) {
        r->pending_tunnel = r->slot;
    }
}

void gd_net_relay_udp_in(struct gd_net *net, const lo_addr_t *from) {
    net_relay_t *r = &net->relay;
    if (!r->slot || r->tunnel || !from) return;
    const lo_relay_t *c = &r->cfg[r->slot - 1];
    if (memcmp(from->ip, c->server.ip, 4) == 0 && from->port == c->server.port) {
        r->udp_unanswered = 0;
    }
}

void gd_net_relay_tunnel_out(void *user, int slot, const uint8_t *data, size_t len) {
    struct gd_net *net = user;
    net_relay_t *r = &net->relay;
    if (!r->tun_ws || slot != r->tun_slot || !len || len > 1500) return;
    if (r->tun_open) {
        (void)gd_net_ws_send_data(r->tun_ws, data, len);
    } else if (r->tun_qn < 8) {
        memcpy(r->tun_q[r->tun_qn], data, len);
        r->tun_qlen[r->tun_qn++] = len;
    }
}

void gd_net_relay_event(void *user, int slot, int event, int code) {
    struct gd_net *net = user;
    net_relay_t *r = &net->relay;
    int64_t now = tr_nearby_now_ms();
    if (event == LO_RELAY_READY) {
        r->state = NET_RELAY_READY;
        r->slot = slot;
        r->udp_unanswered = r->fails = 0;
        r->hunt = false;
        r->ready_ms = now;
        r->why[0] = '\0';
        r->till = 0;
        net->news = true;
    } else if (event == LO_RELAY_LOST) {
        if (!code && slot >= 1 && slot <= LO_RELAY_SLOTS && !r->cfg[slot - 1].tunnel && r->wss[slot - 1][0]) {
            r->pending_tunnel = slot;
        } else {
            slot_failed(net, slot, now);
        }
    } else if (event == LO_RELAY_REFUSED && code == 403 && slot >= 1 && slot <= LO_RELAY_SLOTS && r->have[2 - slot]) {
        slot_failed(net, slot, now); /* it does not let us in; another one may */
    } else if (event == LO_RELAY_REFUSED) {
        r->pending_drop = slot;
        r->state = NET_RELAY_REFUSED;
        r->retry_ms = now + RELAY_REFUSED_MS;
        if (!r->why[0]) snprintf(r->why, sizeof(r->why), "%s", code == 486 ? "allocations" : "");
        net->news = true;
    }
}

void gd_net_relay_poll(const struct gd_net *net, struct pollfd *p) {
    if (net->relay.tun_ws) gd_net_ws_poll(net->relay.tun_ws, p);
    else *p = (struct pollfd){.fd = -1};
}

void gd_net_relay_step(struct gd_net *net, short revents, int64_t now) {
    net_relay_t *r = &net->relay;
    if (!r->tun_ws) return;
    gd_net_ws_step(r->tun_ws, revents, now);
    if (r->tun_open && !gd_net_ws_open(r->tun_ws)) {
        int slot = r->tun_slot;
        tun_clear(r);
        slot_failed(net, slot, now);
    }
}

void gd_net_relay_tick(struct gd_net *net, int64_t now) {
    net_relay_t *r = &net->relay;
    if (r->pending_drop) {
        int s = r->pending_drop;
        r->pending_drop = 0;
        if (s == r->tun_slot) tun_clear(r);
        if (net->lo) lo_net_relay_drop(net->lo, s);
        if (r->slot == s) {
            r->slot = 0;
            r->tunnel = false;
        }
    }
    if (r->pending_tunnel) {
        int s = r->pending_tunnel;
        r->pending_tunnel = 0;
        if (s >= 1 && s <= LO_RELAY_SLOTS && r->have[s - 1] && r->wss[s - 1][0]) {
            start_slot(net, s, true, now);
        }
    }
    if (r->pending_udp) {
        int s = r->pending_udp;
        r->pending_udp = 0;
        if (s >= 1 && s <= LO_RELAY_SLOTS && r->have[s - 1]) {
            start_slot(net, s, false, now);
        }
    }
    bool has_link = false;
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (l->used && !l->dead) has_link = true;
    }
    if (r->wanted && !has_link && now - r->last_use_ms >= RELAY_IDLE_MS) {
        r->wanted = false;
        gd_net_relay_stop(net);
        return;
    }
    if (!r->wanted) return;
    refresh_creds(net, now, has_link);
    if (r->tunnel && r->slot > 0 && r->udp_retry_ms && now >= r->udp_retry_ms) {
        r->udp_retry_ms = 0;
        start_slot(net, r->slot, false, now);
    }
    if (r->slot && (r->need_other || (r->hunt && r->have[2 - r->slot]))) {
        const int was = r->slot, other = 3 - was;
        const bool move = r->have[other - 1];
        r->need_other = false;
        r->hunt = !move; /* the only one: made anew, which also shows whether it still answers */
        r->cred_ask_ms = 0;
        if (move || r->have[was - 1]) {
            if (net->lo) lo_net_relay_drop(net->lo, was);
            start_slot(net, move ? other : was, false, now);
        }
    } else if (r->slot == 0 && r->state != NET_RELAY_REFUSED && now >= r->retry_ms) {
        if (r->have[0] || r->have[1]) start_slot(net, r->have[0] ? 1 : 2, false, now);
    }
    /* Send pending "ways" records after 1 s, and when the new relay is there. */
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        const bool ready = gd_net_relay_ready(net);
        if (!l->used || l->dead || !l->stream || !(l->want_way || (l->way_relay && ready))) continue;
        if (!ready && now < l->way_ms && r->state != NET_RELAY_REFUSED) continue;
        l->want_way = false;
        if (ready) l->way_relay = false;
        lo_find_t keys;
        if (gd_net_keys(l->user, l->id, &keys)) {
            uint8_t wn[8];
            gd_net_random(net, wn, sizeof(wn));
            gd_net_send_record(net, "ways", &keys, l->id, wn, l->n, false);
            lo_wipe(&keys, sizeof(keys));
        }
    }
}

static bool parse_endpoint_ip(const char *ep, uint8_t out[4]) {
    if (!ep || !ep[0]) return false;
    char buf[32];
    snprintf(buf, sizeof(buf), "%s", ep);
    char *colon = strrchr(buf, ':');
    if (colon) *colon = '\0';
    struct in_addr ip;
    if (inet_pton(AF_INET, buf, &ip) != 1) return false;
    memcpy(out, &ip, 4);
    return true;
}

static bool is_relay_ip(const struct gd_net *net, const uint8_t ip[4]) {
    for (int k = 0; k < LO_RELAY_SLOTS; ++k) {
        if (net->relay.have[k] && memcmp(net->relay.cfg[k].server.ip, ip, 4) == 0) return true;
    }
    if (net->dir) {
        gd_dir_node_t nodes[GD_DIR_MAX_NODES];
        size_t n = gd_dir_relays(net->dir, nodes);
        for (size_t i = 0; i < n; ++i) {
            uint8_t rip[4];
            if (parse_endpoint_ip(nodes[i].endpoint, rip) && memcmp(rip, ip, 4) == 0) return true;
        }
    }
    return false;
}

const char *gd_net_link_way(const struct gd_net *net, const net_link_t *l) {
    if (!l || !l->stream) return "direct";
    lo_addr_t at;
    if (!lo_stream_way(l->stream, &at)) return "direct";
    if (at.via == 0) return is_relay_ip(net, at.ip) ? "relay" : "direct";
    int idx = at.via - 1;
    return (idx >= 0 && idx < LO_RELAY_SLOTS && net->relay.cfg[idx].tunnel) ? "relay443" : "relay";
}

void gd_net_relay_state(const struct gd_net *net, tr_jb_t *jb) {
    static const char *const st_names[] = {"off", "ready", "lost", "refused"};
    const net_relay_t *r = &net->relay;
    int st = (r->state >= 0 && r->state <= 3) ? r->state : 0;
    tr_jb_kv_obj_begin(jb, "relay");
    tr_jb_kv_str(jb, "state", st_names[st]);
    tr_jb_kv_bool(jb, "tunnel", r->tunnel);
    tr_jb_kv_str(jb, "why", r->why);
    tr_jb_kv_int(jb, "till", r->till);
    tr_jb_obj_end(jb);
    tr_jb_kv_arr_begin(jb, "links");
    for (size_t i = 0; i < NET_LINKS; ++i) {
        const net_link_t *l = &net->link[i];
        if (!l->used || !l->stream || l->dead) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", l->id);
        tr_jb_kv_str(jb, "way", gd_net_link_way(net, l));
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "knocked");
    for (size_t i = 0; i < NET_KNOCKED; ++i) {
        bool met = !net->knocked[i].id[0] || tr_nearby_now_ms() - net->knocked[i].ms > NET_KNOCKED_MS;
        for (size_t k = 0; k < NET_LINKS && !met; ++k) {
            const net_link_t *l = &net->link[k];
            met = l->used && l->stream && !l->dead && strcmp(l->id, net->knocked[i].id) == 0;
        }
        if (!met) tr_jb_str(jb, net->knocked[i].id);
    }
    tr_jb_arr_end(jb);
}
