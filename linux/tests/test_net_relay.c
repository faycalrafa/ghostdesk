/* Tests for Slice 10: gd_net_relay, gd_net_endpoints order, blocked UDP without wss, and limit/refused state. */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "test_nearby_util.h"

#include "net/gd_dir.h"
#include "net/gd_dir_turn.h"
#include "net/gd_net.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static uint16_t get16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xa4, 0x42};
static const char k_realm[] = "test.local";
static const char k_nonce[] = "nonce-1234";
static const char k_user[] = "9999999999:0123456789abcdef";
static const char k_pass[] = "secret-pass";

static size_t attr_put(uint8_t *buf, size_t at, uint16_t type, const void *val, size_t len) {
    put16(buf + at, type);
    put16(buf + at + 2, (uint16_t)len);
    if (len) memcpy(buf + at + 4, val, len);
    size_t pad = (4 - (len & 3)) & 3;
    if (pad) memset(buf + at + 4 + len, 0, pad);
    return at + 4 + len + pad;
}

static size_t sign_mi(uint8_t *buf, size_t at) {
    char key_src[256];
    int kl = snprintf(key_src, sizeof(key_src), "%s:%s:%s", k_user, k_realm, k_pass);
    uint8_t key[16], hmac[20];
    unsigned int hlen = sizeof(hmac), mlen = 16;
    EVP_Digest(key_src, (size_t)kl, key, &mlen, EVP_md5(), NULL);
    put16(buf + 2, (uint16_t)(at + 24 - 20));
    HMAC(EVP_sha1(), key, sizeof(key), buf, at, hmac, &hlen);
    return attr_put(buf, at, 0x0008u, hmac, 20);
}

static bool has_attr(const uint8_t *buf, size_t len, uint16_t want) {
    size_t at = 20;
    while (at + 4 <= len) {
        uint16_t t = get16(buf + at), l = get16(buf + at + 2);
        if (t == want) return true;
        at += 4 + ((size_t)(l + 3) & ~3u);
    }
    return false;
}

/* Minimal TURN responder: 401 -> 200 Allocate with XOR-RELAYED-ADDRESS 203.0.113.9:40000. */
static void fake_turn_step(int fd, bool drop, bool refuse486, int *allocs) {
    uint8_t pkt[1500], out[512];
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    ssize_t n = recvfrom(fd, pkt, sizeof(pkt), MSG_DONTWAIT, (struct sockaddr *)&from, &flen);
    if (n < 20 || memcmp(pkt + 4, COOKIE, 4) != 0) return;
    if (drop) return;
    uint16_t type = get16(pkt);
    memset(out, 0, 20);
    memcpy(out + 4, COOKIE, 4);
    memcpy(out + 8, pkt + 8, 12);
    size_t at = 20;
    if (type == 0x0003u && !has_attr(pkt, (size_t)n, 0x0008u)) {
        put16(out, 0x0113u);
        uint8_t err[4] = {0, 0, 4, 1};
        at = attr_put(out, at, 0x0009u, err, 4);
        at = attr_put(out, at, 0x0014u, k_realm, strlen(k_realm));
        at = attr_put(out, at, 0x0015u, k_nonce, strlen(k_nonce));
        put16(out + 2, (uint16_t)(at - 20));
    } else if (type == 0x0003u && refuse486) {
        put16(out, 0x0113u);
        uint8_t err[4] = {0, 0, 4, 86};
        at = attr_put(out, at, 0x0009u, err, 4);
        at = sign_mi(out, at);
    } else if (type == 0x0003u) {
        put16(out, 0x0103u);
        uint8_t rel[8] = {0, 1, (uint8_t)(((40000 >> 8) & 0xff) ^ 0x21), (uint8_t)((40000 & 0xff) ^ 0x12),
                          203 ^ 0x21, 0 ^ 0x12, 113 ^ 0xa4, 9 ^ 0x42};
        uint8_t life[4];
        put32(life, 600);
        at = attr_put(out, at, 0x0016u, rel, 8);
        at = attr_put(out, at, 0x000du, life, 4);
        at = sign_mi(out, at);
        if (allocs) ++(*allocs);
    } else if (type == 0x0004u) {
        put16(out, 0x0104u);
        uint8_t life[4];
        put32(life, 600);
        at = attr_put(out, at, 0x000du, life, 4);
        at = sign_mi(out, at);
    } else if (type == 0x0008u) {
        put16(out, 0x0108u);
        at = sign_mi(out, at);
    } else {
        return;
    }
    (void)sendto(fd, out, at, 0, (struct sockaddr *)&from, flen);
}

static void feed_str(gd_dir_t *d, const char *s) { gd_dir_test_feed(d, s, s ? strlen(s) : 0); }
static void changed(void *u) { (void)u; }

static tr_jv_t *net_state(gd_net_t *net) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    gd_net_state(net, &jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tr_jv_t *v = tr_json_parse(json, len);
    free(json);
    return v;
}

