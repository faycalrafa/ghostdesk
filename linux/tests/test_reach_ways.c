/* Multi-way stream (R24) on an in-memory network with direct + 2 TURN tunnel relays. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "failed at line %d: %s\n", __LINE__, #cond); exit(1); } } while (0)

#define QUEUE 4096
#define FIVE_MIB (5u * 1024 * 1024)

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xa4, 0x42};
static uint16_t g16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void p16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

typedef struct {
  uint8_t data[1500];
  size_t len;
  int to, slot; /* slot 0 = direct UDP, 1..2 = TURN tunnel */
  lo_addr_t from;
  int64_t at;
} pkt_t;

typedef struct {
  lo_net_t *net;
  lo_stream_t *stream;
  lo_addr_t addr, found;
  int meets, ends, want_ways, relay_ready;
  size_t got;
  int64_t next;
  uint8_t via_seen[3];
  int lo2_sent;
  uint16_t chan[3];
  lo_addr_t chan_peer[3];
} side_t;

static pkt_t queue[2][QUEUE];
static unsigned head[2], tail[2];
static side_t sides[2];
static int64_t now;
static bool block_via[3];
static int delay_via[3];
static int loss_via[3];
static uint32_t lcg = 7;
static uint8_t turn_key[16];

static uint32_t rnd(void) { return (lcg = lcg * 1103515245 + 12345) >> 16; }
static uint8_t byte_at(size_t i) { return (uint8_t)(i * 13 + (i >> 9)); }

