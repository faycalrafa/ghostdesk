#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

/* Nearby sharing through Tailscale. Loopback plays the part of 100.64/10, with
 * 127.0.0.2 as the address that Tailscale gave to B. */

#define OWN 2
#define FULL "{\"v\":1,\"type\":\"hello\",\"name\":\"raw\",\"device\":\"phone\",\"port\":7445}"
#define ANONYMOUS "{\"v\":1,\"type\":\"hello\"}"

void test_routes(void);  /* test_nearby_routes.c */
void test_attacks(void); /* test_nearby_relay.c */
void pick_port(void);

static atomic_bool g_connected = true;
static atomic_int g_asked;

static bool fake_tailnet(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop) {
    (void)user, (void)stop;
    g_asked++;
    if (!g_connected) return false;
    out->own = inet_addr("127.0.0.2");
    return true;
}

static bool own_is_known(void) {
    pthread_mutex_lock(&B->mu);
    bool known = B->own_tailnet_ip != 0;
    pthread_mutex_unlock(&B->mu);
    return known;
}

static void begin_tailnet(bool with_callback) {
    tr_nearby_config_t cfg = {.identity_path = in_root("b"), .display_name = "b", .transfer = g_transfer,
                              .tailnet = with_callback ? fake_tailnet : NULL};
    B = tr_nearby_start(&cfg);
    assert(B && tr_nearby_port(B) != 0);
    if (!with_callback) return;
    int asked = g_asked;
    assert(tr_nearby_spawn(B, tr_nearby_tailnet_main, B));
    WAIT(g_asked > asked);
    WAIT(!g_connected || !tr_nearby_in_tailnet_range(inet_addr("127.0.0.2")) || own_is_known());
}

static struct sockaddr_in loopback(int host, uint16_t port) {
    return (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(port),
                                .sin_addr.s_addr = htonl(INADDR_LOOPBACK - 1 + (uint32_t)host)};
}

/* From 127.0.0.`host` to B at 127.0.0.`at` */
static int connect_at(int host, int at) {
    struct sockaddr_in from = loopback(host, 0), to = loopback(at, tr_nearby_port(B));
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0 && bind(fd, (const struct sockaddr *)&from, sizeof(from)) == 0 &&
           connect(fd, (const struct sockaddr *)&to, sizeof(to)) == 0 &&
           fcntl(fd, F_SETFL, O_NONBLOCK) == 0);
    return fd;
}

static bool turned_away(int host, int at) {
    int fd = connect_at(host, at);
    struct pollfd p = {.fd = fd, .events = POLLIN};
    char byte;
    bool closed = poll(&p, 1, 300) == 1 && recv(fd, &byte, 1, 0) <= 0;
    close(fd);
    return closed;
}

/* Whether B still has a connection from 127.0.0.`host`. It gives the place back only after
 * the other side has seen it close, and on a busy machine long after: connections that
 * follow at once would be turned away, or take the place of one that has not spoken yet. */
static bool holds(int host) {
    bool found = false;
    pthread_mutex_lock(&B->mu);
    for (int i = 0; i < TR_NEARBY_CONN_SLOTS; ++i) {
        found = found || (B->conns[i].used && B->conns[i].addr == loopback(host, 0).sin_addr.s_addr);
    }
    pthread_mutex_unlock(&B->mu);
    return found;
}

static void open_from(raw_t *r, int host) {
    WAIT(!holds(host));
    raw_identity(r, "raw");
    r->t.fd = connect_at(host, OWN);
    OK(tr_nearby_tls_handshake(&r->t, r->ctx, false, soon()));
}

static void answered(raw_t *r) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_hello_t h;
    OK(tr_nearby_frame_read(&r->t, &json, &len, soon()));
    assert(strncmp(json, "{\"type\":\"hello\",\"name\":\"b\",\"device\":\"desktop\"", 45) == 0);
    assert(tr_nearby_hello_parse(json, len, true, &h) && strcmp(h.name, "b") == 0);
    free(json);
    /* Then both close. */
    assert(tr_nearby_frame_read(&r->t, &json, &len, soon()) == TR_NEARBY_IO_CLOSED);
}

/* `reason`: of a refusal; NULL when an answer is due */
static void hello_from(int host, const char *json, const char *reason) {
    raw_t r;
    open_from(&r, host);
    OK(tr_nearby_frame_write(&r.t, strdup(json), 5000));
    if (reason) {
        raw_expect(&r, "refuse", reason);
    } else {
        answered(&r);
    }
    raw_close(&r);
}

