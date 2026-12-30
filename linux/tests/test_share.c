/* cap-exception: one scenario with its peers; a second file would repeat all of them. */
/* Peers on loopback: "a" shares, "b" looks with the whole feature, "c" is a stranger, and "d" is
 * a paired peer that sends whatever it likes. Every file is in one temporary folder, which is
 * also the home folder of the test. */

#include "test_nearby_util.h"

#include "services/gd_services.h"
#include "services/gd_share_fs.h"
#include "services/gd_transfer_log.h"

#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define BIG (64u << 20)

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "sa"}, g_b = {.name = "sb"}, g_c = {.name = "sc"}, g_d = {.name = "sd"};
static char g_share[320];

static const char *in(const char *rel) {
    static char bufs[8][640];
    static unsigned next;
    char *b = bufs[next++ % 8];
    snprintf(b, sizeof(bufs[0]), "%s/%s", g_share, rel);
    return b;
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static bool exists(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0;
}

static size_t parts(const char *dir) {
    DIR *d = opendir(dir);
    assert(d);
    size_t n = 0;
    struct dirent *e;
    while ((e = readdir(d))) n += !strncmp(e->d_name, ".ghostdesk", 10);
    closedir(d);
    return n;
}

/* ---- the sides ---- */

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_changed(atomic_load(&s->services));
}

static void start_side(side_t *s, bool services) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = services ? on_devices : NULL, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    if (services) {
        atomic_store(&s->services, gd_services_new(s->n, s->trust));
        assert(s->services);
    }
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

/* ---- the page ---- */

static int act(side_t *s, const char *action, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int act(side_t *s, const char *action, const char *fmt, ...) {
    char text[2048], err[128] = "";
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    tr_jv_t *body = tr_json_parse(text, strlen(text));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "folder", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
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

/* "a.b" below the state of the service, as text. */
static const char *peek(side_t *s, const char *a, const char *b) {
    static char out[4][256];
    static unsigned next;
    char *o = out[next++ % 4];
    tr_jv_t *root = state(s);
    const tr_jv_t *v = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "folder"), a);
    if (b) v = tr_jv_get(v, b);
    if (tr_jv_is_arr(v)) snprintf(o, 256, "%zu", tr_jv_len(v));
    else if (tr_jv_is_bool(v)) snprintf(o, 256, "%d", tr_jv_bool(v, false));
    else snprintf(o, 256, "%s", tr_jv_str(v, ""));
    tr_json_free(root);
    return o;
}

#define IS(s, a, b, want) WAIT(strcmp(peek(s, a, b), want) == 0)

static void share_id(char id[17]) {
    tr_jv_t *root = state(&g_a);
    const tr_jv_t *list = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "folder"), "shares");
    snprintf(id, 17, "%s", tr_jv_str(tr_jv_get(tr_jv_at(list, 0), "id"), ""));
    tr_json_free(root);
}

/* Lists a folder and waits for the answer. */
static void show(const char *id, const char *path) {
    assert(act(&g_b, "list", "{\"share\":\"%s\",\"path\":\"%s\"}", id, path) == 200);
    IS(&g_b, "visit", "loading", "0");
}

static void refused(const char *id, const char *what, const char *more) {
    assert(act(&g_b, what, "{\"share\":\"%s\"%s}", id, more) == 200);
    IS(&g_b, "visit", "working", "0");
    IS(&g_b, "visit", "note", "permission");
}

static void level(const char *id, const char *word) {
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"%s\"}", id, word) == 200);
    for (int i = 0;; ++i, usleep(10 * 1000)) { /* the other side hears of it */
        tr_jv_t *root = state(&g_b);
        const tr_jv_t *visit = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "folder"), "visit");
        bool same = !strcmp(tr_jv_str(tr_jv_get(tr_jv_at(tr_jv_get(visit, "shares"), 0), "level"), ""), word);
        tr_json_free(root);
        if (same) break;
        assert(i < 500);
    }
}

/* ---- the peer that sends what it likes ---- */

