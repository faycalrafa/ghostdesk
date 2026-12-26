/* Cast control between peers on loopback. PATH holds only a fake xdg-open, which notes the
 * address: no browser is opened and nothing leaves this computer. */

#include "test_nearby_util.h"

#include "services/gd_cast.h"
#include "services/gd_cast_net.h"
#include "test_cast_upstream.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "cast-a"}, g_b = {.name = "cast-b"}, g_c = {.name = "cast-c"};
static char g_opened[256], g_film[256];

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_t *services = atomic_load(&s->services);
    if (services) gd_services_changed(services);
}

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
    gd_services_web_dir(s->services, WEB_DIR);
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

static int act(side_t *s, const char *action, const char *body_text) {
    char err[200] = "";
    tr_jv_t *body = tr_json_parse(body_text, strlen(body_text));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "cast", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}

static int start_cast(const side_t *to, const char *what) {
    char body[512];
    snprintf(body, sizeof(body), "{\"devices\":[\"%s\"],\"what\":\"%s\"}", tr_nearby_id(to->n), what);
    return act(&g_a, "start", body);
}

static tr_jv_t *state(side_t *s) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    return root;
}

/* One field of the cast, or of its first receiver when `receiver`. */
static bool is(side_t *s, bool receiver, const char *key, const char *value) {
    tr_jv_t *root = state(s);
    const tr_jv_t *cast = tr_jv_get(tr_jv_get(root, "services"), "cast");
    if (receiver) cast = tr_jv_at(tr_jv_get(cast, "receivers"), 0);
    bool yes = strcmp(tr_jv_str(tr_jv_get(cast, key), ""), value) == 0;
    tr_json_free(root);
    return yes;
}

static size_t shown_here(side_t *s) {
    tr_jv_t *root = state(s);
    size_t n = tr_jv_len(tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "cast"), "playing_here"));
    tr_json_free(root);
    return n;
}

/* ---- the receiver's browser ---------------------------------------------------------------- */

typedef struct {
    uint16_t port;
    char path[96]; /* "/c/<token>/" */
} page_t;

/* Waits for the fake browser to be asked for the `nth` address. */
static page_t opened(int nth) {
    for (int i = 0;; ++i, usleep(1000)) {
        assert(i < 20000);
        FILE *f = fopen(g_opened, "r");
        char line[256] = "";
        int n = 0;
        while (f && n < nth && fgets(line, sizeof(line), f) && strchr(line, '\n')) ++n;
        if (f) fclose(f);
        if (n < nth) continue;
        page_t p = {0};
        unsigned port;
        assert(sscanf(line, "http://127.0.0.1:%u%95s", &port, p.path) == 2);
        assert(strlen(p.path) == 3 + 64 + 1);
        p.port = (uint16_t)port;
        return p;
    }
}

static answer_t page_ask(const page_t *p, const char *from, const char *what, const char *body) {
    char path[160], extra[64];
    snprintf(path, sizeof(path), "%s%s", p->path, what);
    snprintf(extra, sizeof(extra), "Origin: http://h:%u\r\n", p->port);
    return ask_from(from, p->port, body ? "POST" : "GET", path, body ? extra : NULL, body);
}

static int status_of(const page_t *p, const char *from, const char *what) {
    answer_t a = page_ask(p, from, what, NULL);
    free(a.body);
    return a.status;
}

static void say(const page_t *p, const char *body) {
    answer_t a = page_ask(p, "127.0.0.1", "state", body);
    assert(a.status == 204);
    free(a.body);
}

static tr_jv_t *clock_of(const page_t *p) {
    answer_t a = page_ask(p, "127.0.0.1", "clock", NULL);
    assert(a.status == 200);
    tr_jv_t *root = tr_json_parse((const char *)a.body, a.len);
    assert(root);
    free(a.body);
    return root;
}

/* ---- tests -------------------------------------------------------------------------------- */