static void enqueue_pkt(int to, int slot, const lo_addr_t *from, const uint8_t *data, size_t len, int delay) {
  CHECK(len <= sizeof(queue[0][0].data) && tail[to] - head[to] < QUEUE);
  pkt_t *p = &queue[to][tail[to]++ % QUEUE];
  memcpy(p->data, data, len);
  p->len = len; p->to = to; p->slot = slot; p->from = *from; p->at = now + delay;
}
static size_t put_attr(uint8_t *b, size_t at, uint16_t t, const void *v, size_t l) {
  size_t pad = (4 - (l & 3u)) & 3u;
  p16(b + at, t); p16(b + at + 2, (uint16_t)l);
  if (l) memcpy(b + at + 4, v, l);
  if (pad) memset(b + at + 4 + l, 0, pad);
  return at + 4 + l + pad;
}
static size_t put_xor(uint8_t *b, size_t at, uint16_t t, const lo_addr_t *a) {
  uint8_t v[8] = {0, 1};
  p16(v + 2, (uint16_t)(a->port ^ 0x2112u));
  for (int i = 0; i < 4; i++) v[4 + i] = a->ip[i] ^ COOKIE[i];
  return put_attr(b, at, t, v, 8);
}
static size_t sign_reply(uint8_t *b, size_t at) {
  uint8_t mac[20];
  p16(b + 2, (uint16_t)(at + 24 - 20));
  lo_hmac_sha1(turn_key, 16, b, at, mac);
  return put_attr(b, at, 0x0008, mac, 20);
}
static void sim_tunnel(void *user, int slot, const uint8_t *data, size_t len) {
  side_t *from = user;
  int me = from == &sides[1], other = !me;
  CHECK(slot >= 1 && slot <= 2);
  lo_addr_t zero = {0};
  if (len >= 4 && (data[0] & 0xc0u) == 0x40u) {
    from->via_seen[slot] = 1;
    if (len >= 7 && memcmp(data + 4, "LO2", 3) == 0) from->lo2_sent++;
    if (block_via[slot] || (int)(rnd() % 100) < loss_via[slot]) return;
    uint16_t clen = g16(data + 2);
    if (sides[other].chan[slot]) {
      uint8_t cd[1500]; p16(cd, sides[other].chan[slot]); p16(cd + 2, clen);
      memcpy(cd + 4, data + 4, clen);
      enqueue_pkt(other, slot, &zero, cd, 4 + clen, delay_via[slot]);
    } else {
      uint8_t r[1500]; p16(r, 0x0017); memcpy(r + 4, COOKIE, 4); memset(r + 8, 1, 12);
      size_t at = put_attr(r, put_xor(r, 20, 0x0012, &from->addr), 0x0013, data + 4, clen);
      p16(r + 2, (uint16_t)(at - 20));
      enqueue_pkt(other, slot, &zero, r, at, delay_via[slot]);
    }
    return;
  }
  uint16_t type = g16(data), body = g16(data + 2), ch = 0;
  bool has_mi = false; lo_addr_t peer = {0}; const uint8_t *pdata = NULL; size_t plen = 0;
  for (size_t at = 20; at + 4 <= (size_t)20 + body;) {
    uint16_t t = g16(data + at), l = g16(data + at + 2);
    const uint8_t *v = data + at + 4;
    if (t == 0x0008) has_mi = true;
    else if (t == 0x000c && l >= 2) ch = g16(v);
    else if (t == 0x0012 && l >= 8) {
      peer.port = (uint16_t)(g16(v + 2) ^ 0x2112u);
      for (int i = 0; i < 4; i++) peer.ip[i] = v[4 + i] ^ COOKIE[i];
    } else if (t == 0x0013) { pdata = v; plen = l; }
    at += 4 + ((size_t)(l + 3) & ~(size_t)3);
  }
  if (type == 0x0016) {
    from->via_seen[slot] = 1;
    if (plen >= 3 && memcmp(pdata, "LO2", 3) == 0) from->lo2_sent++;
    if (block_via[slot] || (int)(rnd() % 100) < loss_via[slot] || peer.port != sides[other].addr.port) return;
    uint8_t r[1500]; p16(r, 0x0017); memcpy(r + 4, COOKIE, 4); memset(r + 8, 2, 12);
    size_t at = put_attr(r, put_xor(r, 20, 0x0012, &from->addr), 0x0013, pdata, plen);
    p16(r + 2, (uint16_t)(at - 20));
    enqueue_pkt(other, slot, &zero, r, at, delay_via[slot]);
    return;
  }
  uint8_t r[512]; memcpy(r + 4, COOKIE, 4); memcpy(r + 8, data + 8, 12); size_t at = 20;
  if (type == 0x0003 && !has_mi) {
    uint8_t e[4] = {0, 0, 4, 1}; p16(r, 0x0113);
    at = put_attr(r, at, 0x0009, e, 4); at = put_attr(r, at, 0x0014, "lo", 2); at = put_attr(r, at, 0x0015, "n1", 2);
    p16(r + 2, (uint16_t)(at - 20));
    enqueue_pkt(me, slot, &zero, r, at, 1);
    return;
  }
  if (type == 0x0003) {
    lo_addr_t rel = {{203, 0, 113, (uint8_t)(10 * slot + me + 1)}, (uint16_t)(40000 + slot * 10 + me), 0};
    uint8_t lt[4] = {0, 0, 2, 0x58}; p16(r, 0x0103);
    at = sign_reply(r, put_attr(r, put_xor(r, at, 0x0016, &rel), 0x000d, lt, 4));
    enqueue_pkt(me, slot, &zero, r, at, 1);
    return;
  }
  if (type == 0x0009) { from->chan[slot] = ch; from->chan_peer[slot] = peer; }
  p16(r, (uint16_t)(type | 0x0100u)); at = sign_reply(r, at);
  enqueue_pkt(me, slot, &zero, r, at, 1);
}

static void sim_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
  side_t *from = user;
  int other = from == &sides[0];
  from->via_seen[0] = 1;
  if (len >= 3 && memcmp(data, "LO2", 3) == 0) from->lo2_sent++;
  if (to->port != sides[other].addr.port) return;
  if (block_via[0] || (int)(rnd() % 100) < loss_via[0]) return;
  enqueue_pkt(other, 0, &from->addr, data, len, delay_via[0]);
}

static void sim_random(void *user, uint8_t *out, size_t n) { (void)user, memset(out, 5, n); }
static int64_t sim_wall(void *user) { return (void)user, 1800000000; }
static void on_relay(void *user, int slot, int event, int code) {
  (void)slot, (void)code;
  if (event == LO_RELAY_READY) ((side_t *)user)->relay_ready++;
}
static void on_want_way(void *user, lo_stream_t *s) { (void)s; ((side_t *)user)->want_ways++; }

