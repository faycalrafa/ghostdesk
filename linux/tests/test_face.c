/* Profile pictures between peers on loopback: own devices, friends and who is neither. */

#include "test_nearby_util.h"

#include "nearby/tr_person.h"
#include "services/gd_face.h"

#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* ---- the fixture ---- */

static tr_jv_t *g_fixture;
static uint8_t *g_jpeg;
static size_t g_jpeg_len;
static char g_sha[65];

static void load_fixture(void) {
    static char text[65536];
    FILE *f = fopen(FIXTURES "/face.json", "r");
    assert(f);
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    assert(fclose(f) == 0 && n > 0 && (g_fixture = tr_json_parse(text, n)));
    assert((g_jpeg = gd_face_decode(tr_jv_get(g_fixture, "jpeg"), &g_jpeg_len)));
    gd_face_digest(g_jpeg, g_jpeg_len, g_sha);
}

/* ---- pictures that must not pass ---- */

typedef struct {
    uint8_t data[GD_FACE_MAX + 4096];
    size_t len;
} pic_t;

static pic_t copy_of(void) {
    pic_t p = {.len = g_jpeg_len};
    memcpy(p.data, g_jpeg, g_jpeg_len);
    return p;
}

static pic_t wide(void) {
    pic_t p = copy_of();
    size_t i = 2;
    while (p.data[i + 1] != 0xc0) i += 2 + ((size_t)p.data[i + 2] << 8 | p.data[i + 3]);
    p.data[i + 5] = 2, p.data[i + 6] = 0; /* 512 high */
    p.data[i + 7] = 2, p.data[i + 8] = 0;
    return p;
}

static pic_t with_segment(uint8_t marker) {
    pic_t p = {.len = g_jpeg_len + 10};
    const uint8_t segment[10] = {0xff, marker, 0, 8, 'E', 'x', 'i', 'f', 0, 0};
    memcpy(p.data, g_jpeg, 2);
    memcpy(p.data + 2, segment, sizeof(segment));
    memcpy(p.data + 12, g_jpeg + 2, g_jpeg_len - 2);
    return p;
}

static pic_t large(size_t len) {
    pic_t p = copy_of();
    memset(p.data + g_jpeg_len - 2, 0, len - g_jpeg_len);
    memcpy(p.data + len - 2, "\xff\xd9", 2);
    p.len = len;
    return p;
}

static void test_pictures(void) {
    assert(gd_face_jpeg_ok(g_jpeg, g_jpeg_len));
    pic_t p = large(GD_FACE_MAX);
    assert(gd_face_jpeg_ok(p.data, p.len));
    p = large(GD_FACE_MAX + 1);
    assert(!gd_face_jpeg_ok(p.data, p.len));
    p = wide();
    assert(!gd_face_jpeg_ok(p.data, p.len));
    p = with_segment(0xe1);
    assert(!gd_face_jpeg_ok(p.data, p.len));
    p = with_segment(0xfe);
    assert(!gd_face_jpeg_ok(p.data, p.len));
    assert(!gd_face_jpeg_ok(g_jpeg, g_jpeg_len - 2) && !gd_face_jpeg_ok((const uint8_t *)"\x89PNG", 4));
}

static void test_heads(void) {
    gd_face_head_t h;
    const tr_jv_t *head = tr_jv_get(g_fixture, "head"), *removed = tr_jv_get(g_fixture, "removed");
    const int64_t at = tr_jv_i64(tr_jv_get(head, "at"), 0);
    assert(gd_face_head_parse(head, at, &h) && !strcmp(h.sha, g_sha));
    assert(gd_face_head_parse(removed, at + 100, &h) && !h.sha[0]);
    assert(gd_face_head_parse(head, at - 600, &h) && !gd_face_head_parse(head, at - 601, &h));
}

/* ---- the peers ---- */

typedef struct {
    const char *name;
    char config[256], id[33], who[33];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    tr_person_t *person;
    _Atomic(gd_services_t *) services;
} side_t;

/* a, b: friends with everything. c: a's own second device. f: a friend, e: a stranger, both bare
 * and saying what they like. */
static side_t g_a = {.name = "face-a"}, g_b = {.name = "face-b"}, g_c = {.name = "face-c"},
              g_f = {.name = "face-f"}, g_e = {.name = "face-e"};

