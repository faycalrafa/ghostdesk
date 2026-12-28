#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define MIN_MS (60 * 1000)

static void test_guard(void) {
    const char *const yes[] = {"10.0.0.1", "10.255.255.255", "172.16.0.1", "172.31.255.255",
                               "192.168.1.1", "169.254.3.4", "127.0.0.1"};
    const char *const no[] = {"9.255.255.255", "11.0.0.0", "172.15.0.1", "172.32.0.1", "8.8.8.8",
                              "192.167.1.1", "169.253.0.1", "100.64.0.1", "100.127.255.255"};
    for (size_t i = 0; i < 7; ++i) assert(tr_nearby_ip_allowed(inet_addr(yes[i])));
    for (size_t i = 0; i < 9; ++i) assert(!tr_nearby_ip_allowed(inet_addr(no[i])));

    tr_nearby_guard_t g = {0};
    tr_nearby_guard_strike(&g, 1, 0);
    tr_nearby_guard_strike(&g, 1, 1 * MIN_MS);
    assert(!tr_nearby_guard_blocked(&g, 1, 1 * MIN_MS));
    tr_nearby_guard_strike(&g, 1, 10 * MIN_MS); /* the first one is too old by now */
    assert(!tr_nearby_guard_blocked(&g, 1, 10 * MIN_MS));
    tr_nearby_guard_strike(&g, 1, 11 * MIN_MS - 1);
    assert(tr_nearby_guard_blocked(&g, 1, 11 * MIN_MS));
    assert(!tr_nearby_guard_blocked(&g, 2, 11 * MIN_MS));
    /* Many other addresses must not push the blocked one out. */
    for (uint32_t a = 100; a < 300; ++a) tr_nearby_guard_strike(&g, a, 12 * MIN_MS);
    assert(tr_nearby_guard_blocked(&g, 1, 21 * MIN_MS - 2));
    assert(!tr_nearby_guard_blocked(&g, 1, 21 * MIN_MS));
}

static void test_accept(void) {
    begin(0);
    const char *paths[] = {make_file("big.bin", 20u << 20), make_file("empty.txt", 0),
                           make_file("50%41 \xC3\xA9.txt", 1000)};
    ask(paths, 3);
    tr_nearby_transfer_t t = get(B, g_in);
    assert(t.incoming && t.count == 3 && t.total == (20u << 20) + 1000 && t.done == 0);
    assert(strcmp(t.peer_id, tr_nearby_id(A)) == 0 && strcmp(t.peer_name, "a") == 0);
    assert(strcmp(t.peer_type, "desktop") == 0 && strcmp(t.file, "big.bin") == 0);
    assert(!tr_nearby_answer(A, g_out, true)); /* only the receiver answers */
    assert(tr_nearby_answer(B, g_in, true) && !tr_nearby_answer(B, g_in, false));
    ends(A, TR_NEARBY_DONE, "");
    ends(B, TR_NEARBY_DONE, "");
    assert(get(A, g_out).done == t.total && get(B, g_in).done == t.total);
    assert(!tr_nearby_cancel(B, g_in) && !tr_nearby_answer(B, g_in, true));
    assert_saved(paths[0], "big.bin");
    assert_saved(paths[1], "empty.txt");
    assert_saved(paths[2], "50%41 \xC3\xA9.txt");
    /* The same name again never replaces the first file. */
    ask_and_accept(paths + 2, 1);
    ends(A, TR_NEARBY_DONE, "");
    assert_saved(paths[2], "50%41 \xC3\xA9 (2).txt");
    /* Only the newest transfers are kept. */
    for (int i = 0; i < 20; ++i) {
        ask_and_accept(paths + 1, 1);
        ends(A, TR_NEARBY_DONE, "");
        ends(B, TR_NEARBY_DONE, "");
    }
    tr_nearby_transfer_t list[32];
    assert(tr_nearby_transfers(A, list, 32) == 16 && strcmp(list[0].id, g_out) == 0);
    end(24);
}

