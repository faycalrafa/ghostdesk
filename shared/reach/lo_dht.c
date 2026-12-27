/* Mainline DHT, client only (BEP 5, BEP 43, BEP 44): lookups, get and put of mutable items. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>

#include "../third_party/monocypher/optional/monocypher-ed25519.h"

#define K 8
#define QUERY_MS 1500
#define LOOKUP_MS 12000
#define RATE 40 /* packets a second */

typedef enum { Q_PING, Q_FIND, Q_GET, Q_PUT } query_t;

static bool take_token(lo_net_t *net) {
  int64_t gained = (net->now - net->tokens_at) * RATE; /* thousandths of a packet */
  net->tokens_at = net->now;
  if (gained > 0) net->tokens_milli += gained;
  if (net->tokens_milli > RATE * 1000) net->tokens_milli = RATE * 1000;
  if (net->tokens_milli < 1000) return false;
  net->tokens_milli -= 1000;
  return true;
}

/* What BEP 44 signs: 4:salt<salt>3:seqi<seq>e1:v<value>. */
static size_t signed_bytes(const char *salt, int64_t seq, const uint8_t *value, size_t len, uint8_t *out, size_t cap) {
  lo_bw_t w = {out, cap, 0, false};
  if (salt[0]) {
    lo_ben_put_key(&w, "salt");
    lo_ben_put_key(&w, salt);
  }
  lo_ben_put_key(&w, "seq");
  lo_ben_put_int(&w, seq);
  lo_ben_put_key(&w, "v");
  lo_ben_put_str(&w, value, len);
  return w.bad ? 0 : w.len;
}

/* Keys in each dictionary are in sorted order, as bencode asks. */
static void send_query(lo_net_t *net, const lo_addr_t *to, query_t q, const uint8_t tid[4], const lo_lookup_t *l,
                       const lo_cand_t *c) {
  static const char *const name[] = {"ping", "find_node", "get", "put"};
  uint8_t packet[1400];
  lo_bw_t w = {packet, sizeof(packet), 0, false};
  lo_bw_text(&w, "d1:ad");
  lo_ben_put_key(&w, "id");
  lo_ben_put_str(&w, net->id, 20);
  if (q == Q_PUT) {
    uint8_t msg[LO_DHT_VALUE_MAX + 96], sig[64];
    size_t n = signed_bytes(l->salt, l->seq, l->value, l->len, msg, sizeof(msg));
    crypto_ed25519_sign(sig, l->secret, msg, n);
    lo_ben_put_key(&w, "k");
    lo_ben_put_str(&w, l->public_key, 32);
    lo_ben_put_key(&w, "salt");
    lo_ben_put_key(&w, l->salt);
    lo_ben_put_key(&w, "seq");
    lo_ben_put_int(&w, l->seq);
    lo_ben_put_key(&w, "sig");
    lo_ben_put_str(&w, sig, 64);
    lo_ben_put_key(&w, "token");
    lo_ben_put_str(&w, c->token, c->token_len);
    lo_ben_put_key(&w, "v");
    lo_ben_put_str(&w, l->value, l->len);
  } else if (q != Q_PING) {
    lo_ben_put_key(&w, "target");
    lo_ben_put_str(&w, l->target, 20);
  }
  lo_bw_text(&w, "e");
  lo_ben_put_key(&w, "q");
  lo_ben_put_key(&w, name[q]);
  lo_ben_put_key(&w, "ro");
  lo_ben_put_int(&w, 1);
  lo_ben_put_key(&w, "t");
  lo_ben_put_str(&w, tid, 4);
  lo_ben_put_key(&w, "y");
  lo_ben_put_key(&w, "q");
  lo_bw_text(&w, "e");
  if (!w.bad) net->ops.send(net->ops.user, to, packet, w.len);
}

void lo_net_dht_add(lo_net_t *net, const lo_addr_t *node) {
  for (size_t i = 0; i < net->boot_count; i++)
    if (lo_addr_same(&net->boot[i], node)) return;
  if (net->boot_count < LO_BOOT_MAX) net->boot[net->boot_count++] = *node;
}

