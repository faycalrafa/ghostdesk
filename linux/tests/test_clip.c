/* The clipboard of own devices, between peers on loopback. The clipboard is faked: none is read or
 * written. */

#include "test_nearby_util.h"

#include "services/gd_services.h"
#include "tr_input.h"

#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define TEXT_MAX (256u * 1024)
#define PICTURE_MAX (12u * 1024 * 1024)

/* ---- the fake clipboard ---- */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_got;
static size_t g_got_len;
static char g_mime[64];
static atomic_int g_written;
static atomic_bool g_broken;

int tr_clipboard_write(const char *mime, const uint8_t *data, size_t len) {
    if (atomic_load(&g_broken)) return -1;
    pthread_mutex_lock(&g_mu);
    free(g_got);
    assert((g_got = malloc(len)));
    memcpy(g_got, data, len);
    g_got_len = len;
    snprintf(g_mime, sizeof(g_mime), "%s", mime);
    pthread_mutex_unlock(&g_mu);
    atomic_fetch_add(&g_written, 1);
    return 0;
}

static bool holds(const char *mime, const uint8_t *data, size_t len) {
    pthread_mutex_lock(&g_mu);
    const bool yes = !strcmp(g_mime, mime) && g_got_len == len && !memcmp(g_got, data, len);
    pthread_mutex_unlock(&g_mu);
    return yes;
}

/* ---- the peers ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

/* a: receives. b: own. o: own, without the service. d: own, f: friend, e: stranger, all three bare
 * and asking as they like. */
static side_t g_a = {.name = "clip-a"}, g_b = {.name = "clip-b"}, g_o = {.name = "clip-o"},
              g_d = {.name = "clip-d"}, g_f = {.name = "clip-f"}, g_e = {.name = "clip-e"};

static void on_devices(void *user) {
    gd_services_t *services = atomic_load(&((side_t *)user)->services);
    if (services) gd_services_changed(services);
}

static void start_side(side_t *s, bool full) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    if (!full) return;
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
}

static void pair(const side_t *s, const side_t *other) {
    tr_nearby_paired_t d = {.user = "Karim", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", other->name);
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_trust_add(s->trust, &d));
}

static void befriend(const side_t *s, const side_t *other) {
    tr_nearby_friend_t f = {.type = "desktop", .since = 1};
    snprintf(f.name, sizeof(f.name), "%s", other->name);
    snprintf(f.id, sizeof(f.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(s->n), &f));
}

/* ---- a device that sends by itself ---- */

static const uint8_t *g_send; /* NULL: says nothing and stays */
static size_t g_send_len;
static atomic_bool g_end;
static char g_reply[16], g_reason[16];
static atomic_int g_closed;

static tr_nearby_verdict_t bare_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                      char **args) {
    (void)user, (void)ask, (void)reason, (void)args;
    return TR_NEARBY_LET_IN;
}

static void bare_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask, const tr_jv_t *args) {
    (void)user, (void)ask, (void)args;
    if (!g_send) return;
    for (size_t at = 0, part; at < g_send_len; at += part) {
        part = g_send_len - at < 65536 ? g_send_len - at : 65536;
        (void)tr_nearby_channel_send(ch, 0xA0, g_send + at, part, false);
    }
    if (atomic_load(&g_end)) (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, "{\"t\":\"end\"}", 11, false);
}

static void bare_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user;
    assert(kind == TR_NEARBY_PACKET_JSON);
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    snprintf(g_reply, sizeof(g_reply), "%s", strcmp(t, "no") ? t : tr_jv_str(tr_jv_get(root, "why"), ""));
    tr_json_free(root);
    tr_nearby_channel_close(ch, "ended");
}

static void bare_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    (void)user, (void)ch;
    snprintf(g_reason, sizeof(g_reason), "%s", reason);
    atomic_fetch_add(&g_closed, 1);
}

static void add_bare(side_t *s) {
    const tr_nearby_service_t bare = {.name = "clip", .judge = bare_judge, .on_open = bare_open,
                                      .on_packet = bare_packet, .on_close = bare_close};
    assert(tr_nearby_service_add(s->n, &bare));
}

