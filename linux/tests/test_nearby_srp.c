#include "nearby/tr_nearby_number.h"
#include "nearby/tr_nearby_srp.h"
#include "tr_json.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/bn.h>
#ifndef OPENSSL_NO_SRP
#include <openssl/srp.h>
#endif

#define LEN TR_NEARBY_SRP_LEN
#define HASH TR_NEARBY_HASH_LEN

static tr_jv_t *g_root;
static const char *g_a, *g_b; /* the ids */

static const char *text(const tr_jv_t *v, const char *key) {
    const char *s = tr_jv_str(tr_jv_get(v, key), NULL);
    assert(s);
    return s;
}

static void hex(const tr_jv_t *v, const char *key, uint8_t *out, size_t len) {
    const char *s = text(v, key);
    assert(strlen(s) == len * 2);
    for (size_t i = 0; i < len; ++i) {
        unsigned byte;
        assert(sscanf(s + i * 2, "%2x", &byte) == 1);
        out[i] = (uint8_t)byte;
    }
}

static void is(const tr_jv_t *v, const char *key, const uint8_t *got, size_t len) {
    uint8_t want[LEN];
    hex(v, key, want, len);
    if (memcmp(got, want, len) != 0) fprintf(stderr, "%s differs\n", key);
    assert(memcmp(got, want, len) == 0);
}

static bool all_zero(const void *bytes, size_t len) {
    const uint8_t *p = bytes;
    while (len > 0 && *p == 0) ++p, --len;
    return len == 0;
}

static void load(void) {
    static char buf[65536];
    FILE *f = fopen(FIXTURES "/nearby-pairing.json", "rb");
    assert(f);
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    assert(n < sizeof(buf) && (g_root = tr_json_parse(buf, n)));
    g_a = text(g_root, "idA");
    g_b = text(g_root, "idB");
}

static void test_number(void) {
    const tr_jv_t *cases = tr_jv_get(g_root, "compare");
    assert(tr_jv_len(cases) == 2);
    for (size_t i = 0; i < tr_jv_len(cases); ++i) {
        const tr_jv_t *v = tr_jv_at(cases, i);
        uint8_t na[TR_NEARBY_NONCE_LEN], nb[TR_NEARBY_NONCE_LEN], commit[HASH];
        char number[TR_NEARBY_NUMBER_LEN + 1];
        hex(v, "nonceA", na, sizeof(na));
        hex(v, "nonceB", nb, sizeof(nb));
        assert(tr_nearby_commit(g_a, g_b, na, commit));
        is(v, "commit", commit, sizeof(commit));
        assert(tr_nearby_number(g_a, g_b, na, nb, number) && strcmp(number, text(v, "number")) == 0);
        assert(tr_nearby_commit_check(commit, g_a, g_b, na));
        assert(!tr_nearby_commit_check(commit, g_b, g_a, na));
        assert(!tr_nearby_commit_check(commit, g_a, g_b, nb));
        commit[31] ^= 1;
        assert(!tr_nearby_commit_check(commit, g_a, g_b, na));
        assert(!tr_nearby_commit(g_a, "short", na, commit) && all_zero(commit, sizeof(commit)));
        assert(!tr_nearby_number(NULL, g_b, na, nb, number) && number[0] == '\0');
    }
}

/* The fixture's prime comes from the formula of the RFC; both tables of OpenSSL agree. */
static void test_group(void) {
    const tr_jv_t *group = tr_jv_get(g_root, "group");
    BN_CTX *ctx = BN_CTX_new();
    BIGNUM *n = NULL, *half = BN_new(), *rfc3526 = BN_get_rfc3526_prime_3072(NULL);
    assert(ctx && half && rfc3526 && BN_hex2bn(&n, text(group, "n")) == LEN * 2);
    assert(BN_cmp(n, rfc3526) == 0 && tr_jv_i64(tr_jv_get(group, "g"), 0) == 5);
    assert(BN_rshift1(half, n));
    assert(BN_check_prime(n, ctx, NULL) == 1 && BN_check_prime(half, ctx, NULL) == 1);
#ifndef OPENSSL_NO_SRP
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    const SRP_gN *rfc5054 = SRP_get_default_gN("3072");
#pragma GCC diagnostic pop
    assert(rfc5054 && BN_cmp(n, rfc5054->N) == 0 && BN_is_word(rfc5054->g, 5));
#endif
    BN_free(rfc3526);
    BN_free(half);
    BN_free(n);
    BN_CTX_free(ctx);
}