void lo_net_dht_ping(lo_net_t *net, const lo_addr_t *node) {
  unsigned i = net->ping_next++ % LO_PINGS;
  net->pings[i].used = true;
  net->pings[i].addr = *node;
  net->ops.random(net->ops.user, net->pings[i].tid, 4);
  send_query(net, node, Q_PING, net->pings[i].tid, NULL, NULL);
}

static bool start(lo_net_t *net, lo_lookup_t *l, const uint8_t public_key[32], const char *salt) {
  int slot = 0;
  while (slot < LO_LOOKUPS && net->lookups[slot]) slot++;
  if (slot == LO_LOOKUPS || strlen(salt) >= sizeof(l->salt)) return false;
  uint8_t text[32 + sizeof(l->salt)];
  memcpy(text, public_key, 32);
  memcpy(text + 32, salt, strlen(salt));
  lo_dht_sha1(text, 32 + strlen(salt), l->target);
  memcpy(l->public_key, public_key, 32);
  snprintf(l->salt, sizeof(l->salt), "%s", salt);
  l->started = -1;
  for (size_t i = 0; i < net->good_count; i++) lo_dht_cand_add(l, net->good[i].id, &net->good[i].addr);
  for (size_t i = 0; i < net->boot_count; i++) lo_dht_cand_add(l, NULL, &net->boot[i]);
  net->lookups[slot] = l;
  return true;
}

bool lo_net_dht_get(lo_net_t *net, const uint8_t public_key[32], const char *salt, lo_dht_done_t done, void *user) {
  lo_lookup_t *l = calloc(1, sizeof(*l));
  if (!l) return false;
  l->done = done;
  l->user = user;
  if (start(net, l, public_key, salt)) return true;
  free(l);
  return false;
}

bool lo_net_dht_put(lo_net_t *net, const uint8_t sign_seed[32], const char *salt, const uint8_t *value, size_t len,
                    int64_t seq, lo_dht_done_t done, void *user) {
  if (!len || len > LO_DHT_VALUE_MAX) return false;
  lo_lookup_t *l = calloc(1, sizeof(*l));
  if (!l) return false;
  uint8_t seed[32], public_key[32];
  memcpy(seed, sign_seed, 32); /* the key pair function wipes its seed */
  crypto_ed25519_key_pair(l->secret, public_key, seed);
  memcpy(l->value, value, len);
  l->len = len;
  l->seq = seq;
  l->is_put = true;
  l->done = done;
  l->user = user;
  if (start(net, l, public_key, salt)) return true;
  lo_wipe(l, sizeof(*l));
  free(l);
  return false;
}

/* A found item counts only with our key and a right signature; the highest seq wins. */
static void take_item(lo_lookup_t *l, lo_ben_t r) {
  lo_ben_t k, sig, v, seq;
  const uint8_t *kp, *sp, *vp;
  size_t kn, sn, vn;
  int64_t number;
  if (l->is_put || !lo_ben_dict(r, "v", &v) || !lo_ben_str(v, &vp, &vn) || !vn || vn > LO_DHT_VALUE_MAX) return;
  if (!lo_ben_dict(r, "k", &k) || !lo_ben_str(k, &kp, &kn) || kn != 32 || memcmp(kp, l->public_key, 32)) return;
  if (!lo_ben_dict(r, "sig", &sig) || !lo_ben_str(sig, &sp, &sn) || sn != 64) return;
  if (!lo_ben_dict(r, "seq", &seq) || !lo_ben_int(seq, &number) || number < 0) return;
  uint8_t msg[LO_DHT_VALUE_MAX + 96];
  size_t n = signed_bytes(l->salt, number, vp, vn, msg, sizeof(msg));
  if (!n || crypto_ed25519_check(sp, l->public_key, msg, n) != 0) return;
  l->copies++;
  if (l->len && number <= l->seq) return;
  memcpy(l->value, vp, vn);
  l->len = vn;
  l->seq = number;
}

