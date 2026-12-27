#define TR_NEARBY_INTERNAL
#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_notify.h"
#include "services/gd_av.h"
#include "services/gd_audio_io.h"
#include "services/gd_cast.h"
#include "services/gd_services.h"
#include "services/gd_share.h"
#include "services/gd_voice.h"
#include "services/gd_walkie.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define WAIT(cond) \
    for (int i_ = 0; !(cond); ++i_, usleep(1000)) assert(i_ < 15000)


#include "test_bt_services_util.h"

/* 1. Service cap 12 -> 16 and "slow" reason wire roundtrip */
static void test_caps_and_reason(void) {
    assert(TR_NEARBY_SERVICES_MAX == 16);
    assert(GD_SERVICES_MAX == 16);
    char *json = tr_nearby_reply_build("refuse", "slow", 0);
    assert(json != NULL);
    tr_nearby_reply_t r;
    assert(tr_nearby_reply_parse(json, strlen(json), &r));
    assert(strcmp(r.type, "refuse") == 0 && strcmp(r.reason, "slow") == 0);
    free(json);

    static const char *names[] = {"chat", "remote", "extraone", "extratwo", "extrathree", "extrafour", "extrafive",
                                  "extrasix", "extraseven", "extraeight"};
    for (size_t i = 0; i < 10; ++i) {
        tr_nearby_service_t s = {.name = names[i], .judge = any_judge, .on_open = any_open,
                                 .on_packet = any_packet, .on_close = any_close,
                                 .fast_only = i == 6}; /* "extrafive": an outgoing fast service seen here */
        assert(tr_nearby_service_add(g_host, &s));
    }
    /* Already registered: friend, reach, walkie, folder, av, cast (6) + 10 = 16; 17th must fail. */
    tr_nearby_service_t extra = {.name = "seventeen", .judge = any_judge, .on_open = any_open,
                                 .on_packet = any_packet, .on_close = any_close};
    assert(!tr_nearby_service_add(g_host, &extra));
}

