/* The remote service: its packets, what is held, and two devices with a fake keyboard, mouse,
 * gamepad and layout. Nothing reaches this desktop. */

#include "test_nearby_util.h"

#include "input/tr_gamepad.h"
#include "input/tr_uinput_remote.h"
#include "services/gd_remote_wire.h"
#include "services/gd_services.h"
#include "tr_input.h"

#include <openssl/evp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* ---- the fakes ---- */

static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_log[4096];
static atomic_int g_devices, g_pads;

static void note(const char *what, long a, long b) {
    pthread_mutex_lock(&g_log_mu);
    size_t at = strlen(g_log);
    snprintf(g_log + at, sizeof(g_log) - at, "%s%ld,%ld ", what, a, b);
    pthread_mutex_unlock(&g_log_mu);
}

static bool logged(const char *what) {
    pthread_mutex_lock(&g_log_mu);
    bool yes = strstr(g_log, what) != NULL;
    pthread_mutex_unlock(&g_log_mu);
    return yes;
}

static void clear_log(void) {
    pthread_mutex_lock(&g_log_mu);
    g_log[0] = '\0';
    pthread_mutex_unlock(&g_log_mu);
}

static int g_dummy;
const char *tr_uinput_remote_unavailable_reason(void) { return NULL; }
tr_uinput_remote_t *tr_uinput_remote_create(void) {
    atomic_fetch_add(&g_devices, 1);
    return (tr_uinput_remote_t *)&g_dummy;
}
void tr_uinput_remote_key(tr_uinput_remote_t *d, uint32_t code, bool down) { (void)d; note("k", code, down); }
void tr_uinput_remote_move(tr_uinput_remote_t *d, int dx, int dy) { (void)d; note("m", dx, dy); }
void tr_uinput_remote_button(tr_uinput_remote_t *d, int i, bool down) { (void)d; note("b", i, down); }
void tr_uinput_remote_point(tr_uinput_remote_t *d, uint16_t x, uint16_t y, bool down) {
    (void)d;
    note(down ? "P" : "p", x, y);
}
void tr_uinput_remote_wheel(tr_uinput_remote_t *d, int dx, int dy) { (void)d; note("w", dx, dy); }
void tr_uinput_remote_release_all(tr_uinput_remote_t *d) { (void)d; }
void tr_uinput_remote_destroy(tr_uinput_remote_t *d) {
    if (d) atomic_fetch_sub(&g_devices, 1);
}

const char *gd_gamepad_unavailable_reason(void) { return NULL; }
gd_gamepad_t *gd_gamepad_create(gd_gamepad_type_t type) {
    (void)type;
    atomic_fetch_add(&g_pads, 1);
    return (gd_gamepad_t *)&g_dummy;
}
void gd_gamepad_update(gd_gamepad_t *pad, const gd_gamepad_state_t *s) { (void)pad; note("p", s->buttons, s->lx); }
void gd_gamepad_destroy(gd_gamepad_t *pad) {
    if (pad) atomic_fetch_sub(&g_pads, 1);
}
bool gd_gamepad_decode(const uint8_t *d, size_t len, uint32_t *seq, gd_gamepad_state_t *out) {
    if (len != 17) return false;
    *seq = d[1];
    *out = (gd_gamepad_state_t){.buttons = d[5], .lx = d[7]};
    return true;
}
bool gd_gamepad_seq_newer(uint32_t seq, uint32_t last) { return last == 0 || seq > last; }

/* A layout with "a" and "A"; "б" is in another group and nothing else is anywhere. */
tr_input_t *tr_input_create(void) { return (tr_input_t *)&g_dummy; }
void tr_input_destroy(tr_input_t *in) { (void)in; }
void tr_input_text(tr_input_t *in, const char *utf8) {
    (void)in;
    if (strcmp(utf8, "б") == 0) note("t", 1, 0);
}
bool tr_input_lookup_char(tr_input_t *in, uint32_t cp, uint32_t *evdev, uint32_t *mods) {
    (void)in;
    *evdev = cp == 'a' || cp == 'A' || cp == 0x431 ? 30 : 0;
    *mods = cp == 'A' ? 1 : 0;
    return cp == 'a' || cp == 'A';
}
uint32_t tr_input_dom_keycode(const char *code) { return strcmp(code, "KeyC") == 0 ? 46 : 0; }

