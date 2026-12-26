/* The chat service: its history on disk, and two devices talking. */

#include "test_nearby_util.h"

#include "services/gd_chat_store.h"
#include "services/gd_services.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define PEER "0123456789abcdef0123456789abcdef"

/* ---- the store ---- */

static void add(const char *dir, gd_chat_log_t *log, unsigned i) {
    char id[33];
    snprintf(id, sizeof(id), "%032x", i);
    assert(gd_chat_log_add(dir, log, id, false, GD_CHAT_NEW, i, "line"));
}

static void test_store(void) {
    const char *dir = in_root("store");
    assert(mkdir(dir, 0700) == 0);
    gd_chat_log_t log;
    assert(!gd_chat_log_load(dir, "../x", &log) && !gd_chat_log_load(dir, "../456789abcdef0123456789abcdef", &log));
    assert(!gd_chat_log_load(dir, "0123456789ABCDEF0123456789ABCDEF", &log));
    assert(gd_chat_log_load(dir, PEER, &log) && log.count == 0);
    for (unsigned i = 0; i < GD_CHAT_LINES_MAX; ++i) add(dir, &log, i);
    assert(log.count == GD_CHAT_LINES_MAX);
    add(dir, &log, GD_CHAT_LINES_MAX);
    assert(log.count == GD_CHAT_KEEP && log.lines == GD_CHAT_KEEP && log.msg[0].at == 201);
    gd_chat_log_free(&log);

    char path[600];
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, PEER);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    FILE *f = fopen(path, "a");
    assert(f && fputs("{broken\n{\"id\":\"x\"}\n{\"id\":\"cut", f) >= 0 && fclose(f) == 0);
    assert(gd_chat_log_load(dir, PEER, &log) && log.count == GD_CHAT_KEEP && log.lines == GD_CHAT_KEEP + 3);
    add(dir, &log, 5000); /* not glued to the cut line */
    gd_chat_log_free(&log);
    assert(gd_chat_log_load(dir, PEER, &log) && log.msg[log.count - 1].at == 5000);
    assert(gd_chat_log_delete(dir, &log) && log.count == 0 && stat(path, &st) != 0);
    gd_chat_log_free(&log);

    static char in[5 * GD_CHAT_TEXT_MAX], out[sizeof(in)];
    assert(gd_chat_text_clean("a\x01\tb\n\x7f\xc2\x85", 8, out) == 7 && strcmp(out, "a \tb\n  ") == 0);
    assert(!gd_chat_text_clean("", 0, out) && !gd_chat_text_clean("\xff", 1, out));
    assert(!gd_chat_text_clean("\xc0\xaf", 2, out) && !gd_chat_text_clean("\xed\xa0\x80", 3, out));
    for (size_t i = 0; i <= GD_CHAT_TEXT_MAX; ++i) memcpy(in + 4 * i, "\xf0\x9f\x91\xbb", 4);
    assert(gd_chat_text_clean(in, 4 * GD_CHAT_TEXT_MAX, out) == GD_CHAT_TEXT_MAX);
    assert(!gd_chat_text_clean(in, 4 * GD_CHAT_TEXT_MAX + 4, out));
    assert(gd_chat_text_cut(out, 2) == 8);
}

/* ---- two devices ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "ka"}, g_b = {.name = "kb"};

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_changed(atomic_load(&s->services));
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

static int act(side_t *s, const char *action, const char *id, const char *text) {
    tr_jb_t jb, out;
    tr_jb_init(&jb, 256);
    tr_jb_init(&out, 16);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", id);
    if (text) tr_jb_kv_str(&jb, "text", text);
    tr_jb_obj_end(&jb);
    char *json = tr_jb_take(&jb, NULL), err[128] = "";
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    int status = gd_services_action(s->services, "chat", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    free(json);
    return status;
}

/* "chat" of the state; the caller frees the whole tree. */
static const tr_jv_t *chat_state(side_t *s, tr_jv_t **root) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert((*root = tr_json_parse(json, strlen(json))));
    free(json);
    return tr_jv_get(tr_jv_get(*root, "services"), "chat");
}

/* Messages in the open thread of `s` that have `state`. */
static size_t count(side_t *s, const char *state) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(tr_jv_get(chat_state(s, &root), "open"), "messages");
    size_t n = 0;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        n += strcmp(tr_jv_str(tr_jv_get(tr_jv_at(list, i), "state"), ""), state) == 0;
    }
    tr_json_free(root);
    return n;
}

static size_t unread(side_t *s) {
    tr_jv_t *root;
    size_t n = (size_t)tr_jv_i64(tr_jv_get(tr_jv_at(tr_jv_get(chat_state(s, &root), "threads"), 0), "unread"), 0);
    tr_json_free(root);
    return n;
}