static void take_nodes(lo_net_t *net, lo_lookup_t *l, lo_ben_t r) {
  lo_ben_t nodes;
  const uint8_t *p;
  size_t n;
  if (!lo_ben_dict(r, "nodes", &nodes) || !lo_ben_str(nodes, &p, &n) || n % 26) return;
  for (size_t i = 0; i < n && i < 26 * 16; i += 26) {
    lo_addr_t a;
    memcpy(a.ip, p + i + 20, 4);
    a.port = (uint16_t)(p[i + 24] << 8 | p[i + 25]);
    if (!a.port || (!net->ops.local_ok && !lo_addr_public(&a))) continue;
    lo_dht_cand_add(l, p + i, &a);
  }
}

/* The "ip" field of an answer (BEP 42): what the other side sees. STUN is trusted more. */
static void take_ip(lo_net_t *net, lo_ben_t message) {
  lo_ben_t ip;
  const uint8_t *p;
  size_t n;
  if (net->outside_from_stun || !lo_ben_dict(message, "ip", &ip) || !lo_ben_str(ip, &p, &n) || n != 6) return;
  lo_addr_t a;
  memcpy(a.ip, p, 4);
  a.port = (uint16_t)(p[4] << 8 | p[5]);
  if (!a.port || (net->has_outside && lo_addr_same(&a, &net->outside))) return;
  if (!net->ops.local_ok && !lo_addr_public(&a)) return;
  net->outside = a;
  net->has_outside = true;
  if (net->ops.outside) net->ops.outside(net->ops.user, &a);
}

void lo_dht_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  lo_ben_t m, y, t, r, id, token;
  const uint8_t *yp, *tp, *idp = NULL, *p;
  size_t yn, tn, idn = 0, n;
  if (!lo_ben_parse(data, len, &m) || !lo_ben_dict(m, "y", &y) || !lo_ben_str(y, &yp, &yn) || yn != 1) return;
  if ((*yp != 'r' && *yp != 'e') || !lo_ben_dict(m, "t", &t) || !lo_ben_str(t, &tp, &tn) || tn != 4) return;
  bool good = *yp == 'r' && lo_ben_dict(m, "r", &r) && lo_ben_dict(r, "id", &id) && lo_ben_str(id, &idp, &idn) && idn == 20;

  for (int i = 0; i < LO_PINGS; i++) {
    if (!net->pings[i].used || memcmp(net->pings[i].tid, tp, 4) || !lo_addr_same(&net->pings[i].addr, from)) continue;
    net->pings[i].used = false;
    if (good) lo_dht_good_add(net, idp, from);
    return;
  }
  for (int s = 0; s < LO_LOOKUPS; s++) {
    lo_lookup_t *l = net->lookups[s];
    if (!l) continue;
    for (size_t i = 0; i < l->count; i++) {
      lo_cand_t *c = &l->cand[i];
      /* Only the right transaction id from the right address. */
      if (memcmp(c->tid, tp, 4) || !lo_addr_same(&c->addr, from)) continue;
      if (c->put == 1) {
        c->put = good ? 2 : 3;
      } else if (c->state == LO_C_SENT || c->state == LO_C_FAILED) {
        if (!good) {
          c->state = LO_C_FAILED;
          return;
        }
        take_ip(net, m);
        lo_dht_good_add(net, idp, from);
        take_item(l, r);
        if (lo_ben_dict(r, "token", &token) && lo_ben_str(token, &p, &n) && n && n <= sizeof(c->token)) {
          memcpy(c->token, p, n);
          c->token_len = (uint8_t)n;
        }
        if (c->has_id) {
          c->state = LO_C_DONE;
          take_nodes(net, l, r);
        } else { /* a start node: its id is known now, so it gets its place and a real query */
          c->state = LO_C_NEW;
          lo_dht_cand_named(l, i, idp);
          take_nodes(net, l, r);
        }
      }
      return;
    }
  }
}

