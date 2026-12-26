/* Pictures of a screen between peers on loopback. What takes the picture and notify-send are
 * faked: no screen is read and nothing is shown. */

#include "test_nearby_util.h"

#include "services/gd_screen.h"
#include "services/gd_services.h"

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define LONG_MS 15000

/* ---- the fake screen ---- */

static uint8_t *g_png;
static _Atomic size_t g_len;
static _Atomic uint32_t g_width = 1920;
static _Atomic(const char *) g_why;
static atomic_int g_taken;
static atomic_bool g_hold;

static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }

/* A PNG as far as anybody here looks at it, then bytes that differ. */
static void make_png(uint8_t *p, size_t len, uint32_t width, uint32_t height) {
    for (size_t i = 0; i < len; ++i) p[i] = (uint8_t)(i * 31 + (i >> 8) * 7 + (i >> 16));
    memcpy(p, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16);
    be32(p + 16, width), be32(p + 20, height);
}

static const char *still(void *user, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height) {
    assert(user == &g_taken);
    atomic_fetch_add(&g_taken, 1);
    while (atomic_load(&g_hold)) usleep(1000);
    if (atomic_load(&g_why)) return atomic_load(&g_why);
    *len = atomic_load(&g_len);
    *png = malloc(*len);
    assert(*png);
    memcpy(*png, g_png, *len);
    *width = atomic_load(&g_width);
    *height = 1080;
    return NULL;
}

/* ---- the peers ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "screen-a"}, g_b = {.name = "screen-b"}, g_c = {.name = "screen-c"}, g_d = {.name = "screen-d"};

static void on_devices(void *user) {
    gd_services_t *services = atomic_load(&((side_t *)user)->services);
    if (services) gd_services_changed(services);
}

/* `full`: with the services; else a bare device whose service the test plays. */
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

static void befriend(const side_t *s, const side_t *other, const char *as) {
    tr_nearby_friend_t f = {.type = "desktop", .since = 1};
    snprintf(f.name, sizeof(f.name), "%s", as);
    snprintf(f.id, sizeof(f.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(s->n), &f));
}

/* ---- trust that goes away between the yes and the open channel ---- */

static _Atomic(const side_t *) g_forget_own, g_forget_friend; /* by A */

char *__real_tr_nearby_service_accept(const char *args_json);
char *__wrap_tr_nearby_service_accept(const char *args_json);
char *__wrap_tr_nearby_service_accept(const char *args_json) {
    const side_t *own = atomic_exchange(&g_forget_own, NULL), *friend_ = atomic_exchange(&g_forget_friend, NULL);
    if (own) assert(tr_nearby_trust_remove(g_a.trust, tr_nearby_id(own->n)));
    if (friend_) assert(tr_nearby_friends_remove(tr_nearby_friends_of(g_a.n), tr_nearby_id(friend_->n)));
    return __real_tr_nearby_service_accept(args_json);
}

/* ---- the page ---- */

static int act(side_t *s, const char *action, const char *key, const char *value, char channel[17]) {
    char err[128] = "", text[128];
    snprintf(text, sizeof(text), "{\"%s\":\"%s\"}", key, value);
    tr_jv_t *body = tr_json_parse(text, strlen(text));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "screen", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    size_t len = 0;
    char *json = tr_jb_take(&out, &len);
    if (channel && status == 200) {
        tr_jv_t *root = tr_json_parse(json, len);
        snprintf(channel, 17, "%s", tr_jv_str(tr_jv_get(root, "channel"), ""));
        assert(strlen(channel) == 16);
        tr_json_free(root);
    }
    free(json);
    return status;
}

static char g_ch[17];
static void shoot(side_t *s, const side_t *to) { assert(act(s, "shoot", "id", tr_nearby_id(to->n), g_ch) == 200); }

