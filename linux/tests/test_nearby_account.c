#include "nearby/tr_nearby_trust.h"
#include "nearby/tr_nearby_wire.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The username, the account secret and what is kept of both */

static char g_dir[] = "/tmp/gd-account-XXXXXX";

static const char *at(const char *leaf) {
    static char bufs[4][256];
    static size_t next;
    char *b = bufs[next++ % 4];
    snprintf(b, sizeof(bufs[0]), "%s/%s", g_dir, leaf);
    return b;
}

static void put(const char *leaf, const char *data) {
    FILE *f = fopen(at(leaf), "wb");
    assert(f && fputs(data, f) >= 0 && fclose(f) == 0);
}

static bool there(const char *leaf) { return access(at(leaf), F_OK) == 0; }

static void test_usernames(void) {
    char out[TR_NEARBY_USER_CAP];
    assert(tr_nearby_user_clean("  Karim R  ", out) && strcmp(out, "Karim R") == 0);
    assert(tr_nearby_user_clean("ab", out) && !tr_nearby_user_clean("a", out) && !out[0]);
    assert(!tr_nearby_user_clean("", out) && !tr_nearby_user_clean("   a   ", out) && !tr_nearby_user_clean(NULL, out));
    assert(tr_nearby_user_clean("abcdefghijklmnopqrstuvwxyz012345", out));
    assert(!tr_nearby_user_clean("abcdefghijklmnopqrstuvwxyz0123456", out)); /* 33 code points */
    char wide[128] = "";
    for (int i = 0; i < 15; ++i) strcat(wide, "👻");
    strcat(wide, "abc"); /* 63 bytes */
    assert(tr_nearby_user_clean(wide, out) && strlen(out) == 63);
    strcat(wide, "d");
    assert(!tr_nearby_user_clean(wide, out));
    static const char *const bad[] = {"a\tb", "a\x7F", "a\xC2\x85", "e\xCC\x81", "ab\xC3", "ab\xC0\xAF", "ab\xED\xA0\x80"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) assert(!tr_nearby_user_clean(bad[i], out));
    assert(tr_nearby_user_equal("Karim", "kARIM") && !tr_nearby_user_equal("Élodie", "élodie"));
    assert(!tr_nearby_user_equal("", "") && !tr_nearby_user_equal("ab", "abc") && !tr_nearby_user_equal(NULL, "ab"));
}

static void test_passkeys(void) {
    assert(strcmp(tr_nearby_account_problem("x", "correct horse"), "A username needs 2 to 32 characters.") == 0);
    assert(strcmp(tr_nearby_account_problem("ab", "xk7 pq2"), "A passkey needs 8 to 64 characters.") == 0);
    assert(!tr_nearby_account_problem("ab", "xk7 pq2!"));
    char longest[66] = "";
    for (int i = 0; i < 64; ++i) strcat(longest, i % 3 ? "a" : "7");
    assert(!tr_nearby_account_problem("ab", longest));
    strcat(longest, "a");
    assert(strcmp(tr_nearby_account_problem("ab", longest), "A passkey needs 8 to 64 characters.") == 0);
    assert(strstr(tr_nearby_account_problem("ab", "12345678"), "too easy"));
    assert(strstr(tr_nearby_account_problem("ab", "cle\xCC\x81 secrete"), "accent"));
    assert(strstr(tr_nearby_account_problem("ab", "tab\tinside it"), "control"));
    assert(tr_nearby_account_problem("ab", NULL));
}

static void test_fixture(void) {
    static char buf[65536];
    FILE *f = fopen(FIXTURES "/nearby-pairing.json", "rb");
    assert(f);
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    tr_jv_t *root = tr_json_parse(buf, n);
    const tr_jv_t *accounts = tr_jv_get(root, "accounts");
    assert(tr_jv_len(accounts) == 3);
    for (size_t i = 0; i < 3; ++i) {
        const tr_jv_t *v = tr_jv_at(accounts, i);
        tr_nearby_account_t a;
        assert(tr_nearby_account_make(tr_jv_str(tr_jv_get(v, "user"), ""), tr_jv_str(tr_jv_get(v, "passkey"), ""), &a));
        assert(strcmp(a.secret, tr_jv_str(tr_jv_get(v, "secret"), "")) == 0 && tr_nearby_verifier_valid(&a.verifier));
    }
    tr_json_free(root);
}

