#include "test_nearby_util.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <openssl/rand.h>

/* Asking to control a computer */

#define TOKEN "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

static tr_nearby_trust_t *g_ta, *g_tb;
static atomic_int g_grants, g_grant_paired, g_revoked, g_remove_meanwhile;

static void on_unpaired(void *user, const char *id, tr_nearby_parted_t why) {
    (void)user, (void)why;
    assert(strlen(id) == 32);
    g_revoked++;
}

static bool grant(void *user, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out) {
    (void)user;
    assert(strlen(ask->id) == 32 && ask->addr && !ask->via_tailnet);
    g_grants++;
    g_grant_paired = ask->paired;
    if (g_remove_meanwhile) assert(tr_nearby_trust_block(g_tb, ask->id));
    *out = (tr_nearby_access_grant_t){.port = 5000, .token = TOKEN};
    return true;
}

static tr_nearby_t *start_with(const char *key, tr_nearby_trust_t *trust, int answer_ms, bool grants) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer,
                              .answer_timeout_ms = answer_ms, .trust = trust, .grant = grants ? grant : NULL, .on_unpaired = on_unpaired};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    return n;
}

static void begin_access(int answer_ms, bool grants) {
    const char *dirs[] = {in_root("ta"), in_root("tb")};
    for (int i = 0; i < 2; ++i) (void)mkdir(dirs[i], 0700);
    g_ta = tr_nearby_trust_open(dirs[0]);
    g_tb = tr_nearby_trust_open(dirs[1]);
    A = start_with("ka", g_ta, 0, false);
    B = start_with("kb", g_tb, answer_ms, grants);
    introduce(A, B);
    g_grants = 0;
}

static void end_access(void) {
    end(0);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", in_root("ta"), in_root("tb"));
    assert(system(cmd) == 0);
}

static tr_nearby_access_t newest(tr_nearby_t *n) {
    tr_nearby_access_t all[TR_NEARBY_ACCESS_MAX] = {{.state = TR_NEARBY_ACCESS_WAITING}};
    (void)tr_nearby_accesses(n, all, TR_NEARBY_ACCESS_MAX);
    return all[0];
}

static void connect_b(void) {
    char id[17];
    if (!tr_nearby_connect(A, tr_nearby_id(B), id, g_err, sizeof(g_err))) fprintf(stderr, "%s\n", g_err);
    assert(id[0] && !g_err[0]);
}

static void ends_as(tr_nearby_t *n, tr_nearby_access_state_t state, const char *reason) {
    WAIT(newest(n).state != TR_NEARBY_ACCESS_WAITING);
    tr_nearby_access_t a = newest(n);
    if (a.state != state || strcmp(a.reason, reason) != 0) {
        fprintf(stderr, "%s: got %d/%s, want %d/%s\n", n == A ? "A" : "B", a.state, a.reason, state, reason);
        abort();
    }
}

static void asked(void) {
    WAIT(newest(B).id[0] && newest(B).state == TR_NEARBY_ACCESS_WAITING && newest(B).incoming);
    assert(strcmp(newest(B).peer_id, tr_nearby_id(A)) == 0 && strcmp(newest(B).name, "ka") == 0);
}

static void forgive_b(void) {
    pthread_mutex_lock(&B->mu);
    B->guard = (tr_nearby_guard_t){0};
    pthread_mutex_unlock(&B->mu);
}

static void test_stranger(void) {
    begin_access(0, true);
    connect_b();
    asked();
    assert(g_grants == 0 && !tr_nearby_access_answer(A, newest(A).id, true));
    assert(tr_nearby_access_answer(B, newest(B).id, true));
    ends_as(A, TR_NEARBY_ACCESS_GRANTED, "");
    ends_as(B, TR_NEARBY_ACCESS_GRANTED, "");
    char want[256];
    snprintf(want, sizeof(want), "http://127.0.0.1:5000/t/%s", TOKEN);
    assert(strcmp(newest(A).url, want) == 0 && !newest(B).url[0] && g_grants == 1 && !g_grant_paired);
    assert(!tr_nearby_access_answer(B, newest(B).id, true) && !tr_nearby_access_cancel(A, newest(A).id));

    connect_b();
    asked();
    assert(tr_nearby_access_answer(B, newest(B).id, false));
    ends_as(A, TR_NEARBY_ACCESS_REFUSED, "declined");
    ends_as(B, TR_NEARBY_ACCESS_REFUSED, "declined");

    connect_b(); /* withdrawn */
    asked();
    assert(tr_nearby_access_cancel(A, newest(A).id));
    ends_as(A, TR_NEARBY_ACCESS_FAILED, "cancelled");
    ends_as(B, TR_NEARBY_ACCESS_FAILED, "cancelled");

    forgive_b();
    for (int i = 0; i < 3; ++i) {
        connect_b();
        asked();
        assert(tr_nearby_access_answer(B, newest(B).id, false));
        ends_as(A, TR_NEARBY_ACCESS_REFUSED, "declined");
        ends_as(B, TR_NEARBY_ACCESS_REFUSED, "declined");
    }
    connect_b();
    ends_as(A, TR_NEARBY_ACCESS_REFUSED, "limit");

    forgive_b(); /* removed while it waits */
    connect_b();
    asked();
    assert(tr_nearby_unpair(B, tr_nearby_id(A)) && tr_nearby_trust_removed(g_tb, tr_nearby_id(A)));
    ends_as(A, TR_NEARBY_ACCESS_REFUSED, "hidden");
    assert(!tr_nearby_unpair(B, tr_nearby_id(A)) && g_grants == 1);
    end_access();
}