/* Is the shot of g_ch in this state, for this reason? */
static bool is(side_t *s, const char *state, const char *why) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    const tr_jv_t *a = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "screen"), "shots");
    assert(tr_jv_is_arr(a) && tr_jv_len(a) <= 4);
    bool yes = false;
    for (size_t i = 0; i < tr_jv_len(a); ++i) {
        const tr_jv_t *e = tr_jv_at(a, i);
        if (strcmp(tr_jv_str(tr_jv_get(e, "channel"), ""), g_ch) != 0) continue;
        yes = !strcmp(tr_jv_str(tr_jv_get(e, "state"), ""), state) && !strcmp(tr_jv_str(tr_jv_get(e, "why"), ""), why);
        if (yes && !strcmp(state, "ready")) {
            assert(tr_jv_i64(tr_jv_get(e, "done"), 0) == tr_jv_i64(tr_jv_get(e, "bytes"), -1));
            assert(tr_jv_i64(tr_jv_get(e, "width"), 0) == 1920 && tr_jv_i64(tr_jv_get(e, "height"), 0) == 1080);
        }
    }
    tr_json_free(root);
    return yes;
}

static void compare(void *user, const uint8_t *png, size_t len) {
    *(bool *)user = len == atomic_load(&g_len) && memcmp(png, g_png, len) == 0;
}
static bool there(side_t *s) {
    bool same = false;
    assert(gd_services_picture(s->services, g_ch, compare, &same) == same);
    return same;
}

static bool prompt(char id[17]) {
    tr_nearby_prompt_t p;
    if (tr_nearby_prompts(g_a.n, &p, 1) != 1) return false;
    assert(strcmp(p.service, "screen") == 0);
    snprintf(id, 17, "%s", p.id);
    return true;
}

/* ---- notifications, through the fake notify-send ---- */

static char g_notes[128];

static void fake_notify(void) {
    char path[128];
    snprintf(g_notes, sizeof(g_notes), "%s/notes", g_root);
    snprintf(path, sizeof(path), "%s/notify-send", g_root);
    FILE *f = fopen(path, "w");
    assert(f && fprintf(f, "#!/bin/sh\necho \"$*\" >> '%s'\n", g_notes) > 0);
    assert(fclose(f) == 0 && chmod(path, 0700) == 0);
}

/* How many notices hold `text`; NULL: all. */
static int notes(const char *text) {
    char line[512];
    int count = 0;
    FILE *f = fopen(g_notes, "r");
    while (f && fgets(line, sizeof(line), f)) count += !text || strstr(line, text) != NULL;
    if (f) fclose(f);
    return count;
}

/* ---- a device that breaks the contract, or asks by itself ---- */

typedef enum { HONEST, SIGNATURE, WIDTH, MORE, LESS, NOTHING, HUGE_BYTES, WIDE, FRACTION, EARLY, TWICE, TYPE, EMPTY, SILENT, NO_BYE } lie_t;
static _Atomic lie_t g_lie;
static char g_reason[16];
static atomic_int g_closed;
static _Atomic(tr_nearby_channel_t *) g_kept;

static tr_nearby_verdict_t liar_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **args) {
    (void)user, (void)ask, (void)reason, (void)args;
    return TR_NEARBY_LET_IN;
}

static void say(tr_nearby_channel_t *ch, const char *type, const char *width, size_t bytes) {
    char text[160];
    int n = snprintf(text, sizeof(text), "{\"t\":\"image\",\"type\":\"%s\",\"width\":%s,\"height\":1080,\"bytes\":%zu}", type, width, bytes);
    (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, text, (size_t)n, false);
}

