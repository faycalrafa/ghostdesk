/* TURN client (RFC 8656 / 8489) over UDP or WebSocket tunnel. No sockets, threads or own clock. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"
#include <stdlib.h>

#define TURN_PKT_MAX 1500
#define TURN_ALLOW_MAX 32
#define TURN_PEERS_MAX 32
#define TURN_TX_MAX 16
#define TURN_LIFETIME_S 600
#define PERM_MS (4 * 60 * 1000)
#define CHAN_MS (8 * 60 * 1000)
#define KEEP_UDP_MS 20000
#define KEEP_TUN_MS (4 * 60 * 1000)
#define CHAN_PKT_THRESH 32
#define CHAN_MIN 0x4000u
#define CHAN_MAX 0x7ffeu

enum {
  M_BIND_REQ = 0x0001u, M_BIND_OK = 0x0101u, M_ALLOC_REQ = 0x0003u, M_ALLOC_OK = 0x0103u, M_ALLOC_ERR = 0x0113u,
  M_REFRESH_REQ = 0x0004u, M_REFRESH_OK = 0x0104u, M_SEND_IND = 0x0016u, M_DATA_IND = 0x0017u,
  M_PERM_REQ = 0x0008u, M_PERM_OK = 0x0108u, M_CHAN_REQ = 0x0009u, M_CHAN_OK = 0x0109u,
  A_USER = 0x0006u, A_MI = 0x0008u, A_ERR = 0x0009u, A_CHAN = 0x000cu, A_LIFE = 0x000du,
  A_PEER = 0x0012u, A_DATA = 0x0013u, A_REALM = 0x0014u, A_NONCE = 0x0015u, A_RELAY = 0x0016u, A_TRANS = 0x0019u,
};
enum { T_OFF, T_ASK, T_ALLOC, T_READY, T_LOST, T_FAILED };
enum { TX_ASK = 1, TX_ALLOC, TX_REFRESH, TX_PERM, TX_CHAN };

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xa4, 0x42};
static const int RTO_MS[5] = {250, 500, 1000, 2000, 2000};

typedef struct {
  bool used, perm_ok, chan_ok, perm_wait, chan_wait;
  uint8_t ip[4];
  uint16_t port, chan, chan_port;
  uint32_t pkts;
  int64_t perm_at, chan_at;
} lo_tpeer_t;
typedef struct {
  bool used;
  uint8_t kind, tid[12];
  int peer_idx, tries, stale_tries;
  uint16_t chan;
  int64_t sent_at, due_at;
} lo_ttx_t;
typedef struct {
  lo_relay_t cfg;
  int state, restarts;
  lo_addr_t relayed;
  char realm[128], nonce[128];
  uint8_t key[16];
  bool has_auth;
  uint16_t next_chan;
  int64_t refresh_at, keep_at;
  lo_tpeer_t peers[TURN_PEERS_MAX];
  lo_ttx_t tx[TURN_TX_MAX];
} lo_slot_t;
struct lo_turn {
  lo_slot_t slot[LO_RELAY_SLOTS];
  uint8_t allow[TURN_ALLOW_MAX][4];
  size_t allow_count, allow_next;
};

static uint16_t get16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static bool ct_eq(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}
static void copy_str(char *dst, size_t cap, const char *src, size_t len) {
  size_t n = len < cap - 1 ? len : cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = '\0';
}
static void notify_slot(lo_net_t *net, int slot, int event, int code) {
  if (net->ops.relay) net->ops.relay(net->ops.user, slot, event, code);
}
static void wire_out(lo_net_t *net, int slot, const lo_slot_t *s, const uint8_t *data, size_t len) {
  if (s->cfg.tunnel) { if (net->ops.tunnel) net->ops.tunnel(net->ops.user, slot, data, len); return; }
  lo_addr_t to = s->cfg.server; to.via = 0;
  net->ops.send(net->ops.user, &to, data, len);
}
static struct lo_turn *turn_ensure(lo_net_t *net) {
  if (!net->turn) net->turn = calloc(1, sizeof(*net->turn));
  return net->turn;
}
static bool ip_allowed(const struct lo_turn *t, const uint8_t ip[4]) {
  for (size_t i = 0; i < t->allow_count; i++) if (!memcmp(t->allow[i], ip, 4)) return true;
  return false;
}
static int peer_find(lo_slot_t *s, const uint8_t ip[4]) {
  for (int i = 0; i < TURN_PEERS_MAX; i++) if (s->peers[i].used && !memcmp(s->peers[i].ip, ip, 4)) return i;
  return -1;
}
static int peer_ensure(lo_slot_t *s, const uint8_t ip[4]) {
  int i = peer_find(s, ip), empty = -1, oldest = 0;
  if (i >= 0) return i;
  for (i = 0; i < TURN_PEERS_MAX; i++) {
    if (!s->peers[i].used) { empty = i; break; }
    if (s->peers[i].perm_at < s->peers[oldest].perm_at) oldest = i;
  }
  i = empty >= 0 ? empty : oldest;
  memset(&s->peers[i], 0, sizeof(s->peers[i]));
  s->peers[i].used = true; memcpy(s->peers[i].ip, ip, 4);
  return i;
}
static void derive_key(lo_slot_t *s) {
  char buf[96 + 128 + 128 + 4];
  size_t ul = strlen(s->cfg.user), rl = strlen(s->realm), pl = strlen(s->cfg.pass);
  memcpy(buf, s->cfg.user, ul); buf[ul] = ':';
  memcpy(buf + ul + 1, s->realm, rl); buf[ul + 1 + rl] = ':';
  memcpy(buf + ul + 1 + rl + 1, s->cfg.pass, pl);
  lo_md5(buf, ul + 1 + rl + 1 + pl, s->key);
  lo_wipe(buf, ul + 1 + rl + 1 + pl);
  s->has_auth = true;
}
static size_t attr_put(uint8_t *buf, size_t at, size_t cap, uint16_t type, const void *val, size_t len) {
  size_t pad = (4 - (len & 3u)) & 3u;
  if (at + 4 + len + pad > cap) return 0;
  put16(buf + at, type); put16(buf + at + 2, (uint16_t)len);
  if (len) memcpy(buf + at + 4, val, len);
  if (pad) memset(buf + at + 4 + len, 0, pad);
  return at + 4 + len + pad;
}
static size_t attr_xor_addr(uint8_t *buf, size_t at, size_t cap, uint16_t type, const uint8_t ip[4], uint16_t port) {
  uint8_t v[8] = {0, 0x01};
  put16(v + 2, (uint16_t)(port ^ 0x2112u));
  for (int i = 0; i < 4; i++) v[4 + i] = ip[i] ^ COOKIE[i];
  return attr_put(buf, at, cap, type, v, sizeof(v));
}
static size_t stun_begin(uint8_t *buf, uint16_t type, const uint8_t tid[12]) {
  put16(buf, type); put16(buf + 2, 0); memcpy(buf + 4, COOKIE, 4); memcpy(buf + 8, tid, 12);
  return 20;
}
static size_t stun_sign(uint8_t *buf, size_t at, size_t cap, const lo_slot_t *s) {
  uint8_t mac[20];
  at = attr_put(buf, at, cap, A_USER, s->cfg.user, strlen(s->cfg.user));
  if (at) at = attr_put(buf, at, cap, A_REALM, s->realm, strlen(s->realm));
  if (at) at = attr_put(buf, at, cap, A_NONCE, s->nonce, strlen(s->nonce));
  if (!at || at + 24 > cap) return 0;
  put16(buf + 2, (uint16_t)(at + 24 - 20));
  lo_hmac_sha1(s->key, 16, buf, at, mac);
  return attr_put(buf, at, cap, A_MI, mac, 20);
}
static bool verify_mi(const uint8_t *data, size_t msg_len, size_t mi_off, const uint8_t key[16]) {
  uint8_t tmp[TURN_PKT_MAX], mac[20];
  if (mi_off < 20 || mi_off + 24 > msg_len || mi_off > sizeof(tmp)) return false;
  memcpy(tmp, data, mi_off); put16(tmp + 2, (uint16_t)(mi_off + 24 - 20));
  lo_hmac_sha1(key, 16, tmp, mi_off, mac);
  return ct_eq(mac, data + mi_off + 4, 20);
}
static void tx_clear_all(lo_slot_t *s) {
  memset(s->tx, 0, sizeof(s->tx));
  for (int i = 0; i < TURN_PEERS_MAX; i++) s->peers[i].perm_wait = s->peers[i].chan_wait = false;
}
static void tx_send(lo_net_t *net, int slot, lo_slot_t *s, const lo_ttx_t *tx) {
  uint8_t buf[TURN_PKT_MAX], v[4] = {17, 0, 0, 0};
  size_t at = 0;
  if (tx->kind == TX_ASK || tx->kind == TX_ALLOC) {
    at = attr_put(buf, stun_begin(buf, M_ALLOC_REQ, tx->tid), sizeof(buf), A_TRANS, v, 4);
    put32(v, TURN_LIFETIME_S);
    if (at) at = attr_put(buf, at, sizeof(buf), A_LIFE, v, 4);
    if (at && tx->kind == TX_ALLOC) at = stun_sign(buf, at, sizeof(buf), s);
    else if (at) put16(buf + 2, (uint16_t)(at - 20));
  } else if (tx->kind == TX_REFRESH) {
    put32(v, TURN_LIFETIME_S);
    at = attr_put(buf, stun_begin(buf, M_REFRESH_REQ, tx->tid), sizeof(buf), A_LIFE, v, 4);
    if (at) at = stun_sign(buf, at, sizeof(buf), s);
  } else if (tx->kind == TX_PERM) {
    at = attr_xor_addr(buf, stun_begin(buf, M_PERM_REQ, tx->tid), sizeof(buf), A_PEER, s->peers[tx->peer_idx].ip, 0);
    if (at) at = stun_sign(buf, at, sizeof(buf), s);
  } else if (tx->kind == TX_CHAN) {
    put16(v, tx->chan); v[2] = v[3] = 0;
    at = attr_put(buf, stun_begin(buf, M_CHAN_REQ, tx->tid), sizeof(buf), A_CHAN, v, 4);
    if (at) at = attr_xor_addr(buf, at, sizeof(buf), A_PEER, s->peers[tx->peer_idx].ip, s->peers[tx->peer_idx].port);
    if (at) at = stun_sign(buf, at, sizeof(buf), s);
  }
  if (at) wire_out(net, slot, s, buf, at);
}
static bool tx_start(lo_net_t *net, int slot, lo_slot_t *s, uint8_t kind, int peer_idx, uint16_t chan) {
  int i = 0;
  while (i < TURN_TX_MAX && s->tx[i].used) i++;
  if (i == TURN_TX_MAX) return false;
  lo_ttx_t *tx = &s->tx[i];
  memset(tx, 0, sizeof(*tx));
  tx->used = true; tx->kind = kind; tx->peer_idx = peer_idx; tx->chan = chan; tx->sent_at = -1;
  net->ops.random(net->ops.user, tx->tid, 12);
  if (kind == TX_PERM) s->peers[peer_idx].perm_wait = true;
  if (kind == TX_CHAN) s->peers[peer_idx].chan_wait = true;
  tx_send(net, slot, s, tx);
  return true;
}
static uint16_t alloc_chan(lo_slot_t *s) {
  for (uint32_t k = 0; k < (CHAN_MAX - CHAN_MIN + 1); k++) {
    uint16_t c = (s->next_chan < CHAN_MIN || s->next_chan > CHAN_MAX) ? CHAN_MIN : s->next_chan;
    s->next_chan = (uint16_t)(c == CHAN_MAX ? CHAN_MIN : (unsigned)c + 1u);
    bool used = false;
    for (int i = 0; i < TURN_PEERS_MAX; i++) if (s->peers[i].used && s->peers[i].chan == c) used = true;
    if (!used) return c;
  }
  return 0;
}
static void restart_alloc(lo_net_t *net, int slot, lo_slot_t *s, int code) {
  tx_clear_all(s); memset(&s->relayed, 0, sizeof(s->relayed));
  for (int i = 0; i < TURN_PEERS_MAX; i++) {
    s->peers[i].perm_ok = s->peers[i].chan_ok = false; s->peers[i].perm_at = 0; s->peers[i].chan = s->peers[i].chan_port = 0;
  }
  if (++s->restarts > 3) { s->state = T_FAILED; notify_slot(net, slot, LO_RELAY_REFUSED, code); return; }
  s->state = s->has_auth ? T_ALLOC : T_ASK;
  tx_start(net, slot, s, s->has_auth ? TX_ALLOC : TX_ASK, -1, 0);
}
static void maybe_bind_chan(lo_net_t *net, int slot, lo_slot_t *s, int idx) {
  lo_tpeer_t *p = &s->peers[idx];
  if (s->state != T_READY || p->pkts <= CHAN_PKT_THRESH || p->chan || p->chan_wait || !p->port) return;
  uint16_t c = alloc_chan(s);
  if (c) {
    p->chan = c; p->chan_port = p->port;
    if (!tx_start(net, slot, s, TX_CHAN, idx, c)) { p->chan = 0; p->chan_port = 0; }
  }
}

bool lo_net_relay_set(lo_net_t *net, int slot, const lo_relay_t *cfg) {
  if (!net || !cfg || slot < 1 || slot > LO_RELAY_SLOTS || (!cfg->tunnel && !cfg->server.port)) return false;
  struct lo_turn *t = turn_ensure(net);
  if (!t) return false;
  lo_net_relay_drop(net, slot);
  lo_slot_t *s = &t->slot[slot - 1];
  s->cfg = *cfg; s->cfg.server.via = 0;
  s->cfg.user[sizeof(s->cfg.user) - 1] = s->cfg.pass[sizeof(s->cfg.pass) - 1] = '\0';
  s->state = T_ASK; s->next_chan = CHAN_MIN;
  for (size_t i = 0; i < t->allow_count; i++) peer_ensure(s, t->allow[i]);
  tx_start(net, slot, s, TX_ASK, -1, 0);
  return true;
}
void lo_net_relay_drop(lo_net_t *net, int slot) {
  if (!net || !net->turn || slot < 1 || slot > LO_RELAY_SLOTS) return;
  lo_slot_t *s = &net->turn->slot[slot - 1];
  if (s->state == T_READY && s->has_auth) {
    uint8_t buf[TURN_PKT_MAX], tid[12], v[4] = {0};
    net->ops.random(net->ops.user, tid, 12);
    size_t at = attr_put(buf, stun_begin(buf, M_REFRESH_REQ, tid), sizeof(buf), A_LIFE, v, 4);
    if (at) at = stun_sign(buf, at, sizeof(buf), s);
    if (at) wire_out(net, slot, s, buf, at);
  }
  lo_wipe(s, sizeof(*s));
}
bool lo_net_relay_at(const lo_net_t *net, int slot, lo_addr_t *out) {
  if (!net || !net->turn || slot < 1 || slot > LO_RELAY_SLOTS) return false;
  const lo_slot_t *s = &net->turn->slot[slot - 1];
  if (s->state != T_READY || !s->relayed.port) return false;
  if (out) *out = s->relayed;
  return true;
}
void lo_net_relay_allow(lo_net_t *net, const lo_addr_t *peer) {
  static const uint8_t ZERO[4] = {0};
  if (!net || !peer || !memcmp(peer->ip, ZERO, 4)) return;
  struct lo_turn *t = turn_ensure(net);
  if (!t) return;
  if (!ip_allowed(t, peer->ip))
    memcpy(t->allow[t->allow_count < TURN_ALLOW_MAX ? t->allow_count++ : (t->allow_next++ % TURN_ALLOW_MAX)], peer->ip, 4);
  for (int i = 0; i < LO_RELAY_SLOTS; i++) {
    lo_slot_t *s = &t->slot[i];
    if (s->state == T_OFF) continue;
    int p = peer_ensure(s, peer->ip);
    if (s->state == T_READY && !s->peers[p].perm_wait && !s->peers[p].perm_ok)
      tx_start(net, i + 1, s, TX_PERM, p, 0);
  }
}
void lo_send(lo_net_t *net, const lo_addr_t *to, const uint8_t *data, size_t len) {
  if (!to || !to->via) { net->ops.send(net->ops.user, to, data, len); return; }
  if (!net->turn || to->via > LO_RELAY_SLOTS || len > TURN_PKT_MAX - 4) return;
  int slot = to->via; lo_slot_t *s = &net->turn->slot[slot - 1];
  if (s->state != T_READY) return;
  int pi = peer_find(s, to->ip);
  if (pi >= 0) {
    s->peers[pi].pkts++; s->peers[pi].port = to->port;
    if (s->peers[pi].chan_ok && s->peers[pi].chan) {
      if (s->peers[pi].chan_port == to->port) {
        uint8_t buf[TURN_PKT_MAX];
        put16(buf, s->peers[pi].chan); put16(buf + 2, (uint16_t)len);
        if (len) memcpy(buf + 4, data, len);
        wire_out(net, slot, s, buf, 4 + len);
        return;
      }
      s->peers[pi].chan_ok = false; s->peers[pi].chan = 0; s->peers[pi].chan_port = 0;
    }
    maybe_bind_chan(net, slot, s, pi);
  }
  uint8_t buf[TURN_PKT_MAX];
  put16(buf, M_SEND_IND); memcpy(buf + 4, COOKIE, 4); net->ops.random(net->ops.user, buf + 8, 12);
  size_t at = attr_xor_addr(buf, 20, sizeof(buf), A_PEER, to->ip, to->port);
  if (at) at = attr_put(buf, at, sizeof(buf), A_DATA, data, len);
  if (at) { put16(buf + 2, (uint16_t)(at - 20)); wire_out(net, slot, s, buf, at); }
}

typedef struct {
  int err; uint32_t life;
  bool has_life, has_relay, has_peer, has_data, has_realm, has_nonce, has_mi;
  lo_addr_t relay, peer;
  const uint8_t *data, *realm, *nonce;
  size_t data_len, realm_len, nonce_len, mi_off;
} stun_attrs_t;

static bool parse_xor_addr(const uint8_t *v, size_t n, lo_addr_t *out) {
  if (n < 8 || v[1] != 0x01) return false;
  out->port = (uint16_t)(get16(v + 2) ^ 0x2112u); out->via = 0;
  for (int i = 0; i < 4; i++) out->ip[i] = v[4 + i] ^ COOKIE[i];
  return out->port != 0;
}
static bool parse_attrs(const uint8_t *p, size_t msg_len, stun_attrs_t *a) {
  memset(a, 0, sizeof(*a));
  for (size_t at = 20; at + 4 <= msg_len;) {
    uint16_t type = get16(p + at), len = get16(p + at + 2);
    if (len > msg_len - (at + 4)) return false;
    const uint8_t *v = p + at + 4;
    if (type == A_ERR && len >= 4) a->err = (v[2] & 7) * 100 + v[3];
    else if (type == A_LIFE && len == 4) { a->life = get32(v); a->has_life = true; }
    else if (type == A_RELAY && parse_xor_addr(v, len, &a->relay)) a->has_relay = true;
    else if (type == A_PEER && parse_xor_addr(v, len, &a->peer)) a->has_peer = true;
    else if (type == A_DATA) { a->data = v; a->data_len = len; a->has_data = true; }
    else if (type == A_REALM) { a->realm = v; a->realm_len = len; a->has_realm = true; }
    else if (type == A_NONCE) { a->nonce = v; a->nonce_len = len; a->has_nonce = true; }
    else if (type == A_MI && len == 20 && !a->has_mi) { a->has_mi = true; a->mi_off = at; }
    size_t step = 4 + ((size_t)(len + 3) & ~(size_t)3);
    if (step > msg_len - at) break;
    at += step;
  }
  return true;
}
static void deliver_peer(lo_net_t *net, int slot, lo_slot_t *s, const uint8_t ip[4], uint16_t port,
                         const uint8_t *data, size_t len) {
  if (!len || !ip_allowed(net->turn, ip)) return;
  int pi = peer_find(s, ip);
  if (pi >= 0) { s->peers[pi].pkts++; s->peers[pi].port = port; maybe_bind_chan(net, slot, s, pi); }
  lo_addr_t from = {.port = port, .via = (uint8_t)slot};
  memcpy(from.ip, ip, 4);
  lo_net_input(net, data, len, &from, net->now);
}
static void handle_tx_reply(lo_net_t *net, int slot, lo_slot_t *s, int ti, uint16_t type,
                            const uint8_t *data, size_t msg_len, const stun_attrs_t *a) {
  lo_ttx_t tx = s->tx[ti];
  bool is_err = (type & 0x0110u) == 0x0110u;
  if (a->has_mi && s->has_auth && !verify_mi(data, msg_len, a->mi_off, s->key)) return;
  if (tx.kind == TX_ASK) {
    if (type == M_ALLOC_ERR && a->err == 401 && a->has_realm && a->has_nonce) {
      copy_str(s->realm, sizeof(s->realm), (const char *)a->realm, a->realm_len);
      copy_str(s->nonce, sizeof(s->nonce), (const char *)a->nonce, a->nonce_len);
      derive_key(s); memset(&s->tx[ti], 0, sizeof(s->tx[ti]));
      s->state = T_ALLOC; tx_start(net, slot, s, TX_ALLOC, -1, 0);
    } else if (type == M_ALLOC_ERR && (a->err == 486 || a->err == 403)) {
      tx_clear_all(s); s->state = T_FAILED; notify_slot(net, slot, LO_RELAY_REFUSED, a->err);
    }
    return;
  }
  if (is_err && a->err == 438 && a->has_nonce && tx.stale_tries < 3) {
    if (a->has_realm) { copy_str(s->realm, sizeof(s->realm), (const char *)a->realm, a->realm_len); derive_key(s); }
    copy_str(s->nonce, sizeof(s->nonce), (const char *)a->nonce, a->nonce_len);
    s->tx[ti].stale_tries++; s->tx[ti].tries = 0; s->tx[ti].sent_at = net->now; s->tx[ti].due_at = net->now + RTO_MS[0];
    tx_send(net, slot, s, &s->tx[ti]);
    return;
  }
  if (tx.kind == TX_ALLOC && is_err && a->err != 486 && a->err != 403 && a->err != 441 && a->err != 437) {
    tx_clear_all(s); s->state = T_LOST; notify_slot(net, slot, LO_RELAY_LOST, a->err); return; /* 401: it knows our credential no more */
  }
  if (!a->has_mi) return;
  if (is_err && (a->err == 441 || a->err == 437)) { restart_alloc(net, slot, s, a->err); return; }
  if (is_err && (a->err == 486 || a->err == 403)) {
    tx_clear_all(s); s->state = T_FAILED; notify_slot(net, slot, LO_RELAY_REFUSED, a->err); return;
  }
  memset(&s->tx[ti], 0, sizeof(s->tx[ti]));
  uint32_t life = a->has_life ? a->life : TURN_LIFETIME_S;
  life = life < 10 ? 10 : life > 3600 ? 3600 : life;
  if (tx.kind == TX_ALLOC && type == M_ALLOC_OK && a->has_relay) {
    s->relayed = a->relay; s->restarts = 0; s->state = T_READY;
    s->refresh_at = net->now + (int64_t)(life / 2) * 1000;
    s->keep_at = net->now + (s->cfg.tunnel ? KEEP_TUN_MS : KEEP_UDP_MS);
    notify_slot(net, slot, LO_RELAY_READY, 0);
  } else if (tx.kind == TX_REFRESH && type == M_REFRESH_OK) s->refresh_at = net->now + (int64_t)(life / 2) * 1000;
  else if (tx.kind == TX_PERM) {
    s->peers[tx.peer_idx].perm_wait = false;
    if (type == M_PERM_OK) { s->peers[tx.peer_idx].perm_ok = true; s->peers[tx.peer_idx].perm_at = net->now; }
  } else if (tx.kind == TX_CHAN) {
    s->peers[tx.peer_idx].chan_wait = false;
    if (type == M_CHAN_OK) { s->peers[tx.peer_idx].chan_ok = true; s->peers[tx.peer_idx].chan_at = net->now; }
    else { s->peers[tx.peer_idx].chan = 0; s->peers[tx.peer_idx].chan_port = 0; s->peers[tx.peer_idx].chan_ok = false; }
  }
}

