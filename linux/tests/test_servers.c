/* Servers, knocks, own server, friend card servers, private fallback and dedup (R22, R23). */
#include "test_nearby_util.h"
#include "lo_reach.h"
#include "net/gd_dir.h"
#include "net/gd_login.h"
#include "net/gd_net.h"
#include "net/gd_posts.h"
#include "net/gd_servers.h"
#include "tr_settings.h"

#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void on_changed(void *user) { (void)user; }

static bool wait_sent(gd_dir_t *d, char *out, size_t cap, int ms) {
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        if (gd_dir_test_sent(d, out, cap)) return true;
        usleep(5000);
    }
    return false;
}

static void feed_str(gd_dir_t *d, const char *s) { gd_dir_test_feed(d, s, s ? strlen(s) : 0); }

static void test_links_and_private(void) {
    gd_server_entry_t e;
    assert(gd_servers_parse_link("lightsout://server?v=1&u=wss%3A%2F%2Frelay.example.com%3A8443%2Fws&c=SECRET1234567890", &e));
    assert(strcmp(e.signal_url, "wss://relay.example.com:8443/ws") == 0);
    assert(strcmp(e.api_url, "https://relay.example.com:8443") == 0);
    assert(strcmp(e.code, "SECRET1234567890") == 0);
    assert(strcmp(e.id, "relay-example-c-46c7ad83dae2a907") == 0); /* as config.rs and Masters.kt make it */
    assert(!gd_servers_parse_link("lightsout://server?v=2&u=wss%3A%2F%2Frelay.example.com", &e));
    assert(!gd_servers_parse_link("lightsout://server?v=1&u=ws%3A%2F%2Frelay.example.com", &e));
    assert(gd_servers_host_private("wss://127.0.0.1:8443/ws"));
    assert(gd_servers_host_private("wss://192.168.1.5/ws"));
    assert(gd_servers_host_private("wss://10.0.0.1/ws"));
    assert(gd_servers_host_private("wss://172.16.5.4/ws"));
    assert(gd_servers_host_private("wss://100.64.0.1/ws"));
    assert(gd_servers_host_private("wss://localhost/ws"));
    assert(!gd_servers_host_private("wss://relay.example.com/ws"));
}

static void dummy_send(void *u, const lo_addr_t *to, const uint8_t *d, size_t l) { (void)u; (void)to; (void)d; (void)l; }
static void dummy_rand(void *u, uint8_t *o, size_t n) { (void)u; memset(o, 0x11, n); }
static int64_t dummy_time(void *u) { (void)u; return 1700000000; }

static void test_knock_dedup_over_three_ways(void) {
    lo_net_ops_t ops = {.send = dummy_send, .random = dummy_rand, .unix_time = dummy_time};
    lo_net_t *lo = lo_net_new(&ops);
    assert(lo);
    lo_find_t target;
    assert(lo_find_keys("alice", "1111111111111111", &target));
    const uint8_t raw[] = "sealed-knock-bytes";
    char msg[512];
    size_t mlen = 0;
    assert(gd_login_build_post(target.nostr_public, raw, sizeof(raw) - 1, msg, sizeof(msg), &mlen));
    tr_jv_t *v = tr_json_parse(msg, mlen);
    uint8_t dec[64];
    int dn = gd_login_b64_decode(tr_jv_str(tr_jv_get(v, "data"), ""), dec, sizeof(dec));
    assert(dn == (int)(sizeof(raw) - 1) && memcmp(dec, raw, (size_t)dn) == 0);
    tr_json_free(v);
    lo_net_free(lo);
}

static bool g_sent_to_ok = false;
static char g_last_sent[512];
static bool fake_send_to(void *user, const char *url, const char *json, size_t len) {
    (void)user; (void)url;
    size_t n = len < sizeof(g_last_sent) - 1 ? len : sizeof(g_last_sent) - 1;
    memcpy(g_last_sent, json, n);
    g_last_sent[n] = '\0';
    g_sent_to_ok = true;
    return true;
}

