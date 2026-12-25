#include "tr_nearby_srp.h"

#include <string.h>

#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#define ROUNDS 600000
#define LEN TR_NEARBY_SRP_LEN
#define TEXT(s) {(s), sizeof(s) - 1}
#define HASH(out, ...) \
    tr_nearby_hash((const tr_nearby_part_t[]){__VA_ARGS__}, \
                   sizeof((const tr_nearby_part_t[]){__VA_ARGS__}) / sizeof(tr_nearby_part_t), out)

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

typedef struct {
    BN_CTX *ctx; /* clears its numbers when freed */
    BN_MONT_CTX *mont;
    BIGNUM *n, *g, *k;
} group_t;

static void group_free(group_t *m) {
    if (m->ctx) BN_CTX_end(m->ctx);
    BN_MONT_CTX_free(m->mont);
    BN_CTX_free(m->ctx);
    ERR_clear_error(); /* stale errors would confuse other TLS users of this thread */
}

/* Always followed by group_free(). */
static bool group_init(group_t *m) {
    memset(m, 0, sizeof(*m));
    m->ctx = BN_CTX_secure_new();
    if (!m->ctx) return false;
    BN_CTX_start(m->ctx);
    m->n = BN_CTX_get(m->ctx);
    m->g = BN_CTX_get(m->ctx);
    m->k = BN_CTX_get(m->ctx);
    m->mont = BN_MONT_CTX_new();
    uint8_t n[LEN], g[LEN], k[TR_NEARBY_HASH_LEN];
    /* RFC 5054 takes this prime from RFC 3526 and gives it the generator 5. */
    return m->k && m->mont && BN_get_rfc3526_prime_3072(m->n) && BN_set_word(m->g, 5) &&
           BN_MONT_CTX_set(m->mont, m->n, m->ctx) && BN_bn2binpad(m->n, n, LEN) == LEN &&
           BN_bn2binpad(m->g, g, LEN) == LEN && HASH(k, {n, LEN}, {g, LEN}) &&
           BN_bin2bn(k, sizeof(k), m->k);
}

static BIGNUM *number(group_t *m, const uint8_t *bytes, int len) {
    BIGNUM *bn = BN_CTX_get(m->ctx);
    return bn ? BN_bin2bn(bytes, len, bn) : NULL;
}

/* A public number of the other side, reduced; NULL when that is 0. */
static BIGNUM *public_number(group_t *m, const uint8_t pub[LEN]) {
    BIGNUM *bn = number(m, pub, LEN);
    return bn && BN_nnmod(bn, bn, m->n, m->ctx) && !BN_is_zero(bn) ? bn : NULL;
}

/* In constant time for the exponent. `base` is below N. */
static bool power(group_t *m, BIGNUM *out, const BIGNUM *base, const BIGNUM *exponent) {
    return BN_mod_exp_mont_consttime(out, base, exponent, m->n, m->ctx, m->mont) == 1;
}

/* Characters, or -1 when the text is not valid UTF-8 or holds combining marks. */
static int count_characters(const char *text) {
    static const uint32_t smallest[] = {0, 0x80, 0x800, 0x10000};
    const unsigned char *s = (const unsigned char *)text;
    int count = 0;
    for (; *s; ++count) {
        int more = *s < 0x80 ? 0 : (*s & 0xE0) == 0xC0 ? 1 : (*s & 0xF0) == 0xE0 ? 2
                   : (*s & 0xF8) == 0xF0 ? 3 : -1;
        if (more < 0 || count == TR_NEARBY_PASSKEY_MAX) return -1;
        uint32_t c = more == 0 ? *s : *s & (0x3Fu >> more);
        ++s;
        for (int i = 0; i < more; ++i, ++s) {
            if ((*s & 0xC0) != 0x80) return -1; /* also at the end of the text */
            c = c << 6 | (*s & 0x3Fu);
        }
        if (c < smallest[more] || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000) ||
            (c >= 0x300 && c < 0x370)) {
            return -1;
        }
    }
    return count;
}

bool tr_nearby_passkey_valid(const char *passkey) {
    return passkey && count_characters(passkey) >= TR_NEARBY_PASSKEY_MIN;
}

