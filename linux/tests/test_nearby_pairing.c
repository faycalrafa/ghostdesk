/* cap-exception: the cases of one protocol, with the helpers and the owner's decisions already in files of their own */
#include "test_nearby_pairing.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <openssl/rand.h>

/* Pairing over the network */

static void test_messages(void) {
    static const char *const bad[] = {
        "{\"v\":1,\"type\":\"pair\",\"name\":\"x\",\"device\":\"phone\",\"method\":\"compare\"}",
        "{\"v\":1,\"type\":\"pair\",\"name\":\"x\",\"device\":\"phone\",\"method\":\"other\",\"commit\":\"00\"}",
        "{\"type\":\"nonce\",\"nonce\":\"0g\"}", "{\"type\":\"challenge\",\"salt\":\"00\",\"b\":\"00\"}", "{}", "[]"};
    tr_nearby_pair_ask_t ask = {.name = "x\ny", .device = "phone"}, back;
    tr_nearby_step_t step;
    for (size_t i = 0; i < 6; ++i) {
        assert(!tr_nearby_pair_parse(bad[i], strlen(bad[i]), &back) && !back.name[0]);
        assert(!tr_nearby_step_parse(bad[i], strlen(bad[i]), &step));
    }
    for (int passkey = 0; passkey < 2; ++passkey) {
        ask.passkey = passkey;
        memset(passkey ? ask.a : ask.commit, 0xAB, passkey ? sizeof(ask.a) : sizeof(ask.commit));
        char *json = tr_nearby_pair_build(&ask);
        assert(json && tr_nearby_pair_parse(json, strlen(json), &back) && back.passkey == ask.passkey);
        assert(strcmp(back.name, "x_y") == 0 && strcmp(back.device, "phone") == 0);
        assert(memcmp(passkey ? back.a : back.commit, passkey ? ask.a : ask.commit, 32) == 0);
        *strstr(json, "abab") = 'A'; /* one spelling only */
        assert(!tr_nearby_pair_parse(json, strlen(json), &back));
        free(json);
    }
    assert(!tr_nearby_passkey_problem("sechs6") && !tr_nearby_passkey_problem("cl\xC3\xA9 \xE2\x82\xAC\xE2\x82\xAC"));
    assert(strstr(tr_nearby_passkey_problem("five5"), "6 to 64") && strstr(tr_nearby_passkey_problem(NULL), "6 to 64"));
    assert(strstr(tr_nearby_passkey_problem("cle\xCC\x81 long"), "accent"));
    assert(strstr(tr_nearby_passkey_problem("tab\tinside"), "control"));
    assert(strstr(tr_nearby_passkey_problem("c1 \xC2\x85 inside"), "control"));

    tr_nearby_pause_t p = {0};
    for (int i = 0; i < 5; ++i) assert(tr_nearby_pause_begin(&p, 1000));
    assert(!tr_nearby_pause_begin(&p, 1000)); /* those that run count too */
    for (int i = 0; i < 5; ++i) assert(!tr_nearby_pause_end(&p, i > 0, 1000 + i, TR_NEARBY_GUARD_WINDOW_MS));
    assert(tr_nearby_pause_begin(&p, 2000)); /* four failed */
    assert(tr_nearby_pause_end(&p, true, 2000, TR_NEARBY_GUARD_WINDOW_MS));
    assert(!tr_nearby_pause_begin(&p, 601999) && tr_nearby_pause_begin(&p, 602000));
}

static void test_compare(void) {
    begin_trust(0, 0);
    for (int from_b = 0; from_b < 2; ++from_b) {
        tr_nearby_t *asks = from_b ? B : A, *asked = from_b ? A : B;
        pair_with(asks, tr_nearby_id(asked), NULL);
        both_compare();
        assert(strcmp(now(asks).id, g_pid) == 0 && !now(asks).incoming && now(asked).incoming);
        assert(strcmp(now(asked).peer_name, tr_nearby_name(asks)) == 0);
        answer(from_b ? A : B, true);
        WAIT(now(asked).state == TR_NEARBY_PAIR_CONFIRMED);
        usleep(20000);
        assert(none_paired()); /* one side is not enough */
        assert(!tr_nearby_pair_answer(asked, now(asked).id, true) && !tr_nearby_pair_answer(asks, "x", true));
        answer(asks, true);
        pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
        pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
        assert(trusts(g_ta, tr_nearby_id(B)) && trusts(g_tb, tr_nearby_id(A)));
        assert(!tr_nearby_pair_cancel(asks, g_pid));
        assert(tr_nearby_trust_remove(g_ta, tr_nearby_id(B)) && tr_nearby_trust_remove(g_tb, tr_nearby_id(A)));
    }
    end_trust(0);
}