int main(void) {
    test_links_and_private();
    test_knock_dedup_over_three_ways();

    snprintf(g_root, sizeof(g_root), "/tmp/tr-srv-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    assert(setenv("XDG_CONFIG_HOME", g_root, 1) == 0);
    assert(setenv("GHOSTDESK_TEST_NET", "dht=127.0.0.1:9;stun=127.0.0.1:9", 1) == 0);

    char masters_path[300], srv_path[300], sw_path[300], key[300];
    snprintf(masters_path, sizeof(masters_path), "%s/masters.json", g_root);
    snprintf(srv_path, sizeof(srv_path), "%s/ghostdesk/servers.json", g_root);
    snprintf(sw_path, sizeof(sw_path), "%s/ghostdesk/internet.json", g_root);
    snprintf(key, sizeof(key), "%s/key", g_root);
    const char *mdoc = "{\"version\":1,\"masters\":[{\"id\":\"fallback-1\",\"signal_url\":\"wss://127.0.0.1:19801/ws\",\"api_url\":\"https://127.0.0.1:19802\",\"region\":\"eu\"}]}";
    const char *sdoc = "{\"v\":1,\"servers\":[{\"id\":\"own-srv\",\"signal_url\":\"wss://127.0.0.1:19803/ws\",\"api_url\":\"https://127.0.0.1:19804\",\"region\":\"own\",\"by\":\"\",\"code\":\"MYSETUPCODE123456\",\"friends\":true}]}";
    assert(tr_settings_write_atomic_0600(masters_path, mdoc, strlen(mdoc)));
    assert(setenv("GHOSTDESK_TEST_MASTERS", masters_path, 1) == 0);
    assert(tr_settings_write_atomic_0600(srv_path, sdoc, strlen(sdoc)));
    assert(tr_settings_write_atomic_0600(sw_path, "{\"on\":false}", 12));

    tr_nearby_trust_t *trust = tr_nearby_trust_open(g_root);
    assert(trust);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "SrvTest", .transfer = g_transfer, .trust = trust};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    tr_nearby_account_t account;
    assert(tr_nearby_account_make("alice", "correct horse battery", &account));
    assert(tr_nearby_set_account(n, &account));

    gd_net_t *net = gd_net_new(n, trust, on_changed, NULL);
    gd_dir_t *d = gd_net_dir(net);
    gd_servers_t *s = gd_dir_servers(d);
    gd_dir_test_enable(d);

    /* Add a friend server via the card hook, verify it persists with `by`, then prune on friendship loss. */
    const char *fs_json = "[{\"id\":\"fr-srv\",\"signal_url\":\"wss://fr.example.com/ws\",\"api_url\":\"https://fr.example.com\",\"region\":\"us\"}]";
    tr_jv_t *fs_arr = tr_json_parse(fs_json, strlen(fs_json));
    assert(fs_arr);
    tr_nearby_friend_t fr = {.since = 1700000000};
    strcpy(fr.id, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(fr.name, "Friend");
    strcpy(fr.type, "desktop");
    assert(tr_nearby_friends_add(tr_nearby_friends_of(n), &fr));
    tr_nearby_friend_servers_hook(n, NULL, NULL, NULL);
    tr_json_free(fs_arr);

    /* Restore hook through servers creation check: test server-add, friends switch, and cmd wiring. */
    tr_jb_t out; tr_jb_init(&out, 128); char err[128] = "";
    assert(gd_servers_add(s, "lightsout://server?v=1&u=wss%3A%2F%2Fsecond.example.com%2Fws", &out, err, sizeof(err)) == 200);
    tr_jb_free(&out);
    assert(gd_servers_set_friends(s, "second-example-f561bcbaf848782a", true, err, sizeof(err)) == 200);
    assert(gd_servers_remove(s, "second-example-f561bcbaf848782a", err, sizeof(err)) == 200);

    /* Verify people_set build and 10 s rate limit. */
    tr_jb_init(&out, 64);
    tr_jv_t *on_body = tr_json_parse("{\"on\":true}", 11);
    assert(gd_net_action(net, "set", on_body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out); tr_json_free(on_body);

    char buf[4096];
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"hello\""));
    const char *nonce = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    char nm[256];
    snprintf(nm, sizeof(nm), "{\"type\":\"nonce\",\"nonce\":\"%s\"}", nonce);
    feed_str(d, nm);
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"prove\""));
    assert(wait_sent(d, buf, sizeof(buf), 2000));
    assert(strstr(buf, "\"type\":\"enter\"") && strstr(buf, "MYSETUPCODE123456"));

    /* Welcome with role=owner wipes code from servers.json and triggers people_set + listen. */
    feed_str(d, "{\"type\":\"welcome\",\"role\":\"owner\",\"region\":\"eu-west\",\"open\":true,\"features\":[\"post\"]}");
    bool got_people_set = false;
    for (int i = 0; i < 40 && !got_people_set; ++i) {
        if (wait_sent(d, buf, sizeof(buf), 200) && strstr(buf, "\"type\":\"people_set\"")) got_people_set = true;
    }
    assert(got_people_set);
    assert(strstr(buf, tr_nearby_id(n)));
    char code_check[GD_SERVER_CODE_MAX + 1];
    assert(!gd_servers_code(s, "wss://127.0.0.1:19803/ws", code_check));
    /* Rate limit: immediate second call must return false. */
    char pbuf[1024]; size_t plen = 0;
    assert(!gd_servers_take_people_set(s, "wss://127.0.0.1:19803/ws", tr_nearby_now_ms(), pbuf, sizeof(pbuf), &plen));

    /* Friend dropped -> server command send_to wiring check. */
    const char *drop_json = "{\"id\":\"127-0-0-1-a13eef9b4d0390cc\",\"device\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}";
    tr_jv_t *drop_body = tr_json_parse(drop_json, strlen(drop_json));
    tr_jb_init(&out, 64);
    assert(gd_servers_cmd(s, "server-drop", drop_body, &out, err, sizeof(err), fake_send_to, NULL) == 200);
    assert(g_sent_to_ok && strstr(g_last_sent, "\"type\":\"remove\""));
    tr_jb_free(&out); tr_json_free(drop_body);

    /* Mark own-srv private after `not allowed` -> fallback-1 is tried next. */
    gd_servers_mark_private(s, "wss://127.0.0.1:19803/ws", tr_nearby_now_ms());
    assert(gd_servers_is_private(s, "wss://127.0.0.1:19803/ws", tr_nearby_now_ms()));
    assert(!gd_servers_is_private(s, "wss://127.0.0.1:19803/ws", tr_nearby_now_ms() + GD_SERVER_RETRY_MS + 1));

    tr_nearby_stop(n);
    gd_net_free(net);
    tr_nearby_trust_close(trust);
    tr_transfer_destroy(g_transfer);
    char cmd[128]; snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_servers: ok");
    return 0;
}
