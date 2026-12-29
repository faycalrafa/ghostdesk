/* Messages through nodes (R7, R8): the sealed job against the shared vectors and its refusals, the
 * earlier person keys, and three engines on loopback where a node carries a message. */

#pragma GCC diagnostic ignored "-Wunused-function" /* not all of the chat's test sides are used */
#pragma GCC diagnostic ignored "-Wunused-variable"

#include "test_chat_sides.h"

#include "net/gd_dir_check.h"
#include "net/gd_dir_jobs.h"
#include "services/gd_chat_internal.h"
#include "services/gd_mail.h"
#include "services/gd_node.h"
#include "services/gd_node_check.h"

#include <openssl/evp.h>
#include <stdlib.h>
#include <time.h>

/* ---- helpers ---- */

static char *read_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "r");
    assert(f);
    char *buf = calloc(1, 65536);
    *len = fread(buf, 1, 65535, f);
    fclose(f);
    return buf;
}

static uint8_t *unbase64(const char *in, size_t *len) {
    size_t n = strlen(in);
    uint8_t *out = malloc(n + 4);
    int got = n ? EVP_DecodeBlock(out, (const uint8_t *)in, (int)n) : 0;
    assert(got >= 0);
    *len = (size_t)got - (n && in[n - 1] == '=') - (n > 1 && in[n - 2] == '=');
    return out;
}

static tr_person_t *person_in(const char *name, const char *own) {
    char dir[300];
    snprintf(dir, sizeof(dir), "%s", in_root(name));
    (void)mkdir(dir, 0700);
    tr_person_t *p = tr_person_open(dir, own);
    assert(p);
    return p;
}

static const char *str(const tr_jv_t *v, const char *key) { return tr_jv_str(tr_jv_get(v, key), ""); }

#define OWN "0123456789abcdef0123456789abcde0"
#define OTHER "0123456789abcdef0123456789abcde1"

/* The fixture's receiver, with its earlier key kept since `old_at`. */
static tr_person_t *fixture_person(const tr_jv_t *receiver, int64_t old_at) {
    char dir[300], path[320];
    snprintf(dir, sizeof(dir), "%s", in_root("fixture"));
    (void)mkdir(dir, 0700);
    snprintf(path, sizeof(path), "%s/person.json", dir);
    tr_card_t card;
    assert(tr_card_parse(tr_jv_get(receiver, "card"), &card));
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_card_json(&jb, &card);
    char *json = tr_jb_take(&jb, NULL);
    FILE *f = fopen(path, "w");
    assert(f);
    fprintf(f,
            "{\"v\":1,\"secret\":\"%s\",\"since\":1,\"gen\":1,\"was\":[],\"dropped\":[],"
            "\"old\":[{\"key\":\"%s\",\"secret\":\"%s\",\"at\":%lld}],\"card\":%s}",
            str(receiver, "secret"), str(receiver, "earlierKey"), str(receiver, "earlierSecret"), (long long)old_at,
            json);
    fclose(f);
    free(json);
    tr_person_t *p = tr_person_open(dir, OWN);
    assert(p);
    return p;
}

static bool opens(tr_person_t *p, const uint8_t *data, size_t len, const char *job) {
    gd_mail_t mail;
    bool ok = gd_mail_open(p, data, len, job, &mail);
    if (ok) gd_mail_close(&mail);
    return ok;
}

static void test_vectors(void) {
    size_t len = 0;
    char *text = read_all(MAIL_FIXTURE, &len);
    tr_jv_t *root = tr_json_parse(text, len);
    assert(root);
    const tr_jv_t *receiver = tr_jv_get(root, "receiver"), *jobs = tr_jv_get(root, "jobs");
    tr_person_t *p = fixture_person(receiver, (int64_t)time(NULL));
    assert(tr_jv_len(jobs) == 3);
    for (size_t i = 0; i < 3; ++i) {
        const tr_jv_t *j = tr_jv_at(jobs, i);
        size_t n = 0, media_len = 0;
        uint8_t *sealed = unbase64(str(j, "sealed"), &n), *media = unbase64(str(j, "media"), &media_len);
        gd_mail_t mail;
        assert(gd_mail_open(p, sealed, n, str(j, "job"), &mail));
        assert(strcmp(str(mail.msg, "id"), str(j, "id")) == 0 && strcmp(str(mail.msg, "text"), str(j, "text")) == 0);
        assert(mail.media_len == media_len && (!media_len || memcmp(mail.media, media, media_len) == 0));
        assert(strcmp(mail.card.key, str(tr_jv_get(tr_jv_get(root, "writer"), "card"), "key")) == 0);
        gd_mail_close(&mail);
        /* One bit anywhere, a cut, and another job id: nothing opens. */
        const size_t at[] = {0, 1, 40, 66, 78, n / 2, n - 1};
        for (size_t k = 0; k < sizeof(at) / sizeof(at[0]); ++k) {
            sealed[at[k]] ^= 1;
            assert(!opens(p, sealed, n, str(j, "job")));
            sealed[at[k]] ^= 1;
        }
        assert(!opens(p, sealed, n - 1, str(j, "job")) && !opens(p, sealed, 10, str(j, "job")));
        assert(!opens(p, sealed, n, str(tr_jv_at(jobs, (i + 1) % 3), "job")));
        free(sealed), free(media);
    }
    tr_person_close(p);
    /* After 14 days the earlier key opens nothing more. */
    size_t n = 0;
    uint8_t *sealed = unbase64(str(tr_jv_at(jobs, 2), "sealed"), &n);
    p = fixture_person(receiver, (int64_t)time(NULL) - 15 * 24 * 3600);
    assert(!opens(p, sealed, n, str(tr_jv_at(jobs, 2), "job")));
    free(sealed);
    tr_person_close(p);
    tr_json_free(root);
    free(text);
}

