/* Directory client tests (R16): proof signs list id, filtering/cap, RTT sort, state JSON, failover. */

#include "test_nearby_util.h"

#include "net/gd_dir.h"
#include "net/gd_dir_turn.h"
#include "net/gd_net.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static atomic_int g_changed;
static atomic_int g_listener_hits;
static char g_listener_type[32];

static void on_changed(void *user) {
    (void)user;
    atomic_fetch_add(&g_changed, 1);
}

static void on_listener(void *user, const char *type, const tr_jv_t *msg, const char *raw, size_t len) {
    (void)user;
    (void)msg;
    (void)raw;
    (void)len;
    snprintf(g_listener_type, sizeof(g_listener_type), "%s", type);
    atomic_fetch_add(&g_listener_hits, 1);
}

static bool wait_sent(gd_dir_t *d, char *out, size_t cap, int ms) {
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        if (gd_dir_test_sent(d, out, cap)) return true;
        usleep(5000);
    }
    return false;
}

static bool wait_status(gd_dir_t *d, gd_dir_status_t want, int ms) {
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        if (gd_dir_status(d) == want) return true;
        usleep(5000);
    }
    return false;
}

static bool verify_prove_sig(const tr_jv_t *prove, const char *expected_id, const char *expected_master,
                             const char *nonce) {
    const char *dev = tr_jv_str(tr_jv_get(prove, "device"), "");
    const char *key_b64 = tr_jv_str(tr_jv_get(prove, "key"), "");
    const char *sig_b64 = tr_jv_str(tr_jv_get(prove, "sig"), "");
    if (strcmp(dev, expected_id) != 0 || !key_b64[0] || !sig_b64[0]) return false;
    static const uint8_t spki[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01,
                                   0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};
    uint8_t key[128], sig[128], der[sizeof(spki) + 65];
    int klen = EVP_DecodeBlock(key, (const unsigned char *)key_b64, (int)strlen(key_b64));
    int pad = 0;
    size_t slen_b64 = strlen(key_b64);
    if (slen_b64 >= 1 && key_b64[slen_b64 - 1] == '=') ++pad;
    if (slen_b64 >= 2 && key_b64[slen_b64 - 2] == '=') ++pad;
    klen -= pad;
    int slen = EVP_DecodeBlock(sig, (const unsigned char *)sig_b64, (int)strlen(sig_b64));
    size_t sb = strlen(sig_b64);
    int spad = 0;
    if (sb >= 1 && sig_b64[sb - 1] == '=') ++spad;
    if (sb >= 2 && sig_b64[sb - 2] == '=') ++spad;
    slen -= spad;
    if (klen != 65 || key[0] != 0x04 || slen <= 0) return false;
    memcpy(der, spki, sizeof(spki));
    memcpy(der + sizeof(spki), key, 65);
    const uint8_t *p = der;
    EVP_PKEY *pkey = d2i_PUBKEY(NULL, &p, (long)sizeof(der));
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    char msg[160];
    int mlen = snprintf(msg, sizeof(msg), "lightsout-master-v1\n%s\n%s", expected_master, nonce);
    bool ok = pkey && md && mlen > 0 && EVP_DigestVerifyInit(md, NULL, EVP_sha256(), NULL, pkey) == 1 &&
              EVP_DigestVerify(md, sig, (size_t)slen, (const unsigned char *)msg, (size_t)mlen) == 1;
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(pkey);
    return ok;
}

