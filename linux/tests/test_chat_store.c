/* The chat's store: messages, contacts and the move from version 1. Temporary folders only. */
// cap-exception: one suite of one store; its move, interruption and full-disk tests share the fixtures

#include "services/gd_chat_contacts.h"

#include <assert.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define OWN "00000000000000000000000000000001"
#define PEER "0123456789abcdef0123456789abcdef"
#define PAIRED "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1"
#define BLOCKED "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2"
#define ACCEPTED "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3"
#define FULL "d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4"

static char g_root[64];

static const char *in_root(const char *name) {
    static char path[8][600];
    static unsigned n;
    char *p = path[n++ % 8];
    snprintf(p, sizeof(path[0]), "%s/%s", g_root, name);
    return p;
}

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "a");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

/* The bytes of a file, NULL when it is not there. */
static char *slurp(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char *buf = calloc(1, 4u << 20);
    assert(buf && fread(buf, 1, (4u << 20) - 1, f) < (4u << 20) - 1 && fclose(f) == 0);
    return buf;
}

static bool same_file(const char *a, const char *b) {
    char *x = slurp(a), *y = slurp(b);
    bool same = x && y && !strcmp(x, y);
    free(x);
    free(y);
    return same;
}

static bool exists(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0;
}

static gd_chat_msg_t message(unsigned i, bool out, gd_chat_state_t state, int64_t at, char *text) {
    gd_chat_msg_t m = {.out = out, .state = state, .at = at, .text = text};
    snprintf(m.id, sizeof(m.id), "%032x", i);
    return m;
}

static void add(const char *dir, gd_chat_log_t *log, unsigned i, int64_t at) {
    gd_chat_msg_t m = message(i, false, GD_CHAT_NEW, at, "line");
    assert(gd_chat_log_add(dir, log, &m));
}

static bool parses(const char *json, gd_chat_msg_t *m) {
    tr_jv_t *v = tr_json_parse(json, strlen(json));
    assert(v);
    bool ok = gd_chat_msg_parse(v, m);
    tr_json_free(v);
    return ok;
}

/* ---- messages ---- */

static void test_text(void) {
    static char in[5 * GD_CHAT_TEXT_MAX], out[sizeof(in)];
    assert(gd_chat_text_clean("a\x01\tb\n\x7f\xc2\x85", 8, out) == 7 && strcmp(out, "a \tb\n  ") == 0);
    assert(!gd_chat_text_clean("", 0, out) && !gd_chat_text_clean("\xff", 1, out));
    assert(!gd_chat_text_clean("\xc0\xaf", 2, out) && !gd_chat_text_clean("\xed\xa0\x80", 3, out));
    for (size_t i = 0; i <= GD_CHAT_TEXT_MAX; ++i) memcpy(in + 4 * i, "\xf0\x9f\x91\xbb", 4);
    assert(gd_chat_text_clean(in, 4 * GD_CHAT_TEXT_MAX, out) == GD_CHAT_TEXT_MAX);
    assert(!gd_chat_text_clean(in, 4 * GD_CHAT_TEXT_MAX + 4, out));
    assert(gd_chat_text_cut(out, 2) == 8);
}

#define HEAD "{\"id\":\"" PEER "\",\"out\":false,\"at\":5,\"state\":\"new\","
#define SHA "\"sha\":\"0000000000000000000000000000000000000000000000000000000000000000\""

