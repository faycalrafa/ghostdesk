/* The list of transfers (R27): order of life, restarts, the limit, and who is asked to act. */
#include "services/gd_transfer_log.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_said[256];

static int act(void *user, const char *what, const gd_transfer_t *t, char *err, size_t cap) {
    (void)user, (void)err, (void)cap;
    snprintf(g_said, sizeof(g_said), "%s %s %s", what, t->id, t->ref ? t->ref : "");
    return 200;
}

static int post(gd_services_t *s, const char *what, const char *id, char out[512]) {
    char json[128], err[128] = "";
    snprintf(json, sizeof(json), "{\"id\":\"%s\"}", id);
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    const int status = gd_services_action(s, "transfers", what, body, &jb, err, sizeof(err));
    char *text = tr_jb_take(&jb, NULL);
    if (out) snprintf(out, 512, "%s", text ? text : "");
    free(text);
    tr_json_free(body);
    return status;
}

static tr_nearby_t *g_n;
static tr_nearby_trust_t *g_trust;

static gd_services_t *up(const char *root, tr_transfer_t *files) {
    char key[128];
    snprintf(key, sizeof(key), "%s/key", root);
    assert((g_trust = tr_nearby_trust_open(root)));
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "log", .transfer = files, .trust = g_trust};
    assert((g_n = tr_nearby_start(&cfg)));
    gd_services_t *s = gd_services_new(g_n, g_trust);
    assert(s && gd_services_transfers(s));
    return s;
}

static void down(gd_services_t *s) { tr_nearby_stop(g_n), gd_services_free(s), tr_nearby_trust_close(g_trust); }

int main(void) {
    char root[] = "/tmp/tr-log-XXXXXX", file[64], out[512], where[1024];
    assert(mkdtemp(root) && setenv("XDG_CONFIG_HOME", root, 1) == 0);
    snprintf(file, sizeof(file), "%s/a.bin", root);
    fclose(fopen(file, "w"));
    tr_transfer_t *files = tr_transfer_create();
    gd_services_t *s = up(root, files);
    gd_transfer_log_t *t = gd_services_transfers(s);
    gd_transfer_log_handler(t, "chat", act, NULL);
    gd_transfer_t e = {.id = "chat:1", .kind = "chat", .peer = "peer", .name = "a.bin", .size = 100, .done = 40,
                       .state = "running", .ref = "contact"};
    gd_transfer_log_put(t, &e);
    assert(post(s, "pause", "chat:1", NULL) == 200 && !strcmp(g_said, "pause chat:1 contact"));
    assert(post(s, "again", "chat:1", NULL) == 409 && post(s, "remove", "chat:1", NULL) == 409); /* it runs */
    assert(post(s, "pause", "nothing", NULL) == 404 && post(s, "show", "chat:1", NULL) == 404);
    e.state = "done", e.done = 100, e.where = file, e.ref = NULL;
    gd_transfer_log_put(t, &e);
    assert(post(s, "pause", "chat:1", NULL) == 409);
    assert(post(s, "show", "chat:1", out) == 200 && strstr(out, "/a.bin"));
    e = (gd_transfer_t){.id = "x", .kind = "folder", .name = "b", .state = "running"};
    gd_transfer_log_put(t, &e);
    e = (gd_transfer_t){.id = "sent:2", .kind = "chat", .out = true, .name = "c", .state = "running"};
    gd_transfer_log_put(t, &e);
    down(s);

    /* After a restart: what nobody goes on with has ended; a file that others fetch waits. */
    s = up(root, files), t = gd_services_transfers(s);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    gd_services_state(s, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *v = tr_json_parse(json, strlen(json));
    const tr_jv_t *list = tr_jv_get(tr_jv_get(tr_jv_get(v, "services"), "transfers"), "list");
    assert(tr_jv_len(list) == 3);
    for (size_t i = 0; i < 3; ++i) {
        const char *id = tr_jv_str(tr_jv_get(tr_jv_at(list, i), "id"), ""), *state = tr_jv_str(tr_jv_get(tr_jv_at(list, i), "state"), "");
        assert(!strcmp(state, !strcmp(id, "x") ? "failed" : !strcmp(id, "sent:2") ? "waiting" : "done"));
        assert(!tr_jv_get(tr_jv_at(list, i), "where") && !tr_jv_get(tr_jv_at(list, i), "ref")); /* a path is not for the page */
    }
    tr_json_free(v), free(json);
    assert(gd_transfer_log_where(t, "chat:1", where) && !strcmp(where, file));
    /* 200 at most, and what still goes on is not what has to leave. */
    for (int i = 0; i < 250; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "n%d", i);
        e = (gd_transfer_t){.id = id, .kind = "send", .name = "n", .state = "done", .where = file};
        gd_transfer_log_put(t, &e);
    }
    assert(!gd_transfer_log_where(t, "chat:1", where) && gd_transfer_log_where(t, "n249", where));
    assert(post(s, "remove", "sent:2", NULL) == 409 && post(s, "clear", "", NULL) == 200);
    assert(!gd_transfer_log_where(t, "n249", where));
    struct stat st;
    snprintf(out, sizeof(out), "%s/ghostdesk/transfers.json", root);
    assert(stat(out, &st) == 0 && (st.st_mode & 0777) == 0600);
    down(s);
    tr_transfer_destroy(files);
    snprintf(out, sizeof(out), "rm -rf '%s'", root);
    assert(system(out) == 0);
    puts("test_transfer_log: ok");
    return 0;
}
