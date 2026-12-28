#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <openssl/rsa.h>

/* ---- endless TLS records ---- */

typedef struct {
    int fd;
    const char *data;
    long len;
    int64_t cut_ms; /* when the receiver closed; 0 if it took everything */
} flood_t;

static void *flood_main(void *arg) {
    flood_t *f = arg;
    for (long at = 0; at < f->len;) {
        struct pollfd p = {.fd = f->fd, .events = POLLOUT};
        (void)poll(&p, 1, -1);
        ssize_t n = send(f->fd, f->data + at, (size_t)(f->len - at), MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n < 0) {
            f->cut_ms = tr_nearby_now_ms();
            break;
        }
        at += n;
    }
    return NULL;
}

enum { NO_OFFER, ONLY, CANCEL, TIMEOUT, STOP, SAVING };

/* Key updates are complete, valid records without data. They are prepared
 * beforehand, so that the receiver is never faster than they arrive. */
static void flood(int during) {
    begin(during == TIMEOUT ? 300 : 0);
    /* The records are made after the handshake; on a busy machine that takes longer
     * than a sender has for its first message. */
    tr_nearby_test_offer_wait(B, 600000);
    raw_t r;
    if (during == SAVING) {
        raw_accepted(&r, "[{\"name\":\"x\",\"size\":9}]");
    } else {
        raw_offer(&r, "raw", NULL);
    }
    BIO *records = BIO_new(BIO_s_mem());
    assert(records && BIO_up_ref(records));
    SSL_set0_wbio(r.t.ssl, records);
    bool asks = during != NO_OFFER && during != SAVING;
    if (asks) {
        OK(tr_nearby_frame_write(&r.t, strdup("{\"v\":1,\"type\":\"offer\",\"name\":\"raw\",\"device\":"
                                              "\"phone\",\"files\":" ONE "}"), 5000));
    }
    for (int i = 0; i < 150000; ++i) {
        assert(SSL_key_update(r.t.ssl, SSL_KEY_UPDATE_NOT_REQUESTED) == 1 &&
               SSL_do_handshake(r.t.ssl) == 1);
    }
    flood_t f = {.fd = r.t.fd};
    f.len = BIO_get_mem_data(records, &f.data);

    pthread_t thread;
    assert(pthread_create(&thread, NULL, flood_main, &f) == 0);
    int64_t start_ms = tr_nearby_now_ms();
    if (asks) {
        tr_nearby_transfer_t t;
        WAIT(tr_nearby_transfers(B, &t, 1) == 1);
        memcpy(g_in, t.id, sizeof(g_in));
    }
    if (during == CANCEL) (void)tr_nearby_cancel(B, g_in);
    if (asks && during != STOP) {
        WAIT(get(B, g_in).state > TR_NEARBY_ACTIVE);
    } else if (during == STOP) {
        tr_nearby_stop(B);
        B = NULL;
    }
    int64_t over_ms = tr_nearby_now_ms() - start_ms;
    pthread_join(thread, NULL);
    /* After answering, the receiver drops what still arrives for up to 2 s. */
    bool answered = during == CANCEL || during == TIMEOUT;
    if (over_ms >= 1000 || (!answered && (!f.cut_ms || f.cut_ms - start_ms >= 1000))) {
        fprintf(stderr, "flood %d: over after %lld ms, closed after %lld ms\n", during, (long long)over_ms,
                (long long)(f.cut_ms ? f.cut_ms - start_ms : -1));
        abort();
    }
    BIO_free(records);
    raw_close(&r);
    end(0);
}

void test_endless_records(void) {
    const char *only = getenv("FLOOD");
    for (int during = NO_OFFER; during <= SAVING; ++during) {
        if (!only || atoi(only) == during) flood(during);
    }
}

/* ---- too slow ---- */

