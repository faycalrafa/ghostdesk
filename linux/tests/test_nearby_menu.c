#define TR_NEARBY_INTERNAL
#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_menu.h"
#include "transfer/tr_transfer_internal.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define WAIT(cond) \
    for (int i_ = 0; !(cond); ++i_, usleep(10000)) assert(i_ < 3000)
#define KDE "data/kio/servicemenus/ghostdesk-send.desktop"
#define GNOME "data/nautilus/scripts/Send to GhostDesk/"
#define NEMO "data/nemo/scripts/Send to GhostDesk/"
#define MARK(port) "# Made by GhostDesk, which also removes it. Port " port ".\n"
#define SELF "/opt/some where/bin/ghostdesk"

static char g_dir[64], g_text[65536];

static const char *in_dir(const char *leaf) {
    static char paths[4][512];
    static size_t next;
    char *path = paths[next++ % 4];
    snprintf(path, sizeof(paths[0]), "%s/%s", g_dir, leaf);
    return path;
}

static bool exists(const char *leaf) {
    struct stat st;
    return lstat(in_dir(leaf), &st) == 0;
}

static struct stat info(const char *leaf) {
    struct stat st;
    assert(lstat(in_dir(leaf), &st) == 0);
    return st;
}

/* The whole file, empty when there is none */
static const char *text(const char *leaf) {
    FILE *f = fopen(in_dir(leaf), "r");
    size_t len = f ? fread(g_text, 1, sizeof(g_text) - 1, f) : 0;
    if (f) fclose(f);
    g_text[len] = '\0';
    return g_text;
}

static bool has(const char *leaf, const char *part) { return strstr(text(leaf), part) != NULL; }

static int count_of(const char *leaf, const char *part) {
    int count = 0;
    for (const char *p = text(leaf); (p = strstr(p, part)); p += strlen(part)) count++;
    return count;
}

static void put(const char *leaf, const char *content, mode_t mode) {
    FILE *f = fopen(in_dir(leaf), "w");
    assert(f && fputs(content, f) >= 0 && fclose(f) == 0 && chmod(in_dir(leaf), mode) == 0);
}

static void run(const char *format, const char *arg) {
    char command[1024];
    snprintf(command, sizeof(command), format, arg);
    assert(system(command) == 0);
}

/* `digit` makes up the whole id, apart from the last group of the code. */
static tr_nearby_device_t device(const char *name, char digit, const char *group, bool via_tailnet) {
    tr_nearby_device_t d = {.type = "phone", .via_tailnet = via_tailnet};
    memset(d.id, digit, 32);
    memcpy(d.id + 12, group, 4);
    snprintf(d.name, sizeof(d.name), "%s", name);
    return d;
}

/* The tool rejects every Dolphin menu, KDE's own too, for its type; everything else must do. */
static void validate(void) {
    if (system("command -v desktop-file-validate >/dev/null 2>&1") != 0) return;
    run("sed '0,/^Type=Service$/s//Type=Application\\nName=x\\nExec=x/' '%s' > \"$HOME/checked.desktop\"", in_dir(KDE));
    run("desktop-file-validate %s", "\"$HOME/checked.desktop\"");
}

static void test_none(void) {
    tr_nearby_device_t none[1];
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF " (deleted)", "", 7442);
    assert(m);
    tr_nearby_menu_update(m, none, 0);
    WAIT(exists(NEMO "No devices found"));
    assert(strcmp(text(KDE),
                  MARK("7442") "[Desktop Entry]\nType=Service\nX-KDE-ServiceTypes=KonqPopupMenu/Plugin\n"
                  "MimeType=application/octet-stream;\nX-KDE-Protocols=file\nX-KDE-Priority=TopLevel\n"
                  "X-KDE-Submenu=Send to GhostDesk\nActions=device1;\n\n"
                  "[Desktop Action device1]\nName=No devices found\nIcon=ghostdesk\n"
                  "Exec=\"" SELF "\" panel\n") == 0);
    assert(has(GNOME "No devices found", "\nexec '" SELF "' panel\n"));
    assert((info(KDE).st_mode & 07777) == 0755 && (info(GNOME "No devices found").st_mode & 07777) == 0755);
    validate();
    tr_nearby_menu_stop(m);
    assert(!exists(KDE) && !exists(GNOME) && !exists(NEMO) && exists("data/nautilus/scripts"));
}

