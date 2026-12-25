#include "nearby/tr_nearby_trust.h"

#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[] = "/tmp/gd-trust-XXXXXX";

static const char *at(const char *leaf) {
    static char bufs[4][256];
    static size_t next;
    char *b = bufs[next++ % 4];
    snprintf(b, sizeof(bufs[0]), "%s/%s", g_dir, leaf);
    return b;
}

static void put(const char *leaf, const char *data) {
    FILE *f = fopen(at(leaf), "wb");
    assert(f && fputs(data, f) >= 0 && fclose(f) == 0);
}

static size_t slurp(const char *leaf, char *buf, size_t cap) {
    FILE *f = fopen(at(leaf), "rb");
    assert(f);
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n;
}

static bool private_file(const char *leaf) {
    struct stat st;
    return lstat(at(leaf), &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0600;
}

static void clear(void) {
    static const char *const leaves[] = {"nearby-paired.json", "nearby-paired.json.damaged",
                                         "nearby.json", "nearby-passkey.json", "elsewhere"};
    for (size_t i = 0; i < 5; ++i) {
        if (unlink(at(leaves[i])) != 0) (void)rmdir(at(leaves[i]));
    }
}

static tr_nearby_paired_t device(int i) {
    tr_nearby_paired_t d = {.since = 1000 + i};
    snprintf(d.id, sizeof(d.id), "%032x", i);
    snprintf(d.name, sizeof(d.name), "Zoé \"%d\"\n", i);
    snprintf(d.type, sizeof(d.type), i % 2 ? "phone" : "desktop");
    return d;
}

/* Opens and returns how many lines that wrote to stderr. */
static int open_lines(tr_nearby_trust_t **t) {
    char path[256], buf[4096];
    snprintf(path, sizeof(path), "%s", at("stderr"));
    fflush(stderr);
    int saved = dup(2);
    assert(saved >= 0 && freopen(path, "w", stderr));
    *t = tr_nearby_trust_open(g_dir);
    fflush(stderr);
    assert(dup2(saved, 2) == 2);
    close(saved);
    slurp("stderr", buf, sizeof(buf));
    unlink(path);
    int lines = 0;
    for (const char *p = buf; (p = strchr(p, '\n')); ++p) lines++;
    return lines;
}

static tr_nearby_trust_t *reopen(tr_nearby_trust_t *t) {
    tr_nearby_trust_close(t);
    assert(open_lines(&t) == 0 && t);
    return t;
}

static void test_devices(void) {
    tr_nearby_trust_t *t = reopen(NULL);
    static tr_nearby_paired_t list[TR_NEARBY_PAIRED_MAX];
    tr_nearby_paired_t d, got;
    assert(tr_nearby_trust_list(t, list) == 0);
    for (int i = 0; i < TR_NEARBY_PAIRED_MAX; ++i) {
        d = device(i);
        assert(tr_nearby_trust_add(t, &d));
    }
    d = device(64);
    assert(!tr_nearby_trust_add(t, &d) && !tr_nearby_trust_find(t, d.id, NULL));
    assert(private_file("nearby-paired.json"));

    t = reopen(t);
    assert(tr_nearby_trust_list(t, list) == TR_NEARBY_PAIRED_MAX);
    for (int i = 0; i < TR_NEARBY_PAIRED_MAX; ++i) {
        d = device(i);
        assert(tr_nearby_trust_find(t, d.id, &got) && memcmp(&d, &list[i], sizeof(d)) == 0);
        assert(strcmp(got.name, d.name) == 0 && strcmp(got.type, d.type) == 0 && got.since == d.since);
    }

    d = device(5); /* paired again under another name */
    snprintf(d.name, sizeof(d.name), "New name");
    assert(tr_nearby_trust_add(t, &d));
    assert(tr_nearby_trust_remove(t, device(3).id) && !tr_nearby_trust_remove(t, device(3).id));
    t = reopen(t);
    assert(tr_nearby_trust_list(t, list) == 63 && strcmp(list[4].name, "New name") == 0);
    assert(!tr_nearby_trust_find(t, device(3).id, NULL) && tr_nearby_trust_find(t, device(63).id, NULL));
    assert(!tr_nearby_trust_find(t, "", NULL) && !tr_nearby_trust_find(t, NULL, NULL));

    tr_nearby_paired_t bad[5];
    for (int i = 0; i < 5; ++i) bad[i] = device(70);
    bad[0].id[0] = 'A';
    bad[1].name[0] = '\0';
    snprintf(bad[2].type, sizeof(bad[2].type), "tablet");
    bad[3].since = -1;
    memset(bad[4].name, 'x', sizeof(bad[4].name));
    for (int i = 0; i < 5; ++i) assert(!tr_nearby_trust_add(t, &bad[i]));

    for (int i = 0; i < 64; ++i) assert(tr_nearby_trust_remove(t, device(i).id) == (i != 3));
    t = reopen(t);
    assert(tr_nearby_trust_list(t, list) == 0);

    /* what cannot be stored does not count */
    clear();
    assert(mkdir(at("nearby-paired.json"), 0700) == 0);
    d = device(1);
    assert(!tr_nearby_trust_add(t, &d) && !tr_nearby_trust_find(t, d.id, NULL));
    clear();
    assert(tr_nearby_trust_add(t, &d));
    clear();
    assert(mkdir(at("nearby-paired.json"), 0700) == 0);
    assert(!tr_nearby_trust_remove(t, d.id) && tr_nearby_trust_find(t, d.id, &got) && got.since == 1001);
    tr_nearby_trust_close(t);
    clear();
}

#define ID "\"id\":\"00000000000000000000000000000001\""
#define GOOD "{" ID ",\"name\":\"a\",\"type\":\"phone\",\"since\":1}"

/* Nobody is trusted, the file is set aside, and only the first start says so. */
static void set_aside(void) {
    tr_nearby_trust_t *t;
    tr_nearby_paired_t list[TR_NEARBY_PAIRED_MAX], d = device(1);
    struct stat st;
    assert(open_lines(&t) == 1 && t && tr_nearby_trust_list(t, list) == 0);
    assert(lstat(at("nearby-paired.json"), &st) != 0 && lstat(at("nearby-paired.json.damaged"), &st) == 0);
    t = reopen(t);
    assert(tr_nearby_trust_add(t, &d) && tr_nearby_trust_find(t, d.id, NULL));
    tr_nearby_trust_close(t);
    clear();
}

static void test_damaged(void) {
    static const char *const bad[] = {
        "", "[", "null", "{}", "[1]", "[" GOOD, "[" GOOD "," GOOD "]", "[" GOOD ",{}]",
        "[{" ID ",\"name\":\"a\",\"type\":\"phone\"}]",
        "[{" ID ",\"name\":\"a\",\"type\":\"phone\",\"since\":\"1\"}]",
        "[{" ID ",\"name\":\"a\",\"type\":\"phone\",\"since\":-1}]",
        "[{" ID ",\"name\":\"\",\"type\":\"phone\",\"since\":1}]",
        "[{" ID ",\"name\":\"a\\u0000b\",\"type\":\"phone\",\"since\":1}]",
        "[{" ID ",\"name\":\"a\",\"type\":\"tablet\",\"since\":1}]",
        "[{\"id\":\"0000\",\"name\":\"a\",\"type\":\"phone\",\"since\":1}]",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        put("nearby-paired.json", bad[i]);
        set_aside();
    }
    /* unknown fields are ignored, and a readable file becomes private */
    put("nearby-paired.json", "[{" ID ",\"name\":\"a\",\"type\":\"phone\",\"since\":1,\"more\":[]}]");
    assert(chmod(at("nearby-paired.json"), 0644) == 0);
    tr_nearby_trust_t *t = reopen(NULL);
    assert(tr_nearby_trust_find(t, device(1).id, NULL) && private_file("nearby-paired.json"));
    tr_nearby_trust_close(t);
    clear();

    /* too large */
    char *big = malloc(80001);
    assert(big);
    memset(big, ' ', 80000);
    big[0] = '[';
    big[79999] = ']';
    big[80000] = '\0';
    put("nearby-paired.json", big);
    free(big);
    set_aside();
}

static void test_foreign(void) {
    put("elsewhere", "[" GOOD "]"); /* a link to a list someone else may write */
    assert(symlink(at("elsewhere"), at("nearby-paired.json")) == 0);
    set_aside();
    assert(mkfifo(at("nearby-paired.json"), 0600) == 0); /* must not wait for a writer */
    set_aside();
    assert(mkdir(at("nearby-paired.json"), 0700) == 0);
    set_aside();
}

static void test_who(void) {
    static const struct {
        const char *json;
        tr_nearby_who_t who;
        int lines;
    } cases[] = {
        {"{\"visible\":true}\n", TR_NEARBY_WHO_EVERYONE, 0},
        {"{\"visible\":false}\n", TR_NEARBY_WHO_NOBODY, 0},
        {"{\"visible\":false,\"who\":\"paired\"}", TR_NEARBY_WHO_PAIRED, 0},
        {"{\"who\":\"everyone\"}", TR_NEARBY_WHO_EVERYONE, 0},
        {"{\"visible\":true,\"who\":\"friends\"}", TR_NEARBY_WHO_NOBODY, 1},
        {"{\"visible\":true,\"who\":1}", TR_NEARBY_WHO_NOBODY, 1},
        {"{\"visible\":1}", TR_NEARBY_WHO_NOBODY, 1},
        {"{", TR_NEARBY_WHO_NOBODY, 1},
    };
    tr_nearby_trust_t *t = reopen(NULL);
    assert(tr_nearby_trust_who(t) == TR_NEARBY_WHO_EVERYONE); /* nothing chosen yet */
    tr_nearby_trust_close(t);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        put("nearby.json", cases[i].json);
        assert(open_lines(&t) == cases[i].lines && tr_nearby_trust_who(t) == cases[i].who);
        tr_nearby_trust_close(t);
    }
    char buf[256];
    t = tr_nearby_trust_open(g_dir);
    for (int w = 2; w >= 0; --w) {
        tr_nearby_who_t parsed;
        assert(tr_nearby_who_parse(tr_nearby_who_name((tr_nearby_who_t)w), &parsed) && (int)parsed == w);
        assert(tr_nearby_trust_set_who(t, parsed) && private_file("nearby.json"));
        t = reopen(t);
        assert(tr_nearby_trust_who(t) == parsed);
        slurp("nearby.json", buf, sizeof(buf)); /* what version 1.8 would do with it */
        assert((strstr(buf, "\"visible\":true") != NULL) == (parsed == TR_NEARBY_WHO_EVERYONE));
    }
    assert(!tr_nearby_trust_set_who(t, (tr_nearby_who_t)3));
    tr_nearby_trust_close(t);
    clear();
}

