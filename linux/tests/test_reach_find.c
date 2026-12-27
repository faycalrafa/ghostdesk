/* lo_find_keys against the vectors of .blocks/reach-vectors.py, and sealing. No network. */
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      fprintf(stderr, "failed at line %d: %s\n", __LINE__, #cond);       \
      exit(1);                                                           \
    }                                                                    \
  } while (0)

/* The next string value of "key" after *at; moves *at past it. */
static bool next_value(const char **at, const char *key, char *out, size_t cap) {
  char pattern[32];
  snprintf(pattern, sizeof(pattern), "\"%s\": \"", key);
  const char *p = strstr(*at, pattern);
  if (!p) return false;
  p += strlen(pattern);
  const char *end = strchr(p, '"');
  if (!end || (size_t)(end - p) >= cap) return false;
  memcpy(out, p, (size_t)(end - p));
  out[end - p] = 0;
  *at = end + 1;
  return true;
}

static void expect_hex(const char **at, const char *key, const uint8_t got[32]) {
  char want[80], have[65];
  CHECK(next_value(at, key, want, sizeof(want)));
  for (int i = 0; i < 32; i++) snprintf(have + 2 * i, 3, "%02x", got[i]);
  if (strcmp(want, have) != 0) {
    fprintf(stderr, "%s: want %s, have %s\n", key, want, have);
    exit(1);
  }
}

static void vectors(void) {
  static char json[8192];
  FILE *f = fopen(REACH_FIXTURE, "rb");
  CHECK(f);
  size_t n = fread(json, 1, sizeof(json) - 1, f);
  fclose(f);
  json[n] = 0;

  const char *at = json;
  char user[128], code[32];
  int seen = 0;
  while (next_value(&at, "user", user, sizeof(user))) {
    CHECK(next_value(&at, "code", code, sizeof(code)));
    lo_find_t keys;
    CHECK(lo_find_keys(user, code, &keys));
    expect_hex(&at, "f", keys.f);
    expect_hex(&at, "sign_seed", keys.sign_seed);
    expect_hex(&at, "sign_public", keys.sign_public);
    expect_hex(&at, "seal", keys.seal);
    expect_hex(&at, "nostr_secret", keys.nostr_secret);
    expect_hex(&at, "nostr_public", keys.nostr_public);
    seen++;
  }
  CHECK(seen == 3);

  lo_find_t keys;
  CHECK(!lo_find_keys("", "0123456789abcdef", &keys));
  CHECK(!lo_find_keys("faycal", "0123456789ABCDEF", &keys));
  CHECK(!lo_find_keys("faycal", "0123", &keys));
}

static void sealing(void) {
  uint8_t key[32], nonce[24], plain[] = "knock knock", sealed[128], opened[128];
  memset(key, 7, sizeof(key));
  memset(nonce, 9, sizeof(nonce));
  size_t n = lo_seal(key, nonce, plain, sizeof(plain), sealed, sizeof(sealed));
  CHECK(n == sizeof(plain) + LO_SEAL_EXTRA && sealed[0] == 1);
  CHECK(lo_open(key, sealed, n, opened, sizeof(opened)) == sizeof(plain));
  CHECK(memcmp(opened, plain, sizeof(plain)) == 0);
  for (size_t i = 0; i < n; i++) { /* one flipped bit anywhere fails */
    sealed[i] ^= 1;
    CHECK(lo_open(key, sealed, n, opened, sizeof(opened)) == 0);
    sealed[i] ^= 1;
  }
  key[0] ^= 1;
  CHECK(lo_open(key, sealed, n, opened, sizeof(opened)) == 0);
  CHECK(lo_seal(key, nonce, plain, sizeof(plain), sealed, sizeof(plain)) == 0);
  CHECK(lo_open(key, sealed, LO_SEAL_EXTRA, opened, sizeof(opened)) == 0);
  lo_wipe(key, sizeof(key));
  for (size_t i = 0; i < sizeof(key); i++) CHECK(key[i] == 0);
}

int main(void) {
  vectors();
  sealing();
  puts("ok");
  return 0;
}