static void test_passkey(void) {
    begin_trust(0, 0);
    pair_with(A, tr_nearby_id(B), KEY);
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "nopasskey");
    assert(tr_nearby_trust_set_passkey(g_ta, KEY) && tr_nearby_trust_set_passkey(g_tb, KEY));
    pair_with(A, tr_nearby_id(B), "wrong horse");
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "passkey");
    assert(none_paired() && g_told == 0);
    pair_with(A, tr_nearby_id(B), KEY);
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
    WAIT(g_told == 1);
    assert(now(B).incoming && !now(B).number[0]);
    assert(trusts(g_ta, tr_nearby_id(B)) && trusts(g_tb, tr_nearby_id(A)));
    pair_with(B, tr_nearby_id(A), KEY); /* the other way, and paired already */
    pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
    end_trust(0);
}

/* Five wrong ones over all addresses, whatever goes wrong; then even the right one waits. */
static void test_pause(void) {
    begin_trust(0, 0);
    assert(tr_nearby_trust_set_passkey(g_tb, KEY));
    for (int i = 0; i < 5; ++i) {
        raw_open(10 + i);
        tr_nearby_pair_ask_t ask = {.name = "raw", .device = "phone", .passkey = true};
        ask.a[383] = 2;
        OK(tr_nearby_frame_write(&g_raw.t, tr_nearby_pair_build(&ask), 5000));
        (void)hear(&g_raw.t, TR_NEARBY_STEP_CHALLENGE);
        if (i % 2) {
            say(&g_raw.t, TR_NEARBY_STEP_PROOF, ask.a);
            raw_expect(&g_raw, "refuse", "passkey");
        }
        raw_close(&g_raw); /* without a proof it counts too */
    }
    WAIT(({ pthread_mutex_lock(&B->mu); bool over = B->passkey_pause.running == 0; pthread_mutex_unlock(&B->mu); over; }));
    pair_with(A, tr_nearby_id(B), KEY);
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "limit");
    tr_nearby_test_advance(B, TR_NEARBY_GUARD_WINDOW_MS - 5000);
    pair_with(A, tr_nearby_id(B), KEY);
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "limit");
    tr_nearby_test_advance(B, 5000);
    pair_with(A, tr_nearby_id(B), KEY);
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    end_trust(0);
}

static void test_refused(void) {
    begin_trust(400, 400);
    for (int who = 0; who < 4; ++who) { /* A or B says no, or cancels */
        tr_nearby_t *n = who % 2 ? B : A, *other = who % 2 ? A : B;
        forgive(B);
        pair_with(A, tr_nearby_id(B), NULL);
        both_compare();
        answer(other, true); /* one-sided */
        if (who < 2) answer(n, false);
        else assert(tr_nearby_pair_cancel(n, now(n).id));
        pair_ends(n, TR_NEARBY_PAIR_FAILED, who < 2 ? "declined" : "cancelled");
        pair_ends(other, TR_NEARBY_PAIR_FAILED, "declined");
        assert(none_paired());
    }
    forgive(B);
    for (int who = 0; who < 3; ++who) { /* only A confirms, only B, or nobody */
        forgive(B);
        pair_with(A, tr_nearby_id(B), NULL);
        both_compare();
        if (who < 2) answer(who ? B : A, true);
        pair_ends(A, TR_NEARBY_PAIR_FAILED, "timeout");
        pair_ends(B, TR_NEARBY_PAIR_FAILED, "timeout");
        assert(none_paired());
    }
    /* Refused numbers are strikes, also against offers. */
    forgive(B);
    for (int i = 0; i < 3; ++i) {
        pair_with(A, tr_nearby_id(B), NULL);
        both_compare();
        answer(B, false);
        pair_ends(A, TR_NEARBY_PAIR_FAILED, "declined");
        pair_ends(B, TR_NEARBY_PAIR_FAILED, "declined");
    }
    pair_with(A, tr_nearby_id(B), NULL);
    pair_ends(A, TR_NEARBY_PAIR_FAILED, "limit");
    end_trust(0);
}