bool lo_turn_input(lo_net_t *net, int slot, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (!net || !net->turn || !data || !len) return false;
  if (!slot) {
    for (int i = 0; i < LO_RELAY_SLOTS; i++) {
      const lo_slot_t *c = &net->turn->slot[i];
      if (c->state != T_OFF && !c->cfg.tunnel && from && lo_addr_same(&c->cfg.server, from)) { slot = i + 1; break; }
    }
    if (!slot) return false;
  } else if (slot < 1 || slot > LO_RELAY_SLOTS) return false;
  lo_slot_t *s = &net->turn->slot[slot - 1];
  if (s->state == T_OFF) return false;
  if ((data[0] & 0xc0u) == 0x40u) {
    if (s->state != T_READY || len < 4) return true;
    uint16_t chan = get16(data), plen = get16(data + 2);
    if ((size_t)4 + plen > len) return true;
    for (int i = 0; i < TURN_PEERS_MAX; i++)
      if (s->peers[i].used && s->peers[i].chan_ok && s->peers[i].chan == chan) {
        deliver_peer(net, slot, s, s->peers[i].ip, s->peers[i].chan_port, data + 4, plen); break;
      }
    return true;
  }
  if ((data[0] & 0xc0u) != 0x00u || len < 20 || memcmp(data + 4, COOKIE, 4)) return false;
  uint16_t type = get16(data), body = get16(data + 2);
  if ((body & 3u) || (size_t)20 + body > len || type == M_BIND_OK) return true;
  stun_attrs_t a;
  if (!parse_attrs(data, (size_t)20 + body, &a)) return true;
  if (type == M_DATA_IND) {
    if (s->state == T_READY && a.has_peer && a.has_data) deliver_peer(net, slot, s, a.peer.ip, a.peer.port, a.data, a.data_len);
    return true;
  }
  for (int i = 0; i < TURN_TX_MAX; i++)
    if (s->tx[i].used && !memcmp(s->tx[i].tid, data + 8, 12)) { handle_tx_reply(net, slot, s, i, type, data, (size_t)20 + body, &a); return true; }
  return true;
}
void lo_net_tunnel_input(lo_net_t *net, int slot, const uint8_t *data, size_t len, int64_t now_ms) {
  if (!net || !data || !len) return;
  net->now = now_ms; lo_turn_input(net, slot, data, len, NULL);
}
int64_t lo_turn_tick(lo_net_t *net) {
  if (!net || !net->turn) return INT64_MAX;
  int64_t next = INT64_MAX, now = net->now;
  for (int si = 0; si < LO_RELAY_SLOTS; si++) {
    lo_slot_t *s = &net->turn->slot[si];
    if (s->state == T_OFF || s->state == T_LOST || s->state == T_FAILED) continue;
    bool ref_wait = false;
    for (int i = 0; i < TURN_TX_MAX; i++) {
      lo_ttx_t *tx = &s->tx[i];
      if (!tx->used) continue;
      if (tx->sent_at < 0) { tx->sent_at = now; tx->due_at = now + RTO_MS[0]; }
      if (now >= tx->due_at) {
        if (tx->tries >= 4) {
          uint8_t kind = tx->kind; int pi = tx->peer_idx; memset(tx, 0, sizeof(*tx));
          if (kind == TX_ASK || kind == TX_ALLOC || kind == TX_REFRESH) {
            tx_clear_all(s); s->state = T_LOST; notify_slot(net, si + 1, LO_RELAY_LOST, 0); break;
          } else if (kind == TX_PERM) s->peers[pi].perm_wait = false;
          else if (kind == TX_CHAN) { s->peers[pi].chan_wait = false; s->peers[pi].chan = s->peers[pi].chan_port = 0; }
          continue;
        }
        tx->tries++; tx->sent_at = now; tx->due_at = now + RTO_MS[tx->tries];
        tx_send(net, si + 1, s, tx);
      }
      if (tx->kind == TX_REFRESH) ref_wait = true;
      if (tx->due_at < next) next = tx->due_at;
    }
    if (s->state != T_READY) continue;
    if (!ref_wait && now >= s->refresh_at) tx_start(net, si + 1, s, TX_REFRESH, -1, 0);
    if (s->refresh_at > now && s->refresh_at < next) next = s->refresh_at;
    if (now >= s->keep_at) {
      uint8_t pkt[20], tid[12]; net->ops.random(net->ops.user, tid, 12); stun_begin(pkt, M_BIND_REQ, tid);
      wire_out(net, si + 1, s, pkt, sizeof(pkt)); s->keep_at = now + (s->cfg.tunnel ? KEEP_TUN_MS : KEEP_UDP_MS);
    }
    if (s->keep_at < next) next = s->keep_at;
    for (int i = 0; i < TURN_PEERS_MAX; i++) {
      lo_tpeer_t *p = &s->peers[i];
      if (!p->used) continue;
      if (!p->perm_wait && (!p->perm_ok || now >= p->perm_at + PERM_MS)) tx_start(net, si + 1, s, TX_PERM, i, 0);
      else if (p->perm_ok && p->perm_at + PERM_MS < next) next = p->perm_at + PERM_MS;
      if (p->chan_ok && !p->chan_wait && now >= p->chan_at + CHAN_MS) tx_start(net, si + 1, s, TX_CHAN, i, p->chan);
      else if (p->chan_ok && p->chan_at + CHAN_MS < next) next = p->chan_at + CHAN_MS;
    }
  }
  return next;
}
void lo_turn_free(lo_net_t *net) {
  if (!net || !net->turn) return;
  lo_wipe(net->turn, sizeof(*net->turn)); free(net->turn); net->turn = NULL;
}