static void on_devices(void *user) {
    gd_services_t *services = atomic_load(&((side_t *)user)->services);
    if (services) gd_services_changed(services);
}

static void refresh(side_t *s, const char (*ids)[33], size_t count) {
    (void)tr_person_refresh(s->person, s->name, ids, count);
    tr_card_t card;
    tr_person_card(s->person, &card);
    memcpy(s->who, card.id, sizeof(s->who));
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
    snprintf(s->id, sizeof(s->id), "%s", tr_nearby_id(s->n));
    assert((s->person = tr_person_open(s->config, s->id)));
    tr_nearby_set_person(s->n, s->person);
    refresh(s, NULL, 0);
}

static void add_services(side_t *s) {
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
    tr_person_close(s->person);
}

static void befriend(const side_t *s, const side_t *other) {
    tr_nearby_friend_t f = {.type = "desktop", .since = 1};
    tr_card_t card;
    tr_person_card(other->person, &card);
    f.card = &card;
    snprintf(f.name, sizeof(f.name), "%s", other->name);
    memcpy(f.id, other->id, sizeof(f.id));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(s->n), &f));
}

static void same_person(side_t *s, side_t *t) {
    tr_nearby_paired_t d = {.user = "Karim", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", t->name);
    memcpy(d.id, t->id, sizeof(d.id));
    assert(tr_nearby_trust_add(s->trust, &d));
    snprintf(d.name, sizeof(d.name), "%s", s->name);
    memcpy(d.id, s->id, sizeof(d.id));
    assert(tr_nearby_trust_add(t->trust, &d));
    tr_person_share_t of_s, of_t;
    tr_person_share(s->person, &of_s);
    tr_person_share(t->person, &of_t);
    assert(tr_person_adopt(t->person, &of_s) || tr_person_adopt(s->person, &of_t));
    char ids[2][33];
    memcpy(ids[0], s->id, 33);
    memcpy(ids[1], t->id, 33);
    refresh(s, (const char (*)[33])ids, 2);
    refresh(t, (const char (*)[33])ids, 2);
    assert(!strcmp(s->who, t->who));
}

static void meet(const side_t *s, const side_t *t) {
    introduce(s->n, t->n);
    introduce(t->n, s->n);
}

/* ---- what a side shows ---- */

/* "face" of self, or of the friend with this person, is `sha`. */
static bool shows(side_t *s, const char *person, const char *sha) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    const tr_jv_t *entry = person ? NULL : tr_jv_get(root, "self"), *friends = tr_jv_get(root, "friends");
    for (size_t i = 0; person && i < tr_jv_len(friends); ++i) {
        const tr_jv_t *e = tr_jv_at(friends, i);
        if (!strcmp(tr_jv_str(tr_jv_get(e, "key"), ""), person)) entry = e;
    }
    const bool yes = entry && tr_jv_is_str(tr_jv_get(entry, "face")) &&
                     !strcmp(tr_jv_str(tr_jv_get(entry, "face"), "?"), sha);
    tr_json_free(root);
    return yes;
}

static bool same_bytes(void *user, const char *mime, const uint8_t *data, size_t len) {
    const pic_t *p = user;
    return !strcmp(mime, "image/jpeg") && len == p->len && !memcmp(data, p->data, len);
}

static bool has(side_t *s, const char *person, const pic_t *p) {
    return gd_services_face(s->services, person, same_bytes, (void *)p);
}

static int post(side_t *s, const char *what, const pic_t *p, char err[128]) {
    static char json[GD_FACE_MAX * 2];
    int at = snprintf(json, sizeof(json), "{\"data\":\"");
    if (p) at += EVP_EncodeBlock((unsigned char *)json + at, p->data, (int)p->len);
    snprintf(json + at, sizeof(json) - (size_t)at, "\"}");
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    err[0] = '\0';
    const int status = gd_services_action(s->services, "face", what, body, &out, err, 128);
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}

/* Another picture: the same but for one byte of its tables, or so. */
static pic_t variant(uint8_t n) {
    pic_t p = copy_of();
    size_t i = 2;
    while (p.data[i + 1] != 0xdb) i += 2 + ((size_t)p.data[i + 2] << 8 | p.data[i + 3]);
    p.data[i + 5] = (uint8_t)(p.data[i + 5] + n);
    assert(gd_face_jpeg_ok(p.data, p.len));
    return p;
}