/* B is asked by a device that leaves, or lies, at each step. */
static void test_broken_asker(void) {
    begin_trust(0, 0);
    uint8_t nonce[32] = {1}, other[32] = {2};
    for (int step = 0; step < 5; ++step) {
        forgive(B);
        raw_open(1);
        if (step > 0) raw_pair_on(&g_raw.t, nonce);
        if (step > 0) (void)hear(&g_raw.t, TR_NEARBY_STEP_NONCE);
        if (step == 2) { /* not what was committed to */
            say(&g_raw.t, TR_NEARBY_STEP_REVEAL, other);
            raw_expect(&g_raw, "refuse", "invalid");
        }
        if (step < 3) assert(now(B).id[0] == '\0' && g_told == 0);
        if (step >= 3) {
            say(&g_raw.t, TR_NEARBY_STEP_REVEAL, nonce);
            WAIT(now(B).state == TR_NEARBY_PAIR_COMPARE);
            if (step == 4) {
                say(&g_raw.t, TR_NEARBY_STEP_CONFIRM, NULL);
                usleep(20000);
                assert(now(B).state == TR_NEARBY_PAIR_COMPARE);
            }
        }
        raw_close(&g_raw);
        if (step >= 3) pair_ends(B, TR_NEARBY_PAIR_FAILED, "connection");
        assert(none_paired());
    }
    /* Trying numbers in secret: five attempts in all, from any address. */
    forgive(B);
    g_told = 0;
    int taken = 0;
    for (int i = 0; i < 8; ++i) {
        raw_open(20 + i);
        raw_pair_on(&g_raw.t, nonce);
        if (i < 5) (void)hear(&g_raw.t, TR_NEARBY_STEP_NONCE), taken++;
        else raw_expect(&g_raw, "refuse", "limit");
        raw_close(&g_raw);
    }
    assert(taken == 5 && g_told == 0);
    end_trust(0);
}

/* A asks a device that leaves, or lies, at each step. */
static void test_broken_asked(void) {
    begin_trust(0, 0);
    uint16_t port;
    uint8_t zero[32] = {0};
    int fd = raw_listen(&port);
    for (int step = 0; step < 7; ++step) {
        pair_with(A, g_raw.identity.id, step >= 5 ? KEY : NULL);
        raw_take(fd);
        const char *want = "connection";
        (void)raw_asked();
        if (step == 1) { /* 1.8 and older */
            OK(tr_nearby_frame_write(&g_raw.t, tr_nearby_reply_build("refuse", "invalid", 0), 5000));
            want = "version";
        } else if (step >= 5) { /* does not know the passkey */
            tr_nearby_step_t s = {.kind = TR_NEARBY_STEP_CHALLENGE};
            s.b[383] = step == 5 ? 3 : 0;
            OK(tr_nearby_frame_write(&g_raw.t, tr_nearby_step_build(&s), 5000));
            if (step == 5) {
                (void)hear(&g_raw.t, TR_NEARBY_STEP_PROOF);
                say(&g_raw.t, TR_NEARBY_STEP_PAIRED, zero);
            }
            want = step == 5 ? "passkey" : "invalid";
        } else if (step > 1) {
            say(&g_raw.t, TR_NEARBY_STEP_NONCE, zero);
            (void)hear(&g_raw.t, TR_NEARBY_STEP_REVEAL);
            WAIT(now(A).state == TR_NEARBY_PAIR_COMPARE);
            if (step == 3) answer(A, true), (void)hear(&g_raw.t, TR_NEARBY_STEP_CONFIRM);
            if (step == 4) { /* twice */
                say(&g_raw.t, TR_NEARBY_STEP_CONFIRM, NULL);
                say(&g_raw.t, TR_NEARBY_STEP_CONFIRM, NULL);
                want = "invalid";
            }
        }
        if (step != 4) tr_nearby_tls_close(&g_raw.t, true);
        pair_ends(A, TR_NEARBY_PAIR_FAILED, want);
        tr_nearby_tls_close(&g_raw.t, false);
        assert(none_paired());
    }
    raw_close(&g_raw);
    close(fd);
    end_trust(0);
}