static void test_clock(void) {
    gd_cast_clock_t k = {.playing = true};
    assert(gd_cast_clock_pos(&k, 5000) == 0); /* nobody has begun */
    k.started = true;
    k.at = 1000;
    assert(gd_cast_clock_pos(&k, 3500) == 2500);
    assert(gd_cast_clock_do(&k, "pause", 0, 3500) && gd_cast_clock_pos(&k, 9000) == 2500);
    assert(gd_cast_clock_do(&k, "seek", 60000, 9000) && gd_cast_clock_pos(&k, 9500) == 60000);
    assert(gd_cast_clock_do(&k, "play", 0, 10000) && gd_cast_clock_pos(&k, 11000) == 61000);
    k.dur = 62000;
    assert(gd_cast_clock_pos(&k, 99000) == 62000);
    assert(gd_cast_clock_do(&k, "play", 0, 99000) && gd_cast_clock_pos(&k, 99000) == 0);
    assert(gd_cast_clock_do(&k, "seek", 99000, 99000) && gd_cast_clock_pos(&k, 99000) == 62000);
    assert(!gd_cast_clock_do(&k, "seek", -1, 0) && !gd_cast_clock_do(&k, "jump", 0, 0));
}

static void test_cast_and_control(void) {
    assert(start_cast(&g_b, g_film) == 200);
    assert(start_cast(&g_b, g_film) == 409);
    page_t p = opened(1);
    WAIT(is(&g_a, true, "state", "waiting"));
    assert(shown_here(&g_b) == 1);

    /* Only the address of the connection is served. */
    assert(status_of(&p, "127.0.0.5", "") == 403 && status_of(&p, "127.0.0.5", "media") == 403);
    static const char *const files[] = {"", "cast.css", "cast.js", "ghost.js", "ghost.css", "hls.light.min.js"};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) assert(status_of(&p, "127.0.0.1", files[i]) == 200);
    answer_t a = page_ask(&p, "127.0.0.1", "media", NULL);
    assert(a.status == 200 && a.len == 5 && memcmp(a.body, "movie", 5) == 0);
    free(a.body);

    tr_jv_t *c = clock_of(&p);
    assert(!strcmp(tr_jv_str(tr_jv_get(c, "title"), ""), "film.mp4"));
    assert(!strcmp(tr_jv_str(tr_jv_get(c, "kind"), ""), "video") && !tr_jv_bool(tr_jv_get(c, "stop"), true));
    tr_json_free(c);

    say(&p, "{\"t\":\"state\",\"at\":\"playing\",\"pos\":0,\"dur\":600000}");
    WAIT(is(&g_a, true, "state", "playing"));
    say(&p, "{\"t\":\"cmd\",\"do\":\"seek\",\"pos\":120000}");
    say(&p, "{\"t\":\"cmd\",\"do\":\"pause\"}");
    c = clock_of(&p);
    int64_t pos = tr_jv_i64(tr_jv_get(c, "pos"), 0);
    assert(!tr_jv_bool(tr_jv_get(c, "playing"), true) && pos >= 120000 && pos < 125000);
    assert(tr_jv_i64(tr_jv_get(c, "dur"), 0) == 600000);
    tr_json_free(c);
    assert(act(&g_a, "cmd", "{\"do\":\"play\"}") == 200);
    c = clock_of(&p);
    assert(tr_jv_bool(tr_jv_get(c, "playing"), false));
    tr_json_free(c);
    say(&p, "{\"t\":\"state\",\"at\":\"format\",\"pos\":0}");
    WAIT(is(&g_a, true, "error", "cast-b cannot play this kind of file."));

    /* The page goes: after 10 s the receiver has left, and with the last one the cast ends. */
    const time_t quiet = time(NULL);
    WAIT(is(&g_a, true, "state", "closed"));
    assert(time(NULL) - quiet >= 9);
    assert(is(&g_a, true, "why", "left") && is(&g_a, false, "phase", "ended"));
    WAIT(shown_here(&g_b) == 0);
}

static void test_stop(void) {
    assert(start_cast(&g_b, g_film) == 200);
    page_t p = opened(2);
    WAIT(is(&g_a, true, "state", "waiting"));
    assert(act(&g_a, "stop", "{}") == 200);
    tr_jv_t *c = clock_of(&p); /* the page is told before the server goes */
    assert(tr_jv_bool(tr_jv_get(c, "stop"), false));
    tr_json_free(c);
    WAIT(shown_here(&g_b) == 0);
    usleep(2500 * 1000);
}

