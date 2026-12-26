#include "test_nearby_util.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

/* Devices of one account pair by themselves */

static tr_nearby_account_t g_right, g_wrong;
static tr_nearby_trust_t *g_trust[3];
static tr_nearby_t *C;
static atomic_int g_unpaired, g_parted[4], g_pauses;

static void on_unpaired(void *user, const char *id, tr_nearby_parted_t why) {
    (void)user;
    assert(strlen(id) == 32);
    g_parted[why]++;
    g_unpaired++;
}

static void on_pause(void *user) {
    (void)user;
    g_pauses++;
}

static void test_rules(void) {
    tr_nearby_candidate_t c[2] = {{.id = "b", .seen_ms = 1000}, {.id = "d", .seen_ms = 1000}};
    assert(tr_nearby_auto_next(c, 2, "a", 1000) == 0 && tr_nearby_auto_next(c, 2, "c", 1000) == 1);
    assert(tr_nearby_auto_next(c, 2, "e", 15999) == -1 && tr_nearby_auto_next(c, 2, "e", 16000) == 0);
    c[0].stopped = true;
    c[1].seen_ms = 0; /* no candidate at present */
    assert(tr_nearby_auto_next(c, 2, "a", 90000) == -1);

    tr_nearby_candidate_t r = {.seen_ms = 1};
    tr_nearby_auto_result(&r, "busy", false, 100);
    assert(!r.stopped && r.not_before_ms == 5100);
    static const int waits[] = {60, 120, 240, 480, 900, 900};
    static const char *const soft[] = {"unreachable", "connection", "timeout", "hidden", "limit", "storage"};
    for (int i = 0; i < 6; ++i) {
        tr_nearby_auto_result(&r, soft[i], false, 100);
        assert(!r.stopped && r.not_before_ms == 100 + waits[i] * 1000);
    }
    static const char *const hard[] = {"passkey", "nopasskey", "identity", "version"};
    for (int i = 0; i < 4; ++i) {
        r = (tr_nearby_candidate_t){0};
        tr_nearby_auto_result(&r, hard[i], false, 1);
        assert(r.stopped && r.mismatch == (i == 0));
    }
    r = (tr_nearby_candidate_t){0};
    tr_nearby_auto_result(&r, "connection", true, 1); /* our proof was sent */
    assert(r.stopped);
    tr_nearby_auto_result(&r, "", true, 1);
    assert(!r.stopped && !r.mismatch && !r.not_before_ms && !r.wait_ms);
}

static tr_nearby_t *start_one(int i) {
    static const char *const keys[] = {"ka", "kb", "kc"}, *const dirs[] = {"ta", "tb", "tc"};
    (void)mkdir(in_root(dirs[i]), 0700);
    g_trust[i] = tr_nearby_trust_open(in_root(dirs[i]));
    tr_nearby_config_t cfg = {.identity_path = in_root(keys[i]), .display_name = keys[i], .transfer = g_transfer,
                              .trust = g_trust[i], .on_unpaired = on_unpaired, .on_passkey_pause = on_pause};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    return n;
}

static void begin_auto(void) {
    A = start_one(0);
    B = start_one(1);
    assert(strcmp(tr_nearby_id(A), tr_nearby_id(B)) < 0);
    g_unpaired = g_pauses = 0;
}

static void end_auto(void) {
    tr_nearby_stop(C);
    C = NULL;
    end(0);
    for (int i = 0; i < 3; ++i) {
        tr_nearby_trust_close(g_trust[i]);
        g_trust[i] = NULL;
    }
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s' '%s'", in_root("ta"), in_root("tb"), in_root("tc"));
    assert(system(cmd) == 0);
}

/* What the announcement of a device would add: its username. */
static void named(tr_nearby_t *n, const char *id, const char *user) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->device_count; ++i) {
        if (strcmp(n->devices[i].found.id, id) == 0) {
            snprintf(n->devices[i].found.user, sizeof(n->devices[i].found.user), "%s", user);
        }
    }
    pthread_mutex_unlock(&n->mu);
    tr_nearby_devices_changed(n);
}

static void meet(tr_nearby_t *a, tr_nearby_t *b) {
    introduce(a, b);
    named(a, tr_nearby_id(b), "karim");
}

static bool has(tr_nearby_t *n, const tr_nearby_t *other) { return tr_nearby_trusts(n, tr_nearby_id(other)); }

static tr_nearby_device_t listed_as(tr_nearby_t *n, const char *id) {
    tr_nearby_device_t d[TR_NEARBY_DEVICES_MAX], none = {0};
    size_t count = tr_nearby_devices(n, d, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(d[i].id, id) == 0) return d[i];
    }
    return none;
}

static int failures(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    int count = n->passkey_pause.running ? -1 : n->passkey_pause.failed_count;
    pthread_mutex_unlock(&n->mu);
    return count;
}