void test_slow_sender(void) {
    begin(0);
    tr_nearby_test_idle(B, 400);
    raw_t r;
    char data[600] = "";
    raw_accepted(&r, "[{\"name\":\"slow\",\"size\":6000}]");
    for (int i = 0; i < 10; ++i) { /* 1 KiB in less than the limit is enough */
        raw_bytes(&r, data, sizeof(data));
        usleep(100000);
    }
    raw_expect(&r, "done", "");
    raw_close(&r);

    raw_accepted(&r, "[{\"name\":\"slower\",\"size\":6000}]");
    int64_t before = tr_nearby_now_ms();
    while (get(B, g_in).state == TR_NEARBY_ACTIVE) {
        assert(tr_nearby_now_ms() - before < 1500);
        (void)tr_nearby_tls_write(&r.t, data, 1, 1000);
        usleep(30000);
    }
    ends(B, TR_NEARBY_FAILED, "connection");
    raw_close(&r);
    end(1);
}

/* ---- keys other than ours ---- */

static raw_t g_foreign;

/* A receiver of files whose key nobody else would use. */
static void *foreign_main(void *arg) {
    int lfd = *(int *)arg;
    while ((g_foreign.t.fd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) < 0) usleep(1000);
    (void)tr_nearby_tls_handshake(&g_foreign.t, g_foreign.ctx, true, soon());
    char *json = NULL;
    size_t len = 0;
    /* Nothing may be asked of it. */
    assert(tr_nearby_frame_read(&g_foreign.t, &json, &len, soon()) != TR_NEARBY_IO_OK);
    return NULL;
}

void test_foreign_keys(void) {
    begin(0);
    raw_t *r = &g_foreign;
    raw_identity(r, "raw");
    SSL_CTX_free(r->ctx);
    EVP_PKEY *own = r->identity.key;
    r->identity.key = EVP_RSA_gen(2048);
    assert(r->identity.key && X509_set_pubkey(r->identity.cert, r->identity.key) == 1 &&
           X509_sign(r->identity.cert, r->identity.key, EVP_sha256()) > 0);
    EVP_PKEY_free(own);
    r->ctx = tr_nearby_tls_context(&r->identity);
    assert(r->ctx);

    r->t.fd = connect_from(1);
    char *json = NULL;
    size_t len = 0;
    if (tr_nearby_tls_handshake(&r->t, r->ctx, false, soon()) == TR_NEARBY_IO_OK) {
        (void)tr_nearby_frame_write(&r->t, strdup("{\"v\":1,\"type\":\"offer\",\"name\":\"rsa\",\"device\":"
                                                  "\"phone\",\"files\":" ONE "}"), 5000);
        /* Closed without a word, and nobody was asked. */
        assert(tr_nearby_frame_read(&r->t, &json, &len, tr_nearby_now_ms() + 3000) > TR_NEARBY_IO_OK);
    }
    assert(tr_nearby_transfers(B, &(tr_nearby_transfer_t){0}, 1) == 0);
    tr_nearby_tls_close(&r->t, false);

    uint16_t port = 0;
    int lfd = tr_nearby_open_listener(0, &port);
    pthread_t thread;
    assert(lfd >= 0 && pthread_create(&thread, NULL, foreign_main, &lfd) == 0);
    tr_nearby_test_add_device(A, r->identity.id, "rsa", "127.0.0.1", port);
    const char *path = make_file("f", 10);
    assert(send_to(r->identity.id, &path, 1));
    ends(A, TR_NEARBY_FAILED, "identity");
    pthread_join(thread, NULL);
    close(lfd);
    raw_close(r);
    end(0);
}

/* ---- who may connect ---- */

static tr_nearby_net_t net(const char *addr, const char *mask) {
    return (tr_nearby_net_t){.addr = inet_addr(addr), .mask = inet_addr(mask)};
}

static bool closed_at_once(int fd) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    char byte;
    return poll(&p, 1, 300) == 1 && recv(fd, &byte, 1, 0) <= 0;
}

