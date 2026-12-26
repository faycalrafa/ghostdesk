#pragma once

/* Fixture of test_bt_services.c, which includes it once, after the headers it needs. */

/* ---- audio stubs (no PipeWire device opened) ---- */
struct gd_audio { int dummy; };
gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg) { (void)cfg; return calloc(1, sizeof(gd_audio_t)); }
void gd_audio_write(gd_audio_t *a, const int16_t *s, size_t f) { (void)a; (void)s; (void)f; }
int gd_audio_level(const gd_audio_t *a) { (void)a; return 0; }
void gd_audio_close(gd_audio_t *a) { free(a); }

/* ---- BLE connect wrapper for outgoing BT tests ---- */
static atomic_int g_ble_fd = -1;
static atomic_int g_ble_calls = 0;

tr_nearby_io_t __wrap_tr_ble_connect(tr_nearby_tls_t *out, const tr_nearby_bt_addr_t *bt, int64_t deadline) {
    (void)bt; (void)deadline;
    g_ble_calls++;
    int fd = atomic_exchange(&g_ble_fd, -1);
    if (fd < 0) {
        out->fd = -1;
        out->ssl = NULL;
        out->broken = false;
        return TR_NEARBY_IO_LOST;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    out->fd = fd;
    out->ssl = NULL;
    out->broken = false;
    return TR_NEARBY_IO_OK;
}

/* ---- shared fixture state ---- */
static char g_root[96], g_home[128], g_down[160], g_share_dir[160];
static tr_transfer_t *g_transfer;
static tr_nearby_t *g_host;
static tr_nearby_trust_t *g_trust;
static gd_services_t *g_services;

static atomic_int g_opened, g_closed, g_packets;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_last_reason[16], g_last_json[256];
static bool g_last_ask_bt;
static tr_nearby_channel_t *g_last_ch;

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static tr_nearby_verdict_t any_judge(void *u, const tr_nearby_service_ask_t *ask, const char **why, char **ans) {
    (void)u; (void)why; (void)ans;
    pthread_mutex_lock(&g_mu);
    g_last_ask_bt = ask->via_bluetooth;
    pthread_mutex_unlock(&g_mu);
    return TR_NEARBY_LET_IN;
}

static void any_open(void *u, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *ans) {
    (void)u; (void)ans;
    pthread_mutex_lock(&g_mu);
    g_last_ask_bt = ask->via_bluetooth;
    tr_nearby_channel_unref(g_last_ch);
    g_last_ch = tr_nearby_channel_ref(c);
    g_opened++;
    pthread_mutex_unlock(&g_mu);
}

static void any_packet(void *u, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)u; (void)c;
    pthread_mutex_lock(&g_mu);
    if (kind == TR_NEARBY_PACKET_JSON && len < sizeof(g_last_json)) {
        memcpy(g_last_json, data, len);
        g_last_json[len] = '\0';
    }
    g_packets++;
    pthread_mutex_unlock(&g_mu);
}

static void any_close(void *u, tr_nearby_channel_t *c, const char *reason) {
    (void)u; (void)c;
    pthread_mutex_lock(&g_mu);
    snprintf(g_last_reason, sizeof(g_last_reason), "%s", reason);
    g_closed++;
    pthread_mutex_unlock(&g_mu);
}

typedef struct {
    tr_nearby_identity_t id;
    SSL_CTX *ctx;
} peer_t;

static void peer_init(peer_t *p, const char *dir_name) {
    char pdir[192];
    snprintf(pdir, sizeof(pdir), "%s/%s", g_root, dir_name);
    mkdir(pdir, 0700);
    char path[200];
    snprintf(path, sizeof(path), "%s/key", pdir);
    assert(tr_nearby_identity_load(path, &p->id));
    p->ctx = tr_nearby_tls_context(&p->id);
    assert(p->ctx != NULL);
}

static void peer_free(peer_t *p) {
    SSL_CTX_free(p->ctx);
    EVP_PKEY_free(p->id.key);
}

/* Starts an incoming connection over a socketpair tagged with a BT key. */
static void peer_dial_bt(peer_t *p, uint8_t last_byte, tr_nearby_tls_t *client_t) {
    int sp[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sp) == 0);
    uint8_t bd[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, last_byte};
    uint32_t key = tr_nearby_bt_key(bd);
    assert(tr_nearby_accept_conn(g_host, sp[1], key));
    *client_t = (tr_nearby_tls_t){.fd = sp[0], .stop_fd = {-1, -1}};
    assert(tr_nearby_tls_handshake(client_t, p->ctx, false, now_ms() + 5000) == TR_NEARBY_IO_OK);
}

static void send_service_req(tr_nearby_tls_t *t, const char *service, const char *args_json) {
    char msg[512];
    snprintf(msg, sizeof(msg),
             "{\"v\":1,\"type\":\"service\",\"service\":\"%s\",\"name\":\"Peer\",\"device\":\"phone\",\"args\":%s}",
             service, args_json ? args_json : "{}");
    assert(tr_nearby_frame_write(t, strdup(msg), 5000) == TR_NEARBY_IO_OK);
}