static void test_kinds(void) {
    gd_chat_msg_t m, again;
    assert(parses(HEAD "\"text\":\"hi\"}", &m) && m.kind == GD_KIND_TEXT && m.sort == 5 && m.c == 0 && !m.file);
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"text\":\"\",\"kind\":\"file\",\"reply\":\"" OWN "\",\"file\":{\"name\":\"a.jpg\","
                       "\"mime\":\"image/jpeg\",\"size\":1048576," SHA ",\"w\":4,\"h\":3,\"thumb\":\"AAAA\"}}",
                  &m));
    assert(m.kind == GD_KIND_FILE && m.file->size == 1048576 && m.file->w == 4 && !strcmp(m.reply, OWN));
    /* The line reads back the same, and the page does not get the store's own fields. */
    m.sort = 4, m.c = 9, m.told = true, m.held = true;
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    gd_chat_msg_line(&jb, &m);
    char *line = tr_jb_take(&jb, NULL);
    assert(parses(line, &again) && again.sort == 4 && again.c == 9 && again.told && again.held);
    assert(!strcmp(again.file->name, "a.jpg") && !strcmp(again.file->thumb, "AAAA") && again.file->h == 3);
    gd_chat_msg_free(&again);
    free(line);
    tr_jb_init(&jb, 64);
    gd_chat_msg_json(&jb, &m, 10, NULL);
    line = tr_jb_take(&jb, NULL);
    assert(!strstr(line, "\"sort\"") && !strstr(line, "\"c\":") && !strstr(line, "\"told\"") && strstr(line, "\"file\""));
    free(line);
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"text\":\"\",\"kind\":\"voice\",\"file\":{\"name\":\"v\",\"mime\":"
                       "\"audio/x-lightsout-voice\",\"size\":2000000,\"ms\":40,\"holder\":\"" OWN "\"}}",
                  &m));
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"kind\":\"react\",\"text\":\"\",\"reply\":\"" OWN "\"}", &m));
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"kind\":\"ask\",\"text\":\"screen\"}", &m) && m.kind == GD_KIND_ASK);
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"kind\":\"later\",\"text\":\"new thing\"}", &m) && m.kind == GD_KIND_TEXT);
    gd_chat_msg_free(&m);
    assert(parses(HEAD "\"kind\":\"file\",\"text\":\"\",\"gone\":true}", &m) && m.gone && !m.file && !m.text[0]);
    gd_chat_msg_free(&m);
    static const char *const bad[] = {
        HEAD "\"text\":\"\"}",
        HEAD "\"kind\":\"ask\",\"text\":\"all\"}",
        HEAD "\"kind\":\"react\",\"text\":\"x\"}",
        HEAD "\"kind\":\"file\",\"text\":\"\"}",
        HEAD "\"text\":\"a\",\"reply\":\"x\"}",
        HEAD "\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"a/b\",\"size\":1}}",
        HEAD "\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"a/b\",\"size\":2000000," SHA "}}",
        HEAD "\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"A/B\",\"size\":1," SHA "}}",
        "{\"id\":\"" PEER "\",\"out\":true,\"at\":5,\"state\":\"new\",\"text\":\"x\"}"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) assert(!parses(bad[i], &m) && !m.text && !m.file);
}

/* ---- one log ---- */

static void test_log(void) {
    const char *dir = in_root("log");
    assert(mkdir(dir, 0700) == 0);
    gd_chat_log_t log;
    uint64_t clock = 0;
    assert(!gd_chat_log_load(dir, "../x", &clock, &log));
    assert(!gd_chat_log_load(dir, "../456789abcdef0123456789abcdef", &clock, &log));
    assert(!gd_chat_log_load(dir, "0123456789ABCDEF0123456789ABCDEF", &clock, &log));
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == 0);
    for (unsigned i = 0; i < GD_CHAT_LINES_MAX; ++i) add(dir, &log, i, i + 1);
    assert(log.count == GD_CHAT_LINES_MAX && clock == GD_CHAT_LINES_MAX);
    add(dir, &log, GD_CHAT_LINES_MAX, GD_CHAT_LINES_MAX + 1);
    assert(log.count == GD_CHAT_KEEP && log.lines == GD_CHAT_KEEP && log.msg[0].at == 202);
    gd_chat_log_free(&log);

    char path[700];
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, PEER);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    put(path, "{broken\n{\"id\":\"x\"}\n{\"id\":\"cut");
    clock = 0;
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == GD_CHAT_KEEP && log.lines == GD_CHAT_KEEP + 3);
    assert(clock == GD_CHAT_LINES_MAX + 1 && !log.unnumbered);
    add(dir, &log, 5000, 5000); /* not glued to the cut line */
    gd_chat_log_free(&log);
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.msg[log.count - 1].at == 5000);

    /* Out of order goes into its place, on disk too; a time in the future counts as now. */
    add(dir, &log, 6000, 700);
    gd_chat_msg_t future = message(6001, false, GD_CHAT_NEW, (int64_t)1 << 52, "later");
    assert(gd_chat_log_add(dir, &log, &future));
    assert(log.msg[log.count - 1].sort < future.at && log.msg[log.count - 1].at == future.at);
    gd_chat_log_free(&log);
    assert(gd_chat_log_load(dir, PEER, &clock, &log));
    for (size_t i = 1; i < log.count; ++i) assert(log.msg[i - 1].sort <= log.msg[i].sort);

    /* A change gets the next number; a cut removes the old ones. */
    uint64_t before = clock;
    log.msg[0].state = GD_CHAT_READ;
    assert(gd_chat_log_set(dir, &log, 0) && log.msg[0].c == before + 1);
    assert(gd_chat_log_cut(dir, &log, 1000) && log.msg[0].sort > 1000);
    size_t left = log.count;
    gd_chat_log_free(&log);
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == left);
    assert(gd_chat_log_delete(dir, &log) && log.count == 0 && stat(path, &st) != 0);
    gd_chat_log_free(&log);
}

