/* MD5 (RFC 1321) and HMAC-SHA1 (RFC 2104), used only for TURN long-term credentials. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

static uint32_t rotl32(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }

static uint32_t get32le(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static const uint32_t MD5_K[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

static const uint8_t MD5_S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const uint8_t *p) {
  uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 16; i++) w[i] = get32le(p + 4 * i);
  for (int i = 0; i < 64; i++) {
    uint32_t f, g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = (uint32_t)i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (uint32_t)(5 * i + 1) & 15u;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (uint32_t)(3 * i + 5) & 15u;
    } else {
      f = c ^ (b | ~d);
      g = (uint32_t)(7 * i) & 15u;
    }
    uint32_t s = MD5_S[((i >> 4) << 2) | (i & 3)];
    uint32_t t = d;
    d = c;
    c = b;
    b = b + rotl32(a + f + MD5_K[i] + w[g], s);
    a = t;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
}

void lo_md5(const void *data, size_t n, uint8_t out[16]) {
  const uint8_t *p = data;
  uint32_t h[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
  uint8_t tail[128] = {0};
  size_t whole = (n / 64) * 64, rest = n - whole, size = rest < 56 ? 64 : 128;
  for (size_t i = 0; i < whole; i += 64) md5_block(h, p + i);
  if (rest) memcpy(tail, p + whole, rest);
  tail[rest] = 0x80;
  uint64_t bits = (uint64_t)n * 8;
  for (int i = 0; i < 8; i++) tail[size - 8 + i] = (uint8_t)(bits >> (8 * i));
  for (size_t i = 0; i < size; i += 64) md5_block(h, tail + i);
  for (int i = 0; i < 4; i++) put32le(out + 4 * i, h[i]);
  lo_wipe(tail, sizeof(tail));
}

void lo_hmac_sha1(const void *key, size_t key_len, const void *data, size_t n, uint8_t out[20]) {
  uint8_t k[64] = {0}, pad[64 + 20];
  if (key_len > 64)
    lo_dht_sha1(key, key_len, k);
  else if (key_len)
    memcpy(k, key, key_len);

  /* Inner hash: SHA1((k ^ 0x36) || data) without allocating for normal STUN messages. */
  uint8_t inner_stack[1600];
  uint8_t *inner = inner_stack;
  if (64 + n > sizeof(inner_stack)) {
    /* Fallback: should not happen for TURN/STUN packets; keep safe without malloc. */
    lo_wipe(k, sizeof(k));
    memset(out, 0, 20);
    return;
  }
  for (int i = 0; i < 64; i++) inner[i] = k[i] ^ 0x36u;
  if (n) memcpy(inner + 64, data, n);
  lo_dht_sha1(inner, 64 + n, pad + 64);

  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5cu;
  lo_dht_sha1(pad, sizeof(pad), out);

  lo_wipe(k, sizeof(k));
  lo_wipe(pad, sizeof(pad));
  lo_wipe(inner_stack, 64 + n);
}