static void strike(int host) {
    pthread_mutex_lock(&B->mu);
    tr_nearby_guard_strike(&B->guard, loopback(host, 0).sin_addr.s_addr, tr_nearby_now_ms());
    pthread_mutex_unlock(&B->mu);
}

/* Asking shows nothing, apart from the asker itself once it said where it is. */
static void nothing_shown(bool introduced) {
    tr_nearby_device_t list[2];
    assert(tr_nearby_transfers(B, &(tr_nearby_transfer_t){0}, 1) == 0);
    assert(tr_nearby_devices(B, list, 2) == introduced);
    assert(!introduced || list[0].via_tailnet);
}

/* ---- cases ---- */

static void test_rule(void) {
    uint32_t own = inet_addr("100.101.1.2"), peer = inet_addr("100.64.0.1");
    assert(tr_nearby_is_tailnet(peer, own, own));
    assert(tr_nearby_is_tailnet(inet_addr("100.127.255.254"), own, own));
    assert(!tr_nearby_is_tailnet(inet_addr("100.63.255.255"), own, own));
    assert(!tr_nearby_is_tailnet(inet_addr("100.128.0.0"), own, own));
    assert(!tr_nearby_is_tailnet(inet_addr("192.168.1.9"), own, own));
    /* The same peer arriving elsewhere: over Wi-Fi, or at another VPN's address */
    assert(!tr_nearby_is_tailnet(peer, inet_addr("192.168.1.51"), own));
    assert(!tr_nearby_is_tailnet(peer, inet_addr("100.101.1.3"), own));
    assert(!tr_nearby_is_tailnet(peer, own, 0) && !tr_nearby_is_tailnet(peer, 0, 0));
    uint32_t wrong = inet_addr("192.168.1.51");
    assert(!tr_nearby_is_tailnet(peer, wrong, wrong));
}

static void test_hello(void) {
    begin_tailnet(true);
    /* More often than an offer may fail: asking is no offence. */
    hello_from(3, ANONYMOUS, NULL);
    nothing_shown(false);
    for (int i = 0; i < 5; ++i) hello_from(3, i % 2 ? ANONYMOUS : FULL, NULL);
    hello_from(3, "{\"v\":1,\"type\":\"hello\",\"port\":0}", "invalid");
    hello_from(3, "{\"v\":2,\"type\":\"hello\"}", "invalid");
    hello_from(3, "{\"v\":1,\"type\":\"goodbye\"}", "invalid");
    assert(g_asked == 1); /* connections ask nothing */
    nothing_shown(true);
    end(0);
}

static void test_hidden(void) {
    begin_tailnet(true);
    raw_t r;
    open_from(&r, 3);
    tr_nearby_set_visible(B, false);
    OK(tr_nearby_frame_write(&r.t, strdup(FULL), 5000));
    raw_expect(&r, "refuse", "hidden");
    raw_close(&r);
    nothing_shown(false);
    end(0);
}

static void test_blocked(void) {
    begin_tailnet(true);
    for (int i = 0; i < 3; ++i) strike(3);
    hello_from(3, FULL, "limit");
    hello_from(4, FULL, NULL);
    end(0);
}

static void test_arrival(void) {
    begin_tailnet(true);
    assert(turned_away(3, 1)); /* not our Tailscale address */
    assert(!turned_away(3, OWN));
    end(0);

    g_connected = false; /* our own address is unknown */
    begin_tailnet(true);
    assert(turned_away(3, OWN));
    g_connected = true; /* asked again soon, but not for each connection */
    int asked = g_asked;
    assert(turned_away(3, OWN) && g_asked == asked);
    tr_nearby_test_advance(B, 5000);
    WAIT(own_is_known());
    assert(g_asked == asked + 1 && !turned_away(3, OWN));
    end(0);

    begin_tailnet(false);
    assert(turned_away(3, OWN));
    end(0);
    /* The real range again: loopback is an ordinary neighbour, and never Tailscale. */
    tr_nearby_test_tailnet_range(inet_addr("100.64.0.0"), inet_addr("255.192.0.0"));
    begin_tailnet(true);
    asked = g_asked;
    assert(!turned_away(3, 1) && g_asked == asked);
    end(0);
}

