#include "test_nearby_pair.h"

#include "tr_proc.h"

#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

/* What devices on Tailscale can try against the search, and what a hidden one gives away. */

#define RELAY_IP "127.0.0.3"
#define NEW_IP "127.0.0.4"

/* Where A reaches B over Tailscale, as address:port */
static const char *route_of_b(void) {
    static char out[64];
    snprintf(out, sizeof(out), "none");
    pthread_mutex_lock(&A->mu);
    for (size_t i = 0; i < A->device_count; ++i) {
        const tr_nearby_route_t *r = &A->devices[i].routes[TR_NEARBY_TAILNET];
        if (strcmp(A->devices[i].found.id, tr_nearby_id(B)) == 0) snprintf(out, sizeof(out), "%s:%u", r->ip, r->port);
    }
    pthread_mutex_unlock(&A->mu);
    return out;
}

static bool b_is_at(const char *ip, uint16_t port) {
    char wanted[64];
    snprintf(wanted, sizeof(wanted), "%s:%u", ip, port);
    return strcmp(route_of_b(), wanted) == 0;
}

/* A device introduces itself to A. The key of a real introduction was checked by TLS. */
static void introduced(const char *id, const char *type, const char *ip, uint16_t port) {
    tr_nearby_hello_t hello = {.name = "b"};
    snprintf(hello.device, sizeof(hello.device), "%s", type);
    tr_nearby_heard(A, id, &hello, inet_addr(ip), port, inet_addr(A_IP), false);
}

/* ---- a device that passes connections on to B ---- */

typedef struct {
    int listen_fd;
    atomic_int passed; /* connections */
    atomic_bool stop;
    pthread_t thread;
} relay_t;

static bool pass(int from, int to) {
    char buf[4096];
    ssize_t len = recv(from, buf, sizeof(buf), 0);
    return len > 0 && send(to, buf, (size_t)len, MSG_NOSIGNAL) == len;
}

static void *relay_main(void *arg) {
    relay_t *r = arg;
    while (!r->stop) {
        struct pollfd p = {.fd = r->listen_fd, .events = POLLIN};
        int in = poll(&p, 1, 20) == 1 ? accept(r->listen_fd, NULL, NULL) : -1;
        if (in < 0) continue;
        int out = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        struct sockaddr_in from = {.sin_family = AF_INET, .sin_addr.s_addr = inet_addr(RELAY_IP)};
        struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(g_port), .sin_addr.s_addr = inet_addr(B_IP)};
        bool ok = bind(out, (const struct sockaddr *)&from, sizeof(from)) == 0 &&
                  connect(out, (const struct sockaddr *)&to, sizeof(to)) == 0;
        r->passed += ok;
        while (ok && !r->stop) {
            struct pollfd both[2] = {{.fd = in, .events = POLLIN}, {.fd = out, .events = POLLIN}};
            if (poll(both, 2, 20) <= 0) continue;
            if (both[0].revents) ok = pass(in, out);
            if (ok && both[1].revents) ok = pass(out, in);
        }
        close(in);
        close(out);
    }
    return NULL;
}

static void test_relay(void) {
    static const char relay_id[] = "99999999999999999999999999999999";
    relay_t relay = {.listen_fd = silent_at(RELAY_IP, 0)};
    uint16_t port = port_of(relay.listen_fd);
    assert(pthread_create(&relay.thread, NULL, relay_main, &relay) == 0);
    begin_pair();
    search(A);
    WAIT(only(A, B, true));
    assert(b_is_at(B_IP, g_port));
    for (int i = 0; i < 12; ++i) {
        int passed = relay.passed;
        introduced(relay_id, "desktop", RELAY_IP, port); /* A will ask there, and B answers */
        introduced(tr_nearby_id(B), "desktop", RELAY_IP, port); /* B's own hello, passed on */
        tr_nearby_test_advance(A, 61000);
        WAIT(relay.passed > passed);
        for (int k = 0; k < 50; ++k, usleep(2000)) assert(b_is_at(B_IP, g_port));
    }
    relay.stop = true;
    pthread_join(relay.thread, NULL);
    close(relay.listen_fd);
    end(0);
}

/* Tailscale gave B another address. */
static void move_b(void) {
    tr_nearby_set_own_tailnet(B, inet_addr(NEW_IP));
    pthread_mutex_lock(&g_a.mu);
    g_a.net.peers[0].addr = inet_addr(NEW_IP);
    pthread_mutex_unlock(&g_a.mu);
}

static void test_moved(void) {
    begin_pair();
    search(A);
    WAIT(only(A, B, true));
    move_b();
    for (int i = 0; i < 4 && !b_is_at(NEW_IP, g_port); ++i) {
        tr_nearby_test_advance(A, 61000);
        for (int k = 0; k < 300 && !b_is_at(NEW_IP, g_port); ++k) usleep(1000);
    }
    assert(b_is_at(NEW_IP, g_port) && only(A, B, true));
    end(0);
}