static size_t notices(void) {
    FILE *f = fopen(in_root("notices"), "r");
    size_t n = 0;
    for (int ch; f && (ch = getc(f)) != EOF;) n += ch == '\n';
    if (f) fclose(f);
    return n;
}

static void test_delivery(void) {
    start_side(&g_a);
    start_side(&g_b);
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    const char *a = tr_nearby_id(g_a.n), *b = tr_nearby_id(g_b.n);
    assert(act(&g_a, "send", "../x", "hi") == 400 && act(&g_a, "send", PEER, "hi") == 404);
    assert(act(&g_a, "send", b, "") == 400);
    assert(act(&g_a, "open", b, NULL) == 200);
    assert(act(&g_a, "send", b, "while you were away") == 200);
    assert(act(&g_a, "send", b, "and this") == 200);
    assert(count(&g_a, "waiting") == 2);

    introduce(g_a.n, g_b.n); /* it appears: what waits goes, oldest first */
    WAIT(count(&g_a, "delivered") == 2);
    assert(unread(&g_b) == 2);
    WAIT(notices() == 1); /* one notice in three seconds */
    assert(act(&g_b, "open", a, NULL) == 200 && count(&g_b, "read") == 2 && unread(&g_b) == 0);
    assert(act(&g_a, "send", b, "live") == 200);
    WAIT(count(&g_a, "delivered") == 3 && count(&g_b, "read") == 3);
    assert(notices() == 1); /* the page shows the thread */

    /* The history is read again after a restart, and the file is private. */
    char path[600];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", g_b.config, a);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    *strrchr(path, '/') = '\0';
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0700);

    assert(act(&g_b, "block", a, NULL) == 200);
    assert(act(&g_b, "send", a, "no") == 409);
    usleep(1200 * 1000); /* the channel ends on both sides */
    assert(act(&g_a, "send", b, "are you there?") == 200);
    usleep(500 * 1000);
    assert(count(&g_a, "waiting") == 1 && count(&g_b, "read") == 3);
    assert(act(&g_b, "unblock", a, NULL) == 200);
    assert(act(&g_a, "send", b, "again") == 200); /* both go now */
    WAIT(count(&g_a, "delivered") == 5);
    assert(act(&g_a, "clear", b, NULL) == 200 && count(&g_a, "delivered") == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

/* The same id twice is stored once and acknowledged twice: a sender that lost the
 * acknowledgement keeps the message as waiting and sends it again. */
static void test_repeat(void) {
    start_side(&g_a);
    start_side(&g_b);
    char a[33], b[33]; /* copies: A stops and starts again in between */
    snprintf(a, sizeof(a), "%s", tr_nearby_id(g_a.n));
    snprintf(b, sizeof(b), "%s", tr_nearby_id(g_b.n));
    assert(act(&g_a, "open", b, NULL) == 200 && act(&g_b, "open", a, NULL) == 200);
    assert(count(&g_b, "read") == 3 + 2);
    char path[600];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", g_a.config, b);
    stop_side(&g_a);
    FILE *f = fopen(path, "w"); /* one that B has, and A believes unsent */
    assert(f);
    char history[600];
    snprintf(history, sizeof(history), "%s/ghostdesk/chat/%s.jsonl", g_b.config, a);
    FILE *h = fopen(history, "r");
    char line[1024], id[33] = "";
    assert(h && fgets(line, sizeof(line), h) && sscanf(line, "{\"id\":\"%32[0-9a-f]", id) == 1 && fclose(h) == 0);
    fprintf(f, "{\"id\":\"%s\",\"out\":true,\"text\":\"while you were away\",\"at\":1,\"state\":\"waiting\"}\n", id);
    assert(fclose(f) == 0);
    start_side(&g_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200);
    WAIT(count(&g_a, "delivered") == 1);
    assert(count(&g_b, "read") == 5);
    stop_side(&g_a);
    stop_side(&g_b);
}

/* A stranger is asked about once. */
static void test_stranger(void) {
    g_a.name = "sa";
    g_b.name = "sb";
    start_side(&g_a);
    start_side(&g_b);
    char a[33], b[33];
    snprintf(a, sizeof(a), "%s", tr_nearby_id(g_a.n));
    snprintf(b, sizeof(b), "%s", tr_nearby_id(g_b.n));
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", b, "hello") == 200 && act(&g_a, "open", b, NULL) == 200);
    tr_nearby_prompt_t p;
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(strcmp(p.service, "chat") == 0 && strcmp(p.peer_id, a) == 0);
    assert(tr_nearby_prompt_answer(g_b.n, p.id, true));
    WAIT(count(&g_a, "delivered") == 1);
    stop_side(&g_a);
    stop_side(&g_b);
    start_side(&g_a);
    start_side(&g_b);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200 && act(&g_a, "send", b, "me again") == 200);
    WAIT(count(&g_a, "delivered") == 2);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

static int answer_page(side_t *s, const char *id, bool accept) {
    char json[96], err[128] = "";
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"accept\":%s}", id, accept ? "true" : "false");
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    int status = gd_services_prompt(s->services, body, err, sizeof(err));
    tr_json_free(body);
    return status;
}

