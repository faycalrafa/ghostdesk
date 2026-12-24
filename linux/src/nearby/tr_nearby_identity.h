#pragma once

#include <stdbool.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#define TR_NEARBY_ID_LEN 32
#define TR_NEARBY_CODE_LEN 19 /* XXXX-XXXX-XXXX-XXXX */

typedef struct {
    EVP_PKEY *key;
    X509 *cert;
    char id[TR_NEARBY_ID_LEN + 1];
} tr_nearby_identity_t;

/* Loads this device's permanent identity, creating it only when `path` does not
 * exist. An unreadable or damaged file returns false and is left as it is. */
bool tr_nearby_identity_load(const char *path, tr_nearby_identity_t *out);
void tr_nearby_identity_free(tr_nearby_identity_t *identity);

/* First 32 lowercase hex digits of the SHA-256 of the certificate's public key, so
 * nothing else in the certificate can influence it. False, with `out` empty, unless
 * the key is P-256 in its one usual encoding. */
bool tr_nearby_id_from_cert(const X509 *cert, char out[TR_NEARBY_ID_LEN + 1]);

/* Device code shown to people, half of the id; false when `id` is not a valid id. */
bool tr_nearby_code(const char *id, char out[TR_NEARBY_CODE_LEN + 1]);