static void test_passkey(void) {
    tr_nearby_trust_t *t = reopen(NULL);
    tr_nearby_verifier_t v, again;
    assert(!tr_nearby_trust_verifier(t, &v) && tr_nearby_trust_set_passkey(t, NULL));
    assert(!tr_nearby_trust_set_passkey(t, "12345") && !tr_nearby_trust_verifier(t, NULL));
    assert(tr_nearby_trust_set_passkey(t, "clé secrète") && tr_nearby_trust_verifier(t, &v));
    assert(private_file("nearby-passkey.json"));
    char buf[4096];
    slurp("nearby-passkey.json", buf, sizeof(buf));
    assert(!strstr(buf, "secr") && strstr(buf, "\"salt\"") && strstr(buf, "\"verifier\""));
    assert(!tr_nearby_trust_set_passkey(t, "short")); /* the old one stays */
    t = reopen(t);
    assert(tr_nearby_trust_verifier(t, &again) && memcmp(&v, &again, sizeof(v)) == 0);
    assert(tr_nearby_trust_set_passkey(t, NULL) && !tr_nearby_trust_verifier(t, NULL));
    assert(access(at("nearby-passkey.json"), F_OK) != 0);
    tr_nearby_trust_close(t);

    char *digit = strstr(buf, "\"verifier\":\"");
    assert(digit);
    digit[12] = 'G';
    const char *const bad[] = {buf, "", "{}", "{\"salt\":\"00\",\"verifier\":\"00\"}"};
    for (size_t i = 0; i < 4; ++i) {
        put("nearby-passkey.json", bad[i]);
        assert(open_lines(&t) == 1 && !tr_nearby_trust_verifier(t, NULL));
        tr_nearby_trust_close(t);
    }
    clear();
}

