/* What another device could try against a shared folder. Everything happens in one temporary
 * folder, which is also the home folder of the test. */

#undef NDEBUG
#include "services/gd_share_store.h"

#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static char g_root[64];

static const char *at(const char *rel) {
    static char bufs[8][512];
    static unsigned next;
    char *b = bufs[next++ % 8];
    snprintf(b, sizeof(bufs[0]), "%s/%s", g_root, rel);
    return b;
}

static void write_file(const char *rel, const char *text) {
    FILE *f = fopen(at(rel), "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static bool holds(const char *rel, const char *text) {
    char got[64] = "";
    FILE *f = fopen(at(rel), "r");
    if (!f) return false;
    size_t n = fread(got, 1, sizeof(got) - 1, f);
    fclose(f);
    return n == strlen(text) && memcmp(got, text, n) == 0;
}

static bool exists(const char *rel) {
    struct stat st;
    return lstat(at(rel), &st) == 0;
}

static void make_dir(const char *rel) { assert(mkdir(at(rel), 0700) == 0); }

#define IS(result, word) assert((result) && strcmp((result), (word)) == 0)
#define OK(result) assert(!(result))

static const char *put(int root, const char *rel, const char *text, bool replace, char name[256]) {
    gd_share_put_t p;
    const char *why = gd_share_put_begin(root, rel, strlen(text), replace, &p);
    if (!why) why = gd_share_put_write(&p, text, strlen(text));
    if (!why) return gd_share_put_finish(&p, name);
    gd_share_put_abort(&p);
    return why;
}

static const char *get(int root, const char *rel, char *out, size_t cap) {
    int fd;
    uint64_t size;
    const char *why = gd_share_get(root, rel, &fd, &size);
    if (why) return why;
    ssize_t n = read(fd, out, cap - 1);
    out[n < 0 ? 0 : n] = '\0';
    close(fd);
    return NULL;
}

/* How many entries of `rel`; `find` must be among them unless NULL. */
static size_t listed(int root, const char *rel, const char *find) {
    static gd_share_entry_t e[GD_SHARE_PAGE];
    size_t count = 0;
    bool more = false, found = false;
    OK(gd_share_list(root, rel, "", e, &count, &more));
    for (size_t i = 0; i < count; ++i) found = found || (find && !strcmp(e[i].name, find));
    assert(!find || found);
    return count;
}

static void test_paths(void) {
    static const char *const bad[] = {"..",    "a/..",  "../a",  "a/../b", "/etc/passwd", "/",  "a/",   "a//b",
                                      ".",     "./a",   "a/./b", "a\nb",   "a\rb",        "\t", "a\x7f", "a\xc2\x85",
                                      "a\xff", "\xc0\xaf", "x/.ghostdesk-0123456789abcdef.part"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) assert(!gd_share_path_ok(bad[i], strlen(bad[i])));
    assert(!gd_share_path_ok("a\0b", 3));
    assert(gd_share_path_ok("", 0) && gd_share_path_ok("a/b c/..d/é (2).txt", strlen("a/b c/..d/é (2).txt")));
    char path[1100] = "";
    for (int i = 0; i < 32; ++i) strcat(path, i ? "/a" : "a");
    assert(gd_share_path_ok(path, strlen(path)));
    strcat(path, "/a");
    assert(!gd_share_path_ok(path, strlen(path)));
    memset(path, 'a', 1025);
    for (int i = 200; i < 1025; i += 200) path[i] = '/';
    path[1025] = '\0';
    assert(!gd_share_path_ok(path, 1025));
    path[1024] = '\0';
    assert(gd_share_path_ok(path, 1024));
}

static void test_levels(void) {
    static const struct {
        const char *t;
        bool replace, read, add, full;
    } want[] = {{"list", false, true, true, true},     {"get", false, true, true, true},
                {"put", false, false, true, true},     {"mkdir", false, false, true, true},
                {"put", true, false, false, true},     {"rename", false, false, false, true},
                {"delete", false, false, false, true}, {"other", false, false, false, false}};
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); ++i) {
        assert(gd_share_allowed(GD_SHARE_READ, want[i].t, want[i].replace) == want[i].read);
        assert(gd_share_allowed(GD_SHARE_ADD, want[i].t, want[i].replace) == want[i].add);
        assert(gd_share_allowed(GD_SHARE_FULL, want[i].t, want[i].replace) == want[i].full);
    }
}

