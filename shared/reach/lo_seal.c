/* Sealing with XChaCha20-Poly1305: 0x01, 24 nonce bytes, 16 tag bytes, ciphertext (R6). */
#include "lo_reach.h"

#include <string.h>

#include "../third_party/monocypher/monocypher.h"

#define LO_SEAL_VERSION 0x01

size_t lo_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *in, size_t len,
               uint8_t *out, size_t cap) {
  if (!key || !nonce || !in || !out || len == 0 || cap < LO_SEAL_EXTRA || len > cap - LO_SEAL_EXTRA) return 0;
  out[0] = LO_SEAL_VERSION;
  memcpy(out + 1, nonce, LO_NONCE_LEN);
  crypto_aead_lock(out + LO_SEAL_EXTRA, out + 1 + LO_NONCE_LEN, key, nonce, NULL, 0, in, len);
  return len + LO_SEAL_EXTRA;
}

size_t lo_open(const uint8_t key[32], const uint8_t *in, size_t len, uint8_t *out, size_t cap) {
  if (!key || !in || !out || len <= LO_SEAL_EXTRA || in[0] != LO_SEAL_VERSION) return 0;
  size_t plain = len - LO_SEAL_EXTRA;
  if (plain > cap) return 0;
  if (crypto_aead_unlock(out, in + 1 + LO_NONCE_LEN, key, in + 1, NULL, 0, in + LO_SEAL_EXTRA, plain) != 0) return 0;
  return plain;
}

void lo_wipe(void *p, size_t n) {
  if (p && n) crypto_wipe(p, n);
}