/* ---- packets ---- */

static size_t from_hex(const char *hex, uint8_t *out, size_t cap) {
    size_t n = 0;
    for (unsigned b; hex[2 * n] && n < cap && sscanf(hex + 2 * n, "%2x", &b) == 1; ++n) out[n] = (uint8_t)b;
    return n;
}

static void test_packets(const char *path, size_t least) {
    static char text[65536];
    FILE *f = fopen(path, "r");
    assert(f);
    size_t len = fread(text, 1, sizeof(text), f);
    fclose(f);
    tr_jv_t *root = tr_json_parse(text, len);
    const tr_jv_t *list = tr_jv_get(root, "packets");
    assert(tr_jv_len(list) >= least);
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *p = tr_jv_at(list, i);
        uint8_t data[1100];
        size_t n = from_hex(tr_jv_str(tr_jv_get(p, "hex"), ""), data, sizeof(data));
        const char *want = tr_jv_str(tr_jv_get(p, "result"), "");
        gd_remote_event_t e;
        gd_remote_result_t res = gd_remote_decode((uint8_t)tr_jv_i64(tr_jv_get(p, "kind"), 0), data, n, &e);
        assert(strcmp(want, res == GD_REMOTE_OK ? "ok" : res == GD_REMOTE_IGNORE ? "ignore" : "invalid") == 0);
        if (res != GD_REMOTE_OK) continue;
        if (tr_jv_get(p, "code")) assert(e.code == tr_jv_i64(tr_jv_get(p, "code"), -1));
        if (tr_jv_get(p, "down")) assert(e.down == tr_jv_bool(tr_jv_get(p, "down"), false));
        if (tr_jv_get(p, "key")) assert(gd_remote_action_key(e.code) == tr_jv_i64(tr_jv_get(p, "key"), -1));
        if (tr_jv_get(p, "dx")) {
            assert(e.dx == tr_jv_i64(tr_jv_get(p, "dx"), 0) && e.dy == tr_jv_i64(tr_jv_get(p, "dy"), 0));
        }
        if (tr_jv_get(p, "mods")) assert(e.mods == tr_jv_i64(tr_jv_get(p, "mods"), -1));
        if (tr_jv_get(p, "x")) {
            assert(e.code == tr_jv_i64(tr_jv_get(p, "phase"), -1));
            assert(e.x == tr_jv_i64(tr_jv_get(p, "x"), -1) && e.y == tr_jv_i64(tr_jv_get(p, "y"), -1));
            assert(gd_remote_droppable(GD_REMOTE_POINT, data, n) == (e.code == 0));
        }
        if (tr_jv_get(p, "dom")) assert(strcmp(e.dom, tr_jv_str(tr_jv_get(p, "dom"), "")) == 0);
    }
    tr_json_free(root);
}

/* ---- held, with a clock of our own ---- */

static void fake_key(void *user, uint32_t code, bool down) { (void)user; note("k", code, down); }
static void fake_button(void *user, int i, bool down) { (void)user; note("b", i, down); }

static void test_held(void) {
    const gd_remote_out_t out = {.key = fake_key, .button = fake_button};
    gd_remote_held_t h = {0};
    clear_log();
    gd_remote_hold_key(&h, &out, 46, 2, true, 0);
    gd_remote_hold_button(&h, &out, 0, true, 0);
    assert(strcmp(g_log, "k29,1 k46,1 b0,1 ") == 0);
    clear_log();
    gd_remote_hold_key(&h, &out, 46, 2, true, 900); /* repeated */
    gd_remote_held_tick(&h, &out, 999);
    assert(!g_log[0]);
    gd_remote_held_tick(&h, &out, 1000); /* the button was not repeated */
    assert(strcmp(g_log, "b0,0 ") == 0);
    clear_log();
    gd_remote_held_tick(&h, &out, 1900);
    assert(strcmp(g_log, "k46,0 k29,0 ") == 0 && h.keys == 0);
    /* A modifier the sender holds itself stays. */
    clear_log();
    gd_remote_hold_key(&h, &out, 42, 1, true, 0);
    gd_remote_hold_key(&h, &out, 30, 1, true, 0);
    gd_remote_hold_key(&h, &out, 30, 1, false, 0);
    assert(strcmp(g_log, "k42,1 k30,1 k30,0 ") == 0);
    gd_remote_release_all(&h, &out);
    assert(strstr(g_log, "k42,0") && h.keys == 0);
}