/* Asks `a` from a bare device; `answer`: what comes back, "set" or why not. */
static void asks(side_t *s, const char *type, size_t size, const void *data, size_t len, bool end,
                 const char *answer) {
    char args[128], ch[17], err[128];
    snprintf(args, sizeof(args), "{\"v\":1,\"type\":\"%s\",\"size\":%zu}", type, size);
    g_send = data, g_send_len = len;
    atomic_store(&g_end, end);
    g_reply[0] = g_reason[0] = '\0';
    const int before = atomic_load(&g_closed);
    assert(tr_nearby_channel_open(s->n, tr_nearby_id(g_a.n), "clip", args, NULL, ch, err, sizeof(err)));
    WAIT(atomic_load(&g_closed) == before + 1);
    assert(strcmp(g_reply[0] ? g_reply : g_reason, answer) == 0);
}

/* ---- the page's side ---- */

static int post(side_t *s, const char *json, char send[17], char err[128]) {
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    err[0] = '\0';
    const int status = gd_services_action(s->services, "clip", "send", body, &out, err, 128);
    tr_json_free(body);
    size_t len = 0;
    char *answer = tr_jb_take(&out, &len);
    if (status == 200) {
        tr_jv_t *root = tr_json_parse(answer, len);
        snprintf(send, 17, "%s", tr_jv_str(tr_jv_get(root, "send"), ""));
        assert(strlen(send) == 16);
        tr_json_free(root);
    }
    free(answer);
    return status;
}

static int send_text(side_t *s, const side_t *to, const void *text, size_t len, char send[17], char err[128]) {
    const size_t cap = (len + 2) / 3 * 4 + 200;
    char *json = malloc(cap);
    assert(json);
    int at = snprintf(json, cap, "{\"id\":\"%s\",\"type\":\"text/plain\",\"data\":\"", tr_nearby_id(to->n));
    at += EVP_EncodeBlock((unsigned char *)json + at, text, (int)len);
    snprintf(json + at, cap - (size_t)at, "\"}");
    const int status = post(s, json, send, err);
    free(json);
    return status;
}

static int send_path(side_t *s, const side_t *to, const char *type, const char *path, char send[17], char err[128]) {
    char json[1024];
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"type\":\"%s\",\"path\":\"%s\"}", tr_nearby_id(to->n), type, path);
    return post(s, json, send, err);
}

/* Is this send listed in this state, for this reason? */
static bool is(side_t *s, const char *send, const char *state, const char *why) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    const tr_jv_t *a = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "clip"), "sends");
    assert(tr_jv_is_arr(a) && tr_jv_len(a) <= 8);
    bool yes = false;
    for (size_t i = 0; i < tr_jv_len(a); ++i) {
        const tr_jv_t *e = tr_jv_at(a, i);
        if (strcmp(tr_jv_str(tr_jv_get(e, "id"), ""), send) != 0) continue;
        yes = !strcmp(tr_jv_str(tr_jv_get(e, "state"), ""), state) && !strcmp(tr_jv_str(tr_jv_get(e, "why"), ""), why);
    }
    tr_json_free(root);
    return yes;
}

static const char *put(const char *leaf, const uint8_t *data, size_t len) {
    static char path[512];
    snprintf(path, sizeof(path), "%s/run/ghostdesk-clip/%s", g_root, leaf);
    FILE *f = fopen(path, "w");
    assert(f && fwrite(data, 1, len, f) == len && fclose(f) == 0);
    return path;
}

/* ---- the scenario ---- */