static void on_data(void *user, lo_stream_t *s) {
  side_t *side = user;
  uint8_t buf[8192];
  size_t n;
  while ((n = lo_stream_recv(s, buf, sizeof(buf))) > 0) {
    for (size_t i = 0; i < n; i++) CHECK(buf[i] == byte_at(side->got + i));
    side->got += n;
  }
}

static void on_ended(void *user, lo_stream_t *s) { side_t *side = user; side->ends++; lo_stream_close(s); side->stream = NULL; }
static void on_meet(void *user, const lo_addr_t *found) {
  side_t *side = user; side->meets++;
  if (found) side->found = *found; else memset(&side->found, 0, sizeof(side->found));
}

static void step(void) {
  int64_t due = sides[0].next < sides[1].next ? sides[0].next : sides[1].next;
  int pick = -1;
  for (int i = 0; i < 2; i++) {
    if (head[i] != tail[i] && queue[i][head[i] % QUEUE].at <= due) {
      if (pick < 0 || queue[i][head[i] % QUEUE].at < queue[pick][head[pick] % QUEUE].at) pick = i;
    }
  }
  if (pick >= 0) {
    pkt_t p = queue[pick][head[pick]++ % QUEUE];
    now = p.at;
    if (p.slot) lo_net_tunnel_input(sides[p.to].net, p.slot, p.data, p.len, now);
    else lo_net_input(sides[p.to].net, p.data, p.len, &p.from, now);
    sides[p.to].next = lo_net_tick(sides[p.to].net, now);
  } else {
    now = due;
    for (int i = 0; i < 2; i++)
      if (sides[i].next <= now) sides[i].next = lo_net_tick(sides[i].net, now);
  }
}

static void run(int64_t ms) {
  int64_t end = now + ms;
  for (int i = 0; i < 2; i++) sides[i].next = lo_net_tick(sides[i].net, now);
  while (now < end) step();
}

static void reset_sim(void) {
  lo_md5("u:lo:p", 6, turn_key);
  head[0] = head[1] = tail[0] = tail[1] = 0; now = 0;
  memset(block_via, 0, sizeof(block_via)); memset(loss_via, 0, sizeof(loss_via));
  delay_via[0] = 5; delay_via[1] = 25; delay_via[2] = 30;
  lo_net_ops_t ops = {sim_send, sim_random, sim_wall, NULL, NULL, false, on_relay, sim_tunnel, on_want_way};
  for (int i = 0; i < 2; i++) {
    memset(&sides[i], 0, sizeof(sides[i])); ops.user = &sides[i];
    sides[i].net = lo_net_new(&ops);
    sides[i].addr = (lo_addr_t){{198, 51, 100, (uint8_t)(i + 1)}, (uint16_t)(6000 + i), 0};
    CHECK(sides[i].net);
  }
}
static void setup_relays(int slots) {
  for (int slot = 1; slot <= slots; slot++) {
    lo_relay_t cfg = {.server = {{192, 0, 2, (uint8_t)slot}, 3478, 0}, .tunnel = true};
    strcpy(cfg.user, "u"); strcpy(cfg.pass, "p");
    for (int i = 0; i < 2; i++) CHECK(lo_net_relay_set(sides[i].net, slot, &cfg));
  }
  run(50); CHECK(sides[0].relay_ready == slots && sides[1].relay_ready == slots);
  for (int i = 0; i < 2; i++) {
    lo_net_relay_allow(sides[i].net, &sides[!i].addr);
    sides[i].via_seen[0] = sides[i].via_seen[1] = sides[i].via_seen[2] = 0; sides[i].lo2_sent = 0;
  }
  run(50); now = 0; /* Reset clock origin so meeting/probe timers start cleanly at 0. */
}
static void free_sim(void) { for (int i = 0; i < 2; i++) lo_net_free(sides[i].net); }
static uint8_t cur_via(const side_t *side) { lo_addr_t a; CHECK(lo_stream_way(side->stream, &a) == 1); return a.via; }

static void pump(lo_stream_t *s, size_t *sent, size_t goal) {
  uint8_t buf[16384];
  while (*sent < goal && lo_stream_want_write(s)) {
    size_t len = goal - *sent < sizeof(buf) ? goal - *sent : sizeof(buf);
    for (size_t i = 0; i < len; i++) buf[i] = byte_at(*sent + i);
    size_t took = lo_stream_send(s, buf, len);
    *sent += took;
    if (took < len) break;
  }
}