static struct {
    pthread_mutex_t mu;
    _Atomic(tr_nearby_channel_t *) ch;
    atomic_int closed, shares;
    atomic_bool hold; /* takes nothing more for now */
    atomic_long bytes;
    char last[65536];
    int count;
} D = {.mu = PTHREAD_MUTEX_INITIALIZER};

static tr_nearby_verdict_t d_judge(void *u, const tr_nearby_service_ask_t *ask, const char **reason, char **args) {
    (void)u, (void)ask, (void)args;
    *reason = "off";
    return TR_NEARBY_TURN_AWAY;
}

static void d_open(void *u, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask, const tr_jv_t *args) {
    (void)u, (void)ask;
    D.shares = (int)tr_jv_len(tr_jv_get(args, "shares"));
    atomic_store(&D.ch, tr_nearby_channel_ref(ch));
}

static void d_packet(void *u, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)u, (void)ch;
    while (atomic_load(&D.hold)) usleep(1000);
    if (kind == 0x40) {
        atomic_fetch_add(&D.bytes, (long)len);
        return;
    }
    assert(kind == TR_NEARBY_PACKET_JSON && len < sizeof(D.last));
    if (len > 14 && !memcmp(data, "{\"t\":\"shares\"", 13)) return;
    pthread_mutex_lock(&D.mu);
    memcpy(D.last, data, len);
    D.last[len] = '\0';
    D.count++;
    pthread_mutex_unlock(&D.mu);
}

static void d_close(void *u, tr_nearby_channel_t *ch, const char *reason) {
    (void)u, (void)ch, (void)reason;
    atomic_fetch_add(&D.closed, 1);
}

static void d_connect(void) {
    char id[17], err[128];
    atomic_store(&D.ch, NULL);
    assert(tr_nearby_channel_open(g_d.n, tr_nearby_id(g_a.n), "folder", "{}", NULL, id, err, sizeof(err)));
    WAIT(atomic_load(&D.ch) != NULL);
}

static void d_disconnect(void) {
    int before = D.closed;
    tr_nearby_channel_close(D.ch, "ended");
    WAIT(D.closed > before);
    tr_nearby_channel_unref(D.ch);
}

static int d_seen(void) {
    pthread_mutex_lock(&D.mu);
    int n = D.count;
    pthread_mutex_unlock(&D.mu);
    return n;
}

