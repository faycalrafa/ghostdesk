/* Master-relayed sealed job tests (R19): 100 KB give in 4 parts with SHA-256 check, 3 nodes excluding
 * own id, wrong part number, job longer than declared size, switch off mid-give, and valid take. */

#include "test_nearby_util.h"

#include "net/gd_dir_jobs.h"
#include "net/gd_dir_check.h"
#include "tr_settings.h"

#include <openssl/evp.h>
#include <openssl/sha.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static atomic_int g_kept_hits;
static atomic_int g_mail_hits;
static atomic_int g_done_hits;
static size_t g_mail_len;
static uint8_t g_mail_sha[32];
static bool g_mail_ok = true;

static void on_changed(void *user) { (void)user; }

static void on_kept(void *user, const char *job) {
    (void)user;
    (void)job;
    atomic_fetch_add(&g_kept_hits, 1);
}

static bool on_mail(void *user, const char *job, const uint8_t *data, size_t len,
                    char (*writers)[TR_NEARBY_ID_LEN + 1], size_t *count, tr_jb_t *done) {
    (void)user;
    (void)writers;
    (void)count;
    atomic_fetch_add(&g_mail_hits, 1);
    if (!g_mail_ok) return false;
    g_mail_len = len;
    SHA256(data, len, g_mail_sha);
    tr_jb_obj_begin(done);
    tr_jb_kv_str(done, "job", job);
    tr_jb_kv_str(done, "by", "0123456789abcdef0123456789abcdef");
    tr_jb_kv_str(done, "key", "k");
    tr_jb_kv_int(done, "at", 1);
    tr_jb_kv_str(done, "sig", "s");
    tr_jb_obj_end(done);
    return true;
}

static void on_done(void *user, const tr_jv_t *done) {
    (void)user;
    (void)done;
    atomic_fetch_add(&g_done_hits, 1);
}

static bool wait_sent(gd_dir_t *d, char *out, size_t cap, int ms) {
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        if (gd_dir_test_sent(d, out, cap)) return true;
        usleep(2000);
    }
    return false;
}

static void feed_str(gd_dir_t *d, const char *s) { gd_dir_test_feed(d, s, s ? strlen(s) : 0); }

static size_t b64_dec(const char *in, uint8_t *out, size_t cap) {
    size_t slen = strlen(in);
    size_t pad = (slen >= 1 && in[slen - 1] == '=') + (slen >= 2 && in[slen - 2] == '=');
    uint8_t *tmp = malloc(slen + 4);
    assert(tmp);
    int got = EVP_DecodeBlock(tmp, (const unsigned char *)in, (int)slen);
    assert(got >= 0 && (size_t)got >= pad && (size_t)got - pad <= cap);
    size_t n = (size_t)got - pad;
    memcpy(out, tmp, n);
    free(tmp);
    return n;
}

static void set_net_on(gd_net_t *net, bool on) {
    tr_jv_t *body = tr_json_parse(on ? "{\"on\":true}" : "{\"on\":false}", on ? 11 : 12);
    tr_jb_t out;
    tr_jb_init(&out, 64);
    char err[128] = "";
    assert(gd_net_action(net, "set", body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out);
    tr_json_free(body);
}

static void bring_ready_with_caches(gd_dir_t *d, const char *own_id) {
    char *buf = malloc(65536);
    assert(buf);
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"hello\""));
    feed_str(d, "{\"type\":\"nonce\",\"master\":\"m1\",\"nonce\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}");
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"prove\""));
    feed_str(d, "{\"type\":\"welcome\",\"master\":\"m1\",\"region\":\"eu\",\"open\":true}");
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"directory\""));

    char dir_msg[2048];
    snprintf(dir_msg, sizeof(dir_msg),
             "{\"type\":\"directory\",\"source\":{\"id\":\"m1\",\"region\":\"eu\"},\"masters\":[],\"relays\":[],"
             "\"caches\":["
             "{\"node_id\":\"%s\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"c1\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"c2\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"c3\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":99},"
             "{\"node_id\":\"c4\",\"endpoint\":\"\",\"region\":\"eu\",\"capabilities\":[\"cache_node\"],\"active_allocations\":0,\"reliability\":99}"
             "]}",
             own_id);
    feed_str(d, dir_msg);
    for (int64_t end = tr_nearby_now_ms() + 3000; tr_nearby_now_ms() < end;) {
        while (gd_dir_test_sent(d, buf, 65536)) {
            tr_jv_t *m = tr_json_parse(buf, strlen(buf));
            if (strcmp(tr_jv_str(tr_jv_get(m, "type"), ""), "probe") == 0) {
                char ok[128];
                snprintf(ok, sizeof(ok), "{\"type\":\"probe_ok\",\"node_id\":\"%s\",\"n\":%lld}",
                         tr_jv_str(tr_jv_get(m, "node_id"), ""), (long long)tr_jv_i64(tr_jv_get(m, "n"), 0));
                feed_str(d, ok);
            }
            tr_json_free(m);
        }
        gd_dir_node_t caches[GD_DIR_MAX_NODES];
        if (gd_dir_caches(d, caches) == 4) break;
        usleep(5000);
    }
    gd_dir_node_t caches[GD_DIR_MAX_NODES];
    assert(gd_dir_caches(d, caches) == 4);
    free(buf);
}