static void test_refuse_and_rate(void) {
    begin(300);
    const char *path = make_file("f", 10);
    ask(&path, 1);
    assert(tr_nearby_answer(B, g_in, false));
    ends(A, TR_NEARBY_REFUSED, "declined");
    ends(B, TR_NEARBY_REFUSED, "declined");
    ask(&path, 1);
    ends(A, TR_NEARBY_REFUSED, "timeout");
    ends(B, TR_NEARBY_REFUSED, "timeout");
    assert(!tr_nearby_answer(B, g_in, true));
    ask(&path, 1); /* withdrawn: the third in a row that nobody accepted */
    assert(tr_nearby_cancel(A, g_out));
    ends(A, TR_NEARBY_CANCELLED, "");
    ends(B, TR_NEARBY_CANCELLED, "");
    assert(send_to(tr_nearby_id(B), &path, 1));
    ends(A, TR_NEARBY_REFUSED, "limit");
    assert(waiting() == 0);
    end(0);
}

static bool port_open(uint16_t port) {
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0);
    bool open = connect(fd, (const struct sockaddr *)&to, sizeof(to)) == 0;
    close(fd);
    return open;
}

/* A hidden computer has no open port, so nobody can tell that it is there. */
static void test_hidden(void) {
    begin(0);
    const char *path = make_file("f", 10);
    introduce(A, B);
    uint16_t port = tr_nearby_port(B);
    raw_t r;
    raw_offer(&r, "raw", NULL); /* connected before, asks after */
    tr_nearby_set_visible(B, false);
    WAIT(!port_open(port));
    assert(!tr_nearby_visible(B) && tr_nearby_port(B) == 0);
    raw_ask(&r, ONE);
    raw_expect(&r, "refuse", "hidden");
    raw_close(&r);
    assert(send_to(tr_nearby_id(B), &path, 1));
    ends(A, TR_NEARBY_FAILED, "unreachable");
    for (int i = 0; i < 20; ++i) tr_nearby_set_visible(B, i % 2 == 0);
    tr_nearby_set_visible(B, true);
    WAIT(tr_nearby_port(B) != 0 && port_open(tr_nearby_port(B)));
    ask_and_accept(&path, 1);
    ends(A, TR_NEARBY_DONE, "");
    ends(B, TR_NEARBY_DONE, "");
    end(1);

    /* Hidden from the start; the wanted port is used once visible. */
    tr_nearby_config_t cfg = {.identity_path = in_root("a"), .transfer = g_transfer, .port = port, .hidden = true};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n && !port_open(port) && tr_nearby_port(n) == 0);
    tr_nearby_set_visible(n, true);
    WAIT(tr_nearby_port(n) == port);
    assert(port_open(port));
    tr_nearby_stop(n);
}

static void test_cancel_active(void) {
    begin(0);
    const char *path = make_file("huge", 0);
    assert(truncate(path, (off_t)512 << 20) == 0);
    for (int round = 0; round < 3; ++round) {
        ask_and_accept(&path, 1);
        WAIT(get(B, g_in).done > 0);
        if (round == 2) break;
        assert(round ? tr_nearby_cancel(A, g_out) : tr_nearby_cancel(B, g_in));
        ends(A, TR_NEARBY_CANCELLED, "");
        ends(B, round ? TR_NEARBY_FAILED : TR_NEARBY_CANCELLED, round ? "size" : "");
        assert(clean_downloads() == 0);
    }
    int64_t before = tr_nearby_now_ms(); /* stopping in the middle is quick and clean */
    end(0);
    assert(tr_nearby_now_ms() - before < 5000);
    unlink(path);
}