static void d_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void d_send(const char *fmt, ...) {
    char text[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    assert(tr_nearby_channel_send(D.ch, TR_NEARBY_PACKET_JSON, text, (size_t)n, false));
}

/* Waits for answer number `n` + 1 and checks that it has `want` in it. */
static void d_expect(int n, const char *want) {
    WAIT(d_seen() > n);
    pthread_mutex_lock(&D.mu);
    if (!strstr(D.last, want)) {
        fprintf(stderr, "got %s, want %s\n", D.last, want);
        abort();
    }
    pthread_mutex_unlock(&D.mu);
}

#define ASK(want, ...)        \
    do {                      \
        int n_ = d_seen();    \
        d_send(__VA_ARGS__);  \
        d_expect(n_, want);   \
    } while (0)

/* ---- the cases ---- */

/* A stand-in dialog: the files it names reach the page; a line that is no path spoils all. */
static void test_pick_files(void) {
    for (int i = 0; i < 2; ++i) {
        FILE *fake = fopen(in_root("zenity"), "w");
        assert(fake && fputs(i ? "#!/bin/sh\nprintf '/a\\nb\\n'\n" : "#!/bin/sh\nprintf '/a\\n/b c\\n'\n", fake) >= 0);
        assert(fclose(fake) == 0 && chmod(in_root("zenity"), 0700) == 0 && act(&g_a, "pick", "{\"files\":true}") == 200);
        IS(&g_a, "pick", "state", i ? "idle" : "done");
        IS(&g_a, "pick", "files", i ? "0" : "2");
    }
    assert(unlink(in_root("zenity")) == 0);
}
static void test_looking(const char *id) {
    const char *b = tr_nearby_id(g_b.n);
    /* A stranger gets nothing at all. */
    assert(act(&g_c, "browse", "{\"device\":\"%s\"}", tr_nearby_id(g_a.n)) == 200);
    IS(&g_c, "visit", "why", "unpaired");
    /* A device that is not ticked sees nothing, and that is no error. */
    assert(act(&g_b, "browse", "{\"device\":\"%s\"}", tr_nearby_id(g_a.n)) == 200);
    IS(&g_b, "visit", "state", "open");
    IS(&g_b, "visit", "shares", "0");
    assert(act(&g_b, "list", "{\"share\":\"%s\",\"path\":\"\"}", id) == 404);
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"devices\":[\"%s\"]}", id, tr_nearby_id(g_c.n)) == 400);
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"devices\":[\"%s\"]}", id, b) == 200);
    IS(&g_b, "visit", "shares", "1");
    show(id, "");
    IS(&g_b, "visit", "entries", "2"); /* the file and the folder, no link */
    assert(act(&g_b, "list", "{\"share\":\"%s\",\"path\":\"..\"}", id) == 400);

    assert(act(&g_b, "get", "{\"share\":\"%s\",\"path\":\"hello.txt\"}", id) == 200);
    IS(&g_b, "transfer", "state", "done");
    char path[320], got[16] = "";
    snprintf(path, sizeof(path), "%s/hello.txt", g_down);
    FILE *f = fopen(path, "r");
    assert(f && fread(got, 1, sizeof(got), f) == 5 && !strcmp(got, "hello"));
    fclose(f);
    assert(act(&g_b, "get", "{\"share\":\"%s\",\"path\":\"passwd\"}", id) == 200);
    IS(&g_b, "transfer", "state", "failed");
    IS(&g_b, "transfer", "why", "missing");
}

static void test_levels(const char *id) {
    const char *local = make_file("up.bin", 700 * 1024);
    char put[400];
    snprintf(put, sizeof(put), "{\"share\":\"%%s\",\"path\":\"box\",\"files\":[\"%s\"]}", local);

    /* read */
    assert(act(&g_b, "put", put, id) == 200);
    IS(&g_b, "transfer", "why", "permission");
    refused(id, "mkdir", ",\"path\":\"box/new\"");
    refused(id, "rename", ",\"path\":\"hello.txt\",\"to\":\"x\"");
    refused(id, "delete", ",\"path\":\"hello.txt\"");
    assert(!exists(in("box/up.bin")) && !exists(in("box/new")) && exists(in("hello.txt")) && parts(in("box")) == 0);

    level(id, "add");
    assert(act(&g_b, "put", put, id) == 200);
    IS(&g_b, "transfer", "state", "done");
    assert_saved(local, "../home/Shared/box/up.bin");
    assert(act(&g_b, "put", put, id) == 200);
    IS(&g_b, "transfer", "state", "done");
    assert(exists(in("box/up (2).bin")));
    show(id, "box");
    assert(act(&g_b, "mkdir", "{\"share\":\"%s\",\"path\":\"box/new\"}", id) == 200);
    IS(&g_b, "visit", "entries", "3");
    refused(id, "rename", ",\"path\":\"hello.txt\",\"to\":\"x\"");
    refused(id, "delete", ",\"path\":\"box/new\"");

    level(id, "full");
    assert(act(&g_b, "rename", "{\"share\":\"%s\",\"path\":\"box/up (2).bin\",\"to\":\"box/two\"}", id) == 200);
    IS(&g_b, "visit", "working", "0");
    assert(exists(in("box/two")));
    assert(act(&g_b, "delete", "{\"share\":\"%s\",\"path\":\"box\"}", id) == 200);
    IS(&g_b, "visit", "note", "exists");
    assert(act(&g_b, "delete", "{\"share\":\"%s\",\"path\":\"box\",\"recursive\":true}", id) == 200);
    IS(&g_b, "visit", "working", "0");
    assert(!exists(in("box")));
    assert(mkdir(in("box"), 0700) == 0);
}