static tr_nearby_trust_t *g_shared;

static void *worker(void *arg) {
    int base = *(int *)arg;
    static _Thread_local tr_nearby_paired_t list[TR_NEARBY_PAIRED_MAX];
    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 10; ++i) {
            tr_nearby_paired_t d = device(base + i);
            assert(tr_nearby_trust_add(g_shared, &d) && tr_nearby_trust_find(g_shared, d.id, &d));
            size_t n = tr_nearby_trust_list(g_shared, list);
            assert(n > 0 && n <= 20);
            assert(tr_nearby_trust_set_who(g_shared, (tr_nearby_who_t)(i % 3)));
            (void)tr_nearby_trust_who(g_shared);
            (void)tr_nearby_trust_verifier(g_shared, NULL);
            if (round < 9) assert(tr_nearby_trust_remove(g_shared, d.id));
        }
    }
    assert(tr_nearby_trust_set_passkey(g_shared, base ? "123456" : "654321"));
    return NULL;
}

static void test_threads(void) {
    g_shared = reopen(NULL);
    pthread_t threads[2];
    int bases[2] = {0, 100};
    for (int i = 0; i < 2; ++i) assert(pthread_create(&threads[i], NULL, worker, &bases[i]) == 0);
    for (int i = 0; i < 2; ++i) assert(pthread_join(threads[i], NULL) == 0);
    g_shared = reopen(g_shared);
    tr_nearby_paired_t list[TR_NEARBY_PAIRED_MAX];
    assert(tr_nearby_trust_list(g_shared, list) == 20 && tr_nearby_trust_verifier(g_shared, NULL));
    tr_nearby_trust_close(g_shared);
    clear();
}