static void liar_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask, const tr_jv_t *args) {
    (void)user, (void)ask, (void)args;
    if (!tr_nearby_channel_incoming(ch)) return;
    const lie_t lie = atomic_load(&g_lie);
    uint8_t p[600];
    make_png(p, sizeof(p), 1920, 1080);
    if (lie == SIGNATURE) p[1] = 'p';
    if (lie == WIDTH) p[19]++;
    if (lie == EARLY) (void)tr_nearby_channel_send(ch, 0x60, p, 1, false);
    say(ch, lie == TYPE ? "image/jpeg" : "image/png", lie == WIDE ? "16385" : lie == FRACTION ? "1920.5" : "1920",
        lie == NOTHING ? 0 : lie == HUGE_BYTES ? (32u << 20) + 1 : 600);
    if (lie == TWICE) say(ch, "image/png", "1920", 600);
    if (lie == EMPTY) (void)tr_nearby_channel_send(ch, 0x60, p, 0, false);
    (void)tr_nearby_channel_send(ch, 0x60, p, 400, false);
    if (lie == SILENT) {
        tr_nearby_channel_unref(atomic_exchange(&g_kept, tr_nearby_channel_ref(ch)));
        return;
    }
    if (lie != LESS) (void)tr_nearby_channel_send(ch, 0x60, p + 400, 200, false);
    if (lie == MORE) (void)tr_nearby_channel_send(ch, 0x60, p, 1, false);
    if (lie != NO_BYE) tr_nearby_channel_close(ch, "ended");
}

static void liar_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user, (void)ch, (void)kind, (void)data, (void)len;
}

static void liar_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    (void)user;
    if (tr_nearby_channel_incoming(ch)) return;
    snprintf(g_reason, sizeof(g_reason), "%s", reason);
    atomic_fetch_add(&g_closed, 1);
}

static void asks(side_t *s, const side_t *to, const char *want) {
    char ch[17], err[128];
    const int before = atomic_load(&g_closed);
    assert(tr_nearby_channel_open(s->n, tr_nearby_id(to->n), "screen", NULL, NULL, ch, err, sizeof(err)));
    WAIT(atomic_load(&g_closed) == before + 1);
    assert(strcmp(g_reason, want) == 0);
}

/* ---- the scenario ---- */

static void test_relations(void) {
    /* Before there is something that takes pictures */
    shoot(&g_b, &g_a);
    WAIT(is(&g_b, "failed", "unavailable"));
    gd_services_still(g_a.services, still, &g_taken);

    /* An own device gets it byte for byte, small and large, and the owner is told each time. */
    const size_t sizes[] = {33, 16 * 1024, 16 * 1024 + 1, 262143 + 16 * 1024, 5 * 1000 * 1000 + 7};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        atomic_store(&g_len, sizes[i]);
        shoot(&g_b, &g_a);
        WAIT(is(&g_b, "ready", ""));
        assert(there(&g_b) && atomic_load(&g_taken) == (int)i + 1);
        WAIT(notes("-- screen-b looked at this screen") == (int)i + 1);
    }
    atomic_store(&g_len, 100 * 1000);

    /* A friend is asked about, every time. */
    char id[17];
    int taken = atomic_load(&g_taken);
    for (int i = 0; i < 2; ++i) {
        shoot(&g_c, &g_a);
        char first[17];
        memcpy(first, g_ch, 17);
        shoot(&g_c, &g_a); /* pressed again: the same request */
        assert(strcmp(first, g_ch) == 0);
        WAIT(prompt(id));
        assert(atomic_load(&g_taken) == taken && is(&g_c, "asking", ""));
        assert(gd_services_answer(g_a.services, id, true));
        WAIT(is(&g_c, "ready", ""));
        assert(there(&g_c) && atomic_load(&g_taken) == ++taken);
        /* under the name it was accepted with */
        WAIT(notes("-- Carla looked at this screen") == i + 1);
    }
    shoot(&g_c, &g_a);
    WAIT(prompt(id));
    assert(gd_services_answer(g_a.services, id, false));
    WAIT(is(&g_c, "failed", "declined"));

    /* A stranger is not even asked about. */
    gd_services_still(g_b.services, still, &g_taken);
    shoot(&g_c, &g_b);
    WAIT(is(&g_c, "failed", "unpaired"));

    /* Trust that ends before the channel opens: no picture is taken. */
    atomic_store(&g_forget_own, &g_b);
    shoot(&g_b, &g_a);
    WAIT(is(&g_b, "failed", "unpaired"));
    pair(&g_a, &g_b);
    shoot(&g_c, &g_a);
    WAIT(prompt(id));
    atomic_store(&g_forget_friend, &g_c);
    assert(gd_services_answer(g_a.services, id, true));
    WAIT(is(&g_c, "failed", "unpaired"));
    befriend(&g_a, &g_c, "Carla");
    assert(atomic_load(&g_taken) == taken && notes(NULL) == taken);
}