static void test_sent(uint8_t *big) {
    char send[17], err[128];
    const char *text = "h\xc3\xa9llo\nworld \xf0\x9f\x93\x8b";
    assert(send_text(&g_b, &g_a, text, strlen(text), send, err) == 200);
    WAIT(is(&g_b, send, "done", ""));
    assert(holds("text/plain;charset=utf-8", (const uint8_t *)text, strlen(text)));

    memset(big, 'x', TEXT_MAX + 1);
    assert(send_text(&g_b, &g_a, big, TEXT_MAX, send, err) == 200);
    WAIT(is(&g_b, send, "done", ""));
    assert(holds("text/plain;charset=utf-8", big, TEXT_MAX));
    assert(send_text(&g_b, &g_a, big, TEXT_MAX + 1, send, err) == 409);
    assert(!strcmp(err, "This is too large for the clipboard."));

    for (size_t i = 0; i < PICTURE_MAX + 1; ++i) big[i] = (uint8_t)(i * 31 + (i >> 8) * 7);
    memcpy(big, "\x89PNG\r\n\x1a\n", 8);
    assert(send_path(&g_b, &g_a, "image/png", put("p.png", big, PICTURE_MAX), send, err) == 200);
    WAIT(is(&g_b, send, "done", ""));
    assert(holds("image/png", big, PICTURE_MAX));
    assert(send_path(&g_b, &g_a, "image/png", put("p.png", big, PICTURE_MAX + 1), send, err) == 409);
    memcpy(big, "\xff\xd8\xff\xe0", 4);
    assert(send_path(&g_b, &g_a, "image/jpeg", put("p.jpg", big, 1000), send, err) == 200);
    WAIT(is(&g_b, send, "done", ""));
    assert(holds("image/jpeg", big, 1000));

    /* A picture whose bytes are not what it says it is. */
    assert(send_path(&g_b, &g_a, "image/png", put("p.png", big, 1000), send, err) == 200);
    WAIT(is(&g_b, send, "failed", "invalid"));

    /* The clipboard does not take it. */
    atomic_store(&g_broken, true);
    assert(send_text(&g_b, &g_a, "a", 1, send, err) == 200);
    WAIT(is(&g_b, send, "failed", "unavailable"));
    atomic_store(&g_broken, false);

    /* An own device without the service is an older one. */
    assert(send_text(&g_b, &g_o, "a", 1, send, err) == 200);
    WAIT(is(&g_b, send, "failed", "unsupported"));
}

static void test_requests_refused(void) {
    char send[17], err[128], path[512];
    const int written = atomic_load(&g_written);
    /* Only a file of the runtime folder, and no link to one. */
    const char *real = put("real.png", (const uint8_t *)"\x89PNG\r\n\x1a\n", 8);
    snprintf(path, sizeof(path), "%s/run/ghostdesk-clip/link.png", g_root);
    assert(symlink(real, path) == 0);
    assert(send_path(&g_b, &g_a, "image/png", path, send, err) == 400);
    assert(send_path(&g_b, &g_a, "image/png", "/etc/hostname", send, err) == 400);
    snprintf(path, sizeof(path), "%s/run/ghostdesk-clip/../ghostdesk-clip/real.png", g_root);
    assert(send_path(&g_b, &g_a, "image/png", path, send, err) == 400);
    assert(send_path(&g_b, &g_a, "image/gif", real, send, err) == 400);
    /* Not an own device, or not there. */
    assert(send_text(&g_b, &g_e, "a", 1, send, err) == 409 && strstr(err, "is not in reach."));
    assert(atomic_load(&g_written) == written);
}

static void test_peers_refused(uint8_t *big) {
    const int written = atomic_load(&g_written);
    asks(&g_f, "text/plain", 1, "a", 1, true, "unpaired");
    asks(&g_e, "text/plain", 1, "a", 1, true, "unpaired");
    asks(&g_d, "text/html", 1, "a", 1, true, "invalid");
    asks(&g_d, "text/plain", 0, "a", 1, true, "invalid");
    asks(&g_d, "text/plain", TEXT_MAX + 1, "a", 1, true, "limit");
    asks(&g_d, "image/png", PICTURE_MAX + 1, "a", 1, true, "limit");
    asks(&g_d, "text/plain", 3, "a\0b", 3, true, "invalid");
    asks(&g_d, "text/plain", 2, "\xc3\x28", 2, true, "invalid");
    asks(&g_d, "text/plain", 2, "abc", 3, true, "invalid"); /* more than said */
    asks(&g_d, "text/plain", 3, "ab", 2, true, "invalid");  /* less */
    memset(big, 'y', 100);
    asks(&g_d, "image/jpeg", 100, big, 100, true, "invalid"); /* wrong magic */
    assert(atomic_load(&g_written) == written);
    asks(&g_d, "text/plain", 2, "ok", 2, true, "set");
    assert(holds("text/plain;charset=utf-8", (const uint8_t *)"ok", 2));
}