/* A phone is asked every 5 minutes only. When it says that it is elsewhere, within one. */
static void test_moved_phone(void) {
    begin_pair();
    g_a.net.count = 0;
    search(A);
    introduced(tr_nearby_id(B), "phone", B_IP, g_port);
    assert(b_is_at(B_IP, g_port));
    move_b();
    introduced(tr_nearby_id(B), "phone", NEW_IP, g_port);
    assert(b_is_at(B_IP, g_port)); /* not before A has checked */
    tr_nearby_test_advance(A, 61000);
    /* It says so again and again; the check takes longer on a busy machine. */
    WAIT((introduced(tr_nearby_id(B), "phone", NEW_IP, g_port), b_is_at(NEW_IP, g_port)));
    end(0);
}

/* Somebody else on B's computer names another port, where nobody ever answers. */
static void test_usual_port(void) {
    int silent = silent_at(B_IP, 0);
    begin_pair();
    introduced("77777777777777777777777777777777", "desktop", B_IP, port_of(silent));
    search(A);
    WAIT(b_is_at(B_IP, g_port));
    end(0);
    close(silent);
}

/* ---- hidden ---- */

/* Answers one hello at `fd` and tells which key asked. */
static void answer_hello(int fd, raw_t *r, bool anonymous, char id[TR_NEARBY_ID_LEN + 1]) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    assert(poll(&p, 1, 20000) == 1);
    r->t = (tr_nearby_tls_t){.fd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC), .stop_fd = {-1, -1}};
    OK(tr_nearby_tls_handshake(&r->t, r->ctx, true, soon()));
    assert(tr_nearby_tls_peer_id(&r->t, id));
    char *json = NULL;
    size_t len = 0;
    tr_nearby_hello_t asker, own = {.name = "raw", .device = "desktop"};
    OK(tr_nearby_frame_read(&r->t, &json, &len, soon()));
    assert(tr_nearby_hello_parse(json, len, false, &asker) && (asker.port == 0) == anonymous);
    assert(!anonymous || strcmp(json, "{\"v\":1,\"type\":\"hello\"}") == 0);
    free(json);
    OK(tr_nearby_frame_write(&r->t, tr_nearby_hello_build(&own, true), 5000));
    tr_nearby_tls_close(&r->t, true);
}

static void test_hidden_key(void) {
    char first[TR_NEARBY_ID_LEN + 1], second[TR_NEARBY_ID_LEN + 1];
    int fd = silent_at("127.0.0.5", g_port);
    raw_t r;
    raw_identity(&r, "raw");
    A = begin_one("a", &g_a, A_IP, 0);
    add_peer(&g_a, "127.0.0.5", false);
    tr_nearby_set_visible(A, false);
    WAIT(tr_nearby_port(A) == 0);
    search(A);
    answer_hello(fd, &r, true, first);
    WAIT(listed(A, NULL) == 1); /* it still lists others */
    tr_nearby_test_advance(A, 61000);
    answer_hello(fd, &r, true, second);
    assert(strcmp(first, tr_nearby_id(A)) != 0 && strcmp(second, tr_nearby_id(A)) != 0 && strcmp(first, second) != 0);
    tr_nearby_set_visible(A, true);
    WAIT(tr_nearby_port(A) != 0);
    tr_nearby_test_advance(A, 61000);
    answer_hello(fd, &r, false, first);
    assert(strcmp(first, tr_nearby_id(A)) == 0);
    raw_close(&r);
    end(0);
    close(fd);
}

/* ---- a Tailscale command that hangs ---- */

static atomic_int g_hangs;

static bool hanging_tailnet(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop) {
    (void)user, (void)out;
    const char *argv[] = {"sleep", "8", NULL};
    g_hangs++;
    assert(tr_proc_capture_cancellable(argv, 8000, 16, false, stop, NULL, NULL, NULL) == -1);
    return false;
}

static void test_hanging_command(void) {
    tr_nearby_config_t cfg = {.identity_path = in_root("b"), .display_name = "b", .transfer = g_transfer,
                              .tailnet = hanging_tailnet};
    B = tr_nearby_start(&cfg);
    assert(B);
    search(B);
    WAIT(g_hangs == 1);
    /* Connections are dealt with meanwhile: at an address that may be ours, all are closed. The
     * command hangs for 8 s: all this takes less, however busy the machine is. */
    int64_t start = tr_nearby_now_ms();
    for (int i = 0; i < 20; ++i) {
        int fd = connect_from(5);
        struct pollfd p = {.fd = fd, .events = POLLIN};
        assert(poll(&p, 1, 5000) == 1);
        close(fd);
    }
    assert(tr_nearby_now_ms() - start < 6000 && g_hangs == 1);
    start = tr_nearby_now_ms();
    end(0);
    assert(tr_nearby_now_ms() - start < 4000); /* stopping ends the command */
}

void test_attacks(void) {
    test_relay();
    test_moved();
    test_moved_phone();
    test_usual_port();
    test_hidden_key();
    test_hanging_command();
}