static BIGNUM *passkey_number(group_t *m, const char *passkey, const uint8_t *salt) {
    uint8_t x[32];
    BIGNUM *bn = NULL;
    if (tr_nearby_passkey_valid(passkey) &&
        PKCS5_PBKDF2_HMAC(passkey, (int)strlen(passkey), salt, TR_NEARBY_SRP_SALT_LEN, ROUNDS,
                          EVP_sha256(), sizeof(x), x) == 1) {
        bn = number(m, x, sizeof(x));
    }
    OPENSSL_cleanse(x, sizeof(x));
    return bn;
}

bool tr_nearby_verifier_make(const char *passkey, const uint8_t *salt, tr_nearby_verifier_t *out) {
    memset(out, 0, sizeof(*out));
    if (salt) memcpy(out->salt, salt, sizeof(out->salt));
    else if (RAND_bytes(out->salt, sizeof(out->salt)) != 1) return false;
    group_t m;
    BIGNUM *x = NULL, *v = NULL;
    bool ok = group_init(&m) && (x = passkey_number(&m, passkey, out->salt)) &&
              (v = BN_CTX_get(m.ctx)) && power(&m, v, m.g, x) &&
              BN_bn2binpad(v, out->v, LEN) == LEN;
    group_free(&m);
    if (!ok) OPENSSL_cleanse(out, sizeof(*out));
    return ok;
}

bool tr_nearby_verifier_valid(const tr_nearby_verifier_t *verifier) {
    group_t m;
    BIGNUM *v = NULL;
    bool ok = group_init(&m) && (v = number(&m, verifier->v, LEN)) && !BN_is_zero(v) &&
              !BN_is_one(v) && BN_cmp(v, m.n) < 0;
    group_free(&m);
    return ok;
}

bool tr_nearby_srp_public_valid(const uint8_t pub[LEN]) {
    group_t m;
    bool ok = group_init(&m) && public_number(&m, pub) != NULL;
    group_free(&m);
    return ok;
}

void tr_nearby_srp_wipe(tr_nearby_srp_t *side) { OPENSSL_cleanse(side, sizeof(*side)); }

/* g^secret, plus k*v for B. */
static bool begin(tr_nearby_srp_t *side, const tr_nearby_verifier_t *verifier,
                  const uint8_t *secret) {
    tr_nearby_srp_wipe(side);
    if (secret) memcpy(side->secret, secret, sizeof(side->secret));
    else if (RAND_priv_bytes(side->secret, sizeof(side->secret)) != 1) return false;
    group_t m;
    BIGNUM *s = NULL, *pub = NULL, *v = NULL;
    bool ok = group_init(&m) && (s = number(&m, side->secret, sizeof(side->secret))) &&
              (pub = BN_CTX_get(m.ctx)) && power(&m, pub, m.g, s);
    if (ok && verifier) {
        ok = (v = public_number(&m, verifier->v)) && BN_mod_mul(v, m.k, v, m.n, m.ctx) &&
             BN_mod_add(pub, pub, v, m.n, m.ctx);
    }
    side->ready = ok && !BN_is_zero(pub) && BN_bn2binpad(pub, side->pub, LEN) == LEN;
    group_free(&m);
    if (!side->ready) tr_nearby_srp_wipe(side);
    return side->ready;
}

bool tr_nearby_srp_begin_a(tr_nearby_srp_t *a, const uint8_t *secret) {
    return begin(a, NULL, secret);
}

bool tr_nearby_srp_begin_b(tr_nearby_srp_t *b, const tr_nearby_verifier_t *verifier,
                           const uint8_t *secret) {
    return begin(b, verifier, secret);
}

/* u = H(A | B); NULL when it is 0. */
static BIGNUM *mix(group_t *m, const uint8_t *pub_a, const uint8_t *pub_b) {
    uint8_t u[TR_NEARBY_HASH_LEN];
    BIGNUM *bn = HASH(u, {pub_a, LEN}, {pub_b, LEN}) ? number(m, u, sizeof(u)) : NULL;
    return bn && !BN_is_zero(bn) ? bn : NULL;
}