/* The raw device sits between A and B, with a connection to each. */
static void test_relay(void) {
    begin_trust(0, 0);
    assert(tr_nearby_trust_set_passkey(g_tb, KEY));
    uint16_t port;
    uint8_t to_a[32] = {7}, to_b[32] = {8};
    int fd = raw_listen(&port);
    for (int passkey = 0; passkey < 2; ++passkey) {
        pair_with(A, g_raw.identity.id, passkey ? KEY : NULL);
        raw_take(fd);
        tr_nearby_pair_ask_t ask = raw_asked();
        tr_nearby_tls_t b = {.fd = connect_from(1), .stop_fd = {-1, -1}};
        OK(tr_nearby_tls_handshake(&b, g_raw.ctx, false, soon()));
        if (passkey) { /* everything is passed on as it is */
            OK(tr_nearby_frame_write(&b, tr_nearby_pair_build(&ask), 5000));
            tr_nearby_step_t s = hear(&b, TR_NEARBY_STEP_CHALLENGE);
            OK(tr_nearby_frame_write(&g_raw.t, tr_nearby_step_build(&s), 5000));
            s = hear(&g_raw.t, TR_NEARBY_STEP_PROOF);
            say(&b, TR_NEARBY_STEP_PROOF, s.hash);
            WAIT(tr_nearby_tls_peek(&b) == TR_NEARBY_IO_OK);
            assert(none_paired());
        } else { /* two pairings of its own; passing on what A committed to is no use */
            raw_pair_on(&b, to_b);
            (void)hear(&b, TR_NEARBY_STEP_NONCE);
            say(&g_raw.t, TR_NEARBY_STEP_NONCE, to_a);
            (void)hear(&g_raw.t, TR_NEARBY_STEP_REVEAL);
            say(&b, TR_NEARBY_STEP_REVEAL, to_b);
            WAIT(now(A).state == TR_NEARBY_PAIR_COMPARE && now(B).state == TR_NEARBY_PAIR_COMPARE);
            assert(strcmp(now(A).number, now(B).number) != 0);
            answer(B, false);
        }
        tr_nearby_tls_close(&b, false);
        tr_nearby_tls_close(&g_raw.t, false);
        pair_ends(A, TR_NEARBY_PAIR_FAILED, "connection");
        assert(none_paired());
    }
    raw_close(&g_raw);
    close(fd);
    end_trust(0);
}

/* Both owners press Pair at about the same time. */
static void test_crossing(void) {
    begin_trust(0, 0);
    uint8_t nonce[32] = {1};
    for (int i = 0; i < 20; ++i) {
        char ids[2][17];
        tr_nearby_t *first = i % 2 ? B : A, *second = i % 2 ? A : B;
        pair_with(first, tr_nearby_id(second), NULL);
        memcpy(ids[0], g_pid, 17);
        pair_with(second, tr_nearby_id(first), NULL);
        memcpy(ids[1], g_pid, 17);
        both_compare();
        /* Both still know it by the id they were given. */
        assert(strcmp(now(first).id, ids[0]) == 0 && strcmp(now(second).id, ids[1]) == 0);
        assert(!now(A).incoming && !now(B).incoming);
        assert(!tr_nearby_pair(A, tr_nearby_id(B), NULL, g_pid, g_err, sizeof(g_err)) && strstr(g_err, "Another pairing"));
        if (i == 0) { /* somebody else has to wait */
            raw_open(3);
            raw_pair_on(&g_raw.t, nonce);
            raw_expect(&g_raw, "refuse", "busy");
            raw_close(&g_raw);
        }
        answer(A, true);
        answer(B, true);
        pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
        pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
    }
    end_trust(0);
}