static void test_meet_direct_and_relay(void) {
  uint8_t n[8] = {1, 2, 3, 4, 5, 6, 7, 8};

  /* Direct within 3 s; relay is never used during the first 3 s. */
  reset_sim();
  setup_relays(1);
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel = sides[!i].addr;
    rel.via = 1;
    lo_addr_t peers[2] = {sides[!i].addr, rel};
    CHECK(lo_net_meet(sides[i].net, n, peers, 2, on_meet, &sides[i]));
  }
  run(1500);
  CHECK(sides[0].meets == 1 && sides[0].found.via == 0);
  CHECK(sides[1].meets == 1 && sides[1].found.via == 0);
  CHECK(!sides[0].via_seen[1] && !sides[1].via_seen[1]);
  free_sim();

  /* Relay held for 3 s, then takes part. */
  reset_sim();
  setup_relays(1);
  block_via[0] = true;
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel = sides[!i].addr;
    rel.via = 1;
    lo_addr_t peers[2] = {sides[!i].addr, rel};
    CHECK(lo_net_meet(sides[i].net, n, peers, 2, on_meet, &sides[i]));
  }
  run(2700);
  CHECK(now < 3000);
  CHECK(!sides[0].via_seen[1] && !sides[1].via_seen[1]);
  CHECK(sides[0].meets == 0 && sides[1].meets == 0);
  /* Inject an early relay LO1 on side 0 before 3000ms; still waits until 3000ms. */
  uint8_t lo1[11] = {'L', 'O', '1'};
  memcpy(lo1 + 3, n, 8);
  lo_addr_t early = sides[1].addr;
  early.via = 1;
  lo_net_input(sides[0].net, lo1, sizeof(lo1), &early, now);
  CHECK(sides[0].meets == 0);
  run(500);
  CHECK(sides[0].meets == 1 && sides[0].found.via == 1);
  CHECK(sides[1].meets == 1 && sides[1].found.via == 1);
  free_sim();
  puts("meet direct & relay: ok");
}

static void test_relay_direct_relay_5mib(void) {
  reset_sim();
  setup_relays(1);
  block_via[0] = true;
  uint8_t n[8] = {10, 20, 30, 40, 50, 60, 70, 80};
  static const lo_stream_cb_t cb = {on_data, NULL, on_ended};
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel = sides[!i].addr;
    rel.via = 1;
    sides[i].stream = lo_net_stream(sides[i].net, &rel, n, &cb, &sides[i]);
    CHECK(sides[i].stream);
    lo_stream_ways(sides[i].stream, &sides[!i].addr, 1);
  }
  CHECK(cur_via(&sides[0]) == 1 && cur_via(&sides[1]) == 1);

  size_t sent = 0;
  bool went_direct = false, went_back_relay = false;
  while (sides[1].got < FIVE_MIB && now < 90000) {
    /* Pace to ~250 KiB/s so 5 MiB spans both the 10 s upgrade and the 4 s failover. */
    size_t allow = (size_t)((now + 100) * 256);
    if (allow > FIVE_MIB) allow = FIVE_MIB;
    pump(sides[0].stream, &sent, allow);
    if (now >= 9500 && !went_direct) block_via[0] = false;
    if (!went_direct && cur_via(&sides[0]) == 0 && cur_via(&sides[1]) == 0) {
      went_direct = true;
      printf("5 MiB moved to direct at %lld ms (got=%zu)\n", (long long)now, sides[1].got);
    }
    if (went_direct && !went_back_relay && sides[1].got > (FIVE_MIB * 3) / 5) block_via[0] = true;
    if (went_direct && !went_back_relay && block_via[0] && cur_via(&sides[0]) == 1 && cur_via(&sides[1]) == 1) {
      went_back_relay = true;
      printf("5 MiB moved back to relay at %lld ms (got=%zu)\n", (long long)now, sides[1].got);
    }
    step();
  }
  CHECK(went_direct && went_back_relay);
  CHECK(sides[1].got == FIVE_MIB && !sides[0].ends && !sides[1].ends);
  free_sim();
  puts("5 MiB relay->direct->relay: ok");
}