static void test_pairs_by_itself(void) {
    begin_auto();
    meet(A, B);
    meet(B, A);
    usleep(100000);
    assert(!has(A, B) && !has(B, A)); /* no account, no attempt */
    assert(tr_nearby_set_account(A, &g_right));
    usleep(100000);
    assert(!has(A, B)); /* the other one has none yet */
    assert(tr_nearby_set_account(B, &g_right));
    tr_nearby_test_advance(A, 61000); /* after "nopasskey" only a new account would help */
    assert(tr_nearby_set_account(A, &g_right));
    WAIT(has(A, B) && has(B, A));
    tr_nearby_pairing_t p;
    WAIT(tr_nearby_pairing(B, &p) && p.state == TR_NEARBY_PAIR_PAIRED);
    assert(p.automatic && p.incoming && strcmp(p.user, "Karim") == 0);
    tr_nearby_paired_t d;
    assert(tr_nearby_trust_find(g_trust[0], tr_nearby_id(B), &d) && tr_nearby_user_equal(d.user, "karim"));
    assert(listed_as(A, tr_nearby_id(B)).paired && !listed_as(A, tr_nearby_id(B)).mismatch);

    /* a removed device stays away until it is allowed again */
    assert(tr_nearby_unpair(B, tr_nearby_id(A)));
    WAIT(!has(A, B) && g_unpaired == 2);
    assert(g_parted[TR_NEARBY_PARTED_HERE] == 1 && g_parted[TR_NEARBY_PARTED_THERE] == 1);
    assert(listed_as(B, tr_nearby_id(A)).removed);
    usleep(200000);
    assert(!has(A, B) && !has(B, A) && failures(A) == 0);
    assert(tr_nearby_trust_allow(g_trust[1], tr_nearby_id(A)));
    tr_nearby_devices_changed(B);
    tr_nearby_test_advance(B, 16000);
    tr_nearby_test_advance(A, 16000 * 60);
    WAIT(has(A, B) && has(B, A));

    /* another passkey unpairs both sides and is tried once */
    g_unpaired = 0;
    int left = g_parted[TR_NEARBY_PARTED_LEFT];
    assert(tr_nearby_set_account(A, &g_wrong));
    WAIT(!has(A, B) && !has(B, A) && g_unpaired == 2);
    assert(g_parted[TR_NEARBY_PARTED_LEFT] == left + 1 && g_parted[TR_NEARBY_PARTED_THERE] == 1);
    WAIT(listed_as(A, tr_nearby_id(B)).mismatch && listed_as(B, tr_nearby_id(A)).mismatch);
    WAIT(failures(A) >= 0 && failures(B) >= 0);
    int before = failures(A) + failures(B);
    tr_nearby_test_advance(A, 16000);
    tr_nearby_test_advance(B, 16000);
    usleep(200000);
    assert(failures(A) + failures(B) == before && before >= 1 && before <= 2 && !has(A, B) && !has(B, A));
    end_auto();
}

static void test_smaller_asks(void) {
    begin_auto();
    assert(tr_nearby_set_account(A, &g_right) && tr_nearby_set_account(B, &g_right));
    meet(B, A);
    usleep(200000);
    assert(!has(B, A)); /* the larger id waits */
    tr_nearby_test_advance(B, 15000);
    WAIT(has(A, B) && has(B, A));
    end_auto();
}

static void test_three(void) {
    begin_auto();
    C = start_one(2);
    tr_nearby_t *all[] = {A, B, C};
    for (int i = 0; i < 3; ++i) assert(tr_nearby_set_account(all[i], &g_right));
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) {
            if (i != k) meet(all[i], all[k]);
        }
    }
    for (int i = 0; i < 2000; ++i) {
        if (has(A, B) && has(B, A) && has(A, C) && has(C, A) && has(B, C) && has(C, B)) break;
        if (i % 100 == 99) {
            for (int k = 0; k < 3; ++k) tr_nearby_test_advance(all[k], 16000);
        }
        usleep(10000);
    }
    assert(has(A, B) && has(B, A) && has(A, C) && has(C, A) && has(B, C) && has(C, B));
    end_auto();
}

/* A device that claims our username and knows no passkey: it sends the wrong answer
 * (`answers`) or leaves after our proof. */
