#include "test_nearby_pair.h"

#include "cli_commands.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

/* Finding devices through Tailscale, and choosing between two routes. */

static int misses(void) {
    pthread_mutex_lock(&A->mu);
    int count = A->device_count ? A->devices[0].routes[TR_NEARBY_TAILNET].misses : -1;
    pthread_mutex_unlock(&A->mu);
    return count;
}

static int asking(void) {
    int count = 0;
    pthread_mutex_lock(&A->mu);
    for (size_t i = 0; i < TR_NEARBY_ASKS_MAX; ++i) count += A->asks[i].used;
    pthread_mutex_unlock(&A->mu);
    return count;
}

/* Hangs up on everybody who called, and counts them. */
static int callers(int fd) {
    int count = 0;
    for (int c; (c = accept(fd, NULL, NULL)) >= 0; ++count) close(c);
    return count;
}

/* ---- finding ---- */

static void test_one_entry(void) {
    begin_pair();
    search(A);
    WAIT(only(A, B, true));
    WAIT(only(B, A, true)); /* told who asked, and where to find it */
    tr_nearby_test_add_device(A, tr_nearby_id(B), "someone else", A_IP, 9);
    assert(only(A, B, false)); /* two addresses, and the name whose key was checked */
    tr_nearby_test_goodbye(A, tr_nearby_id(B), B_IP);
    assert(only(A, B, false));
    tr_nearby_test_goodbye(A, tr_nearby_id(B), A_IP);
    assert(only(A, B, true));
    /* The local address falls silent: Tailscale remains. */
    tr_nearby_test_add_device(A, tr_nearby_id(B), "b", A_IP, 9);
    tr_nearby_test_expire(A);
    assert(only(A, B, true));
    end(0);
}

static void test_anonymous(void) {
    begin_pair();
    tr_nearby_set_visible(A, false);
    WAIT(tr_nearby_port(A) == 0);
    search(A);
    WAIT(only(A, B, true));
    SETTLE();
    assert(listed(B, NULL) == 0);
    end(0);
}

static void test_leaving(void) {
    begin_pair();
    search(A);
    WAIT(only(A, B, true));
    tr_nearby_set_visible(B, false);
    WAIT(tr_nearby_port(B) == 0);
    tr_nearby_test_advance(A, 50000);
    SETTLE();
    assert(misses() == 0);
    tr_nearby_test_advance(A, 11000);
    WAIT(misses() == 1);
    assert(only(A, B, true));
    tr_nearby_test_advance(A, 61000);
    WAIT(listed(A, NULL) == 0);
    tr_nearby_set_visible(B, true);
    WAIT(tr_nearby_port(B) == g_port);
    tr_nearby_test_advance(A, 61000);
    WAIT(only(A, B, true));
    end(0);
}

static void test_tailnet_lost(void) {
    begin_pair();
    search(A);
    WAIT(only(A, B, true));
    tr_nearby_test_add_device(A, "0123456789abcdef0123456789abcdef", "near", "127.0.0.7", 9);
    assert(listed(A, NULL) == 2);
    set_own(&g_a, NULL);
    tr_nearby_test_advance(A, 31000);
    WAIT(listed(A, NULL) == 1);
    set_own(&g_a, A_IP);
    tr_nearby_test_advance(A, 31000);
    WAIT(listed(A, NULL) == 2); /* asked again at once */
    /* Another account: connections no longer leave from the address that Tailscale gave us. */
    set_own(&g_a, "127.0.0.9");
    tr_nearby_test_advance(A, 31000);
    WAIT(listed(A, NULL) == 1);
    SETTLE();
    assert(listed(A, NULL) == 1);
    end(0);
}

static void test_pace(void) {
    int computer = silent_at("127.0.0.5", g_port), phone = silent_at("127.0.0.6", g_port);
    int own = silent_at(A_IP, g_port), foreign = silent_at("127.0.0.8", g_port);
    A = begin_one("a", &g_a, A_IP, 0);
    add_peer(&g_a, "127.0.0.5", false);
    add_peer(&g_a, "127.0.0.6", true);
    add_peer(&g_a, A_IP, false); /* never asked */
    search(A);
#define ASKED(c, p) (SETTLE(), callers(computer) == (c) && callers(phone) == (p))
    assert(ASKED(1, 1));
    tr_nearby_test_advance(A, 50000);
    assert(ASKED(0, 0));
    tr_nearby_test_advance(A, 11000);
    assert(ASKED(1, 0));
    tr_nearby_test_advance(A, 230000); /* 291 s */
    assert(ASKED(1, 0));
    tr_nearby_test_advance(A, 15000);
    assert(ASKED(0, 1));

    int reads = g_a.reads;
    tr_nearby_looking(A);
    assert(ASKED(1, 0)); /* the last time was 15 s ago; the phone was asked just now */
    tr_nearby_test_advance(A, 11000);
    assert(ASKED(1, 1) && g_a.reads > reads);
    tr_nearby_looking(A);
    assert(ASKED(0, 0)); /* looking often does not ask more often */
    tr_nearby_test_advance(A, 31000);
    assert(ASKED(0, 0)); /* nobody looks any more */
    assert(callers(own) == 0 && callers(foreign) == 0);
    end(0);
    close(computer);
    close(phone);
    close(own);
    close(foreign);
}

