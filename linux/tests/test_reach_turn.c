/* Tests for TURN client (lo_turn.c) and MD5/HMAC-SHA1 (lo_md5.c). No sockets are used. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "fail line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define assert CHECK

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xa4, 0x42};
static uint16_t g16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void p16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static size_t from_hex(const char *hex, uint8_t *out, size_t cap) {
  size_t n = strlen(hex);
  assert((n & 1) == 0 && n / 2 <= cap);
  for (size_t i = 0; i < n / 2; i++) { unsigned v = 0; assert(sscanf(hex + 2 * i, "%2x", &v) == 1); out[i] = (uint8_t)v; }
  return n / 2;
}
static void check_hex(const uint8_t *got, size_t n, const char *expect_hex) {
  uint8_t exp[64];
  assert(from_hex(expect_hex, exp, sizeof(exp)) == n && memcmp(got, exp, n) == 0);
}

static void test_md5_rfc1321(void) {
  uint8_t d[16];
  lo_md5("", 0, d); check_hex(d, 16, "d41d8cd98f00b204e9800998ecf8427e");
  lo_md5("a", 1, d); check_hex(d, 16, "0cc175b9c0f1b6a831c399e269772661");
  lo_md5("abc", 3, d); check_hex(d, 16, "900150983cd24fb0d6963f7d28e17f72");
  lo_md5("message digest", 14, d); check_hex(d, 16, "f96b697d7cb7938d525a2f31aaf161d0");
  lo_md5("abcdefghijklmnopqrstuvwxyz", 26, d); check_hex(d, 16, "c3fcd3d76192e4007dfb496cca67e13b");
  const char *alnum = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  lo_md5(alnum, strlen(alnum), d); check_hex(d, 16, "d174ab98d277d9f5a5611c2c9f419d9f");
}

static void test_hmac_sha1_rfc2202(void) {
  uint8_t key[80], data[50], mac[20];
  memset(key, 0x0b, 20);
  lo_hmac_sha1(key, 20, "Hi There", 8, mac); check_hex(mac, 20, "b617318655057264e28bc0b6fb378c8ef146be00");
  lo_hmac_sha1("Jefe", 4, "what do ya want for nothing?", 28, mac); check_hex(mac, 20, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
  memset(key, 0xaa, 20); memset(data, 0xdd, 50);
  lo_hmac_sha1(key, 20, data, 50, mac); check_hex(mac, 20, "125d7342b9ac11cd91a39af48aa17b4f63f175d3");
  memset(key, 0xaa, 80);
  const char *msg = "Test Using Larger Than Block-Size Key - Hash Key First";
  lo_hmac_sha1(key, 80, msg, strlen(msg), mac); check_hex(mac, 20, "aa4ae5e15272d00e95705637ce8a3b55ed402112");
}

static void test_fixture_rfc5769(void) {
  FILE *f = fopen(TURN_FIXTURE, "r");
  assert(f);
  char text[4096], pass[64], msg_hex[512], mi_hex[64];
  size_t n = fread(text, 1, sizeof(text) - 1, f);
  fclose(f);
  text[n] = '\0';
  lo_json_t root, v;
  int64_t mi_off = 0;
  assert(lo_json_parse(text, n, &root));
  assert(lo_json_get(root, "password", &v) && lo_json_str(v, pass, sizeof(pass)) > 0);
  assert(lo_json_get(root, "message_hex", &v) && lo_json_str(v, msg_hex, sizeof(msg_hex)) > 0);
  assert(lo_json_get(root, "message_integrity", &v) && lo_json_str(v, mi_hex, sizeof(mi_hex)) > 0);
  assert(lo_json_get(root, "message_integrity_offset", &v) && lo_json_int(v, &mi_off));
  uint8_t msg[256], tmp[256], mac[20];
  size_t mlen = from_hex(msg_hex, msg, sizeof(msg));
  assert(mi_off >= 20 && (size_t)mi_off + 24 <= mlen);
  memcpy(tmp, msg, (size_t)mi_off);
  p16(tmp + 2, (uint16_t)(mi_off + 24 - 20));
  lo_hmac_sha1(pass, strlen(pass), tmp, (size_t)mi_off, mac);
  check_hex(mac, 20, mi_hex);
  assert(memcmp(mac, msg + mi_off + 4, 20) == 0);
}

typedef struct { int slot, event, code; } ev_t;
typedef struct {
  uint64_t rng;
  int64_t now;
  lo_net_t *net;
  lo_addr_t srv[2], relayed[2];
  const char *realm, *nonce, *user, *pass;
  uint8_t key[16];
  int err_override, allocs, refreshes, perms, chans, sends, binds, chan_pkts;
  int drop_every_2nd, rx_count, ev_n, tunnel_out, qn, qslot[32];
  bool bad_mi, send_438_once, sent_438, silent, got_437_once, sent_437, srv_tunnel[2], got_stream_data;
  uint16_t bound_chan;
  ev_t evs[16];
  uint8_t got_buf[64], queue[32][1500];
  size_t got_len, qlen[32];
} sim_t;

static void sim_rand(void *u, uint8_t *out, size_t n) {
  sim_t *s = u;
  for (size_t i = 0; i < n; i++) {
    s->rng = s->rng * 6364136223846793005ULL + 1442695040888963407ULL;
    out[i] = (uint8_t)(s->rng >> 56);
  }
}
static int64_t sim_time(void *u) { return ((sim_t *)u)->now / 1000 + 1700000000; }
static void sim_relay(void *u, int slot, int event, int code) {
  sim_t *s = u;
  assert(s->ev_n < 16);
  s->evs[s->ev_n++] = (ev_t){slot, event, code};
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
static size_t sign_reply(sim_t *s, uint8_t *b, size_t at) {
  uint8_t mac[20];
  p16(b + 2, (uint16_t)(at + 24 - 20));
  lo_hmac_sha1(s->key, 16, b, at, mac);
  if (s->bad_mi) mac[0] ^= 0xff;
  return put_attr(b, at, 0x0008, mac, 20);
}
static void enqueue_reply(sim_t *s, int slot, const uint8_t *data, size_t len) {
  assert(s->qn < 32 && len <= 1500);
  memcpy(s->queue[s->qn], data, len);
  s->qlen[s->qn] = len; s->qslot[s->qn++] = slot;
}
static void srv_handle(sim_t *s, int slot, const uint8_t *data, size_t len) {
  if (s->silent || (s->drop_every_2nd && (++s->rx_count & 1))) return;
  if ((data[0] & 0xc0u) == 0x40u) {
    s->chan_pkts++; assert(g16(data) == s->bound_chan); enqueue_reply(s, slot, data, len); return;
  }
  uint16_t type = g16(data), body = g16(data + 2), chan = 0;
  bool has_mi = false;
  lo_addr_t peer = {0};
  const uint8_t *pdata = NULL;
  size_t plen = 0;
  for (size_t at = 20; at + 4 <= (size_t)20 + body;) {
    uint16_t t = g16(data + at), l = g16(data + at + 2);
    const uint8_t *v = data + at + 4;
    if (t == 0x0008) has_mi = true;
    else if (t == 0x000c && l >= 2) chan = g16(v);
    else if (t == 0x0012 && l >= 8) {
      peer.port = (uint16_t)(g16(v + 2) ^ 0x2112u);
      for (int i = 0; i < 4; i++) peer.ip[i] = v[4 + i] ^ COOKIE[i];
    } else if (t == 0x0013) { pdata = v; plen = l; }
    at += 4 + ((size_t)(l + 3) & ~(size_t)3);
  }
  uint8_t r[1500];
  memcpy(r + 4, COOKIE, 4); memcpy(r + 8, data + 8, 12);
  size_t at = 20;
  if (type == 0x0001) { s->binds++; p16(r, 0x0101); p16(r + 2, 0); enqueue_reply(s, slot, r, 20); return; }
  if (type == 0x0016) {
    s->sends++; p16(r, 0x0017);
    at = put_attr(r, put_xor(r, at, 0x0012, &peer), 0x0013, pdata, plen);
    p16(r + 2, (uint16_t)(at - 20)); enqueue_reply(s, slot, r, at); return;
  }
  if (type == 0x0003 && !has_mi) {
    p16(r, 0x0113);
    if (s->err_override) {
      uint8_t e[4] = {0, 0, (uint8_t)(s->err_override / 100), (uint8_t)(s->err_override % 100)};
      at = put_attr(r, at, 0x0009, e, 4);
    } else {
      uint8_t e[4] = {0, 0, 4, 1};
      at = put_attr(r, at, 0x0009, e, 4);
      at = put_attr(r, at, 0x0014, s->realm, strlen(s->realm));
      at = put_attr(r, at, 0x0015, s->nonce, strlen(s->nonce));
    }
    p16(r + 2, (uint16_t)(at - 20)); enqueue_reply(s, slot, r, at); return;
  }
  if (s->send_438_once && !s->sent_438) {
    s->sent_438 = true; s->nonce = "nonce2";
    p16(r, (uint16_t)(type | 0x0110u));
    uint8_t e[4] = {0, 0, 4, 38};
    at = put_attr(r, put_attr(r, at, 0x0009, e, 4), 0x0015, s->nonce, strlen(s->nonce));
    p16(r + 2, (uint16_t)(at - 20)); enqueue_reply(s, slot, r, at); return;
  }
  if (s->got_437_once && !s->sent_437 && type == 0x0008) {
    s->sent_437 = true; p16(r, 0x0118);
    uint8_t e[4] = {0, 0, 4, 37};
    at = sign_reply(s, r, put_attr(r, at, 0x0009, e, 4));
    enqueue_reply(s, slot, r, at); return;
  }
  if (s->err_override && type == 0x0003) {
    uint8_t e[4] = {0, 0, (uint8_t)(s->err_override / 100), (uint8_t)(s->err_override % 100)};
    p16(r, 0x0113); at = sign_reply(s, r, put_attr(r, at, 0x0009, e, 4));
    enqueue_reply(s, slot, r, at); return;
  }
  uint8_t l[4];
  p32(l, 600);
  if (type == 0x0003) { s->allocs++; p16(r, 0x0103); at = put_attr(r, put_xor(r, at, 0x0016, &s->relayed[slot - 1]), 0x000d, l, 4); }
  else if (type == 0x0004) { s->refreshes++; p16(r, 0x0104); at = put_attr(r, at, 0x000d, l, 4); }
  else if (type == 0x0008) { s->perms++; p16(r, 0x0108); }
  else if (type == 0x0009) { s->chans++; s->bound_chan = chan; p16(r, 0x0109); }
  else return;
  enqueue_reply(s, slot, r, sign_reply(s, r, at));
}
static void sim_send(void *u, const lo_addr_t *to, const uint8_t *data, size_t len) {
  sim_t *s = u;
  int slot = lo_addr_same(to, &s->srv[0]) ? 1 : lo_addr_same(to, &s->srv[1]) ? 2 : 0;
  assert(slot > 0);
  srv_handle(s, slot, data, len);
}
static void sim_tunnel(void *u, int slot, const uint8_t *data, size_t len) {
  ((sim_t *)u)->tunnel_out++;
  srv_handle(u, slot, data, len);
}
static void flush(sim_t *s) {
  while (s->qn > 0) {
    uint8_t q[1500]; size_t l = s->qlen[0]; int sl = s->qslot[0];
    memcpy(q, s->queue[0], l);
    memmove(s->queue, s->queue + 1, (size_t)(s->qn - 1) * 1500);
    memmove(s->qlen, s->qlen + 1, (size_t)(s->qn - 1) * sizeof(size_t));
    memmove(s->qslot, s->qslot + 1, (size_t)(s->qn - 1) * sizeof(int));
    s->qn--;
    if (s->srv_tunnel[sl - 1]) lo_net_tunnel_input(s->net, sl, q, l, s->now);
    else lo_net_input(s->net, q, l, &s->srv[sl - 1], s->now);
  }
}
static void on_stream_data(void *u, lo_stream_t *st) {
  sim_t *s = u; s->got_stream_data = true;
  s->got_len += lo_stream_recv(st, s->got_buf + s->got_len, sizeof(s->got_buf) - s->got_len);
}
static void sim_init(sim_t *s) {
  memset(s, 0, sizeof(*s));
  s->rng = 0x12345678abcdef01ULL;
  s->srv[0] = (lo_addr_t){{198, 51, 100, 1}, 3478, 0};
  s->srv[1] = (lo_addr_t){{198, 51, 100, 2}, 3478, 0};
  s->relayed[0] = (lo_addr_t){{198, 51, 100, 10}, 50001, 0};
  s->relayed[1] = (lo_addr_t){{198, 51, 100, 20}, 50002, 0};
  s->realm = "lightsout"; s->nonce = "nonce1";
  s->user = "1700000600:0123456789abcdef"; s->pass = "secretpass";
  char cred[128];
  int cn = snprintf(cred, sizeof(cred), "%s:%s:%s", s->user, s->realm, s->pass);
  lo_md5(cred, (size_t)cn, s->key);
  lo_net_ops_t ops = {.send = sim_send, .random = sim_rand, .unix_time = sim_time,
                      .relay = sim_relay, .tunnel = sim_tunnel, .user = s};
  s->net = lo_net_new(&ops);
  assert(s->net);
}

static void test_full_flow_and_slots(void) {
  sim_t s;
  sim_init(&s);
  s.send_438_once = true; s.got_437_once = true;
  lo_relay_t r1 = {.server = s.srv[0], .tunnel = false};
  lo_relay_t r2 = {.server = s.srv[1], .tunnel = true};
  s.srv_tunnel[1] = true;
  strcpy(r1.user, s.user); strcpy(r1.pass, s.pass);
  strcpy(r2.user, s.user); strcpy(r2.pass, s.pass);
  assert(lo_net_relay_set(s.net, 1, &r1) && lo_net_relay_set(s.net, 2, &r2));
  flush(&s);
  lo_addr_t at1 = {0}, at2 = {0};
  assert(lo_net_relay_at(s.net, 1, &at1) && lo_addr_same(&at1, &s.relayed[0]));
  assert(lo_net_relay_at(s.net, 2, &at2) && lo_addr_same(&at2, &s.relayed[1]));
  assert(s.sent_438 && s.allocs == 2 && s.tunnel_out >= 2);
  assert(s.ev_n == 2 && s.evs[0].event == LO_RELAY_READY && s.evs[1].event == LO_RELAY_READY);

  lo_addr_t peer = {{203, 0, 113, 5}, 40000, 1};
  lo_net_relay_allow(s.net, &peer);
  flush(&s);
  assert(s.sent_437 && s.allocs == 3);
  lo_net_tick(s.net, s.now);
  flush(&s);
  assert(s.perms >= 2);

  /* Unallowed peer is dropped; allowed peer flows through Send/Data and ChannelBind/ChannelData */
  uint8_t bad_ind[64];
  lo_addr_t unallowed = {{203, 0, 113, 99}, 12345, 0};
  p16(bad_ind, 0x0017); memcpy(bad_ind + 4, COOKIE, 4); memset(bad_ind + 8, 7, 12);
  size_t bi = put_attr(bad_ind, put_xor(bad_ind, 20, 0x0012, &unallowed), 0x0013, "hello", 5);
  p16(bad_ind + 2, (uint16_t)(bi - 20));
  uint8_t n8[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  lo_stream_cb_t cb = {.data = on_stream_data};
  lo_stream_t *st = lo_net_stream(s.net, &peer, n8, &cb, &s);
  lo_net_input(s.net, bad_ind, bi, &s.srv[0], s.now);
  assert(!s.got_stream_data);
  for (int i = 0; i < 40; i++) {
    uint8_t d = (uint8_t)('a' + (i % 26));
    assert(lo_stream_datagram(st, &d, 1));
    flush(&s);
  }
  assert(s.sends > 0 && s.chans == 1 && s.chan_pkts > 0);

  /* Refresh at half lifetime (300 s) and UDP keep-alive every 20 s vs tunnel 4 min */
  int binds_before = s.binds, ref_before = s.refreshes;
  s.now += 25000; lo_net_tick(s.net, s.now); flush(&s);
  assert(s.binds == binds_before + 1);
  s.now += 280000; lo_net_tick(s.net, s.now); flush(&s);
  assert(s.refreshes >= ref_before + 2 && s.binds >= binds_before + 2);

  lo_addr_t p0 = peer; p0.via = 0;
  assert(!lo_addr_same(&peer, &p0));
  lo_stream_close(st);
  lo_net_relay_drop(s.net, 1);
  assert(!lo_net_relay_at(s.net, 1, &at1));
  lo_net_free(s.net);
}