static void test_refusals(void) {
    const int taken = atomic_load(&g_taken), told = notes(NULL);
    const char *reasons[] = {"permission", "unavailable", "full"};
    for (size_t i = 0; i < 3; ++i) {
        atomic_store(&g_why, reasons[i]);
        shoot(&g_b, &g_a);
        WAIT(is(&g_b, "failed", reasons[i]));
        assert(!there(&g_b));
    }
    atomic_store(&g_why, NULL);
    atomic_store(&g_width, 16385);
    shoot(&g_b, &g_a);
    WAIT(is(&g_b, "failed", "unavailable"));
    atomic_store(&g_width, 1920);

    /* One at a time; a friend is then not asked about. */
    atomic_store(&g_hold, true);
    shoot(&g_b, &g_a);
    WAIT(atomic_load(&g_taken) == taken + 5);
    asks(&g_d, &g_a, "full");
    char id[17], mine[17];
    memcpy(mine, g_ch, 17);
    shoot(&g_c, &g_a);
    WAIT(is(&g_c, "failed", "full"));
    assert(!prompt(id));
    memcpy(g_ch, mine, 17);
    assert(is(&g_b, "loading", ""));
    atomic_store(&g_hold, false);
    WAIT(is(&g_b, "ready", ""));
    WAIT(notes(NULL) == told + 1);

    /* A desktop that takes too long: the asker hears so in time, and nothing is sent later. */
    gd_screen_test_times(400, 60000);
    atomic_store(&g_hold, true);
    asks(&g_d, &g_a, "timeout");
    asks(&g_d, &g_a, "full"); /* still held up */
    atomic_store(&g_hold, false);
    gd_screen_test_times(LONG_MS, 60000);
    for (int i = 0; ; ++i, usleep(10 * 1000)) {
        assert(i < 500);
        shoot(&g_b, &g_a);
        WAIT(!is(&g_b, "asking", "") && !is(&g_b, "loading", ""));
        if (is(&g_b, "ready", "")) break;
        assert(is(&g_b, "failed", "full"));
    }
    WAIT(notes(NULL) == told + 2);

    /* Over Bluetooth it is `slow`, before anything is taken. */
    const int now = atomic_load(&g_taken);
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
    OK(tr_nearby_frame_write(&peer.t, strdup("{\"v\":1,\"type\":\"service\",\"service\":\"screen\",\"name\":\"Pixel\","
                                             "\"device\":\"phone\",\"args\":{}}"), 5000));
    raw_expect(&peer, "refuse", "slow");
    raw_close(&peer);
    assert(atomic_load(&g_taken) == now);
}

static void test_lies(void) {
    static const struct {
        lie_t lie;
        const char *state, *why;
    } cases[] = {{SIGNATURE, "failed", "invalid"}, {WIDTH, "failed", "invalid"}, {MORE, "failed", "invalid"},
                 {LESS, "failed", "invalid"},      {NOTHING, "failed", "invalid"}, {HUGE_BYTES, "failed", "invalid"},
                 {WIDE, "failed", "invalid"},      {FRACTION, "failed", "invalid"}, {EARLY, "failed", "invalid"},
                 {TWICE, "failed", "invalid"},     {TYPE, "failed", "invalid"},  {EMPTY, "failed", "invalid"},
                 {SILENT, "failed", "timeout"},    {NO_BYE, "ready", ""},        {HONEST, "ready", ""}};
    make_png(g_png, 600, 1920, 1080);
    atomic_store(&g_len, 600);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const bool slow = cases[i].lie == SILENT || cases[i].lie == NO_BYE;
        gd_screen_test_times(slow ? 500 : LONG_MS, 60000);
        atomic_store(&g_lie, cases[i].lie);
        shoot(&g_b, &g_d);
        WAIT(is(&g_b, cases[i].state, cases[i].why));
        assert(there(&g_b) == (cases[i].state[0] == 'r'));
    }
    gd_screen_test_times(LONG_MS, 60000);
}