static void test_who(void) {
    begin_trust(0, 0);
    const char *all[] = {HELLO, OFFER, "{\"v\":1,\"type\":\"pair\"}"};
    raw_first(1, HELLO, NULL);
    raw_first(1, all[2], "invalid");
    raw_open(1);
    char id[33];
    memcpy(id, g_raw.identity.id, sizeof(id));
    raw_close(&g_raw);
    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_PAIRED) && tr_nearby_visible(B));
    for (int i = 0; i < 3; ++i) raw_first(1, all[i], "hidden");
    add(g_tb, id);
    raw_first(1, HELLO, NULL);
    raw_first(1, all[2], "invalid");
    raw_open(1);
    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_NOBODY) && !tr_nearby_visible(B));
    OK(tr_nearby_frame_write(&g_raw.t, strdup(OFFER), 5000));
    raw_expect(&g_raw, "refuse", "hidden"); /* paired ones too */
    raw_close(&g_raw);
    WAIT(tr_nearby_port(B) == 0);
    for (int i = 0; i < 64; ++i) snprintf(id, sizeof(id), "%032x", i), add(g_ta, id);
    assert(!tr_nearby_pair(A, tr_nearby_id(B), NULL, g_pid, g_err, sizeof(g_err)) && strstr(g_err, "Remove a paired"));
    end_trust(0);
    /* Without a trust store everything is as it was in 1.8. */
    begin(0);
    raw_first(1, all[2], "invalid");
    introduce(A, B);
    assert(!tr_nearby_pair(A, tr_nearby_id(B), NULL, g_pid, g_err, sizeof(g_err)) && !tr_nearby_set_who(A, 0));
    end(0);
}

static const char *name_at(tr_nearby_t *n) {
    static tr_nearby_device_t d[4];
    assert(tr_nearby_devices(n, d, 4) == 1);
    return d[0].name;
}

/* A paired device goes by its stored name, whatever it says or is announced as. */
static void test_stored_names(void) {
    begin_trust(0, 0);
    char id[33];
    memcpy(id, tr_nearby_id(A), sizeof(id));
    assert(strcmp(name_at(B), "Mum") != 0);
    tr_nearby_paired_t d = {.name = "Mum", .type = "desktop"};
    memcpy(d.id, id, sizeof(d.id));
    assert(tr_nearby_trust_add(g_tb, &d) && strcmp(name_at(B), "Mum") == 0);
    tr_nearby_test_add_device(B, id, "GhostDesk", "127.0.0.1", tr_nearby_port(A));
    assert(strcmp(name_at(B), "Mum") == 0);
    const char *path = make_file("named", 1000);
    assert(send_to(tr_nearby_id(B), &path, 1));
    ends(A, TR_NEARBY_DONE, "");
    tr_nearby_transfer_t t[4];
    WAIT(tr_nearby_transfers(B, t, 4) == 1 && t[0].state == TR_NEARBY_DONE);
    assert(strcmp(t[0].peer_name, "Mum") == 0);
    /* Pairing again from here keeps it too. */
    pair_with(B, id, NULL);
    assert(strcmp(now(B).peer_name, "Mum") == 0);
    both_compare();
    answer(A, false);
    pair_ends(B, TR_NEARBY_PAIR_FAILED, "declined");
    /* So does its own request, which brings the name that it uses now. */
    pair_with(A, tr_nearby_id(B), NULL);
    both_compare();
    assert(now(B).incoming && strcmp(now(B).peer_name, "Mum") == 0);
    answer(A, true);
    answer(B, true);
    pair_ends(A, TR_NEARBY_PAIR_PAIRED, "");
    pair_ends(B, TR_NEARBY_PAIR_PAIRED, "");
    assert(tr_nearby_trust_find(g_tb, id, &d) && strcmp(d.name, "Mum") == 0);
    assert(tr_nearby_trust_remove(g_tb, id));
    tr_nearby_test_add_device(B, id, "Dad", "127.0.0.1", tr_nearby_port(A));
    assert(strcmp(name_at(B), "Dad") == 0);
    end_trust(1);
}