static void test_names(void) {
    char longest[64] = "";
    for (int i = 0; i < 21; ++i) strcat(longest, "語");
    tr_nearby_device_t d[] = {
        device("Zoé's Pixel", '1', "aaaa", false),
        device("x\nExec=evil\n[Desktop Action device1]", '2', "aaaa", false),
        device("../../../evil; $(touch evil) `id` %F", '3', "aaaa", false),
        device("\"quo\\ted\\n\" & 'single'", '4', "aaaa", true),
        device("..", '5', "aaaa", false),
        device(longest, '6', "aaaa", false),
        device(".hidden\t\x1B[1m", '7', "aaaa", false),
        device("bad id", 'x', "aaaa", false),
    };
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF, "", 7555);
    tr_nearby_menu_update(m, d, sizeof(d) / sizeof(d[0]));
    WAIT(exists(NEMO "_hidden[1m · 7777-7777-7777-AAAA"));
    validate();
    /* One entry each, and only our own commands */
    assert(has(KDE, "\nActions=device1;device2;device3;device4;device5;device6;device7;\n"));
    assert(count_of(KDE, "\n[Desktop Action ") == 7 && count_of(KDE, "\nName=") == 7);
    assert(count_of(KDE, "\nExec=") == 7 && count_of(KDE, "\nExec=\"" SELF "\" send --notify --port 7555 --to ") == 7);
    assert(has(KDE, "\nName=Zoé's Pixel · 1111-1111-1111-AAAA\nIcon=ghostdesk\n"
                    "Exec=\"" SELF "\" send --notify --port 7555 --to 1111-1111-1111-AAAA -- %F\n"));
    assert(has(KDE, "\nName=xExec=evil[Desktop Action device1] · 2222-2222-2222-AAAA\n"));
    assert(has(KDE, "\nName=../../../evil; $(touch evil) `id` %F · 3333-3333-3333-AAAA\n"));
    assert(has(KDE, "\nName=\"quo\\\\ted\\\\n\" & 'single' · 4444-4444-4444-AAAA · Tailscale\n"));
    assert(has(KDE, longest));

    static const char script[] = GNOME "_._.._.._evil; $(touch evil) `id` %F · 3333-3333-3333-AAAA";
    assert(exists(GNOME "_. · 5555-5555-5555-AAAA") && !exists("data/nautilus/evil") && !exists("evil"));
    assert(exists(GNOME "\"quo\\ted\\n\" & 'single' · 4444-4444-4444-AAAA · Tailscale"));
    assert(exists(GNOME "Zoé's Pixel · 1111-1111-1111-AAAA"));
    assert(strcmp(text(script), "#!/bin/sh\n" MARK("7555")
                                "exec '" SELF "' send --notify --port 7555 --to 3333-3333-3333-AAAA -- \"$@\"\n") == 0);
    run("test \"$(ls -A '%s' | wc -l)\" = 7", in_dir(GNOME));
    tr_nearby_menu_stop(m);
    assert(!exists(KDE) && !exists(GNOME) && !exists(NEMO));
}

/* Whoever takes the name of a device that is away must not look like it. */
static void test_same_names(void) {
    tr_nearby_device_t d[] = {device("Office PC", '1', "aaaa", true), device("Office PC", '2', "bbbb", true),
                              device("Office PC · 1111-1111-1111-AAAA", '3', "cccc", false)};
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF, "", 7442);
    tr_nearby_menu_update(m, d, 1);
    WAIT(exists(NEMO "Office PC · 1111-1111-1111-AAAA · Tailscale"));
    assert(has(KDE, "\nName=Office PC · 1111-1111-1111-AAAA · Tailscale\n"));
    d[2].paired = true; /* and so is listed first */
    tr_nearby_menu_update(m, d + 1, 2); /* the first one is gone */
    WAIT(exists(NEMO "Office PC · 2222-2222-2222-BBBB · Tailscale"));
    assert(!exists(NEMO "Office PC · 1111-1111-1111-AAAA · Tailscale") && !has(KDE, "1111"));
    assert(has(GNOME "Office PC · 2222-2222-2222-BBBB · Tailscale", " send --notify --to 2222-2222-2222-BBBB -- "));
    assert(has(KDE, "\nName=Office PC · 2222-2222-2222-BBBB · Tailscale\n"));
    assert(has(KDE, "\n[Desktop Action device1]\nName=Office PC · … · 3333-3333-3333-CCCC · Paired\n"));
    tr_nearby_menu_stop(m);
}