static bool listed_blocked(side_t *s, const char *id) {
    tr_jv_t *root;
    const tr_jv_t *t = tr_jv_at(tr_jv_get(chat_state(s, &root), "threads"), 0);
    bool yes = strcmp(tr_jv_str(tr_jv_get(t, "id"), ""), id) == 0 && tr_jv_bool(tr_jv_get(t, "blocked"), false) &&
               tr_jv_str(tr_jv_get(t, "name"), "")[0];
    tr_json_free(root);
    return yes;
}

/* "Block" on a stranger's request is remembered, also after a restart. */
static void test_block_stranger(void) {
    g_a.name = "xa";
    g_b.name = "xb";
    start_side(&g_a);
    start_side(&g_b);
    char a[33], b[33];
    snprintf(a, sizeof(a), "%s", tr_nearby_id(g_a.n));
    snprintf(b, sizeof(b), "%s", tr_nearby_id(g_b.n));
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", b, "hello") == 200 && act(&g_a, "open", b, NULL) == 200);
    tr_nearby_prompt_t p;
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(answer_page(&g_b, p.id, false) == 200);
    assert(listed_blocked(&g_b, a));
    usleep(500 * 1000);
    assert(act(&g_a, "send", b, "again") == 200);
    usleep(500 * 1000);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0 && count(&g_a, "waiting") == 2);
    stop_side(&g_b);
    start_side(&g_b);
    assert(listed_blocked(&g_b, a));
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", b, "still?") == 200);
    usleep(500 * 1000);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0);
    assert(act(&g_b, "unblock", a, NULL) == 200);
    assert(act(&g_a, "send", b, "now?") == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(answer_page(&g_b, p.id, true) == 200);
    WAIT(count(&g_a, "delivered") == 4);
    stop_side(&g_a);
    stop_side(&g_b);
}

/* Shortens the 15 s of the chat service on one side. */
static void hurry(side_t *s) {
    for (size_t i = 0; i < s->n->service_count; ++i) {
        if (strcmp(s->n->services[i].name, "chat") != 0) continue;
        assert(s->n->services[i].quiet_ms == 15000);
        s->n->services[i].quiet_ms = 200;
    }
}

static tr_nearby_channel_t *open_channel(side_t *s) {
    tr_nearby_channel_t *c = NULL;
    pthread_mutex_lock(&s->n->mu);
    for (size_t i = 0; !c && i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (s->n->channels[i]) c = tr_nearby_channel_ref(s->n->channels[i]);
    }
    pthread_mutex_unlock(&s->n->mu);
    return c;
}

static bool connected(side_t *s) {
    tr_nearby_channel_t *c = open_channel(s);
    tr_nearby_channel_unref(c);
    return c != NULL;
}

/* A quiet channel closes; a message written then, or while it closes, goes over a new one. */
static void test_quiet(void) {
    g_a.name = "qa";
    g_b.name = "qb";
    start_side(&g_a);
    start_side(&g_b);
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    hurry(&g_a);
    hurry(&g_b);
    char b[33];
    snprintf(b, sizeof(b), "%s", tr_nearby_id(g_b.n));
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200 && act(&g_a, "send", b, "one") == 200);
    WAIT(count(&g_a, "delivered") == 1);
    WAIT(!connected(&g_a) && !connected(&g_b));
    assert(act(&g_a, "send", b, "two") == 200);
    WAIT(count(&g_a, "delivered") == 2);

    tr_nearby_channel_t *c = open_channel(&g_a);
    assert(c);
    tr_nearby_channel_close(c, "quiet");
    assert(act(&g_a, "send", b, "as it closes") == 200);
    tr_nearby_channel_unref(c);
    WAIT(count(&g_a, "delivered") == 3);
    stop_side(&g_a);
    stop_side(&g_b);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-chat-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    /* No notification of this test may reach the desktop. */
    FILE *f = fopen(in_root("notify-send"), "w");
    assert(f);
    fprintf(f, "#!/bin/sh\necho shown >> '%s'\n", in_root("notices"));
    assert(fclose(f) == 0 && chmod(in_root("notify-send"), 0700) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_store();
    test_delivery();
    test_repeat();
    test_stranger();
    test_block_stranger();
    test_quiet();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_chat: ok");
    return 0;
}