static void test_forbidden(void) {
    static const char *const no[] = {"home", "home/.ssh", "home/.ssh/keys", "home/.gnupg", "home/.config",
                                     "home/.config/ghostdesk", "home/.config/ghostdesk/chat", "settings",
                                     "settings/ghostdesk", "settings/ghostdesk/chat"};
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); ++i) assert(gd_share_forbidden(at(no[i])));
    assert(gd_share_forbidden("/") && gd_share_forbidden("/tmp") && gd_share_forbidden(g_root));
    assert(gd_share_forbidden("/proc") && gd_share_forbidden("/proc/self") && gd_share_forbidden("/sys") &&
           gd_share_forbidden("/dev/shm") && gd_share_forbidden("relative"));
    assert(!gd_share_forbidden(at("home/Music")) && !gd_share_forbidden(at("share")));
    char real[PATH_MAX];
    assert(gd_share_resolve(at("share"), real));
    assert(!gd_share_resolve(at("share/file"), real) && !gd_share_resolve(at("missing"), real));
    assert(symlink(at("home/.ssh"), at("to-ssh")) == 0 && symlink("/", at("to-root")) == 0);
    assert(!gd_share_resolve(at("to-ssh"), real) && !gd_share_resolve(at("to-root"), real));
    assert(gd_share_open_root(at("to-ssh")) < 0 && gd_share_open_root(at("home/.ssh")) < 0);
    /* A shared folder that became a link afterwards is not opened. */
    assert(symlink(at("outside"), at("moved")) == 0 && gd_share_open_root(at("moved")) < 0);
    /* The keys can live elsewhere, behind a link. */
    make_dir("elsewhere");
    assert(symlink(at("elsewhere"), at("home/.gnupg")) == 0);
    assert(gd_share_forbidden(at("elsewhere")) && gd_share_forbidden(at("elsewhere/x")));
    assert(unlink(at("home/.gnupg")) == 0);
}

static void test_escapes(int root) {
    char got[64], name[256];
    assert(symlink("/etc/passwd", at("share/passwd")) == 0);
    assert(symlink(at("outside"), at("share/out")) == 0);
    assert(symlink("../outside", at("share/up")) == 0);
    assert(symlink("file", at("share/alias")) == 0);
    assert(mkfifo(at("share/pipe"), 0600) == 0);
    write_file("share/new\nline", "x");
    assert(listed(root, "", "file") == 1); /* links, the pipe and the odd name are left out */
    static const char *const links[] = {"passwd", "out/secret", "up/secret", "alias", "pipe", "out", ""};
    for (size_t i = 0; i < sizeof(links) / sizeof(links[0]); ++i) IS(get(root, links[i], got, sizeof(got)), "missing");
    IS(get(root, "../outside/secret", got, sizeof(got)), "name");
    IS(get(root, at("outside/secret"), got, sizeof(got)), "name");
    static gd_share_entry_t e[GD_SHARE_PAGE];
    size_t count;
    bool more;
    IS(gd_share_list(root, "out", "", e, &count, &more), "missing");
    IS(gd_share_list(root, "..", "", e, &count, &more), "name");
    IS(put(root, "out/new", "x", false, name), "missing");
    IS(put(root, "up/secret", "x", true, name), "missing");
    IS(put(root, "passwd", "x", true, name), "exists");
    IS(put(root, "pipe", "x", true, name), "exists");
    IS(put(root, "../outside/new", "x", false, name), "name");
    IS(gd_share_mkdir(root, "out/dir", name), "missing");
    IS(gd_share_mkdir(root, "..", name), "name");
    IS(gd_share_rename(root, "out/secret", "taken"), "missing");
    IS(gd_share_rename(root, "file", "out/file"), "missing");
    IS(gd_share_rename(root, "file", "../file"), "name");
    IS(gd_share_rename(root, "passwd", "p"), "missing");
    IS(gd_share_delete(root, "out/secret", false, NULL, NULL), "missing");
    IS(gd_share_delete(root, "out", true, NULL, NULL), "missing");
    IS(gd_share_delete(root, "passwd", false, NULL, NULL), "missing");
    IS(gd_share_delete(root, "", true, NULL, NULL), "permission");
    IS(gd_share_delete(root, "..", true, NULL, NULL), "name");
    /* A new file next to a link of its name leaves the link's target alone. */
    OK(put(root, "alias", "new", false, name));
    assert(!strcmp(name, "alias (2)") && holds("share/file", "inside"));
    assert(holds("outside/secret", "secret") && !exists("outside/new") && !exists("outside/dir"));
    assert(unlink(at("share/alias (2)")) == 0 && unlink(at("share/passwd")) == 0 && unlink(at("share/out")) == 0 &&
           unlink(at("share/up")) == 0 && unlink(at("share/alias")) == 0 && unlink(at("share/pipe")) == 0 &&
           unlink(at("share/new\nline")) == 0);
}

static atomic_bool g_swapping;