/* A file of exactly 1200 lines loses nothing; one more line and it is trimmed. */
static void test_long_file(void) {
    const char *dir = in_root("long");
    assert(mkdir(dir, 0700) == 0);
    char path[700], line[200];
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, PEER);
    FILE *f = fopen(path, "w");
    for (unsigned i = 0; i < GD_CHAT_LINES_MAX; ++i) {
        fprintf(f, "{\"id\":\"%032x\",\"out\":false,\"text\":\"n\",\"at\":%u,\"state\":\"read\"}\n", i, i + 1);
    }
    assert(fclose(f) == 0);
    gd_chat_log_t log;
    uint64_t clock = 0;
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == GD_CHAT_LINES_MAX && log.unnumbered);
    assert(log.msg[0].c == 1 && log.msg[GD_CHAT_LINES_MAX - 1].c == GD_CHAT_LINES_MAX);
    gd_chat_log_free(&log);
    snprintf(line, sizeof(line), "{\"id\":\"%032x\",\"out\":false,\"text\":\"n\",\"at\":9999,\"state\":\"read\"}\n", 9999u);
    put(path, line);
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == GD_CHAT_KEEP && log.lines == GD_CHAT_KEEP);
    assert(log.msg[0].at == 202 && !log.unnumbered);
    gd_chat_log_free(&log);
}

static void merge(const char *dir, gd_chat_log_t *log, const gd_chat_msg_t *m, bool expect) {
    bool changed = !expect;
    assert(gd_chat_log_merge(dir, log, m, &changed) && changed == expect);
}

static void test_merge(void) {
    const char *dir = in_root("merge");
    assert(mkdir(dir, 0700) == 0);
    gd_chat_log_t log;
    uint64_t clock = 0;
    assert(gd_chat_log_load(dir, PEER, &clock, &log));
    gd_chat_msg_t a = message(1, true, GD_CHAT_WAITING, 100, "one"), b = message(2, true, GD_CHAT_WAITING, 50, "two");
    a.sort = 100, b.sort = 50;
    merge(dir, &log, &a, true);
    merge(dir, &log, &b, true);
    assert(!strcmp(log.msg[0].id, b.id) && clock == 2);
    merge(dir, &log, &a, false);
    merge(dir, &log, &b, false);
    assert(clock == 2);
    a.state = GD_CHAT_SEEN;
    merge(dir, &log, &a, true);
    a.state = GD_CHAT_DELIVERED; /* never back */
    merge(dir, &log, &a, false);
    assert(log.msg[1].state == GD_CHAT_SEEN && log.msg[1].c == 3);
    a.told = true;
    merge(dir, &log, &a, true);
    a.sort = 10;
    merge(dir, &log, &a, true);
    assert(!strcmp(log.msg[0].id, a.id) && log.msg[0].state == GD_CHAT_SEEN);
    a.sort = 500; /* a later place is no news */
    merge(dir, &log, &a, false);
    a.gone = true;
    merge(dir, &log, &a, true);
    assert(log.msg[0].gone && !log.msg[0].text[0] && log.count == 2);
    a.gone = false;
    merge(dir, &log, &a, false);
    gd_chat_log_free(&log);
    assert(gd_chat_log_load(dir, PEER, &clock, &log) && log.count == 2 && log.msg[0].gone && log.msg[0].told);
    assert(gd_chat_log_delete(dir, &log));

    for (unsigned i = 0; i < GD_CHAT_KEEP; ++i) add(dir, &log, 100 + i, 1000 + i);
    gd_chat_msg_t old = message(9, false, GD_CHAT_READ, 5, "old");
    merge(dir, &log, &old, false); /* older than all of a full contact */
    assert(log.count == GD_CHAT_KEEP);
    gd_chat_log_free(&log);
}