/* Four at a time, and stopping does not wait for them. */
static void test_silent_peers(void) {
    int fds[6];
    A = begin_one("a", &g_a, A_IP, 0);
    for (int i = 0; i < 6; ++i) {
        char ip[16];
        snprintf(ip, sizeof(ip), "127.0.1.%d", i + 1);
        fds[i] = silent_at(ip, g_port);
        add_peer(&g_a, ip, false);
    }
    search(A);
    WAIT(asking() == 4);
    int calls[6], called = 0;
    /* On a busy computer the calls come a little later. None ends here before all are counted,
     * as the next peer would then be asked. */
    for (int round = 0; round < 20 && called < 4; ++round) {
        SETTLE();
        for (int i = 0; i < 6; ++i) {
            for (int c; called < 6 && (c = accept(fds[i], NULL, NULL)) >= 0;) calls[called++] = c;
        }
    }
    assert(called == 4 && asking() == 4);
    for (int i = 0; i < called; ++i) close(calls[i]);
    int64_t before = tr_nearby_now_ms();
    end(0);
    assert(tr_nearby_now_ms() - before < 1000);
    for (int i = 0; i < 6; ++i) close(fds[i]);
}

static void hear(int device, const char *ip, uint16_t port, bool answered) {
    char id[33];
    snprintf(id, sizeof(id), "%032x", device);
    tr_nearby_hello_t hello = {.name = "x", .device = "phone"};
    tr_nearby_heard(A, id, &hello, inet_addr(ip), port, inet_addr(A_IP), answered);
}

static void test_list_limits(void) {
    A = begin_one("a", &g_a, A_IP, 0);
    (void)tr_nearby_set_own_tailnet(A, 0);
    hear(1, "127.0.0.5", 9, true);
    assert(listed(A, NULL) == 0); /* Tailscale is not known to run */
    (void)tr_nearby_set_own_tailnet(A, inet_addr(A_IP));
    hear(1, "127.0.0.5", 9, true);
    hear(2, "127.0.0.5", 9, false); /* may claim any port */
    assert(listed(A, NULL) == 2);
    hear(3, "127.0.0.5", 9, true); /* is really there */
    assert(listed(A, NULL) == 1);
    /* Both routes count for one address. */
    for (int i = 10; i < 14; ++i) {
        char id[33];
        snprintf(id, sizeof(id), "%032x", i);
        tr_nearby_test_add_device(A, id, "x", "127.0.0.5", 9);
    }
    for (int i = 20; i < 30; ++i) hear(i, "127.0.0.5", (uint16_t)i, false);
    assert(listed(A, NULL) == 8);
    for (int i = 100; i < 200; ++i) {
        char ip[16];
        snprintf(ip, sizeof(ip), "127.0.2.%d", i);
        hear(i, ip, 9, false);
    }
    assert(listed(A, NULL) == 64);
    end(0);
}

/* ---- sending ---- */

static void accepted(bool via_tailnet) {
    const char *path = make_file("f", 1000);
    assert(send_to(tr_nearby_id(B), &path, 1));
    WAIT(waiting() == 1);
    assert(get(A, g_out).via_tailnet == via_tailnet && get(B, g_in).via_tailnet);
    assert(tr_nearby_answer(B, g_in, true));
    ends(A, TR_NEARBY_DONE, "");
    ends(B, TR_NEARBY_DONE, "");
}

static void test_fallback(void) {
    begin_pair();
    fake_t other = {.mu = PTHREAD_MUTEX_INITIALIZER};
    tr_nearby_t *c = begin_one("c", &other, A_IP, 0);
    int silent = silent_at(A_IP, 0), closed = silent_at(A_IP, 0);
    uint16_t closed_port = port_of(closed);
    close(closed);
    search(A);
    WAIT(only(A, B, true));
    const char *id = tr_nearby_id(B);
    accepted(true); /* Tailscale only */
    tr_nearby_test_add_device(A, id, "b", A_IP, closed_port);
    assert(only(A, B, false));
    accepted(true);
    tr_nearby_test_add_device(A, id, "b", A_IP, port_of(silent));
    int64_t before = tr_nearby_now_ms();
    accepted(true);
    assert(tr_nearby_now_ms() - before >= 1900);
    tr_nearby_test_add_device(A, id, "b", A_IP, tr_nearby_port(c));
    accepted(true); /* somebody else is at the local address */

    /* Nowhere the right one */
    char copy[33];
    snprintf(copy, sizeof(copy), "%s", id);
    const char *path = make_file("f", 1000);
    tr_nearby_stop(B);
    B = NULL;
    assert(send_to(copy, &path, 1));
    ends(A, TR_NEARBY_FAILED, "identity");
    tr_nearby_test_add_device(A, copy, "b", A_IP, closed_port);
    assert(send_to(copy, &path, 1));
    ends(A, TR_NEARBY_FAILED, "unreachable");
    tr_nearby_stop(c);
    close(silent);
    end(4);
}