/* The last shot is ready. */
static void test_forgetting(void) {
    char good[17];
    memcpy(good, g_ch, 17);
    bool same = false;
    const char *wrong[] = {"", "0", "0123456789abcdef", "../../../../etc/", "0123456789ABCDEF", "0123456789abcdef0"};
    for (size_t i = 0; i < 6; ++i) assert(!gd_services_picture(g_b.services, wrong[i], compare, &same));
    assert(act(&g_b, "drop", "channel", "nope", NULL) == 404 && there(&g_b));
    assert(act(&g_b, "drop", "channel", good, NULL) == 200 && !there(&g_b) && !is(&g_b, "ready", ""));
    assert(act(&g_b, "drop", "channel", good, NULL) == 404);
    assert(act(&g_b, "shoot", "id", "xyz", NULL) == 400 && act(&g_b, "keep", "id", "xyz", NULL) == 404);
    assert(act(&g_b, "shoot", "id", "00000000000000000000000000000001", NULL) == 409);

    /* It is kept for a while only. */
    gd_screen_test_times(LONG_MS, 300);
    shoot(&g_b, &g_d);
    WAIT(is(&g_b, "ready", ""));
    WAIT(!there(&g_b) && !is(&g_b, "ready", ""));
    gd_screen_test_times(LONG_MS, 60000);

    /* Dropped while it is on its way: it ends there, and A's owner is told of what was seen. */
    const int taken = atomic_load(&g_taken);
    atomic_store(&g_hold, true);
    shoot(&g_b, &g_a);
    WAIT(atomic_load(&g_taken) == taken + 1);
    assert(act(&g_b, "drop", "channel", g_ch, NULL) == 200);
    atomic_store(&g_hold, false);
    shoot(&g_b, &g_d); /* and there is one to clear away at the end */
    WAIT(is(&g_b, "ready", ""));
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-screen-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* only the fake notify-send */
    fake_notify();
    assert((g_transfer = tr_transfer_create()));
    assert((g_png = malloc(6 << 20)));
    make_png(g_png, 6 << 20, 1920, 1080);

    start_side(&g_a, true);
    start_side(&g_b, true);  /* own */
    start_side(&g_c, true);  /* a friend */
    start_side(&g_d, false); /* own, and plays its part of the service itself */
    const tr_nearby_service_t liar = {.name = "screen", .judge = liar_judge, .on_open = liar_open,
                                      .on_packet = liar_packet, .on_close = liar_close};
    assert(tr_nearby_service_add(g_d.n, &liar));
    side_t *own[] = {&g_a, &g_b, &g_d};
    for (size_t i = 0; i < 9; ++i) {
        if (i / 3 == i % 3) continue;
        pair(own[i / 3], own[i % 3]);
        introduce(own[i / 3]->n, own[i % 3]->n);
    }
    befriend(&g_a, &g_c, "Carla");
    befriend(&g_c, &g_a, "screen-a");
    introduce(g_a.n, g_c.n), introduce(g_c.n, g_a.n);
    introduce(g_b.n, g_c.n), introduce(g_c.n, g_b.n);

    test_relations();
    test_refusals();
    test_lies();
    test_forgetting();

    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    tr_nearby_channel_unref(atomic_exchange(&g_kept, NULL));
    stop_side(&g_d);
    tr_transfer_destroy(g_transfer);
    free(g_png);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_screen: ok");
    return 0;
}