static void test_loss_bad_mi_refused_and_lost(void) {
  sim_t s;
  lo_relay_t r = {.server = {{198, 51, 100, 1}, 3478, 0}};
  sim_init(&s); s.drop_every_2nd = 1;
  strcpy(r.user, s.user); strcpy(r.pass, s.pass);
  assert(lo_net_relay_set(s.net, 1, &r));
  for (int i = 0; i < 40 && !lo_net_relay_at(s.net, 1, NULL); i++) { flush(&s); s.now += 300; lo_net_tick(s.net, s.now); }
  assert(lo_net_relay_at(s.net, 1, NULL));
  lo_net_free(s.net);

  sim_init(&s); s.bad_mi = true;
  assert(lo_net_relay_set(s.net, 1, &r)); flush(&s);
  assert(!lo_net_relay_at(s.net, 1, NULL));
  lo_net_free(s.net);

  sim_init(&s); s.err_override = 486;
  assert(lo_net_relay_set(s.net, 1, &r)); flush(&s);
  assert(s.ev_n == 1 && s.evs[0].event == LO_RELAY_REFUSED && s.evs[0].code == 486);
  lo_net_free(s.net);

  sim_init(&s); s.silent = true;
  assert(lo_net_relay_set(s.net, 1, &r));
  for (int i = 0; i < 30 && s.ev_n == 0; i++) { s.now += 250; lo_net_tick(s.net, s.now); }
  assert(s.ev_n == 1 && s.evs[0].event == LO_RELAY_LOST);
  lo_net_free(s.net);
}