/* What the page would never send. */
static void test_hostile(const char *id) {
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"add\",\"devices\":[\"%s\",\"%s\"]}", id, tr_nearby_id(g_b.n),
               tr_nearby_id(g_d.n)) == 200);
    d_connect();
    assert(D.shares == 1);
    static const char *const bad[] = {"..",       "../../etc/passwd", "/etc/passwd", "box/../..", "a\\nb",
                                      "a\\u0000b", "box//x",           "./hello.txt",
                                      "box/.ghostdesk-0123456789abcdef.part"};
    static const char *const verbs[] = {"list", "get", "mkdir"};
    int r = 1;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        for (size_t v = 0; v < 3; ++v, ++r) {
            ASK("\"why\":\"name\"", "{\"t\":\"%s\",\"r\":%d,\"share\":\"%s\",\"path\":\"%s\"}", verbs[v], r, id, bad[i]);
        }
        ASK("\"why\":\"name\"", "{\"t\":\"put\",\"r\":%d,\"share\":\"%s\",\"path\":\"%s\",\"size\":1}", r++, id, bad[i]);
    }
    ASK("\"why\":\"missing\"", "{\"t\":\"get\",\"r\":90,\"share\":\"%s\",\"path\":\"passwd\"}", id);
    ASK("\"why\":\"missing\"", "{\"t\":\"get\",\"r\":91,\"share\":\"%s\",\"path\":\"out/secret\"}", id);
    ASK("\"why\":\"missing\"", "{\"t\":\"get\",\"r\":92,\"share\":\"%s\",\"path\":\"pipe\"}", id);
    ASK("\"why\":\"name\"", "{\"t\":\"play\",\"r\":80,\"share\":\"%s\",\"path\":\"../secret\"}", id);
    ASK("\"why\":\"missing\"", "{\"t\":\"play\",\"r\":81,\"share\":\"%s\",\"path\":\"out/secret\"}", id);
    /* This test links no cast service. */
    ASK("\"why\":\"missing\"", "{\"t\":\"play\",\"r\":82,\"share\":\"%s\",\"path\":\"hello.txt\"}", id);
    ASK("\"why\":\"permission\"", "{\"t\":\"get\",\"r\":93,\"share\":\"0000000000000000\",\"path\":\"hello.txt\"}");
    /* "add" cannot replace, rename or delete, however it is asked. */
    ASK("\"why\":\"permission\"",
        "{\"t\":\"put\",\"r\":94,\"share\":\"%s\",\"path\":\"hello.txt\",\"size\":1,\"replace\":true}", id);
    ASK("\"why\":\"permission\"", "{\"t\":\"delete\",\"r\":95,\"share\":\"%s\",\"path\":\"box\",\"recursive\":true}",
        id);
    ASK("\"why\":\"permission\"", "{\"t\":\"rename\",\"r\":96,\"share\":\"%s\",\"path\":\"box\",\"to\":\"y\"}", id);
    ASK("\"why\":\"storage\"", "{\"t\":\"put\",\"r\":97,\"share\":\"%s\",\"path\":\"box/n\",\"size\":-1}", id);
    ASK("\"why\":\"space\"", "{\"t\":\"put\",\"r\":98,\"share\":\"%s\",\"path\":\"box/n\",\"size\":9007199254740991}",
        id);

    /* One transfer at a time; more bytes than announced end it. */
    ASK("\"t\":\"ready\"", "{\"t\":\"put\",\"r\":100,\"share\":\"%s\",\"path\":\"box/n\",\"size\":4}", id);
    ASK("\"why\":\"busy\"", "{\"t\":\"get\",\"r\":101,\"share\":\"%s\",\"path\":\"hello.txt\"}", id);
    int n = d_seen();
    assert(tr_nearby_channel_send(D.ch, 0x40, "12345", 5, false));
    d_expect(n, "\"why\":\"storage\"");
    assert(!exists(in("box/n")) && parts(in("box")) == 0);
    /* Fewer bytes than announced. */
    ASK("\"t\":\"ready\"", "{\"t\":\"put\",\"r\":102,\"share\":\"%s\",\"path\":\"box/n\",\"size\":4}", id);
    assert(tr_nearby_channel_send(D.ch, 0x40, "12", 2, false));
    ASK("\"why\":\"storage\"", "{\"t\":\"end\",\"r\":102}");
    assert(!exists(in("box/n")) && parts(in("box")) == 0);
    /* Cancelled, and broken off with the channel. */
    ASK("\"t\":\"ready\"", "{\"t\":\"put\",\"r\":103,\"share\":\"%s\",\"path\":\"box/n\",\"size\":4}", id);
    WAIT(parts(in("box")) == 1);
    d_send("{\"t\":\"cancel\",\"r\":103}");
    WAIT(parts(in("box")) == 0);
    ASK("\"t\":\"ready\"", "{\"t\":\"put\",\"r\":104,\"share\":\"%s\",\"path\":\"box/n\",\"size\":4}", id);
    assert(tr_nearby_channel_send(D.ch, 0x40, "12", 2, false));
    d_disconnect();
    WAIT(parts(in("box")) == 0);
    assert(!exists(in("box/n")));

    /* A level taken back ends an upload within a second, without another packet. */
    d_connect();
    ASK("\"t\":\"ready\"", "{\"t\":\"put\",\"r\":1,\"share\":\"%s\",\"path\":\"box/n\",\"size\":4}", id);
    n = d_seen();
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"read\"}", id) == 200);
    int64_t before = soon();
    d_expect(n, "\"why\":\"permission\"");
    assert(soon() - before < 1000 && parts(in("box")) == 0);

    /* Unticked: the next request is refused, and a running download ends. */
    FILE *f = fopen(in("big"), "w");
    assert(f && ftruncate(fileno(f), BIG) == 0 && fclose(f) == 0);
    n = d_seen();
    atomic_store(&D.hold, true);
    atomic_store(&D.bytes, 0);
    d_send("{\"t\":\"get\",\"r\":2,\"share\":\"%s\",\"path\":\"big\"}", id);
    usleep(200 * 1000);
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"devices\":[\"%s\"]}", id, tr_nearby_id(g_b.n)) == 200);
    usleep(500 * 1000);
    atomic_store(&D.hold, false);
    d_expect(n + 1, "\"why\":\"permission\"");
    assert(atomic_load(&D.bytes) < (long)BIG);
    ASK("\"why\":\"permission\"", "{\"t\":\"list\",\"r\":3,\"share\":\"%s\",\"path\":\"\"}", id);
    d_disconnect();
}