static double g_mbit;
static void *run_speed(void *arg) {
    assert(gd_dir_check_speed(arg, &g_mbit) == 0);
    return NULL;
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/tr-dir-jobs-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    assert(setenv("XDG_CONFIG_HOME", g_root, 1) == 0);
    assert(setenv("GHOSTDESK_TEST_NET", "dht=127.0.0.1:9;stun=127.0.0.1:9", 1) == 0);

    char masters_path[300];
    snprintf(masters_path, sizeof(masters_path), "%s/masters.json", g_root);
    static const char mdoc[] =
        "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":["
        "{\"id\":\"m1\",\"signal_url\":\"wss://127.0.0.1:19981/ws\",\"api_url\":\"https://127.0.0.1:19982\",\"region\":\"eu\"}"
        "]}";
    assert(tr_settings_write_atomic_0600(masters_path, mdoc, strlen(mdoc)));
    assert(setenv("GHOSTDESK_TEST_MASTERS", masters_path, 1) == 0);
    char sw_path[300];
    snprintf(sw_path, sizeof(sw_path), "%s/ghostdesk/internet.json", g_root);
    assert(tr_settings_write_atomic_0600(sw_path, "{\"on\":false}", 12));

    tr_nearby_trust_t *trust = tr_nearby_trust_open(g_root);
    char key[300];
    snprintf(key, sizeof(key), "%s/key", g_root);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "DirJobs", .transfer = g_transfer,
                                    .trust = trust};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    tr_nearby_account_t account;
    assert(tr_nearby_account_make("alice", "correct horse battery", &account));
    assert(tr_nearby_set_account(n, &account));

    gd_net_t *net = gd_net_new(n, trust, on_changed, NULL);
    gd_dir_t *d = gd_net_dir(net);
    gd_dir_jobs_hooks(d, on_mail, on_kept, on_done, NULL);
    gd_dir_test_enable(d);

    const char job1[] = "1111111111111111111111111111111111111111111111111111111111111111";
    const char job2[] = "2222222222222222222222222222222222222222222222222222222222222222";
    const char job3[] = "3333333333333333333333333333333333333333333333333333333333333333";
    const char job4[] = "4444444444444444444444444444444444444444444444444444444444444444";
    const char job5[] = "5555555555555555555555555555555555555555555555555555555555555555";
    const char to[1][TR_NEARBY_ID_LEN + 1] = {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    uint8_t *payload = malloc(100000);
    assert(payload);
    for (size_t i = 0; i < 100000; ++i) payload[i] = (uint8_t)((i * 37 + 13) & 0xff);
    uint8_t want_sha[32];
    SHA256(payload, 100000, want_sha);

    /* Without caching nodes, give returns false. */
    assert(!gd_dir_give(d, job1, to, 1, 999999, payload, 100000));

    set_net_on(net, true);
    bring_ready_with_caches(d, tr_nearby_id(n));

    /* Case 1: give 100 000 bytes -> 3 nodes (never own id), 4 parts, SHA-256 matches. */
    char *buf = malloc(65536);
    assert(buf);
    while (gd_dir_test_sent(d, buf, 65536)) {}
    assert(gd_dir_give(d, job1, to, 1, 999999, payload, 100000));
    assert(wait_sent(d, buf, 65536, 2000));
    tr_jv_t *put = tr_json_parse(buf, strlen(buf));
    assert(strcmp(tr_jv_str(tr_jv_get(put, "type"), ""), "job_put") == 0);
    assert(tr_jv_i64(tr_jv_get(put, "size"), 0) == 100000);
    const tr_jv_t *nodes = tr_jv_get(put, "nodes");
    assert(tr_jv_len(nodes) == 3);
    for (size_t i = 0; i < 3; ++i) assert(strcmp(tr_jv_str(tr_jv_at(nodes, i), ""), tr_nearby_id(n)) != 0);
    tr_json_free(put);

    char go[128];
    snprintf(go, sizeof(go), "{\"type\":\"job_go\",\"job\":\"%s\"}", job1);
    feed_str(d, go);
    uint8_t *got = malloc(100000);
    size_t got_len = 0, parts = 0;
    for (;;) {
        assert(wait_sent(d, buf, 65536, 2000));
        tr_jv_t *m = tr_json_parse(buf, strlen(buf));
        const char *type = tr_jv_str(tr_jv_get(m, "type"), "");
        if (strcmp(type, "job_end") == 0) {
            tr_json_free(m);
            break;
        }
        assert(strcmp(type, "job_part") == 0 && (size_t)tr_jv_i64(tr_jv_get(m, "n"), -1) == parts);
        got_len += b64_dec(tr_jv_str(tr_jv_get(m, "data"), ""), got + got_len, 100000 - got_len);
        ++parts;
        tr_json_free(m);
    }
    assert(parts == 4 && got_len == 100000);
    uint8_t got_sha[32];
    SHA256(got, got_len, got_sha);
    assert(memcmp(got_sha, want_sha, 32) == 0);
    char kept[128];
    snprintf(kept, sizeof(kept), "{\"type\":\"job_kept\",\"job\":\"%s\",\"node_id\":\"c1\"}", job1);
    feed_str(d, kept);
    for (int i = 0; i < 100 && atomic_load(&g_kept_hits) == 0; ++i) usleep(5000);
    assert(atomic_load(&g_kept_hits) == 1);

    /* Case 2: take with wrong n -> aborted, no mail call, no job_done. */
    char msg[1024];
    snprintf(msg, sizeof(msg), "{\"type\":\"jobs\",\"list\":[{\"job\":\"%s\",\"size\":5}]}", job2);
    feed_str(d, msg);
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"job_get\"") && strstr(buf, job2));
    snprintf(msg, sizeof(msg), "{\"type\":\"job_data\",\"job\":\"%s\",\"n\":1,\"data\":\"YWJjZA==\",\"last\":true}", job2);
    feed_str(d, msg);
    usleep(50000);
    assert(atomic_load(&g_mail_hits) == 0 && !gd_dir_test_sent(d, buf, 65536));

    /* Case 3: take longer than declared size -> aborted, no mail call, no job_done. */
    snprintf(msg, sizeof(msg), "{\"type\":\"jobs\",\"list\":[{\"job\":\"%s\",\"size\":3}]}", job3);
    feed_str(d, msg);
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"job_get\"") && strstr(buf, job3));
    snprintf(msg, sizeof(msg), "{\"type\":\"job_data\",\"job\":\"%s\",\"n\":0,\"data\":\"YWJjZGU=\",\"last\":true}", job3);
    feed_str(d, msg);
    usleep(50000);
    assert(atomic_load(&g_mail_hits) == 0 && !gd_dir_test_sent(d, buf, 65536));

    /* Case 4: valid take -> calls mail hook, sends job_done. */
    snprintf(msg, sizeof(msg), "{\"type\":\"jobs\",\"list\":[{\"job\":\"%s\",\"size\":4}]}", job4);
    feed_str(d, msg);
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"job_get\"") && strstr(buf, job4));
    snprintf(msg, sizeof(msg), "{\"type\":\"job_data\",\"job\":\"%s\",\"n\":0,\"data\":\"YWJjZA==\",\"last\":true}", job4);
    feed_str(d, msg);
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"job_done\"") && strstr(buf, job4));
    assert(atomic_load(&g_mail_hits) == 1 && g_mail_len == 4);

    /* A second speed test within 10 min gives the first result: the master would refuse it. */
    pthread_t speed;
    assert(pthread_create(&speed, NULL, run_speed, d) == 0);
    assert(wait_sent(d, buf, 65536, 2000));
    tr_jv_t *ask = tr_json_parse(buf, strlen(buf));
    assert(strcmp(tr_jv_str(tr_jv_get(ask, "type"), ""), "speed") == 0);
    snprintf(msg, sizeof(msg), "{\"type\":\"speed_go\",\"id\":\"%s\"}", tr_jv_str(tr_jv_get(ask, "id"), ""));
    feed_str(d, msg);
    for (int i = 0; i < 32; ++i) assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"speed_part\""));
    snprintf(msg, sizeof(msg), "{\"type\":\"speed\",\"id\":\"%s\",\"ms\":100}", tr_jv_str(tr_jv_get(ask, "id"), ""));
    feed_str(d, msg);
    tr_json_free(ask);
    assert(pthread_join(speed, NULL) == 0 && g_mbit > 83.0 && g_mbit < 84.0);
    double again = 0;
    assert(gd_dir_check_speed(d, &again) == 0 && again == g_mbit);
    assert(!gd_dir_test_sent(d, buf, 65536));

    /* Case 5: switch goes off in the middle of a give -> no parts or job_end sent. */
    assert(gd_dir_give(d, job5, to, 1, 999999, payload, 100000));
    assert(wait_sent(d, buf, 65536, 2000) && strstr(buf, "\"type\":\"job_put\"") && strstr(buf, job5));
    set_net_on(net, false);
    usleep(50000);
    snprintf(go, sizeof(go), "{\"type\":\"job_go\",\"job\":\"%s\"}", job5);
    feed_str(d, go);
    usleep(50000);
    assert(!gd_dir_test_sent(d, buf, 65536));

    free(got);
    free(payload);
    free(buf);
    tr_nearby_stop(n);
    gd_net_free(net);
    tr_nearby_trust_close(trust);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_dir_jobs: ok");
    return 0;
}
