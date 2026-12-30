/* Nodes of the DHT: the ones that answered, the candidates of a lookup by XOR distance, and SHA-1. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

/* ---- SHA-1, only for the target of a mutable item (BEP 44) ---- */
static uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

static void sha1_block(uint32_t h[5], const uint8_t *p) {
  uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 80; i++) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  for (int i = 0; i < 80; i++) {
    uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
    uint32_t k = i < 20 ? 0x5a827999 : i < 40 ? 0x6ed9eba1 : i < 60 ? 0x8f1bbcdc : 0xca62c1d6;
    uint32_t t = rotl(a, 5) + f + e + k + w[i];
    e = d;
    d = c;
    c = rotl(b, 30);
    b = a;
    a = t;
  }
  h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
}

void lo_dht_sha1(const uint8_t *data, size_t n, uint8_t out[20]) {
  uint32_t h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
  uint8_t tail[128] = {0};
  size_t whole = n / 64 * 64, rest = n - whole, size = rest < 56 ? 64 : 128;
  for (size_t i = 0; i < whole; i += 64) sha1_block(h, data + i);
  memcpy(tail, data + whole, rest);
  tail[rest] = 0x80;
  for (int i = 0; i < 8; i++) tail[size - 1 - i] = (uint8_t)(((uint64_t)n * 8) >> (8 * i));
  for (size_t i = 0; i < size; i += 64) sha1_block(h, tail + i);
  for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

bool lo_addr_same(const lo_addr_t *a, const lo_addr_t *b) {
  return a->port == b->port && a->via == b->via && memcmp(a->ip, b->ip, 4) == 0;
}

/* True for an address that a node on the Internet can have. */
bool lo_addr_public(const lo_addr_t *a) {
  const uint8_t *p = a->ip;
  if (!a->port || p[0] == 0 || p[0] == 10 || p[0] == 127 || p[0] >= 224) return false;
  if ((p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168)) return false;
  return !(p[0] == 169 && p[1] == 254) && !(p[0] == 100 && (p[1] & 0xc0) == 64);
}

/* ---- nodes that answered, newest first ---- */
static size_t good_find(const lo_net_t *net, const lo_addr_t *addr) {
  size_t i = 0;
  while (i < net->good_count && !lo_addr_same(&net->good[i].addr, addr)) i++;
  return i;
}

void lo_dht_good_add(lo_net_t *net, const uint8_t id[20], const lo_addr_t *addr) {
  size_t i = good_find(net, addr);
  if (i == net->good_count && net->good_count < LO_GOOD_MAX) net->good_count++;
  if (i == LO_GOOD_MAX) i--;
  memmove(net->good + 1, net->good, i * sizeof(net->good[0]));
  net->good[0].addr = *addr;
  memcpy(net->good[0].id, id, 20);
}

void lo_dht_good_drop(lo_net_t *net, const lo_addr_t *addr) {
  size_t i = good_find(net, addr);
  if (i == net->good_count) return;
  memmove(net->good + i, net->good + i + 1, (net->good_count - i - 1) * sizeof(net->good[0]));
  net->good_count--;
}

size_t lo_net_dht_good(const lo_net_t *net, lo_addr_t *out, size_t cap) {
  size_t n = net->good_count < cap ? net->good_count : cap;
  for (size_t i = 0; i < n; i++) out[i] = net->good[i].addr;
  return n;
}

/* ---- candidates of a lookup: nearest first, those without an id (start and saved nodes) last ---- */
static int closer(const uint8_t target[20], const lo_cand_t *a, const lo_cand_t *b) {
  if (a->has_id != b->has_id) return a->has_id;
  if (!a->has_id) return 0;
  for (int i = 0; i < 20; i++) {
    uint8_t x = a->id[i] ^ target[i], y = b->id[i] ^ target[i];
    if (x != y) return x < y;
  }
  return 0;
}

void lo_dht_cand_add(lo_lookup_t *l, const uint8_t *id, const lo_addr_t *addr) {
  lo_cand_t c;
  memset(&c, 0, sizeof(c));
  c.addr = *addr;
  if (id) {
    memcpy(c.id, id, 20);
    c.has_id = 1;
  }
  for (size_t i = 0; i < l->count; i++)
    if (lo_addr_same(&l->cand[i].addr, addr)) return;
  size_t at = 0;
  while (at < l->count && !closer(l->target, &c, &l->cand[at])) at++;
  if (l->count == LO_CAND_MAX) {
    /* The farthest one that is not waiting for an answer gives way. */
    size_t out = l->count;
    while (out > at && l->cand[out - 1].state == LO_C_SENT) out--;
    if (out <= at) return;
    memmove(l->cand + out - 1, l->cand + out, (l->count - out) * sizeof(c));
    l->count--;
  }
  memmove(l->cand + at + 1, l->cand + at, (l->count - at) * sizeof(c));
  l->cand[at] = c;
  l->count++;
}

/* The address that the DHT shall see next: an id changes a candidate's place. */
void lo_dht_cand_named(lo_lookup_t *l, size_t i, const uint8_t id[20]) {
  lo_cand_t c = l->cand[i];
  if (c.has_id) return;
  c.has_id = 1;
  memcpy(c.id, id, 20);
  memmove(l->cand + i, l->cand + i + 1, (l->count - i - 1) * sizeof(c));
  l->count--;
  size_t at = 0;
  while (at < l->count && !closer(l->target, &c, &l->cand[at])) at++;
  memmove(l->cand + at + 1, l->cand + at, (l->count - at) * sizeof(c));
  l->cand[at] = c;
  l->count++;
}