/* The visitor's side of a share that goes away. */
static void test_removed(const char *id) {
    assert(act(&g_b, "get", "{\"share\":\"%s\",\"path\":\"big\"}", id) == 200);
    assert(act(&g_b, "cancel", "{}") == 200);
    IS(&g_b, "transfer", "state", "cancelled");
    assert(act(&g_a, "remove", "{\"id\":\"%s\"}", id) == 200);
    IS(&g_b, "visit", "shares", "0");
    IS(&g_b, "visit", "share", "");
    assert(clean_downloads() == 0); /* the cancelled one left nothing */
}

/* Who shares with this computer: asked while the page looks, and kept. */
static void test_look(const char *id) {
    IS(&g_b, "from", NULL, "0"); /* nobody asked for it yet */
    assert(act(&g_b, "look", "{}") == 200);
    IS(&g_b, "from", NULL, "1");
    tr_jv_t *root = state(&g_b);
    const tr_jv_t *one = tr_jv_at(tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "folder"), "from"), 0);
    assert(!strcmp(tr_jv_str(tr_jv_get(one, "id"), ""), tr_nearby_id(g_a.n)) && tr_jv_bool(tr_jv_get(one, "online"), false));
    assert(!strcmp(tr_jv_str(tr_jv_at(tr_jv_get(one, "folders"), 0), ""), "Stuff"));
    tr_json_free(root);
    IS(&g_b, "visit", "state", "open"); /* the folder that is open is not disturbed */
    assert(act(&g_c, "look", "{}") == 200);
    usleep(1500 * 1000);
    assert(!strcmp(peek(&g_c, "from", NULL), "0")); /* a stranger is not asked */
    (void)id;
}