void test_who_may_connect(void) {
    const tr_nearby_net_t nets[] = {net("192.168.1.51", "255.255.255.0"), net("10.42.0.1", "255.255.254.0")};
    const char *const yes[] = {"192.168.1.1", "192.168.1.254", "10.42.1.9", "127.0.0.1", "127.9.9.9"};
    const char *const no[] = {"192.168.2.1", "10.42.2.1", "10.0.0.1", "172.17.0.2", "100.100.1.1", "8.8.8.8"};
    for (size_t i = 0; i < 5; ++i) assert(tr_nearby_peer_allowed(inet_addr(yes[i]), nets, 2));
    for (size_t i = 0; i < 6; ++i) assert(!tr_nearby_peer_allowed(inet_addr(no[i]), nets, 2));
    assert(!tr_nearby_peer_allowed(inet_addr("192.168.1.1"), nets, 0));
    /* One's own network, but with addresses of the internet or of Tailscale */
    const tr_nearby_net_t odd[] = {net("8.8.8.1", "255.255.255.0"), net("100.64.0.1", "255.192.0.0")};
    assert(!tr_nearby_peer_allowed(inet_addr("8.8.8.8"), odd, 2));
    assert(!tr_nearby_peer_allowed(inet_addr("100.100.1.1"), odd, 2));

    tr_nearby_net_t own[TR_NEARBY_NETS_MAX];
    size_t count = tr_nearby_own_nets(own, TR_NEARBY_NETS_MAX);
    for (size_t i = 0; i < count; ++i) {
        assert(own[i].mask != 0 && own[i].mask != UINT32_MAX && (ntohl(own[i].addr) >> 24) != 127);
    }

    /* The listener and the device list both ask. */
    begin(0);
    tr_nearby_test_add_device(A, "00000000000000000000000000000001", "far", "10.99.0.1", 7445);
    tr_nearby_test_add_device(A, "00000000000000000000000000000002", "vpn", "100.100.1.1", 7445);
    assert(tr_nearby_devices(A, &(tr_nearby_device_t){0}, 1) == 0);
    int fd = connect_from(1);
    assert(!closed_at_once(fd));
    close(fd);
    end(0);
}

/* ---- fair limits ---- */

void test_limits(void) {
    begin(0);
    raw_t w[3];
    raw_offer_from(&w[0], 1, "raw", ONE);
    WAIT(waiting() > 0);
    raw_t r;
    raw_offer_from(&r, 2, "raw", ONE); /* the same device from another address */
    raw_expect(&r, "refuse", "busy");
    raw_close(&r);
    raw_offer_from(&r, 1, "raw1", ONE); /* another device from the same address */
    raw_expect(&r, "refuse", "busy");
    raw_close(&r);
    raw_offer_from(&w[1], 2, "raw1", ONE);
    raw_offer_from(&w[2], 3, "raw2", ONE);
    WAIT(waiting() == 3);
    raw_offer_from(&r, 4, "raw3", ONE); /* three in all */
    raw_expect(&r, "refuse", "busy");
    raw_close(&r);
    usleep(100000); /* the refused ones are leaving */

    /* Silent connections: three from one address, eight in all, and then the oldest gives way.
     * They leave room for others and never hold up stopping. */
    int silent[8], closed = 0;
    for (int i = 0; i < 8; ++i) silent[i] = connect_from(5);
    for (int i = 0; i < 8; ++i) closed += closed_at_once(silent[i]);
    assert(closed == 5);
    int last[3];
    for (int i = 0; i < 3; ++i) last[i] = connect_from(6 + i);
    for (int i = 0; i < 3; ++i) assert(!closed_at_once(last[i]));
    closed = 0;
    for (int i = 0; i < 8; ++i) closed += closed_at_once(silent[i]);
    assert(closed == 6 && waiting() == 3);
    int64_t before = tr_nearby_now_ms();
    tr_nearby_stop(B);
    B = NULL;
    assert(tr_nearby_now_ms() - before < 3000);
    for (int i = 0; i < 8; ++i) close(silent[i]);
    for (int i = 0; i < 3; ++i) close(last[i]);
    for (int i = 0; i < 3; ++i) raw_close(&w[i]);

    /* One computer cannot fill the device list. */
    char id[33];
    for (int i = 0; i < 100; ++i) {
        snprintf(id, sizeof(id), "%032x", i);
        tr_nearby_test_add_device(A, id, "many", i < 90 ? "127.0.0.2" : "127.0.0.3", 7445);
    }
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    assert(tr_nearby_devices(A, list, TR_NEARBY_DEVICES_MAX) == 16);
    tr_nearby_test_add_device(A, list[0].id, "renamed", "127.0.0.2", 7445); /* a known one still updates */
    assert(tr_nearby_devices(A, list, 1) == 1 && strcmp(list[0].name, "renamed") == 0);
    end(0);
}

