/* Bencode, the DHT against 20 nodes in memory, and STUN. `--live` puts and gets one random record on the
 * real DHT (by hand only, through .blocks/dht-check.py); without it no socket is used. */
#include "lo_reach.h"

#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../../shared/third_party/monocypher/optional/monocypher-ed25519.h"

#define CHECK(cond)                                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      fprintf(stderr, "failed at line %d: %s\n", __LINE__, #cond); \
      exit(1);                                                     \
    }                                                              \
  } while (0)

/* ---- hostile bencode ---- */
static void bencode(void) {
  lo_ben_t v;
  static const char *const bad[] = {"", "i", "ie", "i1", "i-e", "i99999999999999999999e", "5:abc", "9999999:x",
                                    "99999999:x", "l", "d", "d1:a", "di1ei1ee", "lllllllllee", "i1ei2e", "x",
                                    "llllllllleeeeeeeee"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
    CHECK(!lo_ben_parse((const uint8_t *)bad[i], strlen(bad[i]), &v));
  const char *deep = "lllllllleeeeeeee", *good = "d1:ad2:id3:abce1:ni-42ee";
  CHECK(lo_ben_parse((const uint8_t *)deep, strlen(deep), &v));
  CHECK(lo_ben_parse((const uint8_t *)good, strlen(good), &v));
  lo_ben_t a, id, n;
  const uint8_t *p;
  size_t len;
  int64_t x;
  CHECK(lo_ben_dict(v, "a", &a) && lo_ben_dict(a, "id", &id) && lo_ben_str(id, &p, &len) && len == 3);
  CHECK(lo_ben_dict(v, "n", &n) && lo_ben_int(n, &x) && x == -42 && !lo_ben_dict(v, "zz", &n));
  for (size_t cut = 0; cut < strlen(good); cut++) CHECK(!lo_ben_parse((const uint8_t *)good, cut, &v));
  uint32_t seed = 1;
  for (int round = 0; round < 200000; round++) { /* random bytes of the alphabet never break the reader */
    uint8_t text[24];
    size_t size = 1 + (size_t)round % sizeof(text);
    for (size_t i = 0; i < size; i++) text[i] = (uint8_t)"dlie:0123456789-"[(seed = seed * 1103515245 + 12345) >> 16 & 15];
    if (lo_ben_parse(text, size, &v) && lo_ben_dict(v, "a", &a)) lo_ben_str(a, &p, &len);
  }
}

/* ---- 20 nodes and 2 STUN servers in memory ---- */
#define NODES 20
typedef struct {
  uint8_t id[20];
  uint8_t k[32], sig[64], v[1000];
  size_t v_len;
  int64_t seq;
  bool silent;
} node_t;

typedef struct {
  lo_addr_t from;
  uint8_t data[1500];
  size_t len;
  int64_t at;
} packet_t;

static node_t nodes[NODES];
static packet_t queue[256];
static int queued;
static int64_t now;
static bool liar; /* answers come from the wrong address */
static int stun_ports[2];

static lo_addr_t node_addr(int i) { return (lo_addr_t){{10, 0, 0, (uint8_t)(i + 1)}, 6881, 0}; }

static void deliver(const lo_addr_t *from, const uint8_t *data, size_t len) {
  CHECK(queued < 256 && len <= sizeof(queue[0].data));
  packet_t *p = &queue[queued++];
  p->from = *from;
  if (liar) p->from.port++;
  memcpy(p->data, data, len);
  p->len = len;
  p->at = now + 10;
}

static void nearest(const uint8_t *target, lo_bw_t *w) {
  uint8_t out[8 * 26];
  bool used[NODES] = {false};
  for (int k = 0; k < 8; k++) {
    int best = -1;
    for (int i = 0; i < NODES; i++) {
      if (used[i]) continue;
      int b = 0;
      while (best >= 0 && b < 19 && nodes[i].id[b] == nodes[best].id[b]) b++;
      if (best < 0 || (nodes[i].id[b] ^ target[b]) < (nodes[best].id[b] ^ target[b])) best = i;
    }
    used[best] = true;
    lo_addr_t a = node_addr(best);
    memcpy(out + 26 * k, nodes[best].id, 20);
    memcpy(out + 26 * k + 20, a.ip, 4);
    out[26 * k + 24] = (uint8_t)(a.port >> 8);
    out[26 * k + 25] = (uint8_t)a.port;
  }
  lo_ben_put_key(w, "nodes");
  lo_ben_put_str(w, out, sizeof(out));
}

static void node_query(int i, const uint8_t *data, size_t len) {
  node_t *node = &nodes[i];
  lo_ben_t m, q, t, a, x;
  const uint8_t *name, *tid, *target = NULL, *p;
  size_t name_len, tid_len, n;
  int64_t ro = 0;
  CHECK(lo_ben_parse(data, len, &m) && lo_ben_dict(m, "q", &q) && lo_ben_str(q, &name, &name_len));
  CHECK(lo_ben_dict(m, "t", &t) && lo_ben_str(t, &tid, &tid_len) && lo_ben_dict(m, "a", &a));
  CHECK(lo_ben_dict(m, "ro", &x) && lo_ben_int(x, &ro) && ro == 1);
  if (node->silent) return;
  if (lo_ben_dict(a, "target", &x)) CHECK(lo_ben_str(x, &target, &n) && n == 20);
  uint8_t out[1500];
  lo_bw_t w = {out, sizeof(out), 0, false};
  lo_bw_text(&w, "d1:rd");
  lo_ben_put_key(&w, "id");
  lo_ben_put_str(&w, node->id, 20);
  if (name_len == 9 && !memcmp(name, "find_node", 9)) {
    nearest(target, &w);
  } else if (name_len == 3 && !memcmp(name, "get", 3)) {
    if (node->v_len) {
      lo_ben_put_key(&w, "k");
      lo_ben_put_str(&w, node->k, 32);
    }
    nearest(target, &w);
    if (node->v_len) {
      lo_ben_put_key(&w, "seq");
      lo_ben_put_int(&w, node->seq);
      lo_ben_put_key(&w, "sig");
      lo_ben_put_str(&w, node->sig, 64);
    }
    lo_ben_put_key(&w, "token");
    lo_ben_put_str(&w, "tok", 3);
    if (node->v_len) {
      lo_ben_put_key(&w, "v");
      lo_ben_put_str(&w, node->v, node->v_len);
    }
  } else if (name_len == 3 && !memcmp(name, "put", 3)) {
    CHECK(lo_ben_dict(a, "token", &x) && lo_ben_str(x, &p, &n) && n == 3 && !memcmp(p, "tok", 3));
    CHECK(lo_ben_dict(a, "k", &x) && lo_ben_str(x, &p, &n) && n == 32);
    memcpy(node->k, p, 32);
    CHECK(lo_ben_dict(a, "sig", &x) && lo_ben_str(x, &p, &n) && n == 64);
    memcpy(node->sig, p, 64);
    CHECK(lo_ben_dict(a, "seq", &x) && lo_ben_int(x, &node->seq));
    CHECK(lo_ben_dict(a, "v", &x) && lo_ben_str(x, &p, &node->v_len) && node->v_len <= sizeof(node->v));
    memcpy(node->v, p, node->v_len);
  }
  lo_bw_text(&w, "e");
  lo_ben_put_key(&w, "t");
  lo_ben_put_str(&w, tid, tid_len);
  lo_ben_put_key(&w, "y");
  lo_ben_put_key(&w, "r");
  lo_bw_text(&w, "e");
  CHECK(!w.bad);
  lo_addr_t from = node_addr(i);
  deliver(&from, out, w.len);
}

static void sim_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
  (void)user;
  if (to->port == 3478) { /* STUN */
    int s = to->ip[3] - 100;
    uint8_t r[32] = {0x01, 0x01, 0x00, 0x0c};
    memcpy(r + 4, data + 4, 16);
    memcpy(r + 20, "\x00\x20\x00\x08\x00\x01", 6);
    r[26] = (uint8_t)(stun_ports[s] >> 8) ^ 0x21;
    r[27] = (uint8_t)stun_ports[s] ^ 0x12;
    const uint8_t ip[4] = {203, 0, 113, 5};
    for (int i = 0; i < 4; i++) r[28 + i] = ip[i] ^ data[4 + i];
    deliver(to, r, sizeof(r));
    return;
  }
  CHECK(to->ip[3] >= 1 && to->ip[3] <= NODES);
  node_query(to->ip[3] - 1, data, len);
}