/* What the list of transfers knows of a download, and getting it once more from there. */
static void test_again(const char *id) {
    char err[128] = "", tid[64] = "", where[1024];
    (void)clean_downloads();
    assert(act(&g_b, "get", "{\"share\":\"%s\",\"path\":\"hello.txt\"}", id) == 200);
    IS(&g_b, "transfer", "state", "done");
    assert(clean_downloads() == 1);
    gd_transfer_log_t *log = gd_services_transfers(atomic_load(&g_b.services));
    tr_jv_t *root = state(&g_b);
    const tr_jv_t *list = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "transfers"), "list");
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *t = tr_jv_at(list, i);
        assert(!strcmp(tr_jv_str(tr_jv_get(t, "kind"), ""), "folder"));
        if (!strcmp(tr_jv_str(tr_jv_get(t, "state"), ""), "done") && !tr_jv_bool(tr_jv_get(t, "out"), true)) {
            snprintf(tid, sizeof(tid), "%s", tr_jv_str(tr_jv_get(t, "id"), ""));
        }
    }
    const size_t before = tr_jv_len(list);
    tr_json_free(root);
    assert(tid[0] && gd_transfer_log_where(log, tid, where) && strstr(where, "/hello.txt"));
    char text[128];
    snprintf(text, sizeof(text), "{\"id\":\"%s\"}", tid);
    for (int open = 1; open >= 0; --open) { /* with the folder open, and from nothing */
        if (!open) {
            assert(act(&g_b, "browse", "{\"device\":\"%s\"}", tr_nearby_id(g_d.n)) != 0);
        }
        tr_jv_t *body = tr_json_parse(text, strlen(text));
        tr_jb_t out;
        tr_jb_init(&out, 16);
        assert(gd_services_action(g_b.services, "transfers", "again", body, &out, err, sizeof(err)) == 200);
        tr_json_free(body), tr_jb_free(&out);
        WAIT(access(where, F_OK) == 0);
        IS(&g_b, "transfer", "state", "done");
        if (open) assert(clean_downloads() == 1); /* the last one stays, for the tests that follow */
    }
    root = state(&g_b); /* the same entry, not two more */
    assert(tr_jv_len(tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "transfers"), "list")) == before);
    tr_json_free(root);
}

/* ---- a slow disk ---- */

static atomic_bool g_block;
static atomic_int g_waiting, g_asked;
static int g_stop_at; /* the ask of a delete that waits */

/* Inside a listing of "slow", and inside a delete. */
static void slow(const char *rel) {
    if (rel ? strcmp(rel, "slow") != 0 : atomic_fetch_add(&g_asked, 1) + 1 != g_stop_at) return;
    atomic_fetch_add(&g_waiting, 1);
    while (atomic_load(&g_block)) usleep(1000);
}

#define SOON(cond)                  \
    do {                            \
        const int64_t t_ = soon();  \
        cond;                       \
        assert(soon() - t_ < 200);  \
    } while (0)