/* Sends what is due; true when the search part has ended. */
static bool search(lo_net_t *net, lo_lookup_t *l, int64_t *next) {
  int flying = 0, near = 0, answered = 0;
  bool open = false;
  for (size_t i = 0; i < l->count; i++) {
    lo_cand_t *c = &l->cand[i];
    if (c->state == LO_C_SENT && net->now - c->sent >= QUERY_MS) {
      c->state = LO_C_FAILED;
      lo_dht_good_drop(net, &c->addr);
    }
    if (c->state == LO_C_SENT) flying++;
  }
  if (net->now - l->started >= LOOKUP_MS) return true;
  for (size_t i = 0; i < l->count; i++) {
    lo_cand_t *c = &l->cand[i];
    if (c->state == LO_C_FAILED) continue;
    /* The 8 nearest, and start nodes while too few have answered. */
    if (c->has_id ? near++ >= K : answered >= K) continue;
    if (c->state == LO_C_DONE) {
      answered++;
      continue;
    }
    open = true;
    if (c->state == LO_C_NEW && flying < K) {
      if (!take_token(net)) {
        *next = net->now + 1000 / RATE;
        continue;
      }
      c->state = LO_C_SENT;
      c->sent = net->now;
      flying++;
      net->ops.random(net->ops.user, c->tid, 4);
      send_query(net, &c->addr, c->has_id ? Q_GET : Q_FIND, c->tid, l, c);
    }
    if (c->state == LO_C_SENT && c->sent + QUERY_MS < *next) *next = c->sent + QUERY_MS;
  }
  if (l->started + LOOKUP_MS < *next) *next = l->started + LOOKUP_MS;
  return !open;
}

/* Puts to the 8 nearest that gave a token; true when all have answered or the time is over. */
static bool store(lo_net_t *net, lo_lookup_t *l, int64_t *next) {
  int targets = 0;
  bool open = false;
  for (size_t i = 0; i < l->count && targets < K; i++) {
    lo_cand_t *c = &l->cand[i];
    if (c->state != LO_C_DONE || !c->token_len) continue;
    targets++;
    if (c->put == 0) {
      open = true;
      if (!take_token(net)) continue;
      c->put = 1;
      net->ops.random(net->ops.user, c->tid, 4);
      send_query(net, &c->addr, Q_PUT, c->tid, l, c);
    }
    if (c->put == 1) open = true;
  }
  if (net->now - l->put_at >= 2 * QUERY_MS) return true;
  if (open && net->now + 1000 / RATE < *next) *next = net->now + 1000 / RATE;
  return !open;
}

static void release(lo_lookup_t *l) {
  lo_wipe(l, sizeof(*l));
  free(l);
}

int64_t lo_dht_tick(lo_net_t *net) {
  int64_t next = INT64_MAX;
  for (int s = 0; s < LO_LOOKUPS; s++) {
    lo_lookup_t *l = net->lookups[s];
    if (!l) continue;
    if (l->started < 0) l->started = net->now;
    if (!l->putting) {
      if (!search(net, l, &next)) continue;
      if (l->is_put) {
        l->putting = true;
        l->put_at = net->now;
      }
    }
    if (l->putting && !store(net, l, &next)) continue;

    lo_dht_result_t result = {NULL, 0, 0, l->copies};
    if (l->is_put) {
      result.seq = l->seq;
      result.copies = 0;
      for (size_t i = 0; i < l->count; i++) result.copies += l->cand[i].put == 2;
    } else if (l->len) {
      result.value = l->value;
      result.len = l->len;
      result.seq = l->seq;
    }
    net->lookups[s] = NULL; /* free before the call: it may start another lookup */
    if (l->done) l->done(l->user, &result);
    release(l);
    next = net->now;
  }
  return next;
}

void lo_dht_free(lo_net_t *net) {
  for (int s = 0; s < LO_LOOKUPS; s++) {
    if (net->lookups[s]) release(net->lookups[s]);
    net->lookups[s] = NULL;
  }
}