static void test_direct(void) {
    begin_trust(0, 0);
    add(g_tb, tr_nearby_id(A));
    const char *path = make_file("direct", 100000);
    raw_t w[3];
    char key[8];
    for (int i = 0; i < 3; ++i) { /* no place is left for one that asks */
        snprintf(key, sizeof(key), "w%d", i);
        raw_offer_from(&w[i], 2 + i, key, ONE);
    }
    WAIT(waiting() == 3);
    pthread_mutex_lock(&B->mu); /* a blocked address says nothing about a known key */
    for (int i = 0; i < 3; ++i) tr_nearby_guard_strike(&B->guard, inet_addr("127.0.0.1"), tr_nearby_now_ms());
    pthread_mutex_unlock(&B->mu);
    assert(send_to(tr_nearby_id(B), &path, 1));
    ends(A, TR_NEARBY_DONE, "");
    assert_saved(path, "direct");
    assert(waiting() == 3);
    for (int i = 0; i < 3; ++i) raw_close(&w[i]);
    /* Removed while it sends: that one ends, the next one has to ask. */
    WAIT(waiting() == 0);
    assert(truncate(path, (off_t)64 << 20) == 0 && send_to(tr_nearby_id(B), &path, 1));
    WAIT(get(A, g_out).done > 0);
    assert(tr_nearby_trust_remove(g_tb, tr_nearby_id(A)));
    ends(A, TR_NEARBY_DONE, "");
    forgive(B);
    assert(send_to(tr_nearby_id(B), &path, 1));
    WAIT(waiting() == 1);
    assert(tr_nearby_cancel(A, g_out));
    ends(A, TR_NEARBY_CANCELLED, "");
    end_trust(2);
}

static bool one_peer(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop) {
    (void)user, (void)stop;
    *out = (tr_nearby_tailnet_t){.own = inet_addr("127.0.0.1"), .count = 1};
    out->peers[0].addr = inet_addr("127.0.0.2");
    return true;
}

/* For paired devices only, A tells others neither its name nor its key when it asks around. */
static void test_asking_around(void) {
    uint16_t port;
    char id[33], *json = NULL;
    size_t len = 0;
    int fd = tr_nearby_open_listener(0, &port);
    tr_nearby_test_ask_port(port);
    tr_nearby_test_tailnet_range(inet_addr("127.0.0.0"), inet_addr("255.0.0.0"));
    g_tailnet = one_peer;
    begin_trust(0, 0);
    raw_identity(&g_raw, "raw");
    assert(tr_nearby_set_who(A, TR_NEARBY_WHO_PAIRED) && tr_nearby_spawn(A, tr_nearby_tailnet_main, A));
    for (int paired = 0; paired < 2; ++paired) {
        for (int i = 0; i <= paired; ++i) { /* a paired one is met twice */
            tr_nearby_hello_t h;
            raw_take(fd);
            assert(tr_nearby_tls_peer_id(&g_raw.t, id) && (strcmp(id, tr_nearby_id(A)) == 0) == (i == 1));
            tr_nearby_io_t io = tr_nearby_frame_read(&g_raw.t, &json, &len, soon());
            assert((io == TR_NEARBY_IO_OK) == (i == paired));
            assert(!json || (tr_nearby_hello_parse(json, len, false, &h) && (h.port != 0) == (i == 1)));
            free(json);
            tr_nearby_tls_close(&g_raw.t, false);
        }
        add(g_ta, g_raw.identity.id);
        tr_nearby_test_advance(A, 61000);
    }
    end_trust(0);
    raw_close(&g_raw);
    close(fd);
    g_tailnet = NULL;
    tr_nearby_test_tailnet_range(inet_addr("100.64.0.0"), inet_addr("255.192.0.0"));
}

/* To B, each time from another address and port. The ports are not among those that the system
 * hands out: thousands of closed connections there would disturb other tests. */