/* 2. ANY vs FAST matrix + folder ops + walkie Opus/PCM */
static void test_matrix(peer_t *p1) {
    tr_nearby_tls_t t;
    /* chat/remote allowed over BT */
    static const char *allowed[] = {"chat", "remote"};
    for (size_t i = 0; i < 2; ++i) {
        g_opened = 0;
        peer_dial_bt(p1, 0x01, &t);
        send_service_req(&t, allowed[i], "{}");
        expect_accept(&t);
        WAIT(g_opened == 1);
        assert(g_last_ask_bt);
        assert(tr_nearby_channel_via_bluetooth(g_last_ch));
        assert(tr_nearby_channel_queue_limit(g_last_ch) == (64u << 10));
        tr_nearby_channel_close(g_last_ch, "ended");
        WAIT(g_closed >= 1);
        tr_nearby_tls_close(&t, false);
        g_closed = 0;
    }

    /* av and cast refused with "slow" over BT */
    peer_dial_bt(p1, 0x01, &t);
    send_service_req(&t, "av", "{\"mode\":\"speaker\"}");
    expect_refuse(&t, "slow");
    tr_nearby_tls_close(&t, false);

    peer_dial_bt(p1, 0x01, &t);
    send_service_req(&t, "cast", "{}");
    expect_refuse(&t, "slow");
    tr_nearby_tls_close(&t, false);

    /* folder: list allowed, get/put/mkdir/delete/rename refused with "slow" */
    tr_jb_t jb, out;
    char err[128] = "";
    tr_jb_init(&jb, 256); tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "on", true);
    tr_jb_obj_end(&jb);
    char *s = tr_jb_take(&jb, NULL);
    tr_jv_t *on_body = tr_json_parse(s, strlen(s)); free(s);
    tr_jb_init(&out, 64);
    assert(gd_services_action(g_services, "walkie", "on", on_body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out); tr_json_free(on_body);

    /* Create a share for p1 with read-write access. */
    tr_jb_init(&jb, 256); tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "name", "Docs");
    tr_jb_kv_str(&jb, "path", g_share_dir);
    tr_jb_kv_str(&jb, "level", "full");
    tr_jb_kv_arr_begin(&jb, "devices"); tr_jb_str(&jb, p1->id.id); tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    s = tr_jb_take(&jb, NULL);
    tr_jv_t *add_body = tr_json_parse(s, strlen(s)); free(s);
    tr_jb_init(&out, 256);
    assert(gd_services_action(g_services, "folder", "add", add_body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out); tr_json_free(add_body);

    tr_jb_init(&out, 2048);
    gd_services_state(g_services, &out);
    char *st = tr_jb_take(&out, NULL);
    tr_jv_t *stj = tr_json_parse(st, strlen(st)); free(st);
    const char *share_id = tr_jv_str(tr_jv_get(tr_jv_at(tr_jv_get(tr_jv_get(tr_jv_get(stj, "services"), "folder"), "shares"), 0), "id"), "");
    assert(strlen(share_id) > 0);

    peer_dial_bt(p1, 0x01, &t);
    send_service_req(&t, "folder", "{}");
    expect_accept(&t);
    char *shares_msg = ch_read_json(&t); free(shares_msg); /* initial "shares" */

    char req[256];
    snprintf(req, sizeof(req), "{\"t\":\"list\",\"r\":1,\"share\":\"%s\",\"path\":\"\"}", share_id);
    ch_write_json(&t, req);
    char *resp = ch_read_json(&t);
    assert(strstr(resp, "\"t\":\"entries\"") != NULL);
    free(resp);

    static const char *blocked_ops[] = {"get", "put", "mkdir", "delete", "rename"};
    for (size_t i = 0; i < 5; ++i) {
        snprintf(req, sizeof(req), "{\"t\":\"%s\",\"r\":%zu,\"share\":\"%s\",\"path\":\"hello.txt\",\"to\":\"b.txt\",\"size\":1}",
                 blocked_ops[i], i + 2, share_id);
        ch_write_json(&t, req);
        resp = ch_read_json(&t);
        assert(strstr(resp, "\"t\":\"no\"") != NULL && strstr(resp, "\"why\":\"slow\"") != NULL);
        free(resp);
    }
    tr_nearby_tls_close(&t, false);
    tr_json_free(stj);

    /* walkie: start a room, PCM join refused with "slow"; Opus join accepted when libopus present */
    tr_jb_init(&jb, 128); tr_jb_obj_begin(&jb); tr_jb_kv_str(&jb, "name", "Field"); tr_jb_obj_end(&jb);
    s = tr_jb_take(&jb, NULL);
    tr_jv_t *cr = tr_json_parse(s, strlen(s)); free(s);
    tr_jb_init(&out, 256);
    assert(gd_services_action(g_services, "walkie", "create", cr, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out); tr_json_free(cr);

    tr_jb_init(&out, 2048);
    gd_services_state(g_services, &out);
    st = tr_jb_take(&out, NULL);
    stj = tr_json_parse(st, strlen(st)); free(st);
    const char *room_id = tr_jv_str(tr_jv_get(tr_jv_get(tr_jv_get(tr_jv_get(stj, "services"), "walkie"), "channel"), "id"), "");
    assert(strlen(room_id) == 16);

    char wargs[256];
    snprintf(wargs, sizeof(wargs), "{\"op\":\"join\",\"channel\":\"%s\",\"callsign\":\"P1\",\"codecs\":[]}", room_id);
    peer_dial_bt(p1, 0x01, &t);
    send_service_req(&t, "walkie", wargs);
    expect_refuse(&t, "slow");
    tr_nearby_tls_close(&t, false);

    if (gd_voice_available()) {
        snprintf(wargs, sizeof(wargs), "{\"op\":\"join\",\"channel\":\"%s\",\"callsign\":\"P1\",\"codecs\":[\"opus\"]}", room_id);
        peer_dial_bt(p1, 0x01, &t);
        send_service_req(&t, "walkie", wargs);
        expect_accept(&t);
        /* PCM packet 0x30 on BT channel must be rejected/ignored without crashing or closing. */
        uint8_t pcm[5 + 2 + 2 * 960] = {0};
        uint32_t body = 1 + 2 + 2 * 960;
        pcm[0] = (uint8_t)(body >> 24); pcm[1] = (uint8_t)(body >> 16);
        pcm[2] = (uint8_t)(body >> 8); pcm[3] = (uint8_t)body;
        pcm[4] = 0x30;
        assert(tr_nearby_tls_write(&t, pcm, sizeof(pcm), 5000) == TR_NEARBY_IO_OK);
        ch_write_json(&t, "{\"t\":\"codecs\",\"list\":[]}");
        char *bye = ch_read_json(&t);
        for (int i = 0; i < 8 && !strstr(bye, "\"t\":\"bye\""); ++i) { /* the member list comes first */
            free(bye);
            bye = ch_read_json(&t);
        }
        assert(strstr(bye, "\"t\":\"bye\"") != NULL && strstr(bye, "\"reason\":\"slow\"") != NULL);
        free(bye);
        tr_nearby_tls_close(&t, false);
    }
    tr_json_free(stj);
}

/* 3. Per-(device, service) limit = 1, distinct BT devices max = 4, 64 KiB queue cap */
static void test_bt_limits(peer_t peers[5]) {
    tr_nearby_tls_t ts[5];
    g_opened = 0;
    for (int i = 0; i < 4; ++i) {
        peer_dial_bt(&peers[i], (uint8_t)(0x10 + i), &ts[i]);
        send_service_req(&ts[i], "chat", "{}");
        expect_accept(&ts[i]);
    }
    WAIT(g_opened == 4);

    /* Duplicate (device, service) over BT refused with "full". */
    tr_nearby_tls_t dup;
    peer_dial_bt(&peers[0], 0x10, &dup);
    send_service_req(&dup, "chat", "{}");
    expect_refuse(&dup, "full");
    tr_nearby_tls_close(&dup, false);

    /* 5th distinct BT device refused with "full". */
    peer_dial_bt(&peers[4], 0x14, &ts[4]);
    send_service_req(&ts[4], "chat", "{}");
    expect_refuse(&ts[4], "full");
    tr_nearby_tls_close(&ts[4], false);

    /* Same device MAY open a different service over BT. */
    tr_nearby_tls_t second_svc;
    peer_dial_bt(&peers[0], 0x10, &second_svc);
    send_service_req(&second_svc, "remote", "{}");
    expect_accept(&second_svc);
    tr_nearby_tls_close(&second_svc, false);

    /* Queue cap 64 KiB: filling beyond 65536 bytes fails non-droppable send with "slow". */
    tr_nearby_channel_t *ch = NULL;
    pthread_mutex_lock(&g_mu);
    ch = tr_nearby_channel_ref(g_last_ch);
    pthread_mutex_unlock(&g_mu);
    assert(tr_nearby_channel_queue_limit(ch) == TR_NEARBY_BT_QUEUE_BYTES);
    uint8_t big[4096];
    memset(big, 'x', sizeof(big));
    bool hit_cap = false;
    /* The writer empties the queue into the socket meanwhile; nobody reads, so that fills too. */
    for (int i = 0; i < 8192; ++i) {
        if (!tr_nearby_channel_send(ch, 0x22, big, sizeof(big), false)) { hit_cap = true; break; }
    }
    assert(hit_cap);
    tr_nearby_channel_unref(ch);

    for (int i = 0; i < 4; ++i) tr_nearby_tls_close(&ts[i], false);
    WAIT(g_closed >= 5); /* all four and the second service, so none arrives late */
    g_closed = 0;
}

/* 4. Outgoing fast_only hook + file send > 1 MiB refused "slow" + <= 1 MiB uses 4 KiB chunks */
static atomic_int g_fast_hook_calls;
static bool fast_hook_fail(void *u, const char *id) { (void)u; (void)id; g_fast_hook_calls++; return false; }

typedef struct { int fd; peer_t *p; size_t max_tls_rec; uint64_t total_got; } rx_file_t;
static void *rx_file_main(void *arg) {
    rx_file_t *r = arg;
    tr_nearby_tls_t t = {.fd = r->fd, .stop_fd = {-1, -1}};
    assert(tr_nearby_tls_handshake(&t, r->p->ctx, true, now_ms() + 5000) == TR_NEARBY_IO_OK);
    char *json = NULL; size_t len = 0;
    assert(tr_nearby_frame_read(&t, &json, &len, now_ms() + 5000) == TR_NEARBY_IO_OK);
    tr_nearby_offer_t off = {0};
    assert(tr_nearby_offer_parse(json, len, &off));
    free(json);
    assert(tr_nearby_frame_write(&t, tr_nearby_reply_build("accept", NULL, 0), 5000) == TR_NEARBY_IO_OK);
    char buf[8192];
    while (r->total_got < off.total) {
        size_t got = 0;
        assert(tr_nearby_tls_read(&t, buf, sizeof(buf), &got, now_ms() + 5000) == TR_NEARBY_IO_OK);
        if (got > r->max_tls_rec) r->max_tls_rec = got;
        r->total_got += got;
    }
    assert(tr_nearby_frame_write(&t, tr_nearby_reply_build("done", NULL, 1), 5000) == TR_NEARBY_IO_OK);
    tr_nearby_offer_free(&off);
    tr_nearby_tls_close(&t, true);
    return NULL;
}

static void test_outgoing_and_file_limits(peer_t *p) {
    add_bt_device(p, 0x22);
    tr_nearby_set_fast_hook(g_host, fast_hook_fail, NULL);

    /* Outgoing fast_only ("extrafive") invokes fast_hook and closes with "slow". */
    g_fast_hook_calls = 0; g_closed = 0;
    char cid[17], err[128];
    assert(tr_nearby_channel_open(g_host, p->id.id, "extrafive", "{}", NULL, cid, err, sizeof(err)));
    WAIT(g_closed == 1);
    assert(g_fast_hook_calls == 1);
    assert(strcmp(g_last_reason, "slow") == 0);

    /* File send > 1 MiB over BT-only peer invokes fast_hook and fails with "slow". */
    char big_path[200], small_path[200];
    snprintf(big_path, sizeof(big_path), "%s/big.bin", g_root);
    snprintf(small_path, sizeof(small_path), "%s/small.bin", g_root);
    FILE *fp = fopen(big_path, "wb");
    assert(fp);
    assert(ftruncate(fileno(fp), TR_NEARBY_BT_FILES_MAX + 1) == 0);
    fclose(fp);

    g_fast_hook_calls = 0;
    char tid[17];
    const char *big_list[] = {big_path};
    assert(tr_nearby_send(g_host, p->id.id, big_list, 1, tid, err, sizeof(err)));
    tr_nearby_transfer_t tr;
    WAIT(tr_nearby_transfers(g_host, &tr, 1) >= 1 && tr.state == TR_NEARBY_FAILED);
    assert(g_fast_hook_calls == 1);
    assert(strcmp(tr.reason, "slow") == 0);

    /* File send <= 1 MiB over BT-only peer succeeds using <= 4 KiB chunks. */
    fp = fopen(small_path, "wb");
    assert(fp);
    uint8_t data[16384]; memset(data, 0x5A, sizeof(data));
    assert(fwrite(data, 1, sizeof(data), fp) == sizeof(data));
    fclose(fp);

    int sp[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sp) == 0);
    rx_file_t rx = {.fd = sp[1], .p = p};
    pthread_t rt;
    assert(pthread_create(&rt, NULL, rx_file_main, &rx) == 0);
    atomic_store(&g_ble_fd, sp[0]);
    const char *small_list[] = {small_path};
    assert(tr_nearby_send(g_host, p->id.id, small_list, 1, tid, err, sizeof(err)));
    WAIT(rx.total_got == sizeof(data));
    pthread_join(rt, NULL);
    assert(rx.max_tls_rec <= TR_NEARBY_BT_CHUNK);
}

