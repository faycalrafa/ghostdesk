#include "util/gd_service.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

#define UNIT_PATH "config/systemd/user/" GD_SERVICE_UNIT
#define OLD_LINK "config/systemd/user/default.target.wants/" GD_SERVICE_OLD

static const char *read_file(const char *path) {
    static char text[2][4096];
    static int slot;
    slot = !slot;
    FILE *f = fopen(path, "re");
    size_t n = f ? fread(text[slot], 1, sizeof(text[slot]) - 1, f) : 0;
    if (f) fclose(f);
    text[slot][n] = '\0';
    return text[slot];
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "we");
    CHECK(f != NULL);
    CHECK(fputs(text, f) >= 0);
    CHECK(fclose(f) == 0);
}

static ino_t inode_of(const char *path) {
    struct stat st;
    CHECK(stat(path, &st) == 0);
    return st.st_ino;
}

static void unit_is(const char *cgroup, const char *expected) {
    char unit[128];
    gd_service_unit_of(cgroup, unit, sizeof(unit));
    CHECK(strcmp(unit, expected) == 0);
}

static void test_unit_of(void) {
    const char *app = "0::/user.slice/user-1000.slice/user@1000.service/app.slice/";
    char text[256];
    snprintf(text, sizeof(text), "%s%s\n", app, GD_SERVICE_UNIT);
    unit_is(text, GD_SERVICE_UNIT);
    snprintf(text, sizeof(text), "%s%s\n", app, GD_SERVICE_OLD);
    unit_is(text, GD_SERVICE_OLD);
    snprintf(text, sizeof(text), "%sapp-org.kde.konsole-123.scope\n", app);
    unit_is(text, "");
    unit_is("0::/user.slice/user-1000.slice/session-2.scope\n", "");
    unit_is("", "");
}

static void test_wants(void) {
    static char no_qr[] = "--no-qr", port[] = "--port", headless[] = "--headless",
                foreground[] = "--foreground";
    static const char *const installed = "/usr/bin/ghostdesk";
    static const char *const updated = "/home/u/.local/share/ghostdesk/ota/v2.0.0/ghostdesk";
    const struct {
        const char *self;
        char *arg;
        bool usable, wants;
    } rows[] = {
        { installed, NULL, true, true },
        { updated, NULL, true, true },
        { installed, no_qr, true, true },
        { installed, NULL, false, false },
        { "/home/u/ghostdesk/linux/build-full/ghostdesk", NULL, true, false },
        { installed, port, true, false },
        { updated, headless, true, false },
        { installed, foreground, true, false },
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char *argv[] = { rows[i].arg, NULL };
        CHECK(gd_service_wants(rows[i].arg ? 1 : 0, argv, rows[i].self, rows[i].usable) ==
              rows[i].wants);
    }
}

int main(void) {
    test_unit_of();
    test_wants();

    char root[] = "/tmp/gd-service-XXXXXX";
    CHECK(mkdtemp(root) != NULL);
    CHECK(chdir(root) == 0);
    CHECK(mkdir("bin", 0700) == 0);
    /* No test may reach the real systemctl. */
    write_file("bin/systemctl", "#!/bin/sh\necho \"$*\" >>calls\n");
    CHECK(chmod("bin/systemctl", 0700) == 0);
    char path[PATH_MAX], config[PATH_MAX];
    snprintf(path, sizeof(path), "%s/bin:/usr/bin:/bin", root);
    snprintf(config, sizeof(config), "%s/config", root);
    CHECK(setenv("PATH", path, 1) == 0);
    CHECK(setenv("XDG_CONFIG_HOME", config, 1) == 0);

    char err[256] = "";
    /* No packaged unit: ours is written once, with the text of the package. */
    CHECK(gd_service_ensure(err, sizeof(err)));
    CHECK(strcmp(read_file(UNIT_PATH), read_file(GD_TEST_UNIT_SOURCE)) == 0);
    ino_t first = inode_of(UNIT_PATH);
    CHECK(gd_service_ensure(err, sizeof(err)));
    CHECK(inode_of(UNIT_PATH) == first);
    CHECK(strcmp(read_file("calls"), "--user daemon-reload\n") == 0);

    /* An enabled old name moves to the new unit. */
    CHECK(mkdir("config/systemd/user/default.target.wants", 0700) == 0);
    CHECK(symlink("/nowhere", OLD_LINK) == 0);
    CHECK(unlink("calls") == 0);
    CHECK(gd_service_ensure(err, sizeof(err)));
    CHECK(access(OLD_LINK, F_OK) != 0 && readlink(OLD_LINK, path, sizeof(path)) < 0);
    CHECK(strcmp(read_file("calls"),
                 "--user enable " GD_SERVICE_UNIT "\n--user daemon-reload\n") == 0);

    /* With the packaged unit our copy goes, a file with foreign text stays. */
    write_file("packaged.service", "packaged\n");
    CHECK(gd_service_ensure(err, sizeof(err)));
    CHECK(access(UNIT_PATH, F_OK) != 0);
    write_file(UNIT_PATH, "[Service]\nExecStart=/opt/mine\n");
    CHECK(gd_service_ensure(err, sizeof(err)));
    CHECK(strcmp(read_file(UNIT_PATH), "[Service]\nExecStart=/opt/mine\n") == 0);

    CHECK(unlink("calls") == 0);
    CHECK(gd_service_start(true, err, sizeof(err)));
    CHECK(strcmp(read_file("calls"), "--user reset-failed " GD_SERVICE_UNIT
                                     "\n--user restart " GD_SERVICE_UNIT "\n") == 0);
    write_file("bin/systemctl", "#!/bin/sh\necho first\necho 'the reason'\nexit 1\n");
    CHECK(!gd_service_start(false, err, sizeof(err)));
    CHECK(strcmp(err, "the reason") == 0);

    static const char *const k_made[] = {
        UNIT_PATH, "packaged.service", "calls", "bin/systemctl", "bin",
        "config/systemd/user/default.target.wants", "config/systemd/user", "config/systemd",
        "config",
    };
    for (size_t i = 0; i < sizeof(k_made) / sizeof(k_made[0]); ++i) (void)remove(k_made[i]);
    CHECK(chdir("/") == 0);
    CHECK(rmdir(root) == 0);
    puts("test_service: ok");
    return 0;
}