static int connect_quietly(void) {
    static atomic_uint count;
    struct sockaddr_in from = {.sin_family = AF_INET}, to = from;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(tr_nearby_port(B));
    int one = 1, fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) == 0);
    do {
        unsigned c = count++;
        assert(c < 200 * 10000);
        from.sin_addr.s_addr = htonl(INADDR_LOOPBACK + 30 + c % 200);
        from.sin_port = htons((uint16_t)(20000 + c / 200));
    } while (bind(fd, (const struct sockaddr *)&from, sizeof(from)) != 0);
    assert(connect(fd, (const struct sockaddr *)&to, sizeof(to)) == 0 && fcntl(fd, F_SETFL, O_NONBLOCK) == 0);
    return fd;
}

/* Requests, or what follows a good one, with some bytes replaced */
static void *random_main(void *arg) {
    raw_t r = *(raw_t *)arg;
    unsigned seed = (unsigned)r.t.fd; /* a number of its own, until it connects */
    uint8_t nonce[32] = {(uint8_t)seed};
    for (int i = 0; i < 2500; ++i) {
        /* B turns connections away while eight earlier ones are still leaving. */
        for (int64_t deadline = soon();;) {
            r.t.fd = connect_quietly();
            if (tr_nearby_tls_handshake(&r.t, r.ctx, false, deadline) == TR_NEARBY_IO_OK) break;
            tr_nearby_tls_close(&r.t, false);
            assert(tr_nearby_now_ms() < deadline);
            usleep(1000);
        }
        tr_nearby_pair_ask_t ask = {.name = "raw", .device = "phone", .passkey = i % 4 == 0};
        if (i % 2) assert(tr_nearby_commit(r.identity.id, tr_nearby_id(B), nonce, ask.commit));
        else (void)RAND_bytes(ask.a, sizeof(ask.a));
        char *json = tr_nearby_pair_build(&ask);
        if (i % 2) {
            OK(tr_nearby_frame_write(&r.t, json, 5000));
            tr_nearby_step_t s = {.kind = (tr_nearby_step_kind_t)(rand_r(&seed) % 6)};
            json = tr_nearby_step_build(&s);
        }
        size_t len = strlen(json);
        for (int k = rand_r(&seed) % 4; k >= 0; --k) json[(size_t)rand_r(&seed) % len] = (char)(rand_r(&seed) % 255 + 1);
        (void)tr_nearby_frame_write(&r.t, json, 5000);
        tr_nearby_tls_close(&r.t, true);
        forgive(B);
    }
    raw_close(&r);
    return NULL;
}

static void test_random_frames(void) {
    begin_trust(0, 0);
    assert(tr_nearby_trust_set_passkey(g_tb, KEY));
    pthread_t threads[4];
    raw_t raws[4];
    for (int i = 0; i < 4; ++i) {
        raw_identity(&raws[i], "raw");
        raws[i].t.fd = i + 1;
        assert(pthread_create(&threads[i], NULL, random_main, &raws[i]) == 0);
    }
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);
    assert(none_paired() && g_told == 0);
    WAIT(({ forgive(B); pthread_mutex_lock(&B->mu); bool over = B->number_pause.running == 0; pthread_mutex_unlock(&B->mu); over; }));
    pair_with(A, tr_nearby_id(B), NULL); /* still works */
    both_compare();
    end_trust(0);
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        void (*run)(void);
    } tests[] = {{"messages", test_messages}, {"compare", test_compare}, {"passkey", test_passkey}, {"pause", test_pause},
                 {"refused", test_refused}, {"broken_asker", test_broken_asker}, {"broken_asked", test_broken_asked},
                 {"relay", test_relay}, {"crossing", test_crossing}, {"who", test_who},
                 {"stored_names", test_stored_names}, {"direct", test_direct},
                 {"asking_around", test_asking_around}, {"late_choice", test_late_choice}, {"silent_crowd", test_silent_crowd},
                 {"wrong_passkeys", test_wrong_passkeys}, {"longer_pauses", test_longer_pauses},
                 {"easy_passkeys", test_easy_passkeys}, {"texts", test_pairing_text}, {"random_frames", test_random_frames}};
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
    int fds = count_fds();
    for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        if (argc < 2 || strcmp(argv[1], tests[i].name) == 0) tests[i].run();
    }
    assert(count_fds() == fds);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_pairing: ok");
    return 0;
}