static bool wait_sent(gd_dir_t *d, char *out, size_t cap, int ms) {
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        size_t n = gd_dir_test_sent(d, out, cap);
        if (n) {
            out[n < cap ? n : cap - 1] = '\0';
            return true;
        }
        usleep(5000);
    }
    return false;
}

static void dir_ready(gd_dir_t *d, uint16_t stun_port) {
    char buf[2048], msg[1024];
    gd_dir_test_enable(d);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    snprintf(msg, sizeof(msg), "{\"type\":\"nonce\",\"master\":\"m1\",\"nonce\":\"%064x\"}", 1);
    feed_str(d, msg);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    feed_str(d, "{\"type\":\"welcome\",\"region\":\"eu\"}");
    snprintf(msg, sizeof(msg),
             "{\"type\":\"directory\",\"source\":{\"id\":\"m1\",\"region\":\"eu\"},\"masters\":[],"
             "\"relays\":[{\"node_id\":\"r1\",\"endpoint\":\"127.0.0.1:%u\",\"region\":\"eu\","
             "\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":99}],\"caches\":[]}",
             (unsigned)stun_port);
    feed_str(d, msg);
}

static void serve_turn_creds(gd_dir_t *d, uint16_t turn_port, const char *wss, int stun_fd, bool drop, bool refuse486,
                             int *allocs) {
    char buf[1024], msg[512];
    if (gd_dir_test_sent(d, buf, sizeof(buf)) && strstr(buf, "\"type\":\"turn\"")) {
        if (wss && wss[0]) {
            snprintf(msg, sizeof(msg),
                     "{\"type\":\"turn\",\"node_id\":\"r1\",\"urls\":\"turn:127.0.0.1:%u?transport=udp\","
                     "\"username\":\"%s\",\"credential\":\"%s\",\"ttl\":3600,\"wss\":\"%s\"}",
                     (unsigned)turn_port, k_user, k_pass, wss);
        } else {
            snprintf(msg, sizeof(msg),
                     "{\"type\":\"turn\",\"node_id\":\"r1\",\"urls\":\"turn:127.0.0.1:%u?transport=udp\","
                     "\"username\":\"%s\",\"credential\":\"%s\",\"ttl\":3600}",
                     (unsigned)turn_port, k_user, k_pass);
        }
        feed_str(d, msg);
    }
    fake_turn_step(stun_fd, drop, refuse486, allocs);
}

static void answer_stun_bind(int fd) {
    uint8_t pkt[64];
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    ssize_t r = recvfrom(fd, pkt, sizeof(pkt), MSG_DONTWAIT, (struct sockaddr *)&from, &flen);
    if (r == 20 && pkt[0] == 0x00 && pkt[1] == 0x01) {
        pkt[0] = 0x01;
        pkt[1] = 0x01;
        (void)sendto(fd, pkt, 20, 0, (struct sockaddr *)&from, flen);
    }
}

static void test_ready_and_order(gd_net_t *net, gd_dir_t *d, int turn_fd, uint16_t turn_port) {
    int allocs = 0;
    pthread_mutex_lock(&net->mu);
    gd_net_relay_need(net);
    pthread_mutex_unlock(&net->mu);
    gd_net_wake(net);
    bool ready = false;
    for (int64_t end = tr_nearby_now_ms() + 4000; tr_nearby_now_ms() < end;) {
        serve_turn_creds(d, turn_port, "wss://127.0.0.1:4443/relay", turn_fd, false, false, &allocs);
        tr_jv_t *st = net_state(net);
        const tr_jv_t *rel = tr_jv_get(st, "relay");
        ready = strcmp(tr_jv_str(tr_jv_get(rel, "state"), ""), "ready") == 0;
        tr_json_free(st);
        if (ready) break;
        usleep(10000);
    }
    assert(ready && allocs >= 1);

    /* gd_dir_turn stores valid wss. */
    gd_turn_t turns[2];
    assert(gd_dir_turn(d, turns) == 1);
    assert(strcmp(turns[0].wss, "wss://127.0.0.1:4443/relay") == 0);

    /* Endpoint order: direct first, relayed last; with 6 own addresses the last local gives way. */
    pthread_mutex_lock(&net->mu);
    lo_addr_t eps[LO_EP_MAX];
    int n = gd_net_endpoints(net, eps);
    assert(n >= 1 && eps[n - 1].ip[0] == 203 && eps[n - 1].ip[3] == 9 && eps[n - 1].port == 40000);
    assert(eps[n - 1].via == 0);
    /* Simulate 4 local + 1 outside (5) + relay = 6; test cap eviction with fake local count. */
    size_t saved_n = net->local_count;
    uint32_t saved_ip[4];
    memcpy(saved_ip, net->local, sizeof(saved_ip));
    net->local_count = 4;
    for (int i = 0; i < 4; ++i) net->local[i] = htonl(0x0a000001u + (uint32_t)i);
    n = gd_net_endpoints(net, eps);
    assert(n <= LO_EP_MAX && eps[n - 1].ip[0] == 203 && eps[n - 1].ip[3] == 9 && eps[n - 1].port == 40000);
    assert(eps[0].ip[0] == 10 && eps[0].ip[3] == 1);
    net->local_count = saved_n;
    memcpy(net->local, saved_ip, sizeof(saved_ip));
    pthread_mutex_unlock(&net->mu);
}