/* A device added while casting that does not allow it, then the only one is dropped. */
static void test_add_and_drop(void) {
    assert(start_cast(&g_b, g_film) == 200);
    (void)opened(3);
    WAIT(is(&g_a, true, "state", "waiting"));
    char body[96];
    snprintf(body, sizeof(body), "{\"device\":\"%s\"}", tr_nearby_id(g_c.n));
    assert(act(&g_a, "drop", body) == 404 && act(&g_a, "add", body) == 200);
    usleep(1500 * 1000);
    assert(is(&g_a, false, "phase", "casting"));
    snprintf(body, sizeof(body), "{\"device\":\"%s\"}", tr_nearby_id(g_b.n));
    assert(act(&g_a, "drop", body) == 200);
    WAIT(is(&g_a, false, "phase", "ended"));
    WAIT(shown_here(&g_b) == 0);
    assert(act(&g_a, "cmd", "{\"do\":\"play\"}") == 404);
    usleep(2500 * 1000);
}

/* A page in a background tab speaks seldom; a page being closed says so. */
static void test_hidden_page(void) {
    assert(start_cast(&g_b, g_film) == 200);
    page_t p = opened(4);
    WAIT(is(&g_a, true, "state", "waiting"));
    say(&p, "{\"t\":\"state\",\"at\":\"playing\",\"pos\":0,\"hidden\":true}");
    WAIT(is(&g_a, true, "state", "playing"));
    gd_cast_test_advance(11000);
    usleep(600 * 1000); /* the worker looks every 200 ms */
    assert(is(&g_a, true, "state", "playing") && is(&g_a, false, "phase", "casting"));
    gd_cast_test_advance(80000); /* 91 s of silence */
    WAIT(is(&g_a, true, "state", "closed"));
    assert(is(&g_a, true, "why", "left") && is(&g_a, false, "phase", "ended"));
    WAIT(shown_here(&g_b) == 0);
    usleep(2500 * 1000);

    assert(start_cast(&g_b, g_film) == 200);
    p = opened(5);
    WAIT(is(&g_a, true, "state", "waiting"));
    const time_t bye = time(NULL);
    say(&p, "{\"t\":\"bye\"}");
    WAIT(is(&g_a, false, "phase", "ended"));
    assert(time(NULL) - bye <= 2);
    assert(is(&g_a, true, "state", "closed") && is(&g_a, true, "why", "left"));
    WAIT(shown_here(&g_b) == 0);
    usleep(2500 * 1000);
}

static void test_refusals(const char *drm) {
    assert(start_cast(&g_b, "/nowhere/film.mp4") == 200);
    WAIT(is(&g_a, false, "phase", "failed"));
    assert(is(&g_a, false, "why", "unavailable") && is(&g_a, false, "error", "This file cannot be opened."));
    assert(start_cast(&g_b, drm) == 200);
    WAIT(is(&g_a, false, "phase", "failed"));
    assert(is(&g_a, false, "why", "drm"));
    assert(is(&g_a, false, "error", "This service protects its videos. They cannot be cast."));
    assert(start_cast(&g_b, "film.mp4") == 400);

    /* A device that does not know this one. */
    assert(start_cast(&g_c, g_film) == 200);
    WAIT(is(&g_a, true, "why", "unpaired"));
    assert(is(&g_a, false, "phase", "ended") && is(&g_a, true, "error", "cast-c does not allow this device."));
}

int main(void) {
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-cast-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_opened, sizeof(g_opened), "%s/opened", g_root);
    snprintf(g_film, sizeof(g_film), "%s/film.mp4", g_root);
    char tool[256];
    snprintf(tool, sizeof(tool), "%s/xdg-open", g_root);
    FILE *f = fopen(tool, "w");
    assert(f);
    fprintf(f, "#!/bin/sh\necho \"$1\" >> '%s'\n", g_opened);
    assert(fclose(f) == 0 && chmod(tool, 0700) == 0);
    assert(setenv("PATH", g_root, 1) == 0 && setenv("HOME", g_root, 1) == 0);
    assert((f = fopen(g_film, "w")) && fputs("movie", f) >= 0 && fclose(f) == 0);
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));

    test_clock();
    upstream_start();
    gd_cast_test_address("127.0.0.2", GD_CAST_ADDR_PUBLIC);
    start_side(&g_a);
    start_side(&g_b);
    start_side(&g_c);
    introduce(g_a.n, g_b.n);
    introduce(g_a.n, g_c.n);
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    test_cast_and_control();
    test_stop();
    test_add_and_drop();
    test_hidden_page();
    char drm[128];
    snprintf(drm, sizeof(drm), "%s/drm.m3u8", g_public);
    test_refusals(drm);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    upstream_stop();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_cast: ok");
    return 0;
}