static tr_nearby_paired_t device(int i) {
    tr_nearby_paired_t d = {.name = "Pixel", .user = "Karim", .type = "phone", .since = i};
    snprintf(d.id, sizeof(d.id), "%032x", i);
    return d;
}

static void test_store(void) {
    tr_nearby_trust_t *t = tr_nearby_trust_open(g_dir);
    tr_nearby_account_t a, b;
    char user[TR_NEARBY_USER_CAP];
    assert(t && !tr_nearby_trust_account(t, NULL) && !tr_nearby_trust_setup_done(t));
    put("nearby-paired.json", "[{\"id\":\"00000000000000000000000000000001\",\"name\":\"a\",\"type\":\"phone\",\"since\":1}]");
    tr_nearby_trust_close(t);
    t = tr_nearby_trust_open(g_dir);
    assert(!tr_nearby_trust_find(t, device(1).id, NULL) && there("nearby-paired.json")); /* never read */
    put("nearby-passkey.json", "{}");

    assert(tr_nearby_account_make("Karim", "correct horse", &a));
    tr_nearby_paired_t d = device(2), got;
    assert(tr_nearby_trust_add(t, &d));
    assert(tr_nearby_trust_set_account(t, &a) && tr_nearby_trust_set_setup_done(t, true));
    assert(!there("nearby-paired.json") && !there("nearby-passkey.json"));
    assert(!tr_nearby_trust_find(t, d.id, NULL)); /* a new account has no devices yet */
    struct stat st;
    assert(stat(at("nearby-account.json"), &st) == 0 && (st.st_mode & 0777) == 0600);
    assert(tr_nearby_trust_admit(t, &d, &a.verifier, false) == TR_NEARBY_ADMITTED);
    assert(tr_nearby_trust_set_who(t, TR_NEARBY_WHO_PAIRED));
    tr_nearby_trust_close(t);
    t = tr_nearby_trust_open(g_dir);
    assert(tr_nearby_trust_account(t, &b) && memcmp(&a, &b, sizeof(a)) == 0 && tr_nearby_trust_setup_done(t));
    assert(tr_nearby_trust_find(t, d.id, &got) && strcmp(got.user, "Karim") == 0);
    tr_nearby_trust_user(t, user);
    assert(strcmp(user, "Karim") == 0);

    /* removed: off the list, not admitted, until allowed; the oldest of 64 falls out */
    assert(tr_nearby_trust_block(t, d.id) && tr_nearby_trust_removed(t, d.id) && !tr_nearby_trust_find(t, d.id, NULL));
    assert(tr_nearby_trust_admit(t, &d, &a.verifier, true) == TR_NEARBY_NOT_WELCOME);
    for (int i = 100; i < 163; ++i) assert(tr_nearby_trust_block(t, device(i).id));
    assert(tr_nearby_trust_removed(t, d.id) && tr_nearby_trust_block(t, device(200).id));
    assert(!tr_nearby_trust_removed(t, d.id) && tr_nearby_trust_removed(t, device(200).id));
    assert(tr_nearby_trust_allow(t, device(200).id) && !tr_nearby_trust_removed(t, device(200).id));
    static char removed[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1];
    tr_nearby_trust_close(t);
    t = tr_nearby_trust_open(g_dir);
    assert(tr_nearby_trust_removed_list(t, removed) == 63 && strcmp(removed[0], device(100).id) == 0);
    assert(!tr_nearby_trust_block(t, "short"));

    assert(tr_nearby_trust_add(t, &d));
    assert(tr_nearby_trust_set_account(t, NULL) && !tr_nearby_trust_account(t, NULL) && !there("nearby-account.json"));
    assert(!tr_nearby_trust_find(t, d.id, NULL) && tr_nearby_trust_removed_list(t, removed) == 0);

    /* a damaged account is set aside: no account, not set up, no devices, also next time */
    assert(tr_nearby_trust_set_account(t, &a) && tr_nearby_trust_add(t, &d) && tr_nearby_trust_set_setup_done(t, true));
    tr_nearby_trust_close(t);
    put("nearby-account.json", "{\"user\":\"Karim\",\"secret\":\"00\"}");
    for (int i = 0; i < 2; ++i) {
        t = tr_nearby_trust_open(g_dir);
        assert(!tr_nearby_trust_account(t, NULL) && !tr_nearby_trust_setup_done(t));
        assert(!tr_nearby_trust_find(t, d.id, NULL) && there("nearby-account.json.damaged"));
        assert(tr_nearby_trust_who(t) == TR_NEARBY_WHO_PAIRED);
        tr_nearby_trust_close(t);
    }
    static const char *const leaves[] = {"nearby.json", "nearby-devices.json", "nearby-account.json.damaged"};
    for (int i = 0; i < 3; ++i) assert(unlink(at(leaves[i])) == 0);
}