static void liar(const char *key, bool answers) {
    raw_t r;
    uint16_t port;
    int fd = tr_nearby_open_listener(0, &port);
    raw_identity(&r, key);
    tr_nearby_test_add_device(A, r.identity.id, "liar", "127.0.0.1", port);
    named(A, r.identity.id, "Karim");
    WAIT((r.t.fd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0);
    OK(tr_nearby_tls_handshake(&r.t, r.ctx, true, soon()));
    char *json = NULL;
    size_t len = 0;
    tr_nearby_pair_ask_t ask;
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    assert(tr_nearby_pair_parse(json, len, &ask) && ask.account && strcmp(ask.user, "Karim") == 0);
    free(json);
    tr_nearby_step_t s = {.kind = TR_NEARBY_STEP_CHALLENGE};
    s.b[TR_NEARBY_SRP_LEN - 1] = 3;
    OK(tr_nearby_frame_write(&r.t, tr_nearby_step_build(&s), 5000));
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    free(json);
    if (answers) {
        tr_nearby_step_t paired = {.kind = TR_NEARBY_STEP_PAIRED};
        OK(tr_nearby_frame_write(&r.t, tr_nearby_step_build(&paired), 5000));
    }
    tr_nearby_tls_close(&r.t, true);
    tr_nearby_pairing_t p;
    WAIT(tr_nearby_pairing(A, &p) && strcmp(p.peer_id, r.identity.id) == 0 && p.state >= TR_NEARBY_PAIR_PAIRED);
    assert(p.state == TR_NEARBY_PAIR_FAILED && !tr_nearby_trusts(A, r.identity.id));
    tr_nearby_test_advance(A, 16000);
    usleep(100000);
    assert(accept4(fd, NULL, NULL, SOCK_NONBLOCK) < 0); /* one guess */
    raw_close(&r);
    close(fd);
}

/* The account changes while a pairing with the old one is still on its way: a device that
 * knows the old passkey must not become one of the new account. */
static void test_account_changed_meanwhile(void) {
    begin_auto();
    assert(tr_nearby_set_account(A, &g_right));
    raw_t r;
    uint16_t port;
    int fd = tr_nearby_open_listener(0, &port);
    raw_identity(&r, "old");
    tr_nearby_test_add_device(A, r.identity.id, "old", "127.0.0.1", port);
    named(A, r.identity.id, "Karim");
    char id[17];
    (void)tr_nearby_pair_account(A, r.identity.id, id, g_err, sizeof(g_err)); /* unless it started by itself */
    WAIT((r.t.fd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0);
    OK(tr_nearby_tls_handshake(&r.t, r.ctx, true, soon()));
    char *json = NULL;
    size_t len = 0;
    tr_nearby_pair_ask_t ask;
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    assert(tr_nearby_pair_parse(json, len, &ask) && ask.account);
    free(json);
    tr_nearby_srp_t side;
    assert(tr_nearby_srp_begin_b(&side, &g_right.verifier, NULL));
    tr_nearby_step_t challenge = {.kind = TR_NEARBY_STEP_CHALLENGE}, proof, paired = {.kind = TR_NEARBY_STEP_PAIRED};
    memcpy(challenge.salt, g_right.verifier.salt, sizeof(challenge.salt));
    memcpy(challenge.b, side.pub, sizeof(challenge.b));
    OK(tr_nearby_frame_write(&r.t, tr_nearby_step_build(&challenge), 5000));
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    assert(tr_nearby_step_parse(json, len, &proof));
    free(json);
    assert(tr_nearby_srp_finish_b(&side, tr_nearby_id(A), r.identity.id, &g_right.verifier, ask.a, proof.hash,
                                  paired.hash));
    tr_nearby_srp_wipe(&side);
    assert(tr_nearby_set_account(A, &g_wrong));
    OK(tr_nearby_frame_write(&r.t, tr_nearby_step_build(&paired), 5000));
    tr_nearby_pairing_t p;
    WAIT(tr_nearby_pairing(A, &p) && p.state >= TR_NEARBY_PAIR_PAIRED);
    assert(p.state == TR_NEARBY_PAIR_FAILED && !tr_nearby_trusts(A, r.identity.id) && failures(A) == 0);
    raw_close(&r);
    close(fd);
    end_auto();
}

static void test_guesses_and_pause(void) {
    begin_auto();
    assert(tr_nearby_set_account(A, &g_right) && tr_nearby_set_account(B, &g_right));
    for (int i = 0; i < 5; ++i) {
        char key[8];
        snprintf(key, sizeof(key), "liar%d", i);
        liar(key, i % 2);
        assert(failures(A) == (i == 4 ? 0 : i + 1));
    }
    WAIT(g_pauses == 1);
    /* paused in both directions */
    meet(A, B);
    char id[17];
    assert(!tr_nearby_pair_account(A, tr_nearby_id(B), id, g_err, sizeof(g_err)) && strstr(g_err, "paused"));
    meet(B, A);
    assert(tr_nearby_pair_account(B, tr_nearby_id(A), id, g_err, sizeof(g_err)));
    tr_nearby_pairing_t p;
    WAIT(tr_nearby_pairing(B, &p) && p.state >= TR_NEARBY_PAIR_PAIRED);
    assert(p.state == TR_NEARBY_PAIR_FAILED && strcmp(p.reason, "limit") == 0 && !has(A, B));
    end_auto();
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    tr_nearby_identity_t a, b;
    assert(tr_nearby_identity_load(in_root("ka"), &a) && tr_nearby_identity_load(in_root("kb"), &b));
    if (strcmp(a.id, b.id) > 0) {
        assert(rename(in_root("ka"), in_root("k")) == 0 && rename(in_root("kb"), in_root("ka")) == 0 &&
               rename(in_root("k"), in_root("kb")) == 0);
    }
    tr_nearby_identity_free(&a);
    tr_nearby_identity_free(&b);
    assert(tr_nearby_account_make("Karim", "correct horse", &g_right));
    assert(tr_nearby_account_make("Karim", "battery staple", &g_wrong));
    test_rules();
    int fds = count_fds();
    test_pairs_by_itself();
    test_smaller_asks();
    test_three();
    test_guesses_and_pause();
    test_account_changed_meanwhile();
    assert(count_fds() == fds);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_auto: ok");
    return 0;
}
