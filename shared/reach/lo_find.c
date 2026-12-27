/* Find secret and the keys made from it (R6), with a small SHA-256 and HMAC-SHA-256. */
#include "lo_reach.h"

#include <string.h>

#include "../third_party/monocypher/optional/monocypher-ed25519.h"
#include "../third_party/secp256k1/include/secp256k1_extrakeys.h"

typedef struct {
  uint32_t h[8];
  uint8_t block[64];
  size_t fill;
  uint64_t total;
} sha256_t;

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha256_block(sha256_t *s, const uint8_t *p) {
  static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t w[64], v[8];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t a = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t b = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + a + w[i - 7] + b;
  }
  memcpy(v, s->h, sizeof(v));
  for (int i = 0; i < 64; i++) {
    uint32_t t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
    uint32_t t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof(v[0]));
    v[4] += t1;
    v[0] = t1 + t2;
  }
  for (int i = 0; i < 8; i++) s->h[i] += v[i];
  lo_wipe(w, sizeof(w));
  lo_wipe(v, sizeof(v));
}

static void sha256_init(sha256_t *s) {
  static const uint32_t h0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, h0, sizeof(h0));
  s->fill = 0;
  s->total = 0;
}

static void sha256_add(sha256_t *s, const void *data, size_t n) {
  const uint8_t *p = data;
  s->total += n;
  while (n) {
    size_t take = 64 - s->fill;
    if (take > n) take = n;
    memcpy(s->block + s->fill, p, take);
    s->fill += take;
    p += take;
    n -= take;
    if (s->fill == 64) {
      sha256_block(s, s->block);
      s->fill = 0;
    }
  }
}

static void sha256_end(sha256_t *s, uint8_t out[32]) {
  uint64_t bits = s->total * 8;
  uint8_t pad = 0x80, zero = 0, len[8];
  sha256_add(s, &pad, 1);
  while (s->fill != 56) sha256_add(s, &zero, 1);
  for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
  sha256_add(s, len, 8);
  for (int i = 0; i < 32; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
  lo_wipe(s, sizeof(*s));
}

void lo_sha256(const void *data, size_t n, uint8_t out[32]) {
  sha256_t s;
  sha256_init(&s);
  sha256_add(&s, data, n);
  sha256_end(&s, out);
}

/* HMAC-SHA-256 with a 32-byte key over a label. */
static void hmac_label(const uint8_t key[32], const char *label, uint8_t out[32]) {
  uint8_t ipad[64], opad[64], inner[32];
  sha256_t s;
  for (int i = 0; i < 64; i++) {
    uint8_t k = i < 32 ? key[i] : 0;
    ipad[i] = k ^ 0x36;
    opad[i] = k ^ 0x5c;
  }
  sha256_init(&s);
  sha256_add(&s, ipad, sizeof(ipad));
  sha256_add(&s, label, strlen(label));
  sha256_end(&s, inner);
  sha256_init(&s);
  sha256_add(&s, opad, sizeof(opad));
  sha256_add(&s, inner, sizeof(inner));
  sha256_end(&s, out);
  lo_wipe(ipad, sizeof(ipad));
  lo_wipe(opad, sizeof(opad));
  lo_wipe(inner, sizeof(inner));
}

static bool is_code(const char *code) {
  size_t n = strlen(code);
  return n == 16 && strspn(code, "0123456789abcdef") == n;
}

/* The first label (nostr, nostr1, nostr2 ...) whose value is a valid secp256k1 secret. */
static bool nostr_keys(lo_find_t *out) {
  secp256k1_context *ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
  if (!ctx) return false;
  secp256k1_keypair pair;
  secp256k1_xonly_pubkey pub;
  bool ok = false;
  for (int i = 0; i < 10 && !ok; i++) {
    char label[8] = "nostr";
    if (i) label[5] = (char)('0' + i);
    hmac_label(out->f, label, out->nostr_secret);
    ok = secp256k1_keypair_create(ctx, &pair, out->nostr_secret) &&
         secp256k1_keypair_xonly_pub(ctx, &pub, NULL, &pair) &&
         secp256k1_xonly_pubkey_serialize(ctx, out->nostr_public, &pub);
  }
  lo_wipe(&pair, sizeof(pair));
  secp256k1_context_destroy(ctx);
  return ok;
}

bool lo_find_keys(const char *user_folded, const char *code16, lo_find_t *out) {
  if (!out) return false;
  memset(out, 0, sizeof(*out));
  if (!user_folded || !*user_folded || !code16 || !is_code(code16)) return false;

  static const char prefix[] = "lightsout-find-v1\n";
  sha256_t s;
  sha256_init(&s);
  sha256_add(&s, prefix, sizeof(prefix) - 1);
  sha256_add(&s, user_folded, strlen(user_folded));
  sha256_add(&s, "\n", 1);
  sha256_add(&s, code16, 16);
  sha256_end(&s, out->f);

  hmac_label(out->f, "sign", out->sign_seed);
  hmac_label(out->f, "seal", out->seal);

  uint8_t seed[32], secret[64];
  memcpy(seed, out->sign_seed, sizeof(seed)); /* the key pair function wipes its seed */
  crypto_ed25519_key_pair(secret, out->sign_public, seed);
  lo_wipe(secret, sizeof(secret));
  lo_wipe(seed, sizeof(seed));

  if (!nostr_keys(out)) {
    lo_wipe(out, sizeof(*out));
    return false;
  }
  return true;
}