static void test_fuzz_100k(void) {
  sim_t s;
  sim_init(&s); s.silent = true;
  lo_relay_t r = {.server = s.srv[0]};
  strcpy(r.user, s.user); strcpy(r.pass, s.pass);
  assert(lo_net_relay_set(s.net, 1, &r));
  lo_addr_t peer = {{203, 0, 113, 1}, 5000, 0};
  lo_net_relay_allow(s.net, &peer);
  uint8_t buf[256], rnd[2];
  for (int i = 0; i < 100000; i++) {
    sim_rand(&s, rnd, 2);
    size_t len = rnd[0] ? rnd[0] : 1;
    sim_rand(&s, buf, len);
    if ((i & 3) == 0 && len >= 8) memcpy(buf + 4, COOKIE, 4);
    if ((i & 7) == 0) lo_net_tunnel_input(s.net, 1, buf, len, s.now + i);
    else lo_net_input(s.net, buf, len, &s.srv[0], s.now + i);
  }
  lo_net_free(s.net);
}

int main(void) {
  test_md5_rfc1321();
  test_hmac_sha1_rfc2202();
  test_fixture_rfc5769();
  test_full_flow_and_slots();
  test_loss_bad_mi_refused_and_lost();
  test_fuzz_100k();
  puts("test_reach_turn: ok");
  return 0;
}