static void test_passkey(const tr_jv_t *v) {
    const char *passkey = text(v, "passkey");
    uint8_t salt[TR_NEARBY_SRP_SALT_LEN], secret_a[32], secret_b[32], m1[HASH], m2[HASH], answer[HASH];
    hex(v, "salt", salt, sizeof(salt));
    hex(v, "secretA", secret_a, sizeof(secret_a));
    hex(v, "secretB", secret_b, sizeof(secret_b));

    tr_nearby_verifier_t verifier;
    assert(tr_nearby_verifier_make(passkey, salt, &verifier) && tr_nearby_verifier_valid(&verifier));
    is(v, "verifier", verifier.v, LEN);
    tr_nearby_srp_t a, b;
    assert(tr_nearby_srp_begin_a(&a, secret_a) && tr_nearby_srp_begin_b(&b, &verifier, secret_b));
    is(v, "a", a.pub, LEN);
    is(v, "b", b.pub, LEN);
    tr_nearby_srp_t a2 = a, b2 = b, b3 = b;

    assert(tr_nearby_srp_finish_a(&a, g_a, g_b, passkey, salt, b.pub, m1, m2));
    is(v, "m1", m1, HASH);
    is(v, "m2", m2, HASH);
    assert(tr_nearby_srp_finish_b(&b, g_a, g_b, &verifier, a2.pub, m1, answer));
    assert(memcmp(answer, m2, HASH) == 0);

    /* one attempt, one guess */
    assert(all_zero(&a, sizeof(a)) && all_zero(&b, sizeof(b)));
    assert(!tr_nearby_srp_finish_b(&b, g_a, g_b, &verifier, a2.pub, m1, answer));
    assert(all_zero(answer, HASH));

    /* a proof is worth nothing between other devices or when changed */
    assert(!tr_nearby_srp_finish_b(&b2, g_b, g_a, &verifier, a2.pub, m1, answer));
    m1[0] ^= 1;
    assert(!tr_nearby_srp_finish_b(&b3, g_a, g_b, &verifier, a2.pub, m1, answer));
    assert(all_zero(answer, HASH));

    /* accents typed as separate marks would give another key: refused, never guessed at */
    const char *typed = text(v, "typed");
    assert(tr_nearby_passkey_valid(typed) == (strcmp(typed, passkey) == 0));
}

static void test_random_and_wrong(void) {
    tr_nearby_verifier_t one, two;
    assert(tr_nearby_verifier_make("correct horse", NULL, &one));
    assert(tr_nearby_verifier_make("correct horse", NULL, &two));
    assert(memcmp(one.salt, two.salt, sizeof(one.salt)) != 0 && memcmp(one.v, two.v, LEN) != 0);
    const char *const tries[] = {"correct horse", "correct hors", "Correct horse", "correct horse "};
    uint8_t before[LEN] = {0};
    for (size_t i = 0; i < 4; ++i) {
        tr_nearby_srp_t a, b;
        uint8_t m1[HASH], m2[HASH], answer[HASH];
        assert(tr_nearby_srp_begin_a(&a, NULL) && tr_nearby_srp_begin_b(&b, &one, NULL));
        assert(memcmp(before, a.pub, LEN) != 0);
        memcpy(before, a.pub, LEN);
        assert(tr_nearby_srp_finish_a(&a, g_a, g_b, tries[i], one.salt, b.pub, m1, m2));
        assert(tr_nearby_srp_finish_b(&b, g_a, g_b, &one, before, m1, answer) == (i == 0));
        assert(i == 0 ? memcmp(answer, m2, HASH) == 0 : all_zero(answer, HASH));
    }
}

static void test_zero(void) {
    uint8_t zero[LEN] = {0}, n[LEN], m1[HASH], m2[HASH], one[LEN] = {0};
    one[LEN - 1] = 1;
    hex(tr_jv_get(g_root, "group"), "n", n, LEN);
    tr_nearby_verifier_t verifier;
    assert(tr_nearby_verifier_make("123456", NULL, &verifier));
    const uint8_t *const bad[] = {zero, n};
    for (size_t i = 0; i < 2; ++i) {
        assert(!tr_nearby_srp_public_valid(bad[i]));
        tr_nearby_srp_t a, b;
        assert(tr_nearby_srp_begin_a(&a, NULL) && tr_nearby_srp_begin_b(&b, &verifier, NULL));
        assert(!tr_nearby_srp_finish_a(&a, g_a, g_b, "123456", verifier.salt, bad[i], m1, m2));
        assert(all_zero(m1, HASH) && all_zero(m2, HASH) && all_zero(&a, sizeof(a)));
        assert(!tr_nearby_srp_finish_b(&b, g_a, g_b, &verifier, bad[i], m1, m2));
        tr_nearby_verifier_t broken = verifier;
        memcpy(broken.v, bad[i], LEN);
        assert(!tr_nearby_verifier_valid(&broken) && !tr_nearby_srp_begin_b(&b, &broken, NULL));
        assert(all_zero(&b, sizeof(b)));
    }
    assert(tr_nearby_srp_public_valid(one));
}

static void test_passkey_rules(void) {
    char longest[65 * 4 + 1] = "";
    for (int i = 0; i < 64; ++i) strcat(longest, "👻");
    assert(tr_nearby_passkey_valid(longest)); /* characters, not bytes */
    strcat(longest, "👻");
    assert(!tr_nearby_passkey_valid(longest));
    assert(tr_nearby_passkey_valid("éééééé") && !tr_nearby_passkey_valid("ééééé"));
    assert(tr_nearby_passkey_valid("123456") && !tr_nearby_passkey_valid("12345"));
    static const char *const bad[] = {"", "12345\xC3", "12345\xE2\x82", "123456\x80", "123456\xC0\xAF",
                                      "123456\xE0\x80\xAF", "123456\xED\xA0\x80", "123456\xF4\x90\x80\x80",
                                      "123456\xFF", "12345e\xCC\x81"};
    tr_nearby_verifier_t v;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) assert(!tr_nearby_passkey_valid(bad[i]));
    assert(!tr_nearby_passkey_valid(NULL) && !tr_nearby_verifier_make("12345", NULL, &v));
    assert(all_zero(&v, sizeof(v)));
}

int main(void) {
    load();
    test_number();
    test_group();
    const tr_jv_t *passkeys = tr_jv_get(g_root, "passkeys");
    assert(tr_jv_len(passkeys) == 3);
    for (size_t i = 0; i < 3; ++i) test_passkey(tr_jv_at(passkeys, i));
    test_random_and_wrong();
    test_zero();
    test_passkey_rules();
    tr_json_free(g_root);
    puts("test_nearby_srp: ok");
    return 0;
}