static void fake_point(void *user, uint16_t x, uint16_t y, bool down) {
    (void)user;
    note(down ? "P" : "p", x, y);
}

static void test_point(void) {
    const gd_remote_out_t out = {.key = fake_key, .button = fake_button, .point = fake_point};
    gd_remote_held_t h = {0};
    clear_log();
    gd_remote_hold_point(&h, &out, 0, 1, 2, 0); /* a move alone presses nothing */
    gd_remote_hold_point(&h, &out, 2, 1, 2, 0); /* and nothing is released */
    gd_remote_hold_point(&h, &out, 1, 3, 4, 0);
    gd_remote_hold_point(&h, &out, 0, 5, 6, 900);
    gd_remote_held_tick(&h, &out, 1899);
    assert(strcmp(g_log, "p1,2 P3,4 P5,6 ") == 0);
    clear_log();
    gd_remote_held_tick(&h, &out, 1900);
    assert(strcmp(g_log, "p5,6 ") == 0);
    clear_log();
    gd_remote_hold_point(&h, &out, 1, 7, 8, 2000);
    gd_remote_release_all(&h, &out);
    gd_remote_release_all(&h, &out);
    assert(strcmp(g_log, "P7,8 p7,8 ") == 0);

    uint16_t x = 65535, y = 0;
    gd_remote_area(1920, 0, 1920, 1080, 3840, 1080); /* the right one of two displays */
    gd_remote_area_map(&x, &y);
    assert(x == 65535 && y == 0);
    x = 0;
    gd_remote_area_map(&x, &y);
    assert(x == 32767);
    gd_remote_area(0, 0, 0, 0, 0, 0);
    x = 1234;
    gd_remote_area_map(&x, &y);
    assert(x == 1234);
}

/* ---- two devices ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "ra"}, g_b = {.name = "rb"};

static void on_devices(void *user) { gd_services_changed(atomic_load(&((side_t *)user)->services)); }

static void start_side(side_t *s) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
}

/* An action of "remote"; `packet` is the kind and the payload of one, or NULL. */
static int act(side_t *s, const char *action, const char *id, const char *packet, size_t len) {
    char b64[128], body[256], err[320] = "";
    if (packet) {
        EVP_EncodeBlock((unsigned char *)b64, (const unsigned char *)packet, (int)len);
        snprintf(body, sizeof(body), "{\"id\":\"%s\",\"packets\":[\"%s\"]}", id, b64);
    } else {
        snprintf(body, sizeof(body), "{\"id\":\"%s\"}", id);
    }
    tr_jv_t *v = tr_json_parse(body, strlen(body));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "remote", action, v, &out, err, sizeof(err));
    tr_json_free(v);
    tr_jb_free(&out);
    return status;
}

#define SEND(bytes) assert(act(&g_a, "events", b, bytes, sizeof(bytes) - 1) == 200)

/* The state of A's session, "" when none. */
static const char *session(const char *key) {
    static char value[32];
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(g_a.services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    const tr_jv_t *s = tr_jv_at(tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "remote"), "sessions"), 0);
    const tr_jv_t *v = tr_jv_get(s, key);
    if (tr_jv_is_int(v)) snprintf(value, sizeof(value), "%lld", (long long)tr_jv_i64(v, 0));
    else snprintf(value, sizeof(value), "%s", tr_jv_str(v, ""));
    tr_json_free(root);
    free(json);
    return value;
}

static void allow_remote(const char *id, bool on) {
    char body[128], err[128] = "";
    snprintf(body, sizeof(body), "{\"id\":\"%s\",\"op\":\"remote\",\"on\":%s}", id, on ? "true" : "false");
    tr_jv_t *v = tr_json_parse(body, strlen(body));
    assert(gd_services_friend(g_b.services, v, err, sizeof(err)) == 200);
    tr_json_free(v);
}