static tr_jv_t *state_json(gd_net_t *net) {
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    gd_net_state(net, &jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tr_jv_t *v = tr_json_parse(json, len);
    free(json);
    return v;
}

static void feed_str(gd_dir_t *d, const char *s) { gd_dir_test_feed(d, s, s ? strlen(s) : 0); }

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/tr-dir-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    assert(setenv("XDG_CONFIG_HOME", g_root, 1) == 0);
    assert(setenv("GHOSTDESK_TEST_NET", "dht=127.0.0.1:9;stun=127.0.0.1:9", 1) == 0);

    char masters_path[300];
    snprintf(masters_path, sizeof(masters_path), "%s/masters.json", g_root);
    static const char masters_doc[] =
        "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":["
        "{\"id\":\"master-1\",\"signal_url\":\"wss://127.0.0.1:19991/ws\",\"api_url\":\"https://127.0.0.1:19992\",\"region\":\"eu-west\"},"
        "{\"id\":\"master-2\",\"signal_url\":\"wss://127.0.0.1:19993/ws\",\"api_url\":\"https://127.0.0.1:19994\",\"region\":\"us-east\"}"
        "]}";
    assert(tr_settings_write_atomic_0600(masters_path, masters_doc, strlen(masters_doc)));
    assert(setenv("GHOSTDESK_TEST_MASTERS", masters_path, 1) == 0);

    char sw_path[300];
    snprintf(sw_path, sizeof(sw_path), "%s/ghostdesk/internet.json", g_root);
    assert(tr_settings_write_atomic_0600(sw_path, "{\"on\":false}", 12));

    tr_nearby_trust_t *trust = tr_nearby_trust_open(g_root);
    assert(trust);
    char key[300];
    snprintf(key, sizeof(key), "%s/key", g_root);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "DirTest", .transfer = g_transfer,
                                    .trust = trust};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    tr_nearby_account_t account;
    assert(tr_nearby_account_make("alice", "correct horse battery", &account));
    assert(tr_nearby_set_account(n, &account));

    gd_net_t *net = gd_net_new(n, trust, on_changed, NULL);
    assert(net);
    gd_dir_t *d = gd_net_dir(net);
    assert(d);
    assert(gd_dir_listen(d, on_listener, NULL));
    gd_dir_test_enable(d);

    /* Switch on: directory thread sends hello for master-1. */
    tr_jv_t *on_body = tr_json_parse("{\"on\":true}", 11);
    tr_jb_t out;
    tr_jb_init(&out, 64);
    char err[256] = "";
    assert(gd_net_action(net, "set", on_body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out);
    tr_json_free(on_body);

    char buf[4096];
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"hello\""));

    /* Feed nonce claiming another master id; prove MUST sign master-1 (from list). */
    const char *nonce = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    char nonce_msg[256];
    snprintf(nonce_msg, sizeof(nonce_msg), "{\"type\":\"nonce\",\"master\":\"evil-master\",\"nonce\":\"%s\"}", nonce);
    feed_str(d, nonce_msg);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    tr_jv_t *prove = tr_json_parse(buf, strlen(buf));
    assert(verify_prove_sig(prove, tr_nearby_id(n), "master-1", nonce));
    assert(!verify_prove_sig(prove, tr_nearby_id(n), "evil-master", nonce));
    tr_json_free(prove);

    /* Welcome -> ready + directory request. */
    feed_str(d, "{\"type\":\"welcome\",\"master\":\"master-1\",\"region\":\"eu-west\",\"open\":true}");
    assert(wait_status(d, GD_DIR_READY, 2000));
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"directory\""));

    /* Custom message goes to listener without lock. */
    feed_str(d, "{\"type\":\"custom_ev\",\"x\":1}");
    for (int i = 0; i < 100 && atomic_load(&g_listener_hits) == 0; ++i) usleep(5000);
    assert(atomic_load(&g_listener_hits) == 1 && strcmp(g_listener_type, "custom_ev") == 0);

    /* Feed directory with 9 relays + 1 broken endpoint + 1 wrong type + own id, and 3 caches. */
    char dir_msg[4096];
    snprintf(dir_msg, sizeof(dir_msg),
             "{\"type\":\"directory\",\"source\":{\"id\":\"master-1\",\"region\":\"eu-west\"},\"masters\":[],\"relays\":["
             "42,"
             "{\"node_id\":\"badep\",\"endpoint\":\"not-an-ip\",\"region\":\"eu\",\"capabilities\":[\"turn\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"%s\",\"endpoint\":\"198.51.100.1:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"r1\",\"endpoint\":\"198.51.100.10:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r2\",\"endpoint\":\"198.51.100.11:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r3\",\"endpoint\":\"198.51.100.12:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r4\",\"endpoint\":\"198.51.100.13:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r5\",\"endpoint\":\"198.51.100.14:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r6\",\"endpoint\":\"198.51.100.15:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r7\",\"endpoint\":\"198.51.100.16:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r8\",\"endpoint\":\"198.51.100.17:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90},"
             "{\"node_id\":\"r9\",\"endpoint\":\"198.51.100.18:3478\",\"region\":\"eu\",\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":90}"
             "],\"caches\":["
             "{\"node_id\":\"c-slow\",\"endpoint\":\"\",\"region\":\"us\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":95},"
             "{\"node_id\":\"c-dead\",\"endpoint\":\"\",\"region\":\"ap\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":95},"
             "{\"node_id\":\"c-fast\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":95}"
             "]}",
             tr_nearby_id(n));
    feed_str(d, dir_msg);

    /* Answer probes: c-fast right away on each try, c-slow after 60 ms, c-dead never. */
    int fast_n = 0, slow_n = 0;
    int64_t slow_due[3] = {0, 0, 0};
    for (int64_t end = tr_nearby_now_ms() + 3000; tr_nearby_now_ms() < end;) {
        while (gd_dir_test_sent(d, buf, sizeof(buf))) {
            tr_jv_t *m = tr_json_parse(buf, strlen(buf));
            if (strcmp(tr_jv_str(tr_jv_get(m, "type"), ""), "probe") == 0) {
                const char *nid = tr_jv_str(tr_jv_get(m, "node_id"), "");
                int64_t k = tr_jv_i64(tr_jv_get(m, "n"), -1);
                if (strcmp(nid, "c-fast") == 0 && k >= 0 && k < 3) {
                    char ok[128];
                    snprintf(ok, sizeof(ok), "{\"type\":\"probe_ok\",\"node_id\":\"c-fast\",\"n\":%lld}", (long long)k);
                    feed_str(d, ok);
                    ++fast_n;
                } else if (strcmp(nid, "c-slow") == 0 && k >= 0 && k < 3) {
                    slow_due[k] = tr_nearby_now_ms() + 60;
                }
            }
            tr_json_free(m);
        }
        int64_t now = tr_nearby_now_ms();
        for (int k = 0; k < 3; ++k) {
            if (slow_due[k] && now >= slow_due[k]) {
                slow_due[k] = 0;
                char ok[128];
                snprintf(ok, sizeof(ok), "{\"type\":\"probe_ok\",\"node_id\":\"c-slow\",\"n\":%d}", k);
                feed_str(d, ok);
                ++slow_n;
            }
        }
        tr_jv_t *st = state_json(net);
        const tr_jv_t *dir = tr_jv_get(st, "directory");
        bool done = tr_jv_i64(tr_jv_get(dir, "at"), 0) > 0;
        tr_json_free(st);
        if (done) break;
        usleep(5000);
    }
    assert(fast_n == 3 && slow_n == 3);

    /* Verify answered cache order and state JSON. */
    gd_dir_node_t caches[GD_DIR_MAX_NODES];
    size_t nc = gd_dir_caches(d, caches);
    assert(nc == 2);
    assert(strcmp(caches[0].id, "c-fast") == 0 && strcmp(caches[1].id, "c-slow") == 0);
    assert(caches[0].rtt >= 0 && caches[1].rtt >= caches[0].rtt);

    tr_jv_t *st = state_json(net);
    const tr_jv_t *dir = tr_jv_get(st, "directory");
    assert(strcmp(tr_jv_str(tr_jv_get(dir, "state"), ""), "ready") == 0);
    assert(strcmp(tr_jv_str(tr_jv_get(tr_jv_get(dir, "source"), "id"), ""), "master-1") == 0);
    assert(tr_jv_len(tr_jv_get(dir, "relays")) == 8);
    assert(tr_jv_len(tr_jv_get(dir, "caches")) == 3);
    assert(strcmp(tr_jv_str(tr_jv_get(tr_jv_at(tr_jv_get(dir, "caches"), 2), "id"), ""), "c-dead") == 0);
    assert(tr_jv_get(tr_jv_at(tr_jv_get(dir, "caches"), 2), "rtt")->type == TR_JV_NULL);
    tr_json_free(st);

    /* TURN credentials: unsolicited credentials are ignored; requested ones are stored and returned. */
    gd_turn_t turns[2];
    assert(gd_dir_turn(d, turns) == 0);
    feed_str(d, "{\"type\":\"turn\",\"node_id\":\"r-unsolicited\",\"urls\":\"turn:198.51.100.99:3478?transport=udp\",\"username\":\"1:abcd\",\"credential\":\"secret0\",\"ttl\":3600}");
    usleep(50000);
    assert(gd_dir_turn(d, turns) == 0);
    /* Provide a loopback STUN responder so one relay ranks and can be requested for TURN credentials. */
    int stun_fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    assert(stun_fd >= 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    assert(bind(stun_fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    socklen_t slen = sizeof(sa);
    assert(getsockname(stun_fd, (struct sockaddr *)&sa, &slen) == 0);
    char turn_dir[512];
    snprintf(turn_dir, sizeof(turn_dir),
             "{\"type\":\"directory\",\"source\":{\"id\":\"master-1\",\"region\":\"eu-west\"},\"masters\":[],"
             "\"relays\":[{\"node_id\":\"r-turn1\",\"endpoint\":\"127.0.0.1:%u\",\"region\":\"eu\","
             "\"capabilities\":[\"stun\",\"turn\"],\"active_allocations\":0,\"reliability\":99}],\"caches\":[]}",
             (unsigned)ntohs(sa.sin_port));
    feed_str(d, turn_dir);
    for (int64_t end = tr_nearby_now_ms() + 2000; tr_nearby_now_ms() < end;) {
        uint8_t pkt[64];
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        ssize_t r = recvfrom(stun_fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &flen);
        if (r == 20 && pkt[0] == 0x00 && pkt[1] == 0x01) {
            pkt[0] = 0x01;
            pkt[1] = 0x01;
            (void)sendto(stun_fd, pkt, 20, 0, (struct sockaddr *)&from, flen);
        }
        gd_dir_node_t rl[GD_DIR_MAX_NODES];
        if (gd_dir_relays(d, rl) >= 1) break;
        usleep(5000);
    }
    close(stun_fd);
    gd_dir_turn_want(d);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"turn\"") && strstr(buf, "\"node_id\":\"r-turn1\""));
    feed_str(d, "{\"type\":\"turn\",\"node_id\":\"r-other\",\"urls\":\"turn:198.51.100.88:3478?transport=udp\",\"username\":\"1:bad\",\"credential\":\"bad\",\"ttl\":3600}");
    usleep(30000);
    assert(gd_dir_turn(d, turns) == 0);
    feed_str(d, "{\"type\":\"turn\",\"node_id\":\"r-turn1\",\"urls\":\"turn:198.51.100.77:3478?transport=udp\",\"username\":\"9999999999:0123456789abcdef\",\"credential\":\"good-cred\",\"ttl\":3600}");
    for (int i = 0; i < 100 && gd_dir_turn(d, turns) == 0; ++i) usleep(5000);
    assert(gd_dir_turn(d, turns) == 1);
    assert(strcmp(turns[0].urls, "turn:198.51.100.77:3478?transport=udp") == 0);
    assert(strcmp(turns[0].credential, "good-cred") == 0);

    /* Source drops -> second master (master-2) is asked and signed with master-2 id. */
    feed_str(d, NULL);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"hello\""));
    const char *nonce2 = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
    snprintf(nonce_msg, sizeof(nonce_msg), "{\"type\":\"nonce\",\"master\":\"master-2\",\"nonce\":\"%s\"}", nonce2);
    feed_str(d, nonce_msg);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    prove = tr_json_parse(buf, strlen(buf));
    assert(verify_prove_sig(prove, tr_nearby_id(n), "master-2", nonce2));
    tr_json_free(prove);

    tr_nearby_stop(n);
    gd_net_free(net);
    tr_nearby_trust_close(trust);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_dir: ok");
    return 0;
}