static void test_local_first(void) {
    begin_pair();
    (void)tr_nearby_set_own_tailnet(A, inet_addr(A_IP));
    int elsewhere = silent_at("127.0.0.5", 0);
    tr_nearby_hello_t hello = {.name = "b", .device = "desktop"};
    tr_nearby_heard(A, tr_nearby_id(B), &hello, inet_addr("127.0.0.5"), port_of(elsewhere), inet_addr(A_IP), true);
    assert(only(A, B, true));
    tr_nearby_test_add_device(A, tr_nearby_id(B), "b", B_IP, g_port);
    accepted(false);
    /* Asked once: a refusal is the answer. */
    const char *path = make_file("f", 1000);
    assert(send_to(tr_nearby_id(B), &path, 1));
    WAIT(waiting() == 1);
    assert(tr_nearby_answer(B, g_in, false));
    ends(A, TR_NEARBY_REFUSED, "declined");
    /* Nor is there a second try when the other side is lost after the offer. */
    assert(send_to(tr_nearby_id(B), &path, 1));
    WAIT(waiting() == 1);
    tr_nearby_stop(B);
    B = NULL;
    WAIT(get(A, g_out).state > TR_NEARBY_ACTIVE);
    assert(callers(elsewhere) == 0);
    close(elsewhere);
    end(1);
}

/* ---- command line ---- */

#define FAR_CODE "1111-1111-1111-1111"

static int g_looks, g_follows;

char *gd_local_http_req(uint16_t port, const char *method, const char *path, const char *body) {
    assert(port == 7442);
    if (strcmp(method, "POST") == 0) {
        assert(strcmp(path, "/api/nearby/send") == 0 && strstr(body, "\"id\":\"far\""));
        return strdup("{\"transfer\":\"2\"}");
    }
    bool follow = strcmp(path, "/api/nearby?follow=1") == 0;
    assert(strcmp(method, "GET") == 0 && (follow || strcmp(path, "/api/nearby") == 0) && !body);
    g_looks += !follow;
    g_follows += follow;
    return strdup("{\"visible\":true,\"name\":\"me\",\"code\":\"M\",\"devices\":["
                  "{\"id\":\"far\",\"name\":\"Far\",\"type\":\"phone\",\"code\":\"" FAR_CODE "\",\"via\":\"tailscale\"},"
                  "{\"name\":\"Near\",\"type\":\"desktop\",\"code\":\"N\",\"via\":\"lan\"}],\"transfers\":["
                  "{\"id\":\"2\",\"incoming\":false,\"state\":\"done\"},"
                  "{\"id\":\"1\",\"incoming\":true,\"state\":\"waiting\",\"name\":\"Far\",\"file\":\"x\",\"count\":1,"
                  "\"total\":5,\"code\":\"F\",\"via\":\"tailscale\"}]}");
}

static void test_command_line(void) {
    char text[2048];
    fflush(stdout);
    int screen = dup(STDOUT_FILENO), file = open(in_root("out"), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    assert(screen >= 0 && file >= 0 && dup2(file, STDOUT_FILENO) >= 0);
    int result = gd_cmd_nearby(0, NULL);
    fflush(stdout);
    assert(dup2(screen, STDOUT_FILENO) >= 0 && result == 0);
    ssize_t len = pread(file, text, sizeof(text) - 1, 0);
    assert(len > 0);
    text[len] = '\0';
    close(screen);
    close(file);
    assert(strstr(text, "  " FAR_CODE " · Tailscale  Far (phone)\n") && strstr(text, "  N  Near (desktop)\n"));
    assert(strstr(text, "  1  Far wants to send 1 file\n    Device code F · Tailscale · 5 bytes\n    x\n"));
}

/* Following a transfer is not looking for devices. */
static void test_following(void) {
    char to[] = "--to", code[] = FAR_CODE, file[64];
    snprintf(file, sizeof(file), "%s", make_file("f", 10));
    char *argv[] = {to, code, file};
    g_looks = g_follows = 0;
    assert(gd_cmd_send(3, argv) == 0 && g_looks == 1 && g_follows == 1);
}

void test_routes(void) {
    test_one_entry();
    test_anonymous();
    test_leaving();
    test_tailnet_lost();
    test_pace();
    test_silent_peers();
    test_list_limits();
    test_fallback();
    test_local_first();
    test_command_line();
    test_following();
}