static void test_sessions(void) {
    start_side(&g_a);
    start_side(&g_b);
    char a[33], b[33];
    snprintf(a, sizeof(a), "%s", tr_nearby_id(g_a.n));
    snprintf(b, sizeof(b), "%s", tr_nearby_id(g_b.n));
    introduce(g_a.n, g_b.n);
    clear_log();

    /* A stranger is turned away without a question. */
    tr_nearby_prompt_t p;
    assert(act(&g_a, "events", b, "\x10\x05\x01", 3) == 409);
    assert(act(&g_a, "open", b, NULL, 0) == 200);
    WAIT(strcmp(session("state"), "closed") == 0);
    assert(strcmp(session("why"), "unpaired") == 0 && tr_nearby_prompts(g_b.n, &p, 1) == 0);

    /* A friend is asked about while `remote` is off, and let in once it is on. */
    tr_nearby_friend_t f = {.name = "ra", .type = "desktop"};
    memcpy(f.id, a, sizeof(f.id));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(g_b.n), &f));
    assert(act(&g_a, "open", b, NULL, 0) == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(strcmp(p.service, "remote") == 0 && tr_nearby_prompt_answer(g_b.n, p.id, true));
    WAIT(strcmp(session("state"), "open") == 0);
    assert(strcmp(session("why"), "") == 0 && atomic_load(&g_devices) == 1);

    /* Events arrive; what is held goes after a second of silence. */
    SEND("\x10\x05\x01");
    WAIT(logged("k28,1"));
    assert(!logged("k28,0"));
    WAIT(logged("k28,0"));
    SEND("\x11\x00\x05\xff\xfb");
    SEND("\x16\x01\x00\x0a\x00\x14"); /* a press that is not repeated */
    WAIT(logged("P10,20"));
    WAIT(logged("p10,20"));
    SEND("\x14" "aAб€");
    WAIT(strcmp(session("untyped"), "1") == 0);
    assert(logged("m5,-5") && logged("k30,1 k30,0 k42,1 k30,1 k30,0 k42,0 t1,0"));
    assert(act(&g_a, "events", b, "\x10\x05", 2) == 400);

    /* Turning the permission off releases at once and ends the session. */
    allow_remote(a, true);
    clear_log();
    SEND("\x15\x01\x02KeyC");
    SEND("\x12\x00\x01");
    SEND("\x20\x20\x01");
    WAIT(logged("b0,1") && atomic_load(&g_pads) == 1);
    allow_remote(a, false);
    assert(logged("k46,0") && logged("k29,0") && logged("b0,0") && atomic_load(&g_pads) == 0);
    assert(atomic_load(&g_devices) == 0);
    WAIT(strcmp(session("state"), "closed") == 0);
    assert(strcmp(session("why"), "permission") == 0);

    /* On: no question. "Stop" on the target ends it and releases. */
    allow_remote(a, true);
    assert(act(&g_a, "open", b, NULL, 0) == 200);
    WAIT(strcmp(session("state"), "open") == 0);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0);
    clear_log();
    SEND("\x10\x01\x01");
    WAIT(logged("k103,1"));
    assert(act(&g_b, "stop", a, NULL, 0) == 200 && logged("k103,0") && atomic_load(&g_devices) == 0);
    WAIT(strcmp(session("state"), "closed") == 0);

    /* Closing from the sender releases too. */
    assert(act(&g_a, "open", b, NULL, 0) == 200);
    WAIT(strcmp(session("state"), "open") == 0);
    clear_log();
    SEND("\x10\x02\x01");
    WAIT(logged("k108,1"));
    assert(act(&g_a, "close", b, NULL, 0) == 200);
    WAIT(logged("k108,0") && atomic_load(&g_devices) == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-remote-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    /* No notification of this test may reach the desktop. */
    FILE *f = fopen(in_root("notify-send"), "w");
    assert(f);
    fprintf(f, "#!/bin/sh\nexit 0\n");
    assert(fclose(f) == 0 && chmod(in_root("notify-send"), 0700) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_packets(FIXTURES "/remote-packets.json", 20);
    test_packets(FIXTURES "/remote-point.json", 8);
    test_held();
    test_point();
    test_sessions();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_remote_wire: ok");
    return 0;
}