static void expect_refuse(tr_nearby_tls_t *t, const char *want_reason) {
    char *json = NULL;
    size_t len = 0;
    assert(tr_nearby_frame_read(t, &json, &len, now_ms() + 5000) == TR_NEARBY_IO_OK);
    tr_nearby_reply_t r;
    assert(tr_nearby_reply_parse(json, len, &r));
    assert(strcmp(r.type, "refuse") == 0);
    assert(strcmp(r.reason, want_reason) == 0);
    free(json);
}

static void expect_accept(tr_nearby_tls_t *t) {
    char *json = NULL;
    size_t len = 0;
    assert(tr_nearby_frame_read(t, &json, &len, now_ms() + 5000) == TR_NEARBY_IO_OK);
    tr_jv_t *root = tr_json_parse(json, len);
    assert(strcmp(tr_jv_str(tr_jv_get(root, "type"), ""), "accept") == 0);
    tr_json_free(root);
    free(json);
}

static void ch_write_json(tr_nearby_tls_t *t, const char *json) {
    size_t n = strlen(json);
    uint8_t *buf = malloc(5 + n);
    uint32_t body = (uint32_t)(n + 1);
    buf[0] = (uint8_t)(body >> 24);
    buf[1] = (uint8_t)(body >> 16);
    buf[2] = (uint8_t)(body >> 8);
    buf[3] = (uint8_t)body;
    buf[4] = TR_NEARBY_PACKET_JSON;
    memcpy(buf + 5, json, n);
    assert(tr_nearby_tls_write(t, buf, 5 + n, 5000) == TR_NEARBY_IO_OK);
    free(buf);
}

static char *ch_read_json(tr_nearby_tls_t *t) {
    for (;;) {
        uint8_t hdr[4];
        size_t got = 0;
        assert(tr_nearby_tls_read(t, hdr, 4, &got, now_ms() + 5000) == TR_NEARBY_IO_OK && got == 4);
        uint32_t n = (uint32_t)hdr[0] << 24 | (uint32_t)hdr[1] << 16 | (uint32_t)hdr[2] << 8 | hdr[3];
        uint8_t *body = malloc(n + 1);
        assert(tr_nearby_tls_read(t, body, n, &got, now_ms() + 5000) == TR_NEARBY_IO_OK && got == n);
        uint8_t kind = body[0];
        if (kind == TR_NEARBY_PACKET_JSON) {
            char *out = malloc(n);
            memcpy(out, body + 1, n - 1);
            out[n - 1] = '\0';
            free(body);
            return out;
        }
        free(body);
    }
}

static void trust_peer(const peer_t *p, const char *name) {
    tr_nearby_paired_t d = {.type = "phone"};
    snprintf(d.id, sizeof(d.id), "%s", p->id.id);
    snprintf(d.name, sizeof(d.name), "%s", name);
    assert(tr_nearby_trust_add(g_trust, &d));
}

static void add_bt_device(const peer_t *p, uint8_t last_byte) {
    pthread_mutex_lock(&g_host->mu);
    tr_nearby_seen_t *d = &g_host->devices[g_host->device_count++];
    *d = (tr_nearby_seen_t){.found = {.type = "phone", .name = "BT"}};
    snprintf(d->found.id, sizeof(d->found.id), "%s", p->id.id);
    d->routes[TR_NEARBY_BLUETOOTH] = (tr_nearby_route_t){
        .bt = {.bdaddr = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, last_byte}, .addr_type = 1, .psm = 0x0081}};
    pthread_mutex_unlock(&g_host->mu);
}

static void setup(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/gd-bt-svc-XXXXXX");
    assert(mkdtemp(g_root) != NULL);
    snprintf(g_home, sizeof(g_home), "%s/home", g_root);
    snprintf(g_down, sizeof(g_down), "%s/home/Downloads", g_root);
    snprintf(g_share_dir, sizeof(g_share_dir), "%s/share", g_root);
    mkdir(g_home, 0700);
    mkdir(g_down, 0700);
    mkdir(g_share_dir, 0700);
    setenv("HOME", g_home, 1);
    setenv("XDG_CONFIG_HOME", g_home, 1);
    setenv("XDG_DOWNLOAD_DIR", g_down, 1);

    char fpath[200];
    snprintf(fpath, sizeof(fpath), "%s/hello.txt", g_share_dir);
    FILE *fp = fopen(fpath, "wb");
    assert(fp);
    fputs("hello bt", fp);
    fclose(fp);

    g_transfer = tr_transfer_create();
    g_trust = tr_nearby_trust_open(g_root);
    assert(g_trust);
    char key[128];
    snprintf(key, sizeof(key), "%s/key", g_root);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = "Host", .transfer = g_transfer,
                              .trust = g_trust, .answer_timeout_ms = 5000};
    g_host = tr_nearby_start(&cfg);
    assert(g_host);
    assert(tr_nearby_set_who(g_host, TR_NEARBY_WHO_PAIRED));
    tr_nearby_set_visible(g_host, true);

    /* Registers walkie, folder, av and cast. */
    g_services = gd_services_new(g_host, g_trust);
    assert(g_services);
}

static void teardown(void) {
    tr_nearby_stop(g_host);
    gd_services_free(g_services);
    tr_nearby_trust_close(g_trust);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_root);
    assert(system(cmd) == 0);
}
