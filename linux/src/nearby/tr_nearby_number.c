#include "tr_nearby_number.h"

#include <stdio.h>
#include <string.h>

#include <openssl/crypto.h>
#include <openssl/err.h>

#define TEXT(s) {(s), sizeof(s) - 1}

bool tr_nearby_hash(const tr_nearby_part_t *parts, size_t count, uint8_t out[TR_NEARBY_HASH_LEN]) {
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = md && EVP_DigestInit_ex(md, EVP_sha256(), NULL) == 1;
    for (size_t i = 0; ok && i < count; ++i) {
        ok = EVP_DigestUpdate(md, parts[i].data, parts[i].len) == 1;
    }
    ok = ok && EVP_DigestFinal_ex(md, out, NULL) == 1;
    EVP_MD_CTX_free(md); /* wipes its state */
    if (!ok) {
        OPENSSL_cleanse(out, TR_NEARBY_HASH_LEN);
        ERR_clear_error();
    }
    return ok;
}

static bool valid_ids(const char *id_a, const char *id_b) {
    char code[TR_NEARBY_CODE_LEN + 1];
    return tr_nearby_code(id_a, code) && tr_nearby_code(id_b, code);
}

bool tr_nearby_commit(const char *id_a, const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN],
                      uint8_t out[TR_NEARBY_HASH_LEN]) {
    memset(out, 0, TR_NEARBY_HASH_LEN);
    if (!valid_ids(id_a, id_b)) return false;
    const tr_nearby_part_t parts[] = {TEXT("ghostdesk-commit"),
                                      {id_a, TR_NEARBY_ID_LEN},
                                      {id_b, TR_NEARBY_ID_LEN},
                                      {nonce_a, TR_NEARBY_NONCE_LEN}};
    return tr_nearby_hash(parts, sizeof(parts) / sizeof(parts[0]), out);
}

bool tr_nearby_commit_check(const uint8_t commit[TR_NEARBY_HASH_LEN], const char *id_a,
                            const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN]) {
    uint8_t want[TR_NEARBY_HASH_LEN];
    return tr_nearby_commit(id_a, id_b, nonce_a, want) &&
           CRYPTO_memcmp(commit, want, sizeof(want)) == 0;
}

bool tr_nearby_number(const char *id_a, const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN],
                      const uint8_t nonce_b[TR_NEARBY_NONCE_LEN], char out[TR_NEARBY_NUMBER_LEN + 1]) {
    out[0] = '\0';
    if (!valid_ids(id_a, id_b)) return false;
    const tr_nearby_part_t parts[] = {TEXT("ghostdesk-number"),
                                      {id_a, TR_NEARBY_ID_LEN},
                                      {id_b, TR_NEARBY_ID_LEN},
                                      {nonce_a, TR_NEARBY_NONCE_LEN},
                                      {nonce_b, TR_NEARBY_NONCE_LEN}};
    uint8_t md[TR_NEARBY_HASH_LEN];
    if (!tr_nearby_hash(parts, sizeof(parts) / sizeof(parts[0]), md)) return false;
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i) value = value << 8 | md[i];
    unsigned number = (unsigned)(value % 1000000u);
    snprintf(out, TR_NEARBY_NUMBER_LEN + 1, "%03u %03u", number / 1000u, number % 1000u);
    return true;
}