#define PIXEL "Pixel · 1111-1111-1111-AAAA"
#define TABLET "Tablet · 2222-2222-2222-AAAA"
#define LAPTOP "Laptop · 3333-3333-3333-AAAA"

static void test_rewriting(void) {
    run("mkdir -p '%s'", in_dir(GNOME));
    put(GNOME "Mine", "#!/bin/sh\necho mine\n", 0755);
    put(GNOME PIXEL, "somebody else's", 0644);
    put(GNOME "Left over", "#!/bin/sh\n" MARK("1") "exec x\n", 0755);
    put("target", "kept", 0644);
    assert(symlink(in_dir("target"), in_dir(NEMO "../Link")) != 0); /* no such folder yet */
    assert(symlink(in_dir("target"), in_dir(GNOME TABLET)) == 0);
    put("data/kio/servicemenus/other.desktop", "other", 0644);
    put("data/nautilus/scripts/Other", "other", 0755);

    tr_nearby_device_t d[] = {device("Pixel", '1', "aaaa", false), device("Tablet", '2', "aaaa", false),
                              device("Laptop", '3', "aaaa", false)};
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF, "", 7442);
    tr_nearby_menu_update(m, d, 3);
    WAIT(exists(NEMO LAPTOP));
    assert(!exists(GNOME "Left over"));
    struct stat kde = info(KDE), script = info(GNOME LAPTOP);

    /* The same list again, then one that differs, right after each other: at most one
     * writing per second, and only of what changed */
    tr_nearby_menu_update(m, d, 3);
    usleep(1300000);
    assert(info(KDE).st_ino == kde.st_ino && info(KDE).st_mtim.tv_nsec == kde.st_mtim.tv_nsec);
    snprintf(d[1].name, sizeof(d[1].name), "Phone");
    tr_nearby_menu_update(m, d, 3);
    WAIT(exists(NEMO "Phone · 2222-2222-2222-AAAA"));
    assert(info(KDE).st_ino != kde.st_ino && info(GNOME LAPTOP).st_ino == script.st_ino);
    snprintf(d[1].name, sizeof(d[1].name), "Watch");
    tr_nearby_menu_update(m, d, 3);
    usleep(300000);
    assert(!exists(NEMO "Watch · 2222-2222-2222-AAAA"));
    WAIT(exists(NEMO "Watch · 2222-2222-2222-AAAA"));
    assert(!exists(NEMO "Phone · 2222-2222-2222-AAAA") && !exists(NEMO TABLET));

    tr_nearby_menu_stop(m);
    assert(!exists(KDE) && !exists(GNOME LAPTOP) && !exists(NEMO));
    assert(strcmp(text(GNOME "Mine"), "#!/bin/sh\necho mine\n") == 0);
    assert(strcmp(text(GNOME PIXEL), "somebody else's") == 0 && (info(GNOME PIXEL).st_mode & 0777) == 0644);
    assert(S_ISLNK(info(GNOME TABLET).st_mode) && strcmp(text("target"), "kept") == 0);
    assert(exists("data/kio/servicemenus/other.desktop") && exists("data/nautilus/scripts/Other"));
}

/* A menu of the user's own under our name */
static void test_foreign_menu(void) {
    tr_nearby_device_t none[1];
    run("mkdir -p '%s'", in_dir("data/kio/servicemenus"));
    put(KDE, "my own menu", 0644);
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF, "", 7442);
    tr_nearby_menu_update(m, none, 0);
    WAIT(exists(NEMO "No devices found"));
    assert(strcmp(text(KDE), "my own menu") == 0);
    tr_nearby_menu_stop(m);
    assert(strcmp(text(KDE), "my own menu") == 0 && unlink(in_dir(KDE)) == 0);
}