static void sha_of(const pic_t *p, char sha[65]) { gd_face_digest(p->data, p->len, sha); }

/* ---- a device that says what it likes ---- */

static const pic_t *g_send;
static char g_args[1024], g_reason[32];
static atomic_int g_closed;

static tr_nearby_verdict_t bare_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                      char **args) {
    (void)user, (void)ask, (void)reason, (void)args;
    return TR_NEARBY_LET_IN;
}

static void bare_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask, const tr_jv_t *args) {
    (void)user, (void)ask, (void)args;
    if (tr_nearby_channel_incoming(ch)) return;
    if (g_send) {
        for (size_t at = 0, part; at < g_send->len; at += part) {
            part = g_send->len - at < 65536 ? g_send->len - at : 65536;
            (void)tr_nearby_channel_send(ch, 0xA8, g_send->data + at, part, false);
        }
        (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, "{\"t\":\"end\"}", 11, false);
    }
    tr_nearby_channel_close(ch, "ended");
}

static void bare_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user, (void)ch, (void)kind, (void)data, (void)len;
}

static void bare_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    (void)user;
    if (tr_nearby_channel_incoming(ch)) return;
    snprintf(g_reason, sizeof(g_reason), "%s", reason);
    atomic_fetch_add(&g_closed, 1);
}

static void add_bare(side_t *s) {
    const tr_nearby_service_t bare = {.name = "face", .judge = bare_judge, .on_open = bare_open,
                                      .on_packet = bare_packet, .on_close = bare_close};
    assert(tr_nearby_service_add(s->n, &bare));
}

/* Asks `a` with this head and then sends the picture. */
static void says(side_t *s, const gd_face_head_t *h, const pic_t *p, const char *reason) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_key(&jb, "head");
    gd_face_head_json(&jb, h);
    tr_jb_kv_str(&jb, "have", "");
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL), ch[17], err[128];
    snprintf(g_args, sizeof(g_args), "%s", args);
    free(args);
    g_send = p;
    const int before = atomic_load(&g_closed);
    assert(tr_nearby_channel_open(s->n, g_a.id, "face", g_args, NULL, ch, err, sizeof(err)));
    WAIT(atomic_load(&g_closed) == before + 1);
    assert(!strcmp(g_reason, reason));
    usleep(300 * 1000);
}

static gd_face_head_t head_of(side_t *s, const pic_t *p, int64_t at) {
    tr_card_t card;
    tr_person_card(s->person, &card);
    char sha[65];
    sha_of(p, sha);
    gd_face_head_t h;
    assert(gd_face_head_sign(s->person, &card, sha, at, &h));
    return h;
}

/* ---- the scenario ---- */

static void test_passed_on(void) {
    char err[128], one[65], two[65], three[65];
    const pic_t a = copy_of(), b = variant(1), c = variant(2);
    sha_of(&a, one), sha_of(&b, two), sha_of(&c, three);
    assert(shows(&g_a, NULL, "") && shows(&g_a, g_b.who, ""));

    assert(post(&g_a, "set", &a, err) == 200);
    assert(shows(&g_a, NULL, one) && has(&g_a, g_a.who, &a));
    assert(has(&g_a, "self", &a)); /* a window asks for its own without the person id */
    WAIT(shows(&g_b, g_a.who, one) && has(&g_b, g_a.who, &a));
    WAIT(shows(&g_c, NULL, one) && has(&g_c, g_c.who, &a));
    assert(post(&g_b, "set", &b, err) == 200);
    WAIT(shows(&g_a, g_b.who, two) && has(&g_a, g_b.who, &b));
    /* The later one of the own devices wins everywhere. */
    assert(post(&g_c, "set", &c, err) == 200);
    WAIT(shows(&g_a, NULL, three) && has(&g_a, g_a.who, &c));
    WAIT(shows(&g_b, g_a.who, three) && has(&g_b, g_a.who, &c));
    assert(shows(&g_c, NULL, three));

    assert(post(&g_a, "clear", NULL, err) == 200);
    assert(shows(&g_a, NULL, "") && !has(&g_a, g_a.who, &c));
    WAIT(shows(&g_b, g_a.who, "") && shows(&g_c, NULL, ""));
    assert(!has(&g_b, g_a.who, &c));
}