#define ASK "{\"v\":1,\"type\":\"connect\",\"name\":\"n\",\"device\":\"phone\""

static void test_user_on_the_wire(void) {
    tr_nearby_connect_t c;
    static const char *const without[] = {ASK "}", ASK ",\"user\":5}", ASK ",\"user\":\"a\"}", ASK ",\"user\":\"a\\u0000bc\"}",
                                          ASK ",\"user\":\"a\\nb\"}", ASK ",\"user\":null}"};
    for (size_t i = 0; i < sizeof(without) / sizeof(without[0]); ++i) {
        assert(tr_nearby_connect_parse(without[i], strlen(without[i]), &c) && !c.user[0]);
    }
    tr_nearby_hello_t h = {.name = "n", .device = "desktop", .port = 9}, back;
    for (int i = 0; i < 63; ++i) h.user[i] = 'u'; /* 63 bytes, but too many characters */
    char *json = tr_nearby_hello_build(&h, false);
    assert(tr_nearby_hello_parse(json, strlen(json), false, &back) && !back.user[0]);
    free(json);
    memset(h.user, 0, sizeof(h.user));
    for (int i = 0; i < 15; ++i) strcat(h.user, "👻");
    strcat(h.user, "abc");
    json = tr_nearby_hello_build(&h, false);
    assert(strlen(h.user) == 63 && tr_nearby_hello_parse(json, strlen(json), false, &back) && strcmp(back.user, h.user) == 0);
    free(json);

    tr_nearby_file_t file = {.name = "x", .size = 1};
    tr_nearby_offer_t offer = {.name = "n", .user = "Karim", .files = &file, .count = 1}, got;
    json = tr_nearby_offer_build(&offer);
    assert(tr_nearby_offer_parse(json, strlen(json), &got) && strcmp(got.user, "Karim") == 0);
    tr_nearby_offer_free(&got);
    free(json);

    tr_nearby_pair_ask_t pair = {.name = "n", .device = "phone", .user = "Karim", .account = true}, p;
    json = tr_nearby_pair_build(&pair);
    assert(strstr(json, "\"method\":\"account\"") && tr_nearby_pair_parse(json, strlen(json), &p));
    assert(p.account && strcmp(p.user, "Karim") == 0);
    free(json);
}

int main(void) {
    assert(mkdtemp(g_dir));
    test_usernames();
    test_passkeys();
    test_fixture();
    test_store();
    test_user_on_the_wire();
    assert(rmdir(g_dir) == 0);
    puts("test_nearby_account: ok");
    return 0;
}