static void *swap_main(void *arg) {
    (void)arg;
    while (atomic_load(&g_swapping)) {
        assert(renameat2(AT_FDCWD, at("share/d"), AT_FDCWD, at("share/trap"), RENAME_EXCHANGE) == 0);
    }
    return NULL;
}

/* A folder that turns into a link out of the share while it is used. */
static void test_swap(int root) {
    make_dir("share/d");
    write_file("share/d/secret", "inside");
    assert(symlink(at("outside"), at("share/trap")) == 0);
    atomic_store(&g_swapping, true);
    pthread_t t;
    assert(pthread_create(&t, NULL, swap_main, NULL) == 0);
    char got[64], name[256];
    int read_ok = 0;
    for (int i = 0; i < 4000; ++i) {
        const char *why = get(root, "d/secret", got, sizeof(got));
        if (!why) assert(!strcmp(got, "inside")), ++read_ok;
        if (!put(root, "d/made", "x", false, name)) (void)gd_share_delete(root, "d/made", false, NULL, NULL);
        (void)gd_share_mkdir(root, "d/sub", name);
        (void)gd_share_delete(root, "d/sub", true, NULL, NULL);
    }
    atomic_store(&g_swapping, false);
    assert(pthread_join(t, NULL) == 0 && read_ok > 0);
    assert(holds("outside/secret", "secret") && !exists("outside/made") && !exists("outside/sub"));
}

static void test_uploads(int root) {
    char name[256], got[64];
    gd_share_put_t p;
    make_dir("share/u");
    /* Broken off: nothing stays. While under way it is hidden. */
    OK(gd_share_put_begin(root, "u/a.txt", 10, false, &p));
    OK(gd_share_put_write(&p, "12345", 5));
    assert(listed(root, "u", NULL) == 0 && !exists("share/u/a.txt"));
    gd_share_put_abort(&p);
    assert(rmdir(at("share/u")) == 0);
    make_dir("share/u");
    /* More than was announced, and less. */
    OK(gd_share_put_begin(root, "u/a.txt", 3, false, &p));
    IS(gd_share_put_write(&p, "1234", 4), "storage");
    IS(gd_share_put_finish(&p, name), "storage");
    assert(rmdir(at("share/u")) == 0);
    make_dir("share/u");
    IS(gd_share_put_begin(root, "u/big", GD_SHARE_SIZE_MAX, false, &p), "space");
    /* A taken name gets a number, up to 99. */
    for (int i = 1; i <= 99; ++i) OK(put(root, "u/a.txt", "x", false, name));
    assert(!strcmp(name, "a (99).txt") && exists("share/u/a (2).txt"));
    IS(put(root, "u/a.txt", "x", false, name), "exists");
    assert(listed(root, "u", "a.txt") == 99);
    OK(put(root, "u/a.txt", "new", true, name));
    OK(get(root, "u/a.txt", got, sizeof(got)));
    assert(!strcmp(name, "a.txt") && !strcmp(got, "new"));
    OK(put(root, "u/.rc", "x", false, name));
    OK(put(root, "u/.rc", "x", false, name));
    assert(!strcmp(name, ".rc (2)"));
    IS(put(root, "u", "x", true, name), "exists");
    OK(gd_share_mkdir(root, "u/dir", name));
    OK(gd_share_mkdir(root, "u/dir", name));
    assert(!strcmp(name, "dir (2)"));
    IS(gd_share_rename(root, "u/a.txt", "u/.rc"), "exists");
    IS(gd_share_rename(root, "u/dir", "u/dir/inside"), "name");
    OK(gd_share_rename(root, "u/dir", "u/other"));
    assert(exists("share/u/other"));
}

static void test_delete(int root) {
    make_dir("share/del");
    write_file("share/del/f", "x");
    assert(symlink(at("outside"), at("share/del/link")) == 0);
    IS(gd_share_delete(root, "del", false, NULL, NULL), "exists");
    OK(gd_share_delete(root, "del", true, NULL, NULL));
    assert(!exists("share/del") && holds("outside/secret", "secret"));
    make_dir("share/many");
    make_dir("share/many/sub");
    char rel[64];
    for (int i = 0; i < GD_SHARE_DELETE_MAX; ++i) { /* 10 001 with "sub" */
        snprintf(rel, sizeof(rel), "share/many/sub/%05d", i);
        write_file(rel, "");
    }
    static gd_share_entry_t e[GD_SHARE_PAGE];
    size_t count;
    bool more;
    OK(gd_share_list(root, "many/sub", "", e, &count, &more));
    assert(count == GD_SHARE_PAGE && more && !strcmp(e[0].name, "00000") && !strcmp(e[499].name, "00499"));
    OK(gd_share_list(root, "many/sub", "09600", e, &count, &more));
    assert(count == 399 && !more && !strcmp(e[0].name, "09601"));
    IS(gd_share_delete(root, "many", true, NULL, NULL), "many");
    assert(exists("share/many/sub/00000") && exists("share/many/sub/09999"));
    assert(unlink(at("share/many/sub/00000")) == 0);
    OK(gd_share_delete(root, "many", true, NULL, NULL));
    assert(!exists("share/many"));
}