/* ---- contacts ---- */

static gd_contacts_t *open_store(const char *dir) {
    static const char paired[1][GD_CHAT_ID_LEN + 1] = {PAIRED};
    return gd_contacts_open(dir, OWN, paired, 1);
}

static void record(gd_contacts_t *cs, const gd_contact_t *k, bool expect) {
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    gd_contact_json(&jb, k, true);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *v = tr_json_parse(json, strlen(json));
    bool changed = !expect;
    assert(v && gd_contacts_merge(cs, v, &changed) && changed == expect);
    tr_json_free(v);
    free(json);
}

static void test_contacts(void) {
    const char *dir = in_root("contacts"), *who = in_root("person");
    gd_contacts_t *cs = open_store(dir);
    assert(cs && cs->count == 0 && strlen(gd_contacts_epoch(cs)) == 16);
    assert(!exists(in_root("contacts.before-3"))); /* nothing to keep of a new installation */
    assert(!gd_contacts_get(cs, "../x"));
    gd_contact_t *k = gd_contacts_get(cs, PEER);
    assert(k && gd_contacts_find(cs, PEER) == k && gd_contacts_get(cs, PEER) == k);
    k->talk = GD_TALK_OFF, k->accepted = true, k->cleared = 7;
    strcpy(k->name, "Karim");
    gd_contacts_changed(cs, k);
    assert(k->ver == 1 && !strcmp(k->dev, OWN) && k->c == *gd_contacts_clock(cs));
    assert(gd_contacts_save(cs));
    char epoch[17];
    memcpy(epoch, gd_contacts_epoch(cs), 17);
    uint64_t clock = cs->clock;
    gd_contacts_close(cs);
    cs = open_store(dir);
    k = gd_contacts_find(cs, PEER);
    assert(k && !strcmp(epoch, cs->epoch) && cs->clock == clock && k->talk == GD_TALK_OFF && k->cleared == 7);

    /* The larger (ver, dev) wins whole; the same again changes nothing. */
    gd_contact_t in = *k;
    record(cs, &in, false);
    strcpy(in.name, "Other");
    record(cs, &in, false);
    memcpy(in.dev, "00000000000000000000000000000002", 33);
    record(cs, &in, true);
    record(cs, &in, false);
    assert(!strcmp(k->name, "Other") && k->c == cs->clock && k->c > clock);
    in.ver = 9, in.blocked = true;
    record(cs, &in, true);
    in.ver = 8, in.blocked = false;
    record(cs, &in, false);
    assert(k->blocked && k->ver == 9);

    /* A card follows its own rule, whatever the ver. */
    assert(mkdir(who, 0700) == 0);
    tr_person_t *p = tr_person_open(who, OWN);
    assert(p);
    (void)tr_person_refresh(p, "first", NULL, 0);
    static tr_card_t first, second;
    tr_person_card(p, &first);
    assert(tr_person_refresh(p, "second", NULL, 0));
    tr_person_card(p, &second);
    tr_person_close(p);
    in = *k;
    in.ver = 1, in.card = &first;
    record(cs, &in, true);
    in.card = &second;
    record(cs, &in, true);
    in.card = &first;
    record(cs, &in, false);
    assert(k->card && !strcmp(k->card->name, "second") && k->ver == 9);
    in.ver = 10, in.card = NULL; /* a record without one keeps ours */
    record(cs, &in, true);
    assert(k->card && gd_contacts_save(cs));
    gd_contacts_close(cs);
    cs = open_store(dir);
    assert(gd_contacts_find(cs, PEER)->card && !strcmp(gd_contacts_find(cs, PEER)->card->name, "second"));
    gd_contacts_close(cs);

    /* Full: the oldest without messages, not blocked and not accepted, goes. */
    cs = open_store(in_root("crowd"));
    char id[33];
    for (unsigned i = 0; i < GD_CONTACTS_MAX; ++i) {
        snprintf(id, sizeof(id), "%032x", i + 100);
        assert((k = gd_contacts_get(cs, id)));
        k->blocked = i == 0, k->accepted = i == 1;
    }
    char path[700];
    snprintf(path, sizeof(path), "%s/%032x.jsonl", cs->dir, 102);
    put(path, "x\n");
    assert(gd_contacts_get(cs, PEER) && cs->count == GD_CONTACTS_MAX);
    snprintf(id, sizeof(id), "%032x", 103);
    assert(!gd_contacts_find(cs, id));
    snprintf(id, sizeof(id), "%032x", 102);
    assert(gd_contacts_find(cs, id));
    for (size_t i = 0; i < cs->count; ++i) cs->list[i]->accepted = true;
    assert(!gd_contacts_get(cs, FULL) && cs->count == GD_CONTACTS_MAX);
    gd_contacts_close(cs);
}