static void test_timeout_and_no_callback(void) {
    begin_access(300, true);
    connect_b();
    ends_as(A, TR_NEARBY_ACCESS_REFUSED, "timeout");
    ends_as(B, TR_NEARBY_ACCESS_REFUSED, "timeout");
    assert(g_grants == 0);
    end_access();
    begin_access(0, false);
    connect_b();
    asked();
    assert(tr_nearby_access_answer(B, newest(B).id, true));
    ends_as(A, TR_NEARBY_ACCESS_REFUSED, "unavailable");
    ends_as(B, TR_NEARBY_ACCESS_FAILED, "unavailable");
    end_access();
}

static void test_paired(void) {
    begin_access(0, true);
    tr_nearby_paired_t d = {.name = "Mine", .user = "Karim", .type = "desktop"};
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(A));
    assert(tr_nearby_trust_add(g_tb, &d));
    connect_b();
    ends_as(A, TR_NEARBY_ACCESS_GRANTED, ""); /* nobody is asked */
    ends_as(B, TR_NEARBY_ACCESS_GRANTED, "");
    assert(g_grants == 1 && g_grant_paired && strcmp(newest(B).name, "Mine") == 0 && strcmp(newest(B).user, "Karim") == 0);
    end_access();
}

static void on_friends(void *user) { tr_nearby_friends_control_check(user); }

/* A friend is asked about, unless the owner lets it control without asking. */
static void test_friend(void) {
    begin_access(0, true);
    tr_nearby_friends_t *f = tr_nearby_friends_of(B);
    tr_nearby_friend_t d = {.name = "Samira", .type = "desktop", .since = 1};
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(A));
    tr_nearby_friends_on_change(f, on_friends, B);
    for (int ended = 0; ended < 2; ++ended) {
        assert(tr_nearby_friends_add(f, &d));
        connect_b();
        asked();
        assert(tr_nearby_access_answer(B, newest(B).id, false));
        ends_as(A, TR_NEARBY_ACCESS_REFUSED, "declined");
        ends_as(B, TR_NEARBY_ACCESS_REFUSED, "declined");
        g_revoked = g_grants = 0;
        assert(tr_nearby_friends_set_remote(f, d.id, true));
        for (int i = 0; i < 2; ++i) {
            connect_b();
            ends_as(A, TR_NEARBY_ACCESS_GRANTED, ""); /* nobody is asked */
            ends_as(B, TR_NEARBY_ACCESS_GRANTED, "");
        }
        assert(g_grants == 2 && !g_grant_paired && g_revoked == 0);
        /* The switch off and the end of the friendship both end it at once, and once. */
        if (ended) assert(tr_nearby_friend_end(B, d.id));
        else assert(tr_nearby_friends_set_remote(f, d.id, false));
        assert(g_revoked == 1);
        connect_b();
        asked();
        assert(tr_nearby_access_cancel(A, newest(A).id));
        ends_as(B, TR_NEARBY_ACCESS_FAILED, "cancelled");
        assert(g_grants == 2);
        forgive_b();
    }
    end_access();
}

/* The owner removes the device while its permission is made: it must not survive that. */
static void test_removed_meanwhile(void) {
    for (int paired = 0; paired < 2; ++paired) {
        begin_access(0, true);
        tr_nearby_paired_t d = {.name = "Mine", .user = "Karim", .type = "desktop"};
        snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(A));
        if (paired) assert(tr_nearby_trust_add(g_tb, &d));
        g_revoked = 0;
        g_remove_meanwhile = 1;
        connect_b();
        if (!paired) {
            asked();
            assert(tr_nearby_access_answer(B, newest(B).id, true));
        }
        ends_as(A, TR_NEARBY_ACCESS_REFUSED, "hidden");
        ends_as(B, TR_NEARBY_ACCESS_REFUSED, "hidden");
        assert(g_revoked == 1 && !newest(A).url[0]);
        g_remove_meanwhile = 0;
        end_access();
    }
}