/* The first host's port answers while it runs. */
static void test_two_hosts(void) {
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof(sa);
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0 && bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(fd, 64) == 0 &&
           getsockname(fd, (struct sockaddr *)&sa, &len) == 0);
    char port[32];
    snprintf(port, sizeof(port), " Port %u.\n", ntohs(sa.sin_port));
    tr_nearby_device_t d[] = {device("Pixel", '1', "aaaa", false), device("Tablet", '2', "aaaa", false)};
    tr_nearby_menu_t *first = tr_nearby_menu_start(SELF, "", ntohs(sa.sin_port));
    tr_nearby_menu_update(first, d, 1);
    WAIT(exists(NEMO PIXEL));
    tr_nearby_menu_t *second = tr_nearby_menu_start(SELF, "", 1);
    tr_nearby_menu_update(second, d, 2);
    usleep(300000);
    assert(has(KDE, port) && !has(KDE, "Tablet") && has(GNOME PIXEL, port) && !exists(GNOME TABLET));
    tr_nearby_menu_stop(second);
    assert(has(KDE, port) && has(GNOME PIXEL, port) && has(NEMO PIXEL, port));

    /* The first one ends without cleaning up; then the second takes over by itself. */
    second = tr_nearby_menu_start(SELF, "", 1);
    tr_nearby_menu_update(second, d, 2);
    usleep(300000);
    assert(has(KDE, port));
    close(fd);
    WAIT(exists(NEMO TABLET));
    assert(has(KDE, " Port 1.\n") && has(GNOME PIXEL, " Port 1.\n") && !has(GNOME PIXEL, port));
    tr_nearby_menu_stop(first);
    assert(!exists(KDE) || has(KDE, " Port 1.\n"));
    tr_nearby_menu_stop(second);
    assert(!exists(KDE) && !exists(GNOME) && !exists(NEMO));
}

/* A device that changes its name all the time */
static void test_pace(void) {
    tr_nearby_menu_t *m = tr_nearby_menu_start(SELF, "", 7442);
    int written = 0;
    ino_t last = 0;
    for (int i = 0; i < 80; ++i, usleep(100000)) {
        char name[16];
        snprintf(name, sizeof(name), "n%d", i);
        tr_nearby_device_t d = device(name, '1', "aaaa", false);
        tr_nearby_menu_update(m, &d, 1);
        if (!exists(KDE)) continue;
        written += info(KDE).st_ino != last;
        last = info(KDE).st_ino;
    }
    assert(written >= 1 && written <= 2);
    WAIT(has(KDE, "\nName=n79 · ")); /* but the last one is not lost */
    tr_nearby_menu_stop(m);
}

/* Which command is run, and where the menu goes */
static void test_places(void) {
    tr_nearby_device_t none[1];
    run("mkdir -p '%s'", in_dir("ota/v9"));
    put("ota/v9/ghostdesk", "", 0755);
    put("programs/ghostdesk", "", 0755);
    char self[256], expected[256];
    snprintf(self, sizeof(self), "%s", in_dir("ota/v9/ghostdesk (deleted)"));
    snprintf(expected, sizeof(expected), "\nExec=\"%s\" panel\n", in_dir("programs/ghostdesk"));
    tr_nearby_menu_t *m = tr_nearby_menu_start(self, in_dir("ota"), 7442);
    tr_nearby_menu_update(m, none, 0);
    WAIT(exists(KDE));
    assert(has(KDE, expected));
    tr_nearby_menu_stop(m);

    assert(!tr_nearby_menu_start("/opt/$(evil)/bin/ghostdesk", "", 7442));
    assert(!tr_nearby_menu_start("relative/bin/ghostdesk", "", 7442));
    tr_nearby_menu_update(NULL, none, 0);
    tr_nearby_menu_stop(NULL);

    /* Without the variable: the home folder, but only for an installed program */
    unsetenv("XDG_DATA_HOME");
    assert(!tr_nearby_menu_start("/src/linux/build/ghostdesk", "", 7442));
    m = tr_nearby_menu_start(SELF, "", 7442);
    tr_nearby_menu_update(m, none, 0);
    WAIT(exists("home/.local/share/kio/servicemenus/ghostdesk-send.desktop"));
    tr_nearby_menu_stop(m);
    assert(setenv("XDG_DATA_HOME", in_dir("data"), 1) == 0);
    m = tr_nearby_menu_start("/src/linux/build/ghostdesk", "", 7442);
    assert(m);
    tr_nearby_menu_stop(m);

    /* Only the file managers that are there */
    assert(unlink(in_dir("programs/nemo")) == 0);
    m = tr_nearby_menu_start(SELF, "", 7442);
    tr_nearby_menu_update(m, none, 0);
    WAIT(exists(GNOME "No devices found"));
    usleep(100000);
    assert(!exists(NEMO));
    tr_nearby_menu_stop(m);
}

