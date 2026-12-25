#include "test_nearby_pairing.h"
#include "nearby/tr_nearby_text.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

/* What the owner decides while others are already asking, and what strangers cannot use up */

/* ---- the latest decision ---- */

/* Asks B with the account, up to its challenge. */
static tr_nearby_step_t raw_challenged(int host, tr_nearby_srp_t *side) {
    raw_open(host);
    raw_pair_ask(&g_raw.t, side);
    return hear(&g_raw.t, TR_NEARBY_STEP_CHALLENGE);
}

/* The rest, knowing the passkey */
static void raw_prove(tr_nearby_srp_t *side, const tr_nearby_step_t *c) {
    uint8_t m1[32], m2[32];
    assert(tr_nearby_srp_finish_a(side, g_raw.identity.id, tr_nearby_id(B), g_acct.secret, c->salt, c->b, m1, m2));
    say(&g_raw.t, TR_NEARBY_STEP_PROOF, m1);
}

static void no_account(void) { account(g_tb, NULL); }
static void other_account(void) { account(g_tb, &g_other); }
static void hide(void) { assert(tr_nearby_set_who(B, TR_NEARBY_WHO_NOBODY)); }
static void paired_only(void) { assert(tr_nearby_set_who(B, TR_NEARBY_WHO_PAIRED)); }

static void visible_again(void) {
    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_EVERYONE));
    WAIT(tr_nearby_port(B) != 0);
    introduce(A, B); /* perhaps at another port */
    forgive(B);
}

void test_late_choice(void) {
    static const struct {
        void (*change)(void);
        const char *reason;
    } changes[] = {{no_account, "passkey"}, {other_account, "passkey"}, {hide, "hidden"}, {paired_only, "hidden"}};
    begin_trust(0, 0);
    tr_nearby_srp_t side;
    for (size_t i = 0; i < 4; ++i) {
        account(g_tb, &g_acct);
        tr_nearby_step_t c = raw_challenged(1, &side);
        changes[i].change();
        raw_prove(&side, &c);
        raw_expect(&g_raw, "refuse", changes[i].reason);
        raw_close(&g_raw);
        assert(none_paired());
        visible_again();
    }
    /* What the choice allows goes on: a device that is paired already. */
    account(g_tb, &g_acct);
    add(g_tb, tr_nearby_id(A));
    paired_only();
    pair_with(A, tr_nearby_id(B));
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
    end_trust(0);
}

/* ---- places for connections ---- */

static bool is_closed(int fd) {
    char byte;
    return recv(fd, &byte, 1, MSG_DONTWAIT | MSG_PEEK) == 0;
}

void test_silent_crowd(void) {
    begin_trust(0, 0);
    add(g_tb, tr_nearby_id(A));
    int fds[24];
    for (int i = 0; i < 24; ++i) { /* from eight addresses, more than there are places */
        fds[i] = connect_from(40 + i / 3);
        WAIT(i < 8 || is_closed(fds[i - 8])); /* the oldest */
    }
    for (int i = 16; i < 24; ++i) assert(!is_closed(fds[i]));
    const char *path = make_file("crowd", 100000);
    assert(send_to(tr_nearby_id(B), &path, 1));
    ends(A, TR_NEARBY_DONE, "");
    for (int i = 0; i < 24; ++i) close(fds[i]);

    /* Whoever waits for an answer or pairs keeps its place, however many come. */
    raw_t w[2];
    raw_offer_from(&w[0], 2, "w0", ONE);
    raw_offer_from(&w[1], 3, "w1", ONE);
    WAIT(waiting() == 2);
    tr_nearby_srp_t side;
    (void)raw_challenged(4, &side);
    for (int i = 0; i < 24; ++i) fds[i] = connect_from(40 + i / 3);
    WAIT(is_closed(fds[18]));
    assert(waiting() == 2 && !is_closed(w[0].t.fd) && !is_closed(w[1].t.fd));
    for (int i = 0; i < 24; ++i) close(fds[i]);
    raw_close(&w[0]);
    raw_close(&w[1]);
    raw_close(&g_raw);
    WAIT(waiting() == 0);

    /* So does a paired device that has said nothing yet. */
    raw_t quiet[8];
    char key[8];
    for (int i = 0; i < 8; ++i) {
        snprintf(key, sizeof(key), "q%d", i);
        raw_identity(&quiet[i], key);
        add(g_tb, quiet[i].identity.id);
        quiet[i].t.fd = connect_from(50 + i);
        OK(tr_nearby_tls_handshake(&quiet[i].t, quiet[i].ctx, false, soon()));
    }
    WAIT(({
        int kept = 0;
        pthread_mutex_lock(&B->mu);
        for (int i = 0; i < TR_NEARBY_CONN_SLOTS; ++i) kept += B->conns[i].used && B->conns[i].settled && !B->conns[i].leaving;
        pthread_mutex_unlock(&B->mu);
        kept == 8;
    }));
    int late = connect_from(60);
    WAIT(is_closed(late));
    close(late);
    for (int i = 0; i < 8; ++i) {
        assert(!is_closed(quiet[i].t.fd));
        raw_close(&quiet[i]);
    }
    end_trust(1);
}

/* ---- passkeys ---- */