static void test_both_move_at_once(void) {
  reset_sim();
  setup_relays(1);
  block_via[0] = true;
  uint8_t n[8] = {2, 4, 6, 8, 10, 12, 14, 16};
  static const lo_stream_cb_t cb = {on_data, NULL, on_ended};
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel = sides[!i].addr;
    rel.via = 1;
    sides[i].stream = lo_net_stream(sides[i].net, &rel, n, &cb, &sides[i]);
    lo_stream_ways(sides[i].stream, &sides[!i].addr, 1);
  }
  run(9500);
  CHECK(cur_via(&sides[0]) == 1 && cur_via(&sides[1]) == 1);
  block_via[0] = false;
  lo_stream_ways(sides[0].stream, NULL, 0);
  lo_stream_ways(sides[1].stream, NULL, 0);
  run(2500);
  CHECK(cur_via(&sides[0]) == 0 && cur_via(&sides[1]) == 0);
  uint8_t msg[] = {byte_at(0), byte_at(1), byte_at(2)};
  CHECK(lo_stream_send(sides[0].stream, msg, sizeof(msg)) == sizeof(msg));
  run(500);
  CHECK(sides[1].got == sizeof(msg));
  free_sim();
  puts("both move at once: ok");
}

/* A phone goes from Wi-Fi to mobile data while the other side sends to it, straight and without a relay. */
static void test_direct_side_moves(void) {
  reset_sim();
  uint8_t n[8] = {9, 9, 4, 6, 8, 1, 2, 3};
  static const lo_stream_cb_t cb = {on_data, NULL, on_ended};
  for (int i = 0; i < 2; i++) {
    sides[i].stream = lo_net_stream(sides[i].net, &sides[!i].addr, n, &cb, &sides[i]);
    lo_stream_ways(sides[i].stream, &sides[!i].addr, 1);
  }
  run(4000);
  sides[0].addr.port ^= 0x0101;
  lo_stream_ways(sides[0].stream, NULL, 0);
  run(2000);
  uint8_t msg[] = {byte_at(0), byte_at(1), byte_at(2)};
  CHECK(lo_stream_send(sides[1].stream, msg, sizeof(msg)) == sizeof(msg));
  run(500);
  CHECK(sides[0].got == sizeof(msg) && !sides[1].want_ways);
  free_sim();
  puts("direct side moves: ok");
}

static void test_relay_failover_and_security(void) {
  reset_sim();
  setup_relays(2);
  block_via[0] = true;
  uint8_t n[8] = {3, 1, 4, 1, 5, 9, 2, 6};
  static const lo_stream_cb_t cb = {on_data, NULL, on_ended};
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel1 = sides[!i].addr;
    rel1.via = 1;
    sides[i].stream = lo_net_stream(sides[i].net, &rel1, n, &cb, &sides[i]);
    lo_stream_ways(sides[i].stream, NULL, 0);
  }
  /* Wrong n LO2 packet changes nothing. */
  uint8_t bad[16] = {'L', 'O', '2', 9, 9, 9, 9, 9, 9, 9, 9, 1, 0, 0, 0, 1};
  int lo2_before = sides[0].lo2_sent;
  lo_net_input(sides[0].net, bad, sizeof(bad), &sides[1].addr, now);
  CHECK(sides[0].lo2_sent == lo2_before && cur_via(&sides[0]) == 1);

  /* USE for a way that never answered is ignored. */
  uint8_t fake_use[16] = {'L', 'O', '2'};
  memcpy(fake_use + 3, n, 8);
  fake_use[11] = 3;
  fake_use[15] = 1;
  lo_addr_t stranger = sides[1].addr;
  lo_net_input(sides[0].net, fake_use, sizeof(fake_use), &stranger, now);
  CHECK(cur_via(&sides[0]) == 1);

  /* Relay 1 dies while data waits -> want_way fires -> relay 2 takes over. */
  uint8_t payload[64];
  for (size_t i = 0; i < sizeof(payload); i++) payload[i] = byte_at(i);
  block_via[1] = true;
  CHECK(lo_stream_send(sides[0].stream, payload, sizeof(payload)) == sizeof(payload));
  run(4500);
  CHECK(sides[0].want_ways == 1);
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel2 = sides[!i].addr;
    rel2.via = 2;
    lo_stream_ways(sides[i].stream, &rel2, 1);
  }
  run(2000);
  CHECK(cur_via(&sides[0]) == 2 && cur_via(&sides[1]) == 2);
  CHECK(sides[1].got == sizeof(payload) && !sides[0].ends && !sides[1].ends);
  free_sim();
  puts("relay failover & security: ok");
}