/* One at a time for each device; then the quiet one is ended. */
static void test_busy(void) {
    char ch[17], err[128];
    g_send = NULL;
    const int before = atomic_load(&g_closed);
    assert(tr_nearby_channel_open(g_d.n, tr_nearby_id(g_a.n), "clip", "{\"v\":1,\"type\":\"text/plain\",\"size\":1}",
                                  NULL, ch, err, sizeof(err)));
    usleep(300 * 1000);
    assert(atomic_load(&g_closed) == before);
    asks(&g_d, "text/plain", 1, "a", 1, true, "busy");
    char send[17];
    assert(send_text(&g_b, &g_a, "other", 5, send, err) == 200); /* another device is not held up */
    WAIT(is(&g_b, send, "done", ""));
    for (int i = 0; atomic_load(&g_closed) != before + 2; ++i, usleep(10 * 1000)) assert(i < 3000);
    assert(!strcmp(g_reason, "quiet"));
    asks(&g_d, "text/plain", 1, "a", 1, true, "set");
}

static void test_bluetooth(void) {
    const int written = atomic_load(&g_written);
    raw_t peer = {0};
    char key[300];
    snprintf(key, sizeof(key), "%s/bt-key", g_root);
    assert(tr_nearby_identity_load(key, &peer.identity) && (peer.ctx = tr_nearby_tls_context(&peer.identity)));
    tr_nearby_paired_t d = {.name = "Pixel", .type = "phone"};
    snprintf(d.id, sizeof(d.id), "%s", peer.identity.id);
    assert(tr_nearby_trust_add(g_a.trust, &d));
    int sp[2];
    const uint8_t bd[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 1};
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sp) == 0);
    assert(tr_nearby_accept_conn(g_a.n, sp[1], tr_nearby_bt_key(bd)));
    peer.t = (tr_nearby_tls_t){.fd = sp[0], .stop_fd = {-1, -1}};
    OK(tr_nearby_tls_handshake(&peer.t, peer.ctx, false, soon()));
    OK(tr_nearby_frame_write(&peer.t, strdup("{\"v\":1,\"type\":\"service\",\"service\":\"clip\",\"name\":\"Pixel\","
                                             "\"device\":\"phone\",\"args\":{\"v\":1,\"type\":\"image/png\",\"size\":8}}"), 5000));
    raw_expect(&peer, "refuse", "limit");
    raw_close(&peer);
    assert(atomic_load(&g_written) == written);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-clip-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    char run[128], clips[160];
    snprintf(run, sizeof(run), "%s/run", g_root);
    snprintf(clips, sizeof(clips), "%s/ghostdesk-clip", run);
    assert(mkdir(run, 0700) == 0 && mkdir(clips, 0700) == 0 && setenv("XDG_RUNTIME_DIR", run, 1) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* nothing of the system's is started */
    assert((g_transfer = tr_transfer_create()));
    uint8_t *big = malloc(PICTURE_MAX + 1);
    assert(big);

    start_side(&g_a, true);
    start_side(&g_b, true);
    start_side(&g_o, false);
    start_side(&g_d, false);
    start_side(&g_f, false);
    start_side(&g_e, false);
    add_bare(&g_d);
    add_bare(&g_f);
    add_bare(&g_e);
    side_t *own[] = {&g_b, &g_o, &g_d};
    for (size_t i = 0; i < 3; ++i) {
        pair(&g_a, own[i]);
        pair(own[i], &g_a);
    }
    pair(&g_b, &g_o);
    pair(&g_o, &g_b);
    befriend(&g_a, &g_f);
    befriend(&g_f, &g_a);
    side_t *all[] = {&g_b, &g_o, &g_d, &g_f, &g_e};
    for (size_t i = 0; i < 5; ++i) introduce(g_a.n, all[i]->n), introduce(all[i]->n, g_a.n);
    introduce(g_b.n, g_o.n), introduce(g_o.n, g_b.n);

    test_sent(big);
    test_requests_refused();
    test_peers_refused(big);
    test_busy();
    test_bluetooth();

    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_o);
    stop_side(&g_d);
    stop_side(&g_f);
    stop_side(&g_e);
    tr_transfer_destroy(g_transfer);
    free(big);
    free(g_got);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_clip: ok");
    return 0;
}