static void test_join(void) {
    const char *dir = in_root("join");
    gd_contacts_t *cs = open_store(dir);
    gd_contact_t *a = gd_contacts_get(cs, PEER), *b = gd_contacts_get(cs, FULL);
    a->accepted = true, b->blocked = true, b->cleared = 2;
    strcpy(a->name, "Karim");
    gd_chat_log_t x, y;
    assert(gd_chat_log_load(dir, PEER, &cs->clock, &x) && gd_chat_log_load(dir, FULL, &cs->clock, &y));
    add(dir, &x, 1, 1); /* cleared in the other one */
    add(dir, &x, 3, 30);
    add(dir, &x, 5, 50);
    add(dir, &y, 4, 40);
    add(dir, &y, 5, 50); /* in both */
    gd_chat_log_free(&x);
    gd_chat_log_free(&y);
    assert(!gd_contacts_join(cs, PEER, PEER) && !gd_contacts_join(cs, ACCEPTED, FULL));
    assert(gd_contacts_join(cs, PEER, FULL));
    assert(!strcmp(a->to, FULL) && a->accepted && a->blocked && b->accepted && b->blocked && !strcmp(b->name, "Karim"));
    assert(gd_chat_log_load(dir, FULL, &cs->clock, &y) && y.count == 3 && y.msg[0].at == 30 && y.msg[1].at == 40);
    gd_chat_log_free(&y);
    assert(gd_chat_log_load(dir, PEER, &cs->clock, &x) && x.count == 0);
    gd_chat_log_free(&x);
    uint64_t clock = cs->clock;
    assert(gd_contacts_join(cs, PEER, FULL) && cs->clock == clock);
    gd_contacts_close(cs);
}

/* ---- the move from version 1 ---- */

static void v1_line(FILE *f, unsigned i, bool out, const char *state, unsigned at) {
    fprintf(f, "{\"id\":\"%032x\",\"out\":%s,\"text\":\"message %u\",\"at\":%u,\"state\":\"%s\"}\n", i,
            out ? "true" : "false", i, at, state);
}

static FILE *v1_file(const char *dir, const char *id) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, id);
    FILE *f = fopen(path, "w");
    assert(f);
    return f;
}

/* A folder as version 2.x leaves it: <name>/chat. */
static const char *v1(const char *name) {
    static char dir[700];
    char path[800];
    assert(mkdir(in_root(name), 0700) == 0);
    snprintf(dir, sizeof(dir), "%s/%s/chat", g_root, name);
    assert(mkdir(dir, 0700) == 0);
    snprintf(path, sizeof(path), "%s/chat.json", dir);
    put(path, "{\"v\":1,\"accepted\":[\"" ACCEPTED "\",\"" PAIRED "\"],\"blocked\":[\"" BLOCKED "\"],"
              "\"names\":{\"" PEER "\":\"Karim\",\"" BLOCKED "\":\"Spam\",\"" PAIRED "\":\"My phone\"}}");
    FILE *f = v1_file(dir, PEER);
    v1_line(f, 2, false, "new", 200); /* arrived first, written later */
    v1_line(f, 1, true, "delivered", 100);
    fputs("{broken\n", f);
    v1_line(f, 3, true, "waiting", 300);
    fputs("{\"id\":\"cut", f);
    assert(fclose(f) == 0);
    f = v1_file(dir, PAIRED);
    v1_line(f, 10, true, "delivered", 1);
    assert(fclose(f) == 0);
    f = v1_file(dir, FULL);
    for (unsigned i = 0; i < GD_CHAT_LINES_MAX; ++i) v1_line(f, 1000 + i, false, "read", i + 1);
    assert(fclose(f) == 0);
    return dir;
}

/* The folder that stays as version 2.x left it. */
static const char *originals(void) {
    static char path[128];
    snprintf(path, sizeof(path), "%s/original/chat", g_root);
    return path;
}

