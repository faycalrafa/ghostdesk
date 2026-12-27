/* lo_reach: finding people over the Internet (icm/docs/reach.md). No function keeps global state. */
#ifndef LO_REACH_H
#define LO_REACH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LO_KEY_LEN 32
#define LO_NONCE_LEN 24
#define LO_TAG_LEN 16
/* Sealed bytes: 0x01, nonce, tag, ciphertext (R6). */
#define LO_SEAL_EXTRA (1 + LO_NONCE_LEN + LO_TAG_LEN)

typedef struct {
  uint8_t f[32];             /* find secret */
  uint8_t sign_seed[32];     /* ed25519 seed of the DHT item */
  uint8_t sign_public[32];
  uint8_t seal[32];          /* XChaCha20-Poly1305 key */
  uint8_t nostr_secret[32];  /* secp256k1 */
  uint8_t nostr_public[32];  /* x-only */
} lo_find_t;

/* Derives all keys from the folded username and the 16 lower-case hex digits of the device code. */
bool lo_find_keys(const char *user_folded, const char *code16, lo_find_t *out);

/* Returns the sealed length (len + LO_SEAL_EXTRA), or 0 on failure. len must not be 0. */
size_t lo_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *in, size_t len,
               uint8_t *out, size_t cap);

/* Returns the plain length, or 0 on failure. */
size_t lo_open(const uint8_t key[32], const uint8_t *in, size_t len, uint8_t *out, size_t cap);

void lo_wipe(void *p, size_t n);

/* Private router addresses that answer at TTL 2 and 3, in network byte order.
 * Returns their count (0 to 2), or -1 when the sockets are refused. Waits up to timeout_ms for each. */
int lo_trace_outer(uint32_t out[2], int timeout_ms);

#endif