static void test_old_peer_over_relay(void) {
  reset_sim();
  setup_relays(1);
  uint8_t n[8] = {7, 7, 7, 7, 7, 7, 7, 7};
  static const lo_stream_cb_t cb = {on_data, NULL, on_ended};
  for (int i = 0; i < 2; i++) {
    lo_addr_t rel = sides[!i].addr;
    rel.via = 1;
    sides[i].stream = lo_net_stream(sides[i].net, &rel, n, &cb, &sides[i]);
  }
  uint8_t payload[128];
  for (size_t i = 0; i < sizeof(payload); i++) payload[i] = byte_at(i);
  CHECK(lo_stream_send(sides[0].stream, payload, sizeof(payload)) == sizeof(payload));
  run(1000);
  CHECK(sides[1].got == sizeof(payload));
  CHECK(!sides[0].lo2_sent && !sides[1].lo2_sent);
  free_sim();
  puts("old peer over relay: ok");
}

static bool fake_sign(void *user, const uint8_t *msg, size_t len, uint8_t sig[LO_SIG_MAX], size_t *sig_len) {
  (void)user;
  lo_sha256(msg, len, sig);
  *sig_len = 32;
  return true;
}

static bool fake_check(void *user, const char *id, const uint8_t key[65], const uint8_t *msg, size_t len,
                       const uint8_t *sig, size_t sig_len) {
  (void)user, (void)id, (void)key;
  uint8_t want[32];
  lo_sha256(msg, len, want);
  return sig_len == 32 && memcmp(want, sig, 32) == 0;
}

static void test_ways_record(void) {
  reset_sim();
  uint8_t n[8] = {1, 1, 2, 2, 3, 3, 4, 4}, seal[32] = {9}, nonce[24] = {1};
  const char *me = "00112233445566778899aabbccddeeff", *other = "ffeeddccbbaa99887766554433221100";
  lo_signer_t signer = {fake_sign, fake_check, NULL};
  lo_record_t r = {0}, got = {0};
  strcpy(r.t, "ways"); memcpy(r.n, n, 8); memcpy(r.l, n, 8); r.w = 1;
  strcpy(r.id, other); r.key[0] = 4; r.at = 1800000000;
  r.ep[0] = sides[1].addr; r.ep_count = 1;
  strcpy(r.name, "pc"); strcpy(r.user, "u");
  uint8_t out[2048];
  size_t len = lo_record_seal(&r, me, &signer, seal, nonce, out, sizeof(out));
  CHECK(len > 0);
  CHECK(!lo_net_knock_open(sides[0].net, 0, out, len, seal, me, &signer, &got));
  lo_stream_t *s = lo_net_stream(sides[0].net, &sides[1].addr, n, NULL, NULL);
  CHECK(s);
  CHECK(lo_net_knock_open(sides[0].net, 0, out, len, seal, me, &signer, &got));
  CHECK(!strcmp(got.t, "ways") && got.w == 1 && memcmp(got.l, n, 8) == 0);
  int taken = 1;
  for (int i = 1; i < 15; i++) {
    r.n[0] = (uint8_t)i;
    len = lo_record_seal(&r, me, &signer, seal, nonce, out, sizeof(out));
    taken += lo_net_knock_open(sides[0].net, 1, out, len, seal, me, &signer, &got);
  }
  CHECK(taken == 10);
  strcpy(r.t, "knock");
  r.n[0] = 99;
  len = lo_record_seal(&r, me, &signer, seal, nonce, out, sizeof(out));
  CHECK(lo_net_knock_open(sides[0].net, 2, out, len, seal, me, &signer, &got));
  free_sim();
  puts("ways record & rate limit: ok");
}

int main(void) {
  test_meet_direct_and_relay(); test_relay_direct_relay_5mib(); test_both_move_at_once();
  test_direct_side_moves();
  test_relay_failover_and_security(); test_old_peer_over_relay(); test_ways_record();
  puts("ok"); return 0;
}