/* `wrong`: sends a wrong proof, otherwise leaves after the challenge */
static void raw_guess(int host, bool wrong) {
    tr_nearby_srp_t side;
    (void)raw_challenged(host, &side);
    if (wrong) {
        say(&g_raw.t, TR_NEARBY_STEP_PROOF, side.pub);
        raw_expect(&g_raw, "refuse", "passkey");
    }
    raw_close(&g_raw);
    WAIT(({ pthread_mutex_lock(&B->mu); bool over = B->passkey_pause.running == 0; pthread_mutex_unlock(&B->mu); over; }));
}

void test_wrong_passkeys(void) {
    begin_trust(0, 0);
    /* One address cannot cause the pause for everybody. */
    for (int i = 0; i < 3; ++i) raw_guess(10, i % 2);
    raw_first(10, HELLO, "limit");
    assert(g_pauses == 0);
    pair_with(A, tr_nearby_id(B));
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    raw_guess(11, true);
    assert(g_pauses == 0);
    raw_guess(12, false);
    WAIT(g_pauses == 1);
    for (int i = 0; i < 3; ++i) {
        pair_with(A, tr_nearby_id(B));
        pair_ends(A, TR_NEARBY_PAIR_FAILED, "limit");
    }
    /* The second pause lasts twice as long. */
    tr_nearby_test_advance(B, TR_NEARBY_GUARD_WINDOW_MS);
    forgive(B);
    for (int i = 0; i < 5; ++i) raw_guess(20 + i, true);
    WAIT(g_pauses == 2);
    tr_nearby_test_advance(B, TR_NEARBY_GUARD_WINDOW_MS);
    pair_with(A, tr_nearby_id(B));
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "limit");
    /* A new account starts anew. */
    assert(tr_nearby_set_account(A, &g_other) && tr_nearby_set_account(B, &g_other));
    pair_with(A, tr_nearby_id(B));
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    end_trust(0);
}

/* Five failures at `at`. Returns how long the pause lasts that they start. */
static int64_t fail_five(tr_nearby_pause_t *p, int64_t at, int64_t longest) {
    for (int i = 0; i < 5; ++i) {
        assert(tr_nearby_pause_begin(p, at));
        assert(tr_nearby_pause_end(p, true, at, longest) == (i == 4));
    }
    int64_t length = p->until - at;
    assert(!tr_nearby_pause_begin(p, p->until - 1));
    return length;
}

void test_longer_pauses(void) {
    const int64_t minute = 60 * 1000, day = 24 * 60 * minute;
    static const int minutes[] = {10, 20, 40, 80, 160, 320, 640, 1280, 1440, 1440};
    tr_nearby_pause_t p = {0};
    int64_t at = 5;
    for (int i = 0; i < 10; ++i) {
        assert(fail_five(&p, at, TR_NEARBY_PAUSE_LONGEST_MS) == minutes[i] * minute);
        at = p.until + (i % 2 ? 0 : day - 1);
    }
    assert(fail_five(&p, p.until + day, TR_NEARBY_PAUSE_LONGEST_MS) == 10 * minute);
    assert(fail_five(&p, p.until, TR_NEARBY_PAUSE_LONGEST_MS) == 20 * minute);
    tr_nearby_pause_forget(&p);
    assert(fail_five(&p, at, TR_NEARBY_PAUSE_LONGEST_MS) == 10 * minute);
    /* By number it stays at ten minutes. */
    assert(fail_five(&p, p.until, TR_NEARBY_GUARD_WINDOW_MS) == 10 * minute);
}

void test_easy_passkeys(void) {
    static const char *const easy[] = {"aaaaaa", "      ", "ééééééé", "123456", "1234567890", "654321", "0987654321",
                                       "567890123", "abcdef", "zyxwvu", "ABCDEFGH", "👻👻👻👻👻👻", "абвгде"};
    static const char *const good[] = {"aaaaab", "baaaaa", "123457", "112233", "abcabc", "121212", "135790", "ghost1",
                                       "909090", KEY};
    for (size_t i = 0; i < sizeof(easy) / sizeof(easy[0]); ++i) {
        const char *problem = tr_nearby_easy_passkey(easy[i]);
        if (!problem) fprintf(stderr, "%s should be too easy\n", easy[i]);
        assert(problem && strcmp(problem, "This passkey is too easy to guess.") == 0);
    }
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        if (tr_nearby_easy_passkey(good[i])) fprintf(stderr, "%s should be allowed\n", good[i]);
        assert(!tr_nearby_easy_passkey(good[i]));
    }
}

void test_pairing_text(void) {
    static const char *const reasons[] = {"declined", "cancelled", "timeout", "busy", "limit", "hidden", "nopasskey",
                                          "passkey", "version", "invalid", "storage", "unreachable", "identity",
                                          "connection"};
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        const char *text = tr_nearby_pair_failure_text(reasons[i]);
        assert(strcmp(text, "Pairing failed.") != 0 && text[strlen(text) - 1] == '.');
    }
    assert(strcmp(tr_nearby_pair_failure_text("new"), "Pairing failed.") == 0);
    assert(strcmp(tr_nearby_pair_state_name(TR_NEARBY_PAIR_CONNECTING), "connecting") == 0);
    assert(strcmp(tr_nearby_pair_state_name(TR_NEARBY_PAIR_FAILED), "failed") == 0);
}