static uint32_t lcg = 7;
static void sim_random(void *user, uint8_t *out, size_t n) {
  (void)user;
  for (size_t i = 0; i < n; i++) out[i] = (uint8_t)((lcg = lcg * 1103515245 + 12345) >> 16);
}
static int64_t sim_wall(void *user) { return (void)user, 1800000000 + now / 1000; }

static int outside_calls;
static void sim_outside(void *user, const lo_addr_t *a) {
  CHECK(!user && a->ip[0] == 203);
  outside_calls++;
}

typedef struct {
  bool done;
  lo_dht_result_t r;
  uint8_t value[LO_DHT_VALUE_MAX];
} result_t;

static void on_done(void *user, const lo_dht_result_t *r) { /* keeps a copy of the value */
  result_t *out = user;
  out->done = true;
  out->r = *r;
  if (r->value) memcpy(out->value, r->value, r->len);
}

static void run(lo_net_t *net, const bool *done, int64_t limit) {
  int64_t end = now + limit, next = lo_net_tick(net, now);
  while (now < end && !(done && *done)) {
    int first = -1;
    for (int i = 0; i < queued; i++)
      if (queue[i].at <= next && (first < 0 || queue[i].at < queue[first].at)) first = i;
    if (first >= 0) {
      packet_t p = queue[first];
      queue[first] = queue[--queued];
      if (p.at > now) now = p.at;
      lo_net_input(net, p.data, p.len, &p.from, now);
    } else {
      now = next;
    }
    next = lo_net_tick(net, now);
  }
}