static void test_offer(void) {
    begin_tailnet(true);
    raw_t r;
    open_from(&r, 3);
    raw_ask(&r, "[{\"name\":\"x\",\"size\":3}]");
    WAIT(waiting() == 1);
    assert(tr_nearby_answer(B, g_in, true));
    raw_expect(&r, "accept", "");
    raw_bytes(&r, "abc", 3);
    raw_expect(&r, "done", "");
    raw_close(&r);
    ends(B, TR_NEARBY_DONE, "");
    end(1);
}

/* ---- random frames ---- */

#define FRAMES 10000
#define SENDERS 4

/* Bytes of a hello with some replaced, or nothing but noise */
static size_t random_frame(unsigned *seed, char *out, size_t cap) {
    size_t len = (size_t)rand_r(seed) % (cap + 1);
    if (rand_r(seed) % 2) {
        len = strlen(FULL);
        memcpy(out, FULL, len);
        for (int i = rand_r(seed) % 4; i >= 0; --i) out[(size_t)rand_r(seed) % len] = (char)rand_r(seed);
        if (rand_r(seed) % 4 == 0) len = (size_t)rand_r(seed) % len;
    } else {
        for (size_t i = 0; i < len; ++i) out[i] = (char)rand_r(seed);
    }
    return len;
}

typedef struct {
    int host;
    raw_t raw;
} sender_t;

static void reconnect(sender_t *s) {
    WAIT(!holds(s->host));
    s->raw.t = (tr_nearby_tls_t){.fd = connect_at(s->host, OWN), .stop_fd = {-1, -1}};
    OK(tr_nearby_tls_handshake(&s->raw.t, s->raw.ctx, false, soon()));
}

static void *random_main(void *arg) {
    sender_t *s = arg;
    unsigned seed = (unsigned)s->host;
    for (int i = 0; i < FRAMES / SENDERS; ++i) {
        reconnect(s);
        char frame[4 + 200];
        size_t len = random_frame(&seed, frame + 4, sizeof(frame) - 4);
        uint32_t head = htonl(rand_r(&seed) % 16 ? (uint32_t)len : (uint32_t)rand_r(&seed));
        memcpy(frame, &head, 4);
        OK(tr_nearby_tls_write(&s->raw.t, frame, len + 4, 5000));
        (void)SSL_shutdown(s->raw.t.ssl); /* a frame that is cut short ends here */
        char *json = NULL;
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_frame_read(&s->raw.t, &json, &got, soon());
        assert(io != TR_NEARBY_IO_TIMEOUT);
        if (io == TR_NEARBY_IO_OK) {
            tr_nearby_hello_t h;
            tr_nearby_reply_t reply;
            assert(tr_nearby_hello_parse(json, got, true, &h) ||
                   (tr_nearby_reply_parse(json, got, &reply) && strcmp(reply.reason, "invalid") == 0));
            free(json);
        }
        tr_nearby_tls_close(&s->raw.t, false);
    }
    return NULL;
}

static void test_random_frames(void) {
    begin_tailnet(true);
    hello_from(3, FULL, NULL);
    pthread_t threads[SENDERS];
    sender_t senders[SENDERS];
    for (int i = 0; i < SENDERS; ++i) {
        senders[i].host = 10 + i;
        raw_identity(&senders[i].raw, "raw");
        assert(pthread_create(&threads[i], NULL, random_main, &senders[i]) == 0);
    }
    for (int i = 0; i < SENDERS; ++i) {
        pthread_join(threads[i], NULL);
        raw_close(&senders[i].raw);
    }
    nothing_shown(true);
    for (int i = 0; i < SENDERS; ++i) hello_from(10 + i, FULL, NULL); /* nobody is blocked */
    end(0);
}

int main(void) {
    own_network();
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    g_transfer = tr_transfer_create();
    assert(g_transfer);
    int fds = count_fds();

    test_rule();
    tr_nearby_test_tailnet_range(inet_addr("127.0.0.0"), inet_addr("255.0.0.0"));
    test_hello();
    test_hidden();
    test_blocked();
    test_offer();
    test_random_frames();
    pick_port();
    test_routes();
    test_attacks();
    test_arrival(); /* restores the real range */
    assert(count_fds() == fds);

    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_tailnet: ok");
    return 0;
}