static const char *const V1_FILES[] = {"chat.json", PEER ".jsonl", PAIRED ".jsonl", FULL ".jsonl"};

static void assert_backup(const char *dir, const char *original) {
    char a[800], b[800];
    for (size_t i = 0; i < 4; ++i) {
        snprintf(a, sizeof(a), "%s.before-3/%s", dir, V1_FILES[i]);
        snprintf(b, sizeof(b), "%s/%s", original, V1_FILES[i]);
        assert(same_file(a, b));
    }
}

static size_t messages(const char *dir, const char *id, uint64_t *clock, uint64_t *seen, size_t *n) {
    gd_chat_log_t log;
    assert(gd_chat_log_load(dir, id, clock, &log) && !log.unnumbered);
    for (size_t i = 0; i < log.count; ++i) seen[(*n)++] = log.msg[i].c;
    size_t count = log.count;
    gd_chat_log_free(&log);
    return count;
}

static int by_number(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static void assert_moved(const char *dir, const char *original) {
    static uint64_t seen[2 * GD_CHAT_LINES_MAX];
    char path[800], own[800], was[800];
    size_t n = 0;
    uint64_t clock = 0;
    gd_contacts_t *cs = open_store(dir);
    assert(cs && cs->count == 4);
    gd_contact_t *peer = gd_contacts_find(cs, PEER), *blocked = gd_contacts_find(cs, BLOCKED);
    assert(peer && !peer->accepted && !strcmp(peer->name, "Karim") && peer->ver == 1);
    assert(blocked && blocked->blocked && !strcmp(blocked->name, "Spam"));
    assert(gd_contacts_find(cs, ACCEPTED)->accepted && gd_contacts_find(cs, FULL) && !gd_contacts_find(cs, PAIRED));
    snprintf(own, sizeof(own), "%s/own", dir);
    assert(messages(dir, PEER, &clock, seen, &n) == 3 && messages(dir, FULL, &clock, seen, &n) == GD_CHAT_LINES_MAX);
    assert(messages(own, PAIRED, &clock, seen, &n) == 1);
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, PAIRED);
    assert(!exists(path));
    /* Every message has a number of its own, none above the store's. */
    qsort(seen, n, sizeof(*seen), by_number);
    for (size_t i = 1; i < n; ++i) assert(seen[i] > seen[i - 1]);
    assert(seen[0] > 0 && clock <= cs->clock);
    snprintf(path, sizeof(path), "%s/chat.json", dir);
    snprintf(was, sizeof(was), "%s/chat.json", original);
    assert(same_file(path, was));
    assert_backup(dir, original);
    gd_contacts_close(cs);
}

static void test_move(void) {
    const char *original = originals();
    (void)v1("original");
    const char *dir = v1("move");
    gd_contacts_t *cs = open_store(dir);
    assert(cs);
    gd_chat_log_t log;
    assert(gd_chat_log_load(dir, PEER, &cs->clock, &log) && log.count == 3);
    assert(log.msg[0].at == 100 && log.msg[0].sort == 100 && log.msg[1].at == 200 && log.msg[2].state == GD_CHAT_WAITING);
    gd_chat_log_free(&log);
    gd_contacts_close(cs);
    assert_moved(dir, original);

    /* A second run changes nothing. */
    char path[800], full[800], epoch[17];
    snprintf(path, sizeof(path), "%s/contacts.json", dir);
    snprintf(full, sizeof(full), "%s/%s.jsonl", dir, FULL);
    char *before = slurp(path), *lines = slurp(full);
    cs = open_store(dir);
    memcpy(epoch, cs->epoch, 17);
    gd_contacts_close(cs);
    char *after = slurp(path), *same = slurp(full);
    assert(!strcmp(before, after) && !strcmp(lines, same));
    free(before), free(after), free(lines), free(same);

    /* A lost list is made again from the histories; the first copy is left alone. */
    assert(unlink(path) == 0);
    put(path, "{nonsense");
    cs = open_store(dir);
    assert(cs && cs->count == 4 && strcmp(cs->epoch, epoch) != 0 && gd_contacts_find(cs, BLOCKED)->blocked);
    gd_contacts_close(cs);
    assert_backup(dir, original);

    /* Version 1 wrote again for a paired device that was already moved: both are kept. */
    assert(unlink(path) == 0);
    FILE *f = v1_file(dir, PAIRED);
    v1_line(f, 11, false, "new", 2);
    assert(fclose(f) == 0);
    cs = open_store(dir);
    char own[800];
    snprintf(own, sizeof(own), "%s/own", dir);
    assert(cs && gd_chat_log_load(own, PAIRED, &cs->clock, &log) && log.count == 2);
    gd_chat_log_free(&log);
    gd_contacts_close(cs);
}