static bool proofs(const BIGNUM *shared, const char *id_a, const char *id_b, const uint8_t *salt,
                   const uint8_t *pub_a, const uint8_t *pub_b, uint8_t m1[TR_NEARBY_HASH_LEN],
                   uint8_t m2[TR_NEARBY_HASH_LEN]) {
    uint8_t s[LEN], key[TR_NEARBY_HASH_LEN];
    char code[TR_NEARBY_CODE_LEN + 1];
    bool ok = tr_nearby_code(id_a, code) && tr_nearby_code(id_b, code) &&
              BN_bn2binpad(shared, s, LEN) == LEN && HASH(key, {s, LEN}) &&
              HASH(m1, TEXT("ghostdesk-m1"), {id_a, TR_NEARBY_ID_LEN}, {id_b, TR_NEARBY_ID_LEN},
                   {salt, TR_NEARBY_SRP_SALT_LEN}, {pub_a, LEN}, {pub_b, LEN}, {key, sizeof(key)}) &&
              HASH(m2, TEXT("ghostdesk-m2"), {id_a, TR_NEARBY_ID_LEN}, {id_b, TR_NEARBY_ID_LEN},
                   {m1, TR_NEARBY_HASH_LEN}, {key, sizeof(key)});
    OPENSSL_cleanse(s, sizeof(s));
    OPENSSL_cleanse(key, sizeof(key));
    return ok;
}

bool tr_nearby_srp_finish_a(tr_nearby_srp_t *a, const char *id_a, const char *id_b,
                            const char *passkey, const uint8_t salt[TR_NEARBY_SRP_SALT_LEN],
                            const uint8_t pub_b[LEN], uint8_t m1[TR_NEARBY_HASH_LEN],
                            uint8_t m2[TR_NEARBY_HASH_LEN]) {
    group_t m;
    BIGNUM *other = NULL, *u = NULL, *x = NULL, *secret = NULL, *t = NULL;
    /* (B - k * g^x) ^ (a + u * x) */
    bool ok = group_init(&m) && a->ready && (other = public_number(&m, pub_b)) &&
              (u = mix(&m, a->pub, pub_b)) && (x = passkey_number(&m, passkey, salt)) &&
              (secret = number(&m, a->secret, sizeof(a->secret))) && (t = BN_CTX_get(m.ctx)) &&
              power(&m, t, m.g, x) && BN_mod_mul(t, m.k, t, m.n, m.ctx) &&
              BN_mod_sub(other, other, t, m.n, m.ctx) && BN_mul(t, u, x, m.ctx) &&
              BN_add(secret, secret, t) && power(&m, t, other, secret) &&
              proofs(t, id_a, id_b, salt, a->pub, pub_b, m1, m2);
    group_free(&m);
    tr_nearby_srp_wipe(a);
    if (!ok) {
        OPENSSL_cleanse(m1, TR_NEARBY_HASH_LEN);
        OPENSSL_cleanse(m2, TR_NEARBY_HASH_LEN);
    }
    return ok;
}

bool tr_nearby_srp_finish_b(tr_nearby_srp_t *b, const char *id_a, const char *id_b,
                            const tr_nearby_verifier_t *verifier, const uint8_t pub_a[LEN],
                            const uint8_t m1[TR_NEARBY_HASH_LEN], uint8_t m2[TR_NEARBY_HASH_LEN]) {
    group_t m;
    BIGNUM *other = NULL, *u = NULL, *v = NULL, *secret = NULL, *t = NULL;
    uint8_t want[TR_NEARBY_HASH_LEN] = {0};
    /* (A * v^u) ^ b */
    bool ok = group_init(&m) && b->ready && (other = public_number(&m, pub_a)) &&
              (u = mix(&m, pub_a, b->pub)) && (v = public_number(&m, verifier->v)) &&
              (secret = number(&m, b->secret, sizeof(b->secret))) && (t = BN_CTX_get(m.ctx)) &&
              power(&m, t, v, u) && BN_mod_mul(other, other, t, m.n, m.ctx) &&
              power(&m, t, other, secret) &&
              proofs(t, id_a, id_b, verifier->salt, pub_a, b->pub, want, m2) &&
              CRYPTO_memcmp(want, m1, sizeof(want)) == 0;
    group_free(&m);
    tr_nearby_srp_wipe(b);
    OPENSSL_cleanse(want, sizeof(want));
    if (!ok) OPENSSL_cleanse(m2, TR_NEARBY_HASH_LEN);
    return ok;
}