/* While one device waits for the disk, another one and this computer's page go on. */
static void test_slow_disk(const char *id) {
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"full\",\"devices\":[\"%s\",\"%s\"]}", id, tr_nearby_id(g_b.n),
               tr_nearby_id(g_d.n)) == 200);
    assert(mkdir(in("slow"), 0700) == 0);
    d_connect();
    gd_share_test_hook(slow);
    atomic_store(&g_block, true);
    int n = d_seen();
    d_send("{\"t\":\"list\",\"r\":1,\"share\":\"%s\",\"path\":\"slow\"}", id);
    WAIT(atomic_load(&g_waiting) == 1);
    SOON(show(id, ""));
    assert(act(&g_b, "get", "{\"share\":\"%s\",\"path\":\"hello.txt\"}", id) == 200);
    SOON(IS(&g_b, "transfer", "state", "done"));
    SOON(tr_json_free(state(&g_a)));
    assert(d_seen() == n && clean_downloads() == 2); /* this hello.txt and the first one */
    atomic_store(&g_block, false);
    d_expect(n, "\"t\":\"entries\"");

    /* A share taken away stops a delete that is under way: 130 entries are asked about twice in
     * the count and twice while they go. */
    assert(mkdir(in("many"), 0700) == 0);
    for (int i = 0; i < 130; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "many/%d", i);
        write_file(in(name), "x");
    }
    g_stop_at = 3;
    atomic_store(&g_asked, 0);
    atomic_store(&g_waiting, 0);
    atomic_store(&g_block, true);
    n = d_seen();
    d_send("{\"t\":\"delete\",\"r\":2,\"share\":\"%s\",\"path\":\"many\",\"recursive\":true}", id);
    WAIT(atomic_load(&g_waiting) == 1);
    const int64_t before = soon();
    SOON(assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"read\"}", id) == 200));
    atomic_store(&g_block, false);
    d_expect(n, "\"why\":\"permission\"");
    assert(soon() - before < 1000 && exists(in("many")));
    gd_share_test_hook(NULL);
    d_disconnect();
}

/* ---- ten devices at once ---- */

#define CROWD 10

typedef struct {
    side_t side;
    char name[8];
    _Atomic(tr_nearby_channel_t *) ch;
    atomic_int done;
} member_t;

static void m_open(void *u, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask, const tr_jv_t *args) {
    (void)ask, (void)args;
    atomic_store(&((member_t *)u)->ch, tr_nearby_channel_ref(ch));
}

/* Counts the answers that end a request. */
static void m_packet(void *u, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)ch;
    char text[64];
    snprintf(text, sizeof(text), "%.*s", (int)len, (const char *)data);
    if (kind != TR_NEARBY_PACKET_JSON || strstr(text, "\"shares\"") || strstr(text, "\"ready\"")) return;
    assert(!strstr(text, "\"no\""));
    atomic_fetch_add(&((member_t *)u)->done, 1);
}

static void m_close(void *u, tr_nearby_channel_t *ch, const char *reason) { (void)u, (void)ch, (void)reason; }