/* Sealed here, opened there; the earlier key is kept after taking another, and wiped on a removal. */
static void test_keys(void) {
    tr_person_t *w = person_in("kw", OWN), *r = person_in("kr", OWN), *x = person_in("kx", OTHER);
    tr_card_t to;
    tr_person_card(r, &to);
    char job[65];
    size_t len = 0;
    const char *msg = "{\"t\":\"msg\",\"id\":\"00000000000000000000000000000009\",\"text\":\"hi\",\"at\":1}";
    uint8_t *sealed = gd_mail_seal(w, &to, "00000000000000000000000000000009", msg, NULL, 0, job, &len);
    assert(sealed && sealed[0] == 1 && opens(r, sealed, len, job) && !opens(x, sealed, len, job));
    uint8_t *big = calloc(1, GD_MAIL_MEDIA_MAX + 1);
    size_t big_len = 0;
    char big_job[65];
    assert(!gd_mail_seal(w, &to, "00000000000000000000000000000009", msg, big, GD_MAIL_MEDIA_MAX + 1, big_job,
                         &big_len));
    uint8_t *full = gd_mail_seal(w, &to, "00000000000000000000000000000009", msg, big, GD_MAIL_MEDIA_MAX, big_job,
                                 &big_len);
    assert(full && big_len <= 1200000 && opens(r, full, big_len, big_job));
    free(full), free(big);

    /* r takes the key of x, which stays because it is a generation ahead. */
    assert(tr_person_drop(x, "0123456789abcdef0123456789abcde2"));
    tr_person_share_t theirs;
    tr_person_share(x, &theirs);
    assert(tr_person_adopt(r, &theirs));
    assert(opens(r, sealed, len, job));
    tr_person_close(r);
    r = person_in("kr", OWN); /* also after a restart */
    assert(opens(r, sealed, len, job));
    assert(tr_person_drop(r, "0123456789abcdef0123456789abcde3"));
    assert(!opens(r, sealed, len, job));
    free(sealed);
    tr_person_close(w), tr_person_close(r), tr_person_close(x);
}

/* ---- through a node ---- */

static void write_passing_check(const char *name) {
    char base[280], gdir[300], ndir[320];
    snprintf(base, sizeof(base), "%s", in_root(name));
    snprintf(gdir, sizeof(gdir), "%s/ghostdesk", base);
    snprintf(ndir, sizeof(ndir), "%s/node", gdir);
    (void)mkdir(base, 0700);
    (void)mkdir(gdir, 0700);
    (void)mkdir(ndir, 0700);
    gd_check_result_t r = {
        .at_ms = (int64_t)time(NULL) * 1000,
        .ip = "203.0.113.10",
        .wan = true,
        .tier = GD_TIER_FULL,
        .mbit = 50.0,
        .count = GD_CHECK_ITEMS,
        .items = {
            {.id = "disk", .ok = true, .value = "120 MB/s"},
            {.id = "memory", .ok = true, .value = "4096 MiB"},
            {.id = "metered", .ok = true, .value = "no"},
            {.id = "master", .ok = true, .value = "10/10, 20 ms"},
            {.id = "uplink", .ok = true, .value = "50.0 Mbit/s"},
            {.id = "program", .ok = true, .value = "ready, 4 CPUs"},
            {.id = "ports", .ok = true, .value = "3/3 open"},
        },
    };
    assert(gd_node_check_save(ndir, &r));
}

static void node_on(side_t *s) {
    char err[128] = "";
    tr_jv_t *body = tr_json_parse("{\"on\":true}", 11);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    assert(gd_services_action(s->services, "node", "set", body, &out, err, sizeof(err)) == 200);
    tr_jb_free(&out);
    tr_json_free(body);
}