static lo_net_t *sim_net(void) {
  lo_net_ops_t ops = {sim_send, sim_random, sim_wall, sim_outside, NULL, true, NULL, NULL, NULL};
  lo_net_t *net = lo_net_new(&ops);
  CHECK(net);
  lo_addr_t start = node_addr(0);
  lo_net_dht_add(net, &start);
  return net;
}

static void dht(void) {
  for (int i = 0; i < NODES; i++) sim_random(NULL, nodes[i].id, 20);
  nodes[3].silent = nodes[7].silent = true;
  uint8_t seed[32], copy[32], secret[64], public_key[32], value[900];
  sim_random(NULL, seed, 32);
  sim_random(NULL, value, sizeof(value));
  memcpy(copy, seed, 32);
  crypto_ed25519_key_pair(secret, public_key, copy);

  lo_net_t *a = sim_net(), *b = sim_net();
  result_t put = {0}, got = {0};
  CHECK(!lo_net_dht_put(a, seed, "ep", value, LO_DHT_VALUE_MAX + 1, 5, on_done, &put));
  CHECK(lo_net_dht_put(a, seed, "ep", value, sizeof(value), 5, on_done, &put));
  run(a, &put.done, 30000);
  CHECK(put.done && put.r.copies >= 6);
  lo_addr_t saved[LO_DHT_SAVE_MAX];
  CHECK(lo_net_dht_good(a, saved, LO_DHT_SAVE_MAX) >= 6); /* 2 of the 20 are silent */

  CHECK(lo_net_dht_get(b, public_key, "ep", on_done, &got));
  run(b, &got.done, 30000);
  CHECK(got.done && got.r.value && got.r.len == sizeof(value) && got.r.seq == 5 && got.r.copies >= 6);
  CHECK(!memcmp(got.value, value, sizeof(value)));

  /* A newer item on one node only wins; a changed one is not taken. */
  int first = -1;
  for (int i = 0; i < NODES; i++) {
    if (!nodes[i].v_len) continue;
    if (first < 0) first = i;
    else nodes[i].v[0] ^= 1; /* wrong signature */
  }
  result_t again = {0};
  CHECK(lo_net_dht_get(b, public_key, "ep", on_done, &again));
  run(b, &again.done, 30000);
  CHECK(again.done && again.r.copies == 1 && !memcmp(again.value, value, sizeof(value)));
  result_t newer = {0}, latest = {0};
  value[0] ^= 1;
  node_t old = nodes[first];
  CHECK(lo_net_dht_put(a, seed, "ep", value, sizeof(value), 9, on_done, &newer));
  run(a, &newer.done, 30000);
  nodes[first] = old; /* one node missed the new item */
  CHECK(lo_net_dht_get(b, public_key, "ep", on_done, &latest));
  run(b, &latest.done, 30000);
  CHECK(latest.done && latest.r.seq == 9 && !memcmp(latest.value, value, sizeof(value)));

  /* Answers from another address are not taken; the lookup still ends. */
  liar = true;
  result_t none = {0};
  lo_net_t *c = sim_net();
  CHECK(lo_net_dht_get(c, public_key, "ep", on_done, &none));
  run(c, &none.done, 30000);
  CHECK(none.done && !none.r.value && !none.r.copies);
  liar = false;
  lo_net_dht_ping(c, &(lo_addr_t){{10, 0, 0, 1}, 6881, 0});
  run(c, NULL, 100);
  CHECK(lo_net_dht_good(c, saved, LO_DHT_SAVE_MAX) == 1);
  CHECK(lo_net_dht_get(c, public_key, "knock", on_done, &none)); /* freed with a lookup running */
  lo_net_free(a);
  lo_net_free(b);
  lo_net_free(c);
  queued = 0;
}

static void stun(void) {
  for (int round = 0; round < 2; round++) {
    lo_net_t *net = sim_net();
    stun_ports[0] = 40000;
    stun_ports[1] = round ? 40001 : 40000;
    outside_calls = 0;
    for (int s = 0; s < 2; s++) lo_net_stun_server(net, &(lo_addr_t){{10, 0, 0, (uint8_t)(100 + s)}, 3478, 0});
    CHECK(lo_net_nat(net) == 0);
    lo_net_stun_ask(net);
    run(net, NULL, 500);
    lo_addr_t me;
    CHECK(lo_net_outside(net, &me) && me.ip[0] == 203 && me.ip[3] == 5 && me.port == 40000);
    CHECK(lo_net_nat(net) == (round ? 2 : 1) && outside_calls == 1);
    lo_net_free(net);
    queued = 0;
  }
}