static void test_actions_refused(void) {
    char err[128];
    const pic_t bad[] = {wide(), with_segment(0xe1), large(50 * 1024)};
    for (size_t i = 0; i < 3; ++i) {
        assert(post(&g_a, "set", &bad[i], err) == 400 && !strcmp(err, "This picture cannot be used."));
    }
    assert(post(&g_a, "set", NULL, err) == 400 && post(&g_a, "other", NULL, err) == 404);
    assert(shows(&g_a, NULL, ""));
}

static void test_peers_refused(void) {
    const int64_t now = (int64_t)time(NULL);
    const pic_t a = copy_of(), big = large(50 * 1024), high = wide(), exif = with_segment(0xe1);
    char one[65];
    sha_of(&a, one);
    gd_face_head_t h = head_of(&g_f, &a, now);
    h.at += 1; /* the signature no longer fits */
    says(&g_f, &h, &a, "ended");
    h = head_of(&g_b, &a, now + 10); /* another person's, whoever brings it */
    says(&g_f, &h, &a, "ended");
    h = head_of(&g_f, &a, now + 700); /* too far ahead */
    says(&g_f, &h, &a, "ended");
    const pic_t *bad[] = {&big, &high, &exif};
    for (size_t i = 0; i < 3; ++i) {
        h = head_of(&g_f, bad[i], now);
        says(&g_f, &h, bad[i], "ended");
    }
    h = head_of(&g_f, &high, now); /* not the picture it says */
    says(&g_f, &h, &a, "ended");
    assert(shows(&g_a, g_f.who, "") && !shows(&g_a, g_b.who, g_sha));

    h = head_of(&g_f, &a, now);
    says(&g_f, &h, &a, "ended");
    WAIT(shows(&g_a, g_f.who, one) && has(&g_a, g_f.who, &a));

    h = head_of(&g_e, &a, now);
    says(&g_e, &h, &a, "unpaired");
    assert(!has(&g_a, g_e.who, &a));
}

static bool on_disk(const side_t *s, const char *person, const char *ending) {
    char path[512];
    snprintf(path, sizeof(path), "%s/ghostdesk/faces/%s.%s", s->config, person, ending);
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & 0777) == 0600;
}

static void test_ends(void) {
    const pic_t a = copy_of();
    assert(on_disk(&g_a, g_f.who, "jpg") && on_disk(&g_a, g_f.who, "json"));
    /* What is on disk is read again. */
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/ghostdesk/faces", g_a.config);
    gd_face_store_t *store = gd_face_store_open(dir);
    assert(store && gd_face_store_find(store, g_f.who) && gd_face_store_find(store, g_f.who)->friend_);
    gd_face_store_close(store);

    assert(tr_nearby_friends_remove(tr_nearby_friends_of(g_a.n), g_f.id));
    WAIT(!on_disk(&g_a, g_f.who, "json"));
    assert(!on_disk(&g_a, g_f.who, "jpg") && !has(&g_a, g_f.who, &a));
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    load_fixture();
    test_pictures();
    test_heads();

    snprintf(g_root, sizeof(g_root), "/tmp/gd-face-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* nothing of the system's is started */
    assert((g_transfer = tr_transfer_create()));

    side_t *all[] = {&g_a, &g_b, &g_c, &g_f, &g_e};
    for (size_t i = 0; i < 5; ++i) start_side(all[i]);
    same_person(&g_a, &g_c);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    befriend(&g_a, &g_f);
    befriend(&g_f, &g_a);
    add_services(&g_a);
    add_services(&g_b);
    add_services(&g_c);
    add_bare(&g_f);
    add_bare(&g_e);
    meet(&g_a, &g_b);
    meet(&g_a, &g_c);
    meet(&g_a, &g_f);
    meet(&g_a, &g_e);

    test_passed_on();
    test_actions_refused();
    test_peers_refused();
    test_ends();

    for (size_t i = 0; i < 5; ++i) stop_side(all[i]);
    tr_transfer_destroy(g_transfer);
    tr_json_free(g_fixture);
    free(g_jpeg);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_face: ok");
    return 0;
}