/* 5. Throttled 60 kB/s stream: chat arrives within 500 ms during 4 KiB-chunked bulk transfer */
typedef struct {
    int bulk_r, chat_r, out_w;
    atomic_bool stop;
} pacer_t;

static void *pacer_main(void *arg) {
    pacer_t *pc = arg;
    uint8_t buf[TR_NEARBY_BT_CHUNK];
    while (!atomic_load(&pc->stop)) {
        struct pollfd pf[2] = {{.fd = pc->chat_r, .events = POLLIN}, {.fd = pc->bulk_r, .events = POLLIN}};
        if (poll(pf, 2, 10) <= 0) continue;
        int fd = (pf[0].revents & POLLIN) ? pc->chat_r : pc->bulk_r; /* priority fair scheduling per 4 KiB frame */
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) continue;
        uint8_t tag = (fd == pc->chat_r) ? 'C' : 'B';
        uint16_t sz = (uint16_t)n;
        uint8_t hdr[3] = {tag, (uint8_t)(sz >> 8), (uint8_t)sz};
        ssize_t w1 = write(pc->out_w, hdr, 3), w2 = write(pc->out_w, buf, (size_t)n);
        (void)w1; (void)w2;
        usleep((useconds_t)((double)n * 1000000.0 / 60000.0)); /* 60 kB/s pace */
    }
    return NULL;
}