static void m_send(member_t *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void m_send(member_t *m, const char *fmt, ...) {
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    assert(tr_nearby_channel_send(m->ch, TR_NEARBY_PACKET_JSON, text, (size_t)n, false));
}

static void test_crowd(const char *id) {
    static member_t crowd[CROWD];
    char ids[CROWD * (TR_NEARBY_ID_LEN + 3) + 1] = "";
    for (int i = 0; i < CROWD; ++i) {
        member_t *m = &crowd[i];
        snprintf(m->name, sizeof(m->name), "m%d", i);
        m->side.name = m->name;
        start_side(&m->side, false);
        const tr_nearby_service_t service = {.name = "folder", .judge = d_judge, .on_open = m_open,
                                             .on_packet = m_packet, .on_close = m_close, .user = m};
        assert(tr_nearby_service_add(m->side.n, &service));
        pair(&g_a, &m->side);
        pair(&m->side, &g_a);
        introduce(m->side.n, g_a.n);
        snprintf(ids + strlen(ids), sizeof(ids) - strlen(ids), "%s\"%s\"", i ? "," : "", tr_nearby_id(m->side.n));
    }
    assert(setenv("XDG_CONFIG_HOME", g_a.config, 1) == 0);
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"level\":\"full\",\"devices\":[%s]}", id, ids) == 200);
    for (int i = 0; i < CROWD; ++i) {
        char channel[17], err[128];
        assert(tr_nearby_channel_open(crowd[i].side.n, tr_nearby_id(g_a.n), "folder", "{}", NULL, channel, err,
                                      sizeof(err)));
        WAIT(atomic_load(&crowd[i].ch) != NULL); /* one handshake at a time; then all together */
    }
    for (int i = 0; i < CROWD; ++i) {
        member_t *m = &crowd[i];
        m_send(m, "{\"t\":\"list\",\"r\":1,\"share\":\"%s\",\"path\":\"many\"}", id);
        m_send(m, "{\"t\":\"put\",\"r\":2,\"share\":\"%s\",\"path\":\"box/c%d\",\"size\":4}", id, i);
        assert(tr_nearby_channel_send(m->ch, 0x40, "1234", 4, false));
        m_send(m, "{\"t\":\"end\",\"r\":2}");
        m_send(m, "{\"t\":\"get\",\"r\":3,\"share\":\"%s\",\"path\":\"hello.txt\"}", id);
    }
    /* "entries", "ok", "file" and "end" */
    for (int i = 0; i < CROWD; ++i) WAIT(atomic_load(&crowd[i].done) == 4);
    for (int i = 0; i < CROWD; ++i) {
        tr_nearby_channel_close(crowd[i].ch, "ended");
        tr_nearby_channel_unref(crowd[i].ch);
        stop_side(&crowd[i].side);
    }
    assert(act(&g_a, "edit", "{\"id\":\"%s\",\"devices\":[\"%s\"]}", id, tr_nearby_id(g_b.n)) == 200);
    IS(&g_b, "visit", "shares", "1");
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-share-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert(setenv("HOME", in_root("home"), 1) == 0 && mkdir(in_root("home"), 0700) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* no notify-send or kdialog: nothing reaches this desktop */
    snprintf(g_share, sizeof(g_share), "%s", in_root("home/Shared"));
    assert(mkdir(g_share, 0700) == 0 && mkdir(in("box"), 0700) == 0);
    write_file(in("hello.txt"), "hello");
    write_file(in_root("secret"), "secret");
    assert((g_transfer = tr_transfer_create()));
    start_side(&g_a, true);
    start_side(&g_b, true);
    start_side(&g_c, true);
    start_side(&g_d, false);
    const tr_nearby_service_t raw = {.name = "folder", .judge = d_judge, .on_open = d_open, .on_packet = d_packet,
                                     .on_close = d_close};
    assert(tr_nearby_service_add(g_d.n, &raw));
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    pair(&g_a, &g_d);
    pair(&g_d, &g_a);
    introduce(g_a.n, g_b.n);
    introduce(g_b.n, g_a.n);
    introduce(g_c.n, g_a.n);
    introduce(g_d.n, g_a.n);
    assert(setenv("XDG_CONFIG_HOME", g_a.config, 1) == 0);

    /* What must not be shared cannot be added. */
    assert(act(&g_a, "add", "{\"path\":\"/\",\"name\":\"x\",\"level\":\"read\"}") == 400);
    assert(act(&g_a, "add", "{\"path\":\"%s\",\"name\":\"x\",\"level\":\"read\"}", in_root("home")) == 400);
    assert(act(&g_a, "add", "{\"path\":\"%s\",\"name\":\"x\",\"level\":\"read\"}", g_a.config) == 400);
    assert(act(&g_a, "add", "{\"path\":\"%s\",\"name\":\"\",\"level\":\"read\"}", g_share) == 400);
    assert(act(&g_a, "add", "{\"path\":\"%s\",\"name\":\"x\",\"level\":\"all\"}", g_share) == 400);
    assert(act(&g_a, "pick", "{}") == 503), test_pick_files();
    assert(symlink("/etc/passwd", in("passwd")) == 0 && symlink(g_root, in("out")) == 0);
    assert(mkfifo(in("pipe"), 0600) == 0);
    assert(act(&g_a, "add", "{\"path\":\"%s\",\"name\":\"Stuff\",\"level\":\"read\"}", g_share) == 200);
    char file[320], id[17];
    snprintf(file, sizeof(file), "%s/ghostdesk/shares.json", g_a.config);
    struct stat st;
    assert(stat(file, &st) == 0 && (st.st_mode & 0777) == 0600);
    share_id(id);

    test_looking(id);
    test_look(id);
    test_again(id);
    test_levels(id);
    test_hostile(id);
    test_slow_disk(id);
    test_crowd(id);
    test_removed(id);

    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    stop_side(&g_d);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_share: ok");
    return 0;
}