/* ---- on_devices ---- */

/* Nothing is sent here, so the clipboard part of transfers stays out of this test. */
void tr_transfer_ensure_staging_dir(char *out, size_t cap) { snprintf(out, cap, "%s", g_dir); }
void tr_transfer_prune_staging(const char *drops_dir, time_t max_age_sec, const char *skip_name) {
    (void)drops_dir, (void)max_age_sec, (void)skip_name;
}

static tr_nearby_t *_Atomic g_n;
static atomic_int g_calls, g_listed;

static void on_devices(void *user) {
    assert(user == &g_calls);
    tr_nearby_device_t list[4];
    tr_nearby_t *n = atomic_load(&g_n);
    if (n) atomic_store(&g_listed, (int)tr_nearby_devices(n, list, 4)); /* would hang under the lock */
    atomic_fetch_add(&g_calls, 1);
}

static void test_list_changes(void) {
    static const char id[] = "0123456789abcdef0123456789abcdef";
    char key[128];
    snprintf(key, sizeof(key), "%s", in_dir("key.pem"));
    tr_transfer_t *transfer = tr_transfer_create();
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = "here", .transfer = transfer,
                              .hidden = true, .on_devices = on_devices, .user = &g_calls};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    atomic_store(&g_n, n);
    tr_nearby_test_add_device(n, id, "Pixel", "127.0.0.1", 9);
    assert(g_calls == 1 && g_listed == 1);
    tr_nearby_test_add_device(n, id, "Pixel", "127.0.0.1", 9); /* heard again */
    tr_nearby_test_goodbye(n, "ffffffffffffffffffffffffffffffff", "127.0.0.1");
    assert(g_calls == 1);
    tr_nearby_test_add_device(n, id, "Phone", "127.0.0.1", 9);
    assert(g_calls == 2 && g_listed == 1);
    tr_nearby_test_goodbye(n, id, "127.0.0.1");
    assert(g_calls == 3 && g_listed == 0);
    tr_nearby_test_add_device(n, id, "Phone", "127.0.0.1", 9);
    tr_nearby_test_expire(n); /* nobody listens there */
    assert(g_calls == 5 && g_listed == 0);
    tr_nearby_stop(n);
    tr_transfer_destroy(transfer);
}

int main(void) {
    snprintf(g_dir, sizeof(g_dir), "/tmp/ghostdesk-menu-XXXXXX");
    assert(mkdtemp(g_dir));
    run("mkdir -p '%s'", in_dir("programs"));
    run("mkdir -p '%s'", in_dir("home"));
    put("programs/nautilus", "", 0755);
    put("programs/nemo", "", 0755);
    char path[4096];
    snprintf(path, sizeof(path), "%s:/usr/bin:/bin", in_dir("programs"));
    assert(setenv("PATH", path, 1) == 0 && setenv("HOME", in_dir("home"), 1) == 0);
    assert(setenv("XDG_DATA_HOME", in_dir("data"), 1) == 0);
    test_none();
    test_names();
    test_same_names();
    test_foreign_menu();
    test_two_hosts();
    test_pace();
    test_rewriting();
    test_places();
    test_list_changes();
    run("rm -rf '%s'", g_dir);
    puts("test_nearby_menu: ok");
    return 0;
}