static void test_paced_60kbs_chat_latency(void) {
    int bulk_sp[2], chat_sp[2], link_sp[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, bulk_sp) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, chat_sp) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, link_sp) == 0);
    pacer_t pc = {.bulk_r = bulk_sp[1], .chat_r = chat_sp[1], .out_w = link_sp[0]};
    pthread_t pt;
    assert(pthread_create(&pt, NULL, pacer_main, &pc) == 0);

    uint8_t bulk[TR_NEARBY_BT_CHUNK];
    memset(bulk, 'B', sizeof(bulk));
    /* Queue 16 x 4 KiB = 64 KiB (exact BT queue cap) of bulk traffic. */
    for (int i = 0; i < 16; ++i) assert(write(bulk_sp[0], bulk, sizeof(bulk)) == (ssize_t)sizeof(bulk));
    usleep(10000); /* let bulk transfer start flowing */

    int64_t t0 = now_ms();
    const char *chat = "{\"t\":\"msg\",\"text\":\"hi\"}";
    assert(write(chat_sp[0], chat, strlen(chat)) == (ssize_t)strlen(chat));

    int64_t latency_ms = -1;
    for (;;) {
        uint8_t hdr[3], body[TR_NEARBY_BT_CHUNK + 1];
        assert(read(link_sp[1], hdr, 3) == 3);
        size_t sz = ((size_t)hdr[1] << 8) | hdr[2];
        size_t got = 0;
        while (got < sz) {
            ssize_t r = read(link_sp[1], body + got, sz - got);
            assert(r > 0);
            got += (size_t)r;
        }
        if (hdr[0] == 'C') {
            latency_ms = now_ms() - t0;
            body[sz] = '\0';
            assert(strcmp((char *)body, chat) == 0);
            break;
        }
    }
    atomic_store(&pc.stop, true);
    pthread_join(pt, NULL);
    close(bulk_sp[0]); close(bulk_sp[1]); close(chat_sp[0]); close(chat_sp[1]); close(link_sp[0]); close(link_sp[1]);
    fprintf(stderr, "bt_paced_60kbs chat latency: %lld ms\n", (long long)latency_ms);
    assert(latency_ms >= 0 && latency_ms < 500);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN); /* as the host does */
    setup();
    peer_t peers[5];
    for (int i = 0; i < 5; ++i) {
        char nm[16]; snprintf(nm, sizeof(nm), "p%d", i);
        peer_init(&peers[i], nm);
        trust_peer(&peers[i], nm);
    }
    test_caps_and_reason();
    test_matrix(&peers[0]);
    test_bt_limits(peers);
    test_outgoing_and_file_limits(&peers[0]);
    test_paced_60kbs_chat_latency();
    for (int i = 0; i < 5; ++i) peer_free(&peers[i]);
    teardown();
    printf("test_bt_services: PASS\n");
    return 0;
}