/* A device that asked us is stored only while the owner still wants that. */
static void test_admit(void) {
    tr_nearby_trust_t *t = tr_nearby_trust_open(g_dir);
    tr_nearby_paired_t one = device(1), two = device(2), bad = device(3);
    tr_nearby_verifier_t old, new;
    bad.name[0] = '\0';
    assert(tr_nearby_trust_set_passkey(t, "correct horse") && tr_nearby_trust_verifier(t, &old));
    assert(tr_nearby_trust_admit(t, &bad, NULL, false) == TR_NEARBY_NOT_STORED);
    assert(tr_nearby_trust_admit(t, &one, &old, false) == TR_NEARBY_ADMITTED && tr_nearby_trust_find(t, one.id, NULL));
    assert(tr_nearby_trust_set_passkey(t, "correct horse") && tr_nearby_trust_verifier(t, &new));
    assert(tr_nearby_trust_admit(t, &two, &old, true) == TR_NEARBY_OTHER_PASSKEY);
    assert(tr_nearby_trust_set_who(t, TR_NEARBY_WHO_PAIRED));
    assert(tr_nearby_trust_admit(t, &two, &new, false) == TR_NEARBY_NOT_WELCOME);
    assert(tr_nearby_trust_admit(t, &one, &new, false) == TR_NEARBY_ADMITTED);
    assert(tr_nearby_trust_set_who(t, TR_NEARBY_WHO_NOBODY));
    assert(tr_nearby_trust_admit(t, &one, NULL, false) == TR_NEARBY_NOT_WELCOME);
    assert(!tr_nearby_trust_find(t, two.id, NULL));
    assert(tr_nearby_trust_admit(t, &two, NULL, true) == TR_NEARBY_ADMITTED);
    assert(tr_nearby_trust_set_passkey(t, NULL));
    assert(tr_nearby_trust_admit(t, &two, &new, true) == TR_NEARBY_OTHER_PASSKEY);
    tr_nearby_trust_close(t);
    clear();
}

int main(void) {
    assert(mkdtemp(g_dir));
    assert(!tr_nearby_trust_open(NULL) && !tr_nearby_trust_open(""));
    test_devices();
    test_damaged();
    test_foreign();
    test_who();
    test_passkey();
    test_admit();
    test_threads();
    assert(rmdir(g_dir) == 0); /* nothing left behind */
    puts("test_nearby_trust: ok");
    return 0;
}