static int sock; /* ---- the real DHT ---- */
static void live_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
  (void)user;
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(to->port)};
  memcpy(&a.sin_addr, to->ip, 4);
  if (sendto(sock, data, len, 0, (struct sockaddr *)&a, sizeof(a)) < 0) return;
}
static void live_random(void *user, uint8_t *out, size_t n) { CHECK(!user && getrandom(out, n, 0) == (ssize_t)n); }
static int64_t live_wall(void *user) { return (void)user, (int64_t)time(NULL); }
static int64_t mono(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool resolve(const char *host, uint16_t port, lo_addr_t *out) {
  struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *list;
  if (getaddrinfo(host, NULL, &hints, &list) != 0) return false;
  memcpy(out->ip, &((struct sockaddr_in *)(void *)list->ai_addr)->sin_addr, 4);
  out->port = port;
  out->via = 0;
  freeaddrinfo(list);
  return true;
}

static void live_run(lo_net_t *net, const bool *done, int64_t limit) {
  int64_t end = mono() + limit;
  while (mono() < end && !*done) {
    int64_t wait = lo_net_tick(net, mono()) - mono();
    struct pollfd p = {sock, POLLIN, 0};
    if (poll(&p, 1, wait < 0 ? 0 : (int)wait) <= 0) continue;
    uint8_t data[2048];
    struct sockaddr_in a;
    socklen_t size = sizeof(a);
    ssize_t n = recvfrom(sock, data, sizeof(data), 0, (struct sockaddr *)&a, &size);
    if (n <= 0) continue;
    lo_addr_t from = {0};
    memcpy(from.ip, &a.sin_addr, 4);
    from.port = ntohs(a.sin_port);
    lo_net_input(net, data, (size_t)n, &from, mono());
  }
}

static lo_net_t *live_net(void) {
  lo_net_ops_t ops = {live_send, live_random, live_wall, NULL, NULL, false, NULL, NULL, NULL};
  lo_net_t *net = lo_net_new(&ops);
  CHECK(net);
  static const struct {
    const char *host;
    uint16_t port;
  } starts[] = {{"router.bittorrent.com", 6881}, {"dht.transmissionbt.com", 6881}, {"dht.libtorrent.org", 25401}},
    stuns[] = {{"stun.cloudflare.com", 3478}, {"stun.l.google.com", 19302}};
  lo_addr_t a;
  for (int i = 0; i < 3; i++)
    if (resolve(starts[i].host, starts[i].port, &a)) lo_net_dht_add(net, &a);
  for (int i = 0; i < 2; i++)
    if (resolve(stuns[i].host, stuns[i].port, &a)) lo_net_stun_server(net, &a);
  return net;
}

static int live(void) {
  uint8_t seed[32], copy[32], secret[64], public_key[32], value[900];
  live_random(NULL, seed, 32);
  live_random(NULL, value, sizeof(value));
  memcpy(copy, seed, 32);
  crypto_ed25519_key_pair(secret, public_key, copy);
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(sock >= 0);
  lo_net_t *net = live_net();
  lo_net_stun_ask(net);
  result_t put = {0}, got = {0};
  int64_t t0 = mono();
  CHECK(lo_net_dht_put(net, seed, "ep", value, sizeof(value), (int64_t)time(NULL), on_done, &put));
  live_run(net, &put.done, 30000);
  int64_t t1 = mono();
  int nat = lo_net_nat(net);
  lo_net_free(net);
  close(sock);
  sock = socket(AF_INET, SOCK_DGRAM, 0); /* a second socket, knowing only the start nodes */
  CHECK(sock >= 0);
  net = live_net();
  CHECK(lo_net_dht_get(net, public_key, "ep", on_done, &got));
  live_run(net, &got.done, 30000);
  int64_t t2 = mono();
  lo_net_free(net);
  close(sock);
  bool ok = put.r.copies > 0 && got.r.value && got.r.len == sizeof(value) && !memcmp(got.value, value, sizeof(value));
  printf("{\"ok\":%s,\"stored\":%d,\"put_ms\":%lld,\"copies\":%d,\"get_ms\":%lld,\"nat\":%d}\n", ok ? "true" : "false",
         put.r.copies, (long long)(t1 - t0), got.r.copies, (long long)(t2 - t1), nat);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "--live")) return live();
  bencode(), dht(), stun();
  puts("ok");
  return 0;
}