static void test_blocked_no_wss(gd_net_t *net, gd_dir_t *d, int turn_fd, uint16_t turn_port) {
    pthread_mutex_lock(&net->mu);
    gd_net_relay_stop(net);
    net->relay.state = NET_RELAY_OFF;
    net->relay.why[0] = '\0';
    net->relay.till = 0;
    net->relay.retry_ms = 0;
    net->relay.cred_ask_ms = 0;
    net->relay.fails = 0;
    gd_net_relay_need(net);
    pthread_mutex_unlock(&net->mu);
    gd_net_wake(net);
    bool lost = false;
    for (int64_t end = tr_nearby_now_ms() + 8000; tr_nearby_now_ms() < end;) {
        serve_turn_creds(d, turn_port, "", turn_fd, true, false, NULL);
        tr_jv_t *st = net_state(net);
        const tr_jv_t *rel = tr_jv_get(st, "relay");
        lost = strcmp(tr_jv_str(tr_jv_get(rel, "state"), ""), "lost") == 0 &&
               !tr_jv_bool(tr_jv_get(rel, "tunnel"), true);
        tr_json_free(st);
        if (lost) break;
        usleep(10000);
    }
    assert(lost);
}

static void test_limit_month_shows_till(gd_net_t *net, gd_dir_t *d) {
    feed_str(d, "{\"type\":\"limit\",\"what\":\"month\",\"till\":1799999999}");
    bool ok = false;
    for (int64_t end = tr_nearby_now_ms() + 2000; tr_nearby_now_ms() < end;) {
        tr_jv_t *st = net_state(net);
        const tr_jv_t *rel = tr_jv_get(st, "relay");
        ok = strcmp(tr_jv_str(tr_jv_get(rel, "state"), ""), "refused") == 0 &&
             strcmp(tr_jv_str(tr_jv_get(rel, "why"), ""), "month") == 0 &&
             tr_jv_i64(tr_jv_get(rel, "till"), 0) == 1799999999;
        tr_json_free(st);
        if (ok) break;
        usleep(10000);
    }
    assert(ok);
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/tr-netrel-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    assert(setenv("XDG_CONFIG_HOME", g_root, 1) == 0);
    int turn_fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    assert(turn_fd >= 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    assert(bind(turn_fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    socklen_t slen = sizeof(sa);
    assert(getsockname(turn_fd, (struct sockaddr *)&sa, &slen) == 0);
    uint16_t turn_port = ntohs(sa.sin_port);

    char servers[96], masters_path[300], masters_doc[256];
    snprintf(servers, sizeof(servers), "dht=127.0.0.1:%u;stun=127.0.0.1:%u", turn_port, turn_port);
    assert(setenv("GHOSTDESK_TEST_NET", servers, 1) == 0);
    snprintf(masters_path, sizeof(masters_path), "%s/masters.json", g_root);
    snprintf(masters_doc, sizeof(masters_doc),
             "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":[{\"id\":\"m1\","
             "\"signal_url\":\"wss://127.0.0.1:1/ws\",\"api_url\":\"https://127.0.0.1:1\",\"region\":\"eu\"}]}");
    assert(tr_settings_write_atomic_0600(masters_path, masters_doc, strlen(masters_doc)));
    assert(setenv("GHOSTDESK_TEST_MASTERS", masters_path, 1) == 0);

    tr_nearby_trust_t *trust = tr_nearby_trust_open(g_root);
    assert(trust);
    char key[300];
    snprintf(key, sizeof(key), "%s/key", g_root);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "Test", .transfer = g_transfer,
                                    .trust = trust};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    tr_nearby_account_t account;
    assert(tr_nearby_account_make("alice", "correct horse battery", &account));
    assert(tr_nearby_set_account(n, &account));
    gd_net_t *net = gd_net_new(n, trust, changed, NULL);
    assert(net);
    gd_dir_t *d = gd_net_dir(net);
    assert(d);

    /* Wait until net thread activates. */
    for (int i = 0; i < 100 && !net->active; ++i) usleep(10000);
    assert(net->active);

    dir_ready(d, turn_port);
    for (int64_t end = tr_nearby_now_ms() + 2500; tr_nearby_now_ms() < end;) {
        answer_stun_bind(turn_fd);
        gd_dir_node_t rl[GD_DIR_MAX_NODES];
        if (gd_dir_relays(d, rl) >= 1) break;
        usleep(5000);
    }

    test_ready_and_order(net, d, turn_fd, turn_port);
    test_blocked_no_wss(net, d, turn_fd, turn_port);
    test_limit_month_shows_till(net, d);

    tr_nearby_stop(n);
    gd_net_free(net);
    tr_nearby_trust_close(trust);
    tr_transfer_destroy(g_transfer);
    close(turn_fd);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_net_relay: ok");
    return 0;
}