static void test_sending_rules(void) {
    begin(0);
    tr_nearby_t *c = start("c", 0);
    const char *good = make_file("good", 5);
    /* The announced id belongs to another device. */
    tr_nearby_test_add_device(A, tr_nearby_id(c), "c", "127.0.0.1", tr_nearby_port(B));
    assert(send_to(tr_nearby_id(c), &good, 1));
    ends(A, TR_NEARBY_FAILED, "identity");
    assert(waiting() == 0);

    introduce(A, B);
    assert(mkdir(in_root("dir"), 0700) == 0 && symlink(good, in_root("link")) == 0 &&
           mkfifo(in_root("pipe"), 0600) == 0);
    const char *bad[] = {"dir", "dir/", "link", "missing", "pipe"};
    for (size_t i = 0; i < 5; ++i) {
        const char *paths[] = {good, in_root(bad[i])};
        char want[64];
        snprintf(want, sizeof(want), "%.*s is not a file that can be sent.",
                 (int)strcspn(bad[i], "/"), bad[i]);
        assert(!send_to(tr_nearby_id(B), paths, 2) && strcmp(g_err, want) == 0 && !g_out[0]);
    }
    assert(!send_to(tr_nearby_id(B), &good, 0) && !send_to("0123456789abcdef0123456789abcdef", &good, 1));
    assert(strcmp(g_err, "That device is no longer nearby.") == 0);

    /* Our own id is never listed; silent devices stay only while they answer. */
    introduce(A, A);
    introduce(A, c);
    tr_nearby_device_t list[8];
    assert(tr_nearby_devices(A, list, 8) == 2);
    tr_nearby_stop(c);
    tr_nearby_test_expire(A);
    assert(tr_nearby_devices(A, list, 8) == 1 && strcmp(list[0].id, tr_nearby_id(B)) == 0);
    tr_nearby_stop(B);
    B = NULL;
    assert(send_to(list[0].id, &good, 1));
    ends(A, TR_NEARBY_FAILED, "unreachable");
    end(0);
}

static void test_start(void) {
    char err[128];
    tr_nearby_config_t cfg = {.identity_path = g_root, .transfer = g_transfer,
                              .err = err, .err_cap = sizeof(err)};
    assert(!tr_nearby_start(&cfg) && err[0]);
    /* A name of 40 two-byte characters is cut between characters; a taken port is replaced. */
    char name[81];
    for (int i = 0; i < 40; ++i) memcpy(name + i * 2, "\xC3\xA9", 2);
    name[80] = '\0';
    cfg.identity_path = in_root("a");
    cfg.display_name = name;
    tr_nearby_t *a = tr_nearby_start(&cfg);
    assert(a && strlen(tr_nearby_name(a)) == 62);
    cfg.port = tr_nearby_port(a);
    cfg.display_name = "\xFF";
    tr_nearby_t *b = tr_nearby_start(&cfg);
    assert(b && tr_nearby_port(b) != cfg.port && strcmp(tr_nearby_name(b), "Lightsout") == 0);
    tr_nearby_stop(b);
    tr_nearby_stop(a);
}

static const struct {
    const char *name;
    void (*run)(void);
} k_tests[] = {
    {"guard", test_guard},
    {"start", test_start},
    {"accept", test_accept},
    {"refuse_and_rate", test_refuse_and_rate},
    {"hidden", test_hidden},
    {"cancel_active", test_cancel_active},
    {"wrong_size", test_wrong_size},
    {"bad_requests", test_bad_requests},
    {"stuck_receiver", test_stuck_receiver},
    {"sending_rules", test_sending_rules},
    {"endless_records", test_endless_records},
    {"slow_sender", test_slow_sender},
    {"foreign_keys", test_foreign_keys},
    {"who_may_connect", test_who_may_connect},
    {"limits", test_limits},
    {"lan_interfaces", test_lan_interfaces},
    {"forged_goodbyes", test_forged_goodbyes},
};

/* A raw peer in the main thread may write to a connection that the receiver has closed.
 * In any other thread the signal is a fault of the library. */
static void on_pipe(int sig) {
    if (gettid() != getpid()) _exit(128 + sig);
}

/* Runs everything, or only the tests named on the command line. */
int main(int argc, char **argv) {
    own_network();
    signal(SIGPIPE, on_pipe); /* the library must cope by itself */
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    g_transfer = tr_transfer_create();
    assert(g_transfer);

    int fds = count_fds();
    for (size_t i = 0; i < sizeof(k_tests) / sizeof(k_tests[0]); ++i) {
        bool wanted = argc == 1;
        for (int a = 1; a < argc; ++a) wanted = wanted || strcmp(argv[a], k_tests[i].name) == 0;
        if (wanted) k_tests[i].run();
    }
    assert(count_fds() == fds);

    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    printf("test_nearby passed\n");
    return 0;
}