/* ---- what counts as a local network ---- */

static void make_dirs(const char *leaf) {
    char cmd[640];
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s'", in_root(leaf));
    assert(system(cmd) == 0);
}

void test_lan_interfaces(void) {
    /* A stand-in for /sys/class/net */
    static const char *const dirs[] = {
        "net/eth0/device", "net/wlan0/device", "net/zt0", "net/tun0", "net/veth1/brport", "net/lo",
        "net/br-lan/bridge", "net/br-lan/lower_eth0", "net/br-lan/lower_veth1",
        "net/docker0/bridge", "net/docker0/lower_veth1", "net/virbr0/bridge",
        "net/bond0/bonding", "net/bond0/lower_eth0", "net/br1/bridge", "net/br1/lower_bond0",
        "net/vlan5/lower_eth0", "net/loop/bridge", "net/loop/lower_loop"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) make_dirs(dirs[i]);
    const char *net = in_root("net");
    const char *const yes[] = {"eth0", "wlan0", "eth0:1", "br-lan", "bond0", "br1"};
    const char *const no[] = {"zt0", "tun0", "veth1", "docker0", "virbr0", "vlan5", "loop", "missing", "", ".."};
    int wrong = 0;
    for (size_t i = 0; i < 6; ++i) {
        if (!tr_nearby_is_lan(net, yes[i])) wrong += fprintf(stderr, "%s should count\n", yes[i]) > 0;
    }
    for (size_t i = 0; i < 10; ++i) {
        if (tr_nearby_is_lan(net, no[i])) wrong += fprintf(stderr, "%s should not count\n", no[i]) > 0;
    }
    assert(wrong == 0);
}

/* ---- forged goodbyes ---- */

static bool listed_at(const char *ip) {
    pthread_mutex_lock(&A->mu);
    bool ok = A->device_count == 1 && strcmp(A->devices[0].found.ip, ip) == 0;
    pthread_mutex_unlock(&A->mu);
    return ok;
}

void test_forged_goodbyes(void) {
    begin(0);
    const char *id = tr_nearby_id(B);
    uint16_t port = tr_nearby_port(B);
    char copy[33];
    snprintf(copy, sizeof(copy), "%s", id);
    introduce(A, B);
    tr_nearby_test_goodbye(A, id, "127.0.0.9");
    assert(listed_at("127.0.0.1"));
    tr_nearby_test_add_device(A, id, "b", "127.0.0.9", port);
    assert(listed_at("127.0.0.1"));
    tr_nearby_test_check(A); /* it still answers at its old address */
    assert(listed_at("127.0.0.1"));
    tr_nearby_test_goodbye(A, id, "127.0.0.1");
    assert(!listed_at("127.0.0.1"));

    /* It moved, or left, without a word: its old address is silent. */
    introduce(A, B);
    tr_nearby_stop(B);
    B = NULL;
    tr_nearby_test_add_device(A, copy, "b", "127.0.0.9", port);
    assert(listed_at("127.0.0.1"));
    tr_nearby_test_check(A);
    assert(listed_at("127.0.0.9"));
    tr_nearby_test_goodbye(A, copy, "127.0.0.1");
    usleep(10000);
    tr_nearby_test_check(A);
    assert(!listed_at("127.0.0.9"));
    end(0);
}