static int64_t node_jobs(side_t *s) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    int64_t n = tr_jv_i64(tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "node"), "jobs"), -1);
    tr_json_free(root);
    free(json);
    return n;
}

#define SLOW(cond)                                   \
    do {                                             \
        for (int w_ = 0; !(cond); ++w_) {            \
            assert(w_ < 600 && "timed out: " #cond); \
            usleep(50 * 1000);                       \
        }                                            \
    } while (0)

static void test_through_a_node(void) {
    fresh(&g_a, "ma");
    fresh(&g_b, "mb");
    write_passing_check("mn");
    fresh(&g_c, "mn");
    node_on(&g_c);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    befriend(&g_a, &g_c);
    befriend(&g_c, &g_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", g_b.id, "hello") == 200 && act(&g_a, "open", g_b.id, NULL) == 200);
    WAIT(count(&g_a, "delivered") == 1);
    stop_side(&g_b);
    assert(act(&g_a, "send", g_b.who, "through the node") == 200);
    introduce(g_a.n, g_c.n);
    introduce(g_c.n, g_a.n);
    SLOW(node_jobs(&g_c) == 1); /* after 10 s */
    WAIT(having(&g_a, "text", "through the node") == 1 && count(&g_a, "waiting") == 1);
    stop_side(&g_a);

    start_side(&g_b);
    assert(act(&g_b, "open", g_a.who, NULL) == 200);
    introduce(g_c.n, g_b.n);
    introduce(g_b.n, g_c.n);
    SLOW(said(&g_b, "through the node") == 1 && node_jobs(&g_c) == 0);

    start_side(&g_a); /* it gives the job again, and the node knows that it is done */
    assert(act(&g_a, "open", g_b.who, NULL) == 200);
    introduce(g_a.n, g_c.n);
    introduce(g_c.n, g_a.n);
    SLOW(count(&g_a, "waiting") == 0);
    assert(said(&g_b, "through the node") == 1);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
}

/* What arrives from whom, by the same hooks that the node calls. */
static void test_who_is_heard(void) {
    fresh(&g_a, "wa");
    fresh(&g_b, "wb");
    tr_card_t to;
    tr_person_card(g_b.person, &to);
    const char *id = "0000000000000000000000000000000a";
    const char *msg = "{\"t\":\"msg\",\"id\":\"0000000000000000000000000000000a\",\"text\":\"from afar\",\"at\":1}";
    char job[65];
    size_t len = 0;
    uint8_t *sealed = gd_mail_seal(g_a.person, &to, id, msg, NULL, 0, job, &len);
    assert(sealed);
    gd_node_t *node = gd_services_node(g_b.services);
    assert(node);
    /* A stranger's first message is kept and shown, and the contact is not accepted by it. */
    assert(gd_node_test_receive(node, job, sealed, len));
    assert(threads(&g_b) == 1 && act(&g_b, "open", g_a.who, NULL) == 200 && said(&g_b, "from afar") == 1);
    assert(gd_node_test_receive(node, job, sealed, len) && said(&g_b, "from afar") == 1); /* once */
    sealed[len - 1] ^= 1;
    assert(!gd_node_test_receive(node, job, sealed, len)); /* no `done` for a broken copy */
    sealed[len - 1] ^= 1;
    /* Blocked: taken, so that the node lets go, and not shown. */
    assert(act(&g_b, "block", g_a.who, NULL) == 200 && act(&g_b, "clear", g_a.who, NULL) == 200);
    free(sealed);
    sealed = gd_mail_seal(g_a.person, &to, "0000000000000000000000000000000b",
                          "{\"t\":\"msg\",\"id\":\"0000000000000000000000000000000b\",\"text\":\"again\",\"at\":2}", NULL,
                          0, job, &len);
    assert(sealed && gd_node_test_receive(node, job, sealed, len) && said(&g_b, "again") == 0);
    free(sealed);
    stop_side(&g_a);
    stop_side(&g_b);
}

typedef struct {
    gd_dir_kept_fn kept;
    void *user;
} fake_net_t;

static atomic_bool g_fake_net_on;
static atomic_int g_master_give_hits;
static atomic_int g_nostr_mail_hits;
static char g_master_job[65];
static char g_nostr_job[65];

gd_net_t *gd_net_new(tr_nearby_t *n, tr_nearby_trust_t *trust, void (*changed)(void *), void *user) {
    (void)n; (void)trust; (void)changed; (void)user;
    return calloc(1, sizeof(fake_net_t));
}
void gd_net_free(gd_net_t *net) { free(net); }
void gd_net_state(void *self, tr_jb_t *jb) { (void)self; (void)jb; }
int gd_net_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    (void)self; (void)action; (void)body; (void)out; (void)err; (void)cap;
    return 404;
}
bool gd_net_on(gd_net_t *net) { return net && atomic_load(&g_fake_net_on); }
bool gd_net_want(gd_net_t *net, const char *id) { (void)net; (void)id; return true; }
void gd_net_hooks(gd_net_t *net, gd_net_mail_fn mail, gd_net_done_fn done, void *user) {
    (void)net; (void)mail; (void)done; (void)user;
}
gd_dir_t *gd_net_dir(gd_net_t *net) { return (gd_dir_t *)net; }
bool gd_net_outside(gd_net_t *net, uint8_t ip[4], uint16_t *port) { (void)net; (void)ip; (void)port; return false; }
bool gd_dir_masters_known(const gd_dir_t *d) { (void)d; return false; }
bool gd_dir_listen(gd_dir_t *d, gd_dir_msg_fn fn, void *user) { (void)d; (void)fn; (void)user; return false; }
bool gd_dir_send(gd_dir_t *d, const char *json, size_t len) { (void)d; (void)json; (void)len; return false; }
int gd_dir_check_master(gd_dir_t *d, int *a, int *m) { (void)d; (void)a; (void)m; return -1; }
int gd_dir_check_selftest(gd_dir_t *d, const char *e0, const char *e1, const char *e2, bool r[3]) {
    (void)d; (void)e0; (void)e1; (void)e2; (void)r; return -1;
}
size_t gd_dir_queue_room(gd_dir_t *d) { (void)d; return 0; }
int gd_dir_check_speed(gd_dir_t *d, double *m) { (void)d; (void)m; return -1; }
gd_dir_status_t gd_dir_status(gd_dir_t *d) { return d && atomic_load(&g_fake_net_on) ? GD_DIR_READY : GD_DIR_OFF; }
void gd_dir_jobs_hooks(gd_dir_t *d, gd_net_mail_fn mail, gd_dir_kept_fn kept, gd_net_done_fn done, void *user) {
    (void)mail; (void)done;
    fake_net_t *f = (fake_net_t *)d;
    if (f) { f->kept = kept; f->user = user; }
}
bool gd_dir_give(gd_dir_t *d, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count,
                 int64_t till_s, const uint8_t *data, size_t len) {
    (void)to; (void)count; (void)till_s; (void)data; (void)len;
    fake_net_t *f = (fake_net_t *)d;
    snprintf(g_master_job, sizeof(g_master_job), "%s", job);
    atomic_fetch_add(&g_master_give_hits, 1);
    if (f && f->kept) f->kept(f->user, job);
    return true;
}
bool gd_net_mail(gd_net_t *net, const char *job, const char (*devices)[TR_NEARBY_ID_LEN + 1], size_t count,
                 const uint8_t *data, size_t len) {
    (void)net; (void)devices; (void)count; (void)data; (void)len;
    snprintf(g_nostr_job, sizeof(g_nostr_job), "%s", job);
    atomic_fetch_add(&g_nostr_mail_hits, 1);
    return true;
}

/* A message kept by a master is still offered to gd_net_mail (for phones), and only once. */
static void test_master_kept_still_nostr(void) {
    atomic_store(&g_master_give_hits, 0);
    atomic_store(&g_nostr_mail_hits, 0);
    g_master_job[0] = g_nostr_job[0] = '\0';
    atomic_store(&g_fake_net_on, false);
    fresh(&g_a, "ka");
    fresh(&g_b, "kb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", g_b.id, "hello") == 200 && act(&g_a, "open", g_b.id, NULL) == 200);
    WAIT(count(&g_a, "delivered") == 1);
    stop_side(&g_b);
    atomic_store(&g_fake_net_on, true);
    assert(act(&g_a, "send", g_b.who, "via master") == 200);
    SLOW(atomic_load(&g_master_give_hits) == 1 && atomic_load(&g_nostr_mail_hits) == 1);
    assert(strcmp(g_master_job, g_nostr_job) == 0);
    usleep(2500 * 1000);
    assert(atomic_load(&g_master_give_hits) == 1 && atomic_load(&g_nostr_mail_hits) == 1);
    atomic_store(&g_fake_net_on, false);
    stop_side(&g_a);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-mail-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    FILE *f = fopen(in_root("notify-send"), "w");
    assert(f);
    fprintf(f, "#!/bin/sh\necho shown >> '%s'\n", in_root("notices"));
    assert(fclose(f) == 0 && chmod(in_root("notify-send"), 0700) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_vectors();
    test_keys();
    test_through_a_node();
    test_who_is_heard();
    test_master_kept_still_nostr();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_mail: ok");
    return 0;
}