/* ---- interruptions ---- */

static int g_stop, g_steps;

static void on_step(void) {
    if (++g_steps == g_stop) _exit(7); /* as if the power went */
}

static void test_interrupted(void) {
    const char *original = originals();
    for (int stop = 1;; ++stop) {
        char name[32], path[800];
        snprintf(name, sizeof(name), "cut%d", stop);
        const char *dir = v1(name);
        fflush(NULL);
        pid_t pid = fork();
        assert(pid >= 0);
        if (pid == 0) {
            g_stop = stop;
            gd_chat_test_step = on_step;
            _exit(open_store(dir) ? 0 : 1);
        }
        int status;
        assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
        snprintf(path, sizeof(path), "%s/contacts.json", dir);
        bool done = WEXITSTATUS(status) == 0;
        if (!done) {
            assert(WEXITSTATUS(status) == 7);
            /* contacts.json comes last: only the very last step leaves it behind. */
            if (exists(path)) assert_moved(dir, original);
        }
        assert_moved(dir, original);
        if (done) {
            /* Each file copied and the copy named, one move, three rewrites, the list. */
            assert(stop > 10);
            printf("interrupted after each of %d steps\n", stop - 1);
            break;
        }
        assert(stop < 100);
    }
}

/* Every file of the original is still there as it was, in the folder or in its copy. */
static void assert_untouched(const char *dir, const char *original) {
    char a[800], b[800], c[800];
    for (size_t i = 0; i < 4; ++i) {
        snprintf(a, sizeof(a), "%s/%s", dir, V1_FILES[i]);
        snprintf(b, sizeof(b), "%s/%s", original, V1_FILES[i]);
        snprintf(c, sizeof(c), "%s.before-3/%s", dir, V1_FILES[i]);
        assert(same_file(a, b) || same_file(c, b));
    }
    snprintf(a, sizeof(a), "%s/contacts.json", dir);
    assert(!exists(a));
}

static void test_read_only(void) {
    if (geteuid() == 0) return; /* nothing is read-only then */
    const char *original = originals();
    const char *dir = v1("locked");
    assert(chmod(in_root("locked"), 0500) == 0); /* no copy can be made */
    assert(!open_store(dir));
    assert_untouched(dir, original);
    assert(chmod(in_root("locked"), 0700) == 0);
    assert(chmod(dir, 0500) == 0); /* copied, but nothing can be moved */
    assert(!open_store(dir));
    assert_untouched(dir, original);
    assert(chmod(dir, 0700) == 0);
    assert_moved(dir, original);
}

/* The disk takes no file above a size: a write stops half way, as when it is full. */
static void test_full_disk(void) {
    const char *original = originals();
    static const rlim_t limits[] = {0, 40, 300, 1000, 100000, 130000};
    for (size_t i = 0; i < sizeof(limits) / sizeof(*limits); ++i) {
        char name[32];
        snprintf(name, sizeof(name), "full%zu", i);
        const char *dir = v1(name);
        fflush(NULL);
        pid_t pid = fork();
        assert(pid >= 0);
        if (pid == 0) {
            struct rlimit lim = {limits[i], limits[i]};
            signal(SIGXFSZ, SIG_IGN);
            if (!freopen("/dev/null", "w", stderr) || setrlimit(RLIMIT_FSIZE, &lim) != 0) _exit(2);
            _exit(open_store(dir) ? 3 : 0);
        }
        int status;
        assert(waitpid(pid, &status, 0) == pid);
        if (status) fprintf(stderr, "limit %zu: status %d\n", (size_t)limits[i], status);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        assert_untouched(dir, original);
        assert_moved(dir, original);
    }
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/gd-chat-store-XXXXXX");
    assert(mkdtemp(g_root));
    test_text();
    test_kinds();
    test_log();
    test_long_file();
    test_merge();
    test_contacts();
    test_join();
    test_move();
    test_interrupted();
    test_read_only();
    test_full_disk();
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_chat_store: ok");
    return 0;
}