/* A phone asks; and only a computer can be asked. */
static void test_phones(void) {
    begin_access(0, true);
    raw_t r;
    raw_identity(&r, "raw");
    r.t.fd = connect_from(1);
    OK(tr_nearby_tls_handshake(&r.t, r.ctx, false, soon()));
    tr_nearby_connect_t c = {.name = "Pixel", .device = "phone", .user = "Karim"};
    OK(tr_nearby_frame_write(&r.t, tr_nearby_connect_build(&c), 5000));
    WAIT(newest(B).id[0]);
    assert(strcmp(newest(B).type, "phone") == 0 && strcmp(newest(B).user, "Karim") == 0);
    assert(tr_nearby_access_answer(B, newest(B).id, true));
    char *json = NULL;
    size_t len = 0;
    tr_nearby_access_grant_t g;
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    assert(tr_nearby_access_parse(json, len, &g) && g.port == 5000 && strcmp(g.token, TOKEN) == 0 && !g.url[0]);
    free(json);
    raw_close(&r);

    pthread_mutex_lock(&A->mu);
    memcpy(A->devices[0].found.type, "phone", 6);
    pthread_mutex_unlock(&A->mu);
    char id[17];
    assert(!tr_nearby_connect(A, tr_nearby_id(B), id, g_err, sizeof(g_err)) && strstr(g_err, "Only a computer"));
    assert(!tr_nearby_connect(A, "nobody", id, g_err, sizeof(g_err)) && strstr(g_err, "no longer nearby"));
    end_access();
}

static void test_messages(void) {
    static const char *const good[] = {"https://pc.tail1234.ts.net", "https://a-b.ts.net:8443", "https://pc.x.ts.net:65535"};
    static const char *const bad[] = {
        "http://pc.x.ts.net", "https://pc.example.com", "https://user@pc.x.ts.net", "https://pc.x.ts.net/",
        "https://pc.x.ts.net/path", "https://evil.ts.net.example", "https://.ts.net", "https://ts.net",
        "https://pc..ts.net", "https://pc.x.ts.net:", "https://pc.x.ts.net:0", "https://pc.x.ts.net:65536",
        "https://pc.x.ts.net?q", "https://pc.x.ts.net#f", "HTTPS://pc.x.ts.net", "https://evilts.net", ""};
    for (size_t i = 0; i < 3; ++i) assert(tr_nearby_access_url_ok(good[i]));
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        if (tr_nearby_access_url_ok(bad[i])) fprintf(stderr, "%s was accepted\n", bad[i]);
        assert(!tr_nearby_access_url_ok(bad[i]));
    }
    static const char *const refused[] = {
        "{\"type\":\"access\"}", "{\"type\":\"access\",\"port\":1}", "{\"type\":\"access\",\"token\":\"" TOKEN "\"}",
        "{\"type\":\"access\",\"port\":0,\"token\":\"" TOKEN "\"}", "{\"type\":\"access\",\"port\":1,\"token\":\"AB\"}",
        "{\"type\":\"access\",\"port\":1,\"token\":\"" TOKEN "\",\"url\":\"http://x\"}",
        "{\"type\":\"accept\",\"url\":\"https://pc.x.ts.net\"}"};
    tr_nearby_access_grant_t g = {.url = "https://pc.x.ts.net"}, back;
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        assert(!tr_nearby_access_parse(refused[i], strlen(refused[i]), &back) && !back.port && !back.url[0]);
    }
    char *json = tr_nearby_access_build(&g);
    assert(json && tr_nearby_access_parse(json, strlen(json), &back) && strcmp(back.url, g.url) == 0 && !back.port);
    free(json);
    assert(!tr_nearby_access_build(&(tr_nearby_access_grant_t){0}));
    assert(!tr_nearby_access_build(&(tr_nearby_access_grant_t){.port = 1}));
    for (int left = 0; left < 2; ++left) {
        json = tr_nearby_unpair_build(left);
        assert(json && tr_nearby_message_type(json, strlen(json)) == TR_NEARBY_MESSAGE_UNPAIR);
        assert(tr_nearby_unpair_left(json, strlen(json)) == (left == 1));
        free(json);
    }
    static const char odd[] = "{\"v\":1,\"type\":\"unpair\",\"left\":\"true\"}";
    assert(!tr_nearby_unpair_left(odd, sizeof(odd) - 1));

    tr_nearby_connect_t c = {.name = "x", .device = "phone", .user = "Karim"}, parsed;
    char *ask = tr_nearby_connect_build(&c);
    assert(tr_nearby_message_type(ask, strlen(ask)) == TR_NEARBY_MESSAGE_CONNECT);
    size_t len = strlen(ask);
    unsigned seed = 7;
    for (int i = 0; i < 10000; ++i) {
        char frame[256];
        memcpy(frame, ask, len + 1);
        for (int k = rand_r(&seed) % 4; k >= 0; --k) frame[(size_t)rand_r(&seed) % len] = (char)(rand_r(&seed) % 256);
        (void)tr_nearby_connect_parse(frame, len, &parsed);
        (void)tr_nearby_access_parse(frame, len, &back);
        (void)tr_nearby_message_type(frame, len);
    }
    free(ask);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    int fds = count_fds();
    test_messages();
    test_stranger();
    test_timeout_and_no_callback();
    test_paired();
    test_friend();
    test_removed_meanwhile();
    test_phones();
    assert(count_fds() == fds);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_access: ok");
    return 0;
}