static bool stop_now(void *asked) { return ++*(int *)asked > 0; }

/* A delete asks at every 64th entry whether it may go on. */
static void test_stopped(int root) {
    make_dir("share/halt");
    for (int i = 0; i < 70; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "share/halt/%d", i);
        write_file(name, "x");
    }
    int asked = 0;
    const char *why = gd_share_delete(root, "halt", true, stop_now, &asked);
    IS(why, "permission");
    assert(asked == 1 && listed(root, "halt", NULL) == 70);
    OK(gd_share_delete(root, "halt", true, NULL, NULL));
}

static void test_leftovers(int root) {
    const char *old = "share/u/other/.ghostdesk-0123456789abcdef.part";
    const char *young = "share/.ghostdesk-fedcba9876543210.part";
    write_file(old, "x");
    write_file(young, "x");
    write_file("share/u/other/kept", "x");
    struct timeval tv[2] = {{.tv_sec = time(NULL) - 90000}, {.tv_sec = time(NULL) - 90000}};
    assert(utimes(at(old), tv) == 0 && utimes(at("share/u/other/kept"), tv) == 0);
    gd_share_clean(root, NULL, NULL);
    assert(!exists(old) && exists(young) && exists("share/u/other/kept"));
    assert(unlink(at(young)) == 0);
}

static void test_store(void) {
    static gd_share_store_t s;
    const char *file = at("shares.json");
    gd_share_store_load(&s, file);
    assert(s.count == 0 && !s.unread);
    s.count = 1;
    gd_share_t *share = &s.list[0];
    snprintf(share->id, sizeof(share->id), "00112233445566aa");
    snprintf(share->name, sizeof(share->name), "Music");
    snprintf(share->path, sizeof(share->path), "%s", at("share"));
    share->level = GD_SHARE_ADD;
    share->devices = 1;
    memset(share->device[0], 'a', TR_NEARBY_ID_LEN);
    assert(gd_share_store_save(&s));
    struct stat st;
    assert(stat(file, &st) == 0 && (st.st_mode & 0777) == 0600);
    gd_share_store_load(&s, file);
    assert(s.count == 1 && s.list[0].level == GD_SHARE_ADD && s.list[0].devices == 1);
    assert(gd_share_store_names(&s.list[0], s.list[0].device[0]) && !gd_share_store_names(&s.list[0], "b"));
    static const char *const damaged[] = {
        "{", "{\"v\":2,\"shares\":[]}",
        "{\"v\":1,\"shares\":[{\"id\":\"00112233445566aa\",\"name\":\"x\",\"path\":\"/x\",\"level\":\"all\",\"devices\":[]}]}"};
    for (size_t i = 0; i < 3; ++i) {
        write_file("shares.json", damaged[i]);
        gd_share_store_load(&s, file);
        assert(s.count == 0 && !exists("shares.json") && exists("shares.json.damaged"));
    }
}

int main(void) {
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-sharefs-XXXXXX");
    assert(mkdtemp(g_root));
    make_dir("home");
    make_dir("home/.ssh");
    make_dir("home/.ssh/keys");
    make_dir("home/.config");
    make_dir("home/Music");
    make_dir("settings");
    make_dir("share");
    make_dir("outside");
    write_file("share/file", "inside");
    write_file("outside/secret", "secret");
    assert(setenv("HOME", at("home"), 1) == 0 && setenv("XDG_CONFIG_HOME", at("settings"), 1) == 0);

    test_paths();
    test_levels();
    test_forbidden();
    test_store();
    int root = gd_share_open_root(at("share"));
    assert(root >= 0);
    for (int without = 0; without < 2; ++without) { /* the second time as on an old kernel */
        gd_share_test_no_openat2(without != 0);
        test_escapes(root);
        test_swap(root);
        struct stat st;
        assert(lstat(at("share/d"), &st) == 0);
        const bool d_is_dir = S_ISDIR(st.st_mode);
        assert(unlink(at(d_is_dir ? "share/trap" : "share/d")) == 0);
        OK(gd_share_delete(root, d_is_dir ? "d" : "trap", true, NULL, NULL)); /* with what the race left in it */
        test_uploads(root);
        test_delete(root);
        test_stopped(root);
        test_leftovers(root);
        OK(gd_share_delete(root, "u", true, NULL, NULL));
    }
    close(root);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_share_fs: ok");
    return 0;
}
