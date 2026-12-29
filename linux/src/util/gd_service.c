#include "util/gd_service.h"
#include "tr_proc.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef GD_SERVICE_PACKAGED
#define GD_SERVICE_PACKAGED "/usr/lib/systemd/user/" GD_SERVICE_UNIT
#endif

#define GD_SERVICE_PROGRAM "/usr/bin/ghostdesk"
#define GD_SERVICE_TIMEOUT_MS 5000

/* The same text as linux/packaging/app-ghostdesk.service; test_service compares them. */
static const char k_unit_text[] =
    "[Unit]\n"
    "Description=GhostDesk remote desktop host (Faycal Rafa)\n"
    "After=graphical-session.target network-online.target\n"
    "PartOf=graphical-session.target\n"
    "\n"
    "[Service]\n"
    "Type=simple\n"
    "ExecStart=/usr/bin/ghostdesk up --foreground\n"
    "Restart=on-failure\n"
    "RestartSec=2\n"
    "TimeoutStopSec=20\n"
    "\n"
    "[Install]\n"
    "WantedBy=graphical-session.target default.target\n";

void gd_service_unit_of(const char *cgroup, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    for (const char *line = cgroup; line && *line;) {
        size_t len = strcspn(line, "\n");
        if (len > 3 && strncmp(line, "0::", 3) == 0) {
            size_t start = len;
            while (start > 3 && line[start - 1] != '/') start--;
            size_t n = len - start;
            if (n > 8 && n < cap && strncmp(line + len - 8, ".service", 8) == 0) {
                memcpy(out, line + start, n);
                out[n] = '\0';
            }
            return;
        }
        line += len;
        if (*line == '\n') line++;
    }
}

static void own_unit(char *out, size_t cap) {
    out[0] = '\0';
    FILE *f = fopen("/proc/self/cgroup", "re");
    if (!f) return;
    char text[4096];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = '\0';
    gd_service_unit_of(text, out, cap);
}

bool gd_service_inside(void) {
    char unit[256];
    own_unit(unit, sizeof(unit));
    return strcmp(unit, GD_SERVICE_UNIT) == 0 || strcmp(unit, GD_SERVICE_OLD) == 0;
}

bool gd_service_wants(int argc, char **argv, const char *self, bool usable) {
    if (!usable || !self) return false;
    if (strcmp(self, GD_SERVICE_PROGRAM) != 0 && !strstr(self, "/.local/share/ghostdesk/ota/")) {
        return false;
    }
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--no-qr") != 0) return false;
    }
    return true;
}

/* "systemctl --user <verb> [a] [b]"; on failure the last line of its output goes to err. */
static bool run_systemctl(const char *verb, const char *a, const char *b, char *err, size_t cap) {
    const char *argv[] = { "systemctl", "--user", verb, a, b, NULL };
    char *out = NULL;
    size_t len = 0;
    int code = -1;
    int rc = tr_proc_capture(argv, GD_SERVICE_TIMEOUT_MS, 64 * 1024, true, &out, &len, &code);
    bool ok = rc == 0 && code == 0;
    if (!ok && err && cap > 0) {
        while (rc == 0 && out && len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
            out[--len] = '\0';
        }
        if (rc == 0 && out && len > 0) {
            const char *last = strrchr(out, '\n');
            snprintf(err, cap, "%s", last ? last + 1 : out);
        } else {
            snprintf(err, cap, "systemctl --user %s failed", verb);
        }
    }
    free(out);
    return ok;
}

bool gd_service_usable(void) {
    return tr_proc_find_in_path("systemctl") && access(GD_SERVICE_PROGRAM, X_OK) == 0 &&
           run_systemctl("show-environment", NULL, NULL, NULL, 0);
}

bool gd_service_active(void) {
    return run_systemctl("is-active", "--quiet", GD_SERVICE_UNIT, NULL, 0);
}

bool gd_service_stop(void) {
    return run_systemctl("stop", GD_SERVICE_UNIT, NULL, NULL, 0);
}

static bool has_our_text(const char *path) {
    FILE *f = fopen(path, "re");
    if (!f) return false;
    char text[sizeof(k_unit_text) + 1];
    size_t n = fread(text, 1, sizeof(text), f);
    fclose(f);
    return n == sizeof(k_unit_text) - 1 && memcmp(text, k_unit_text, n) == 0;
}

static bool make_dirs(const char *dir) {
    char path[PATH_MAX];
    int n = snprintf(path, sizeof(path), "%s", dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) return false;
    for (char *p = path + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(path, 0755) != 0 && errno != EEXIST) return false;
        *p = '/';
    }
    return mkdir(path, 0755) == 0 || errno == EEXIST;
}

static bool write_unit(const char *dir, const char *path) {
    char tmp[PATH_MAX];
    int n = snprintf(tmp, sizeof(tmp), "%s.XXXXXX", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp) || !make_dirs(dir)) return false;
    int fd = mkostemp(tmp, O_CLOEXEC);
    if (fd < 0) return false;
    size_t len = sizeof(k_unit_text) - 1;
    bool ok = write(fd, k_unit_text, len) == (ssize_t)len && fchmod(fd, 0644) == 0;
    ok = close(fd) == 0 && ok;
    ok = ok && rename(tmp, path) == 0;
    if (!ok) unlink(tmp);
    return ok;
}

static bool is_link(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}

bool gd_service_ensure(char *err, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char dir[PATH_MAX - 128];
    int n = -1;
    if (xdg && xdg[0]) n = snprintf(dir, sizeof(dir), "%s/systemd/user", xdg);
    else if (home && home[0]) n = snprintf(dir, sizeof(dir), "%s/.config/systemd/user", home);
    if (n <= 0 || (size_t)n >= sizeof(dir)) {
        if (err && cap > 0) snprintf(err, cap, "no configuration directory");
        return false;
    }

    char unit[PATH_MAX];
    snprintf(unit, sizeof(unit), "%s/%s", dir, GD_SERVICE_UNIT);
    bool changed = false;
    if (access(GD_SERVICE_PACKAGED, F_OK) == 0) {
        changed = !is_link(unit) && has_our_text(unit) && unlink(unit) == 0;
    } else if (!has_our_text(unit)) {
        if (!write_unit(dir, unit)) {
            if (err && cap > 0) snprintf(err, cap, "cannot write %s", unit);
            return false;
        }
        changed = true;
    }

    static const char *const k_wants[] = { "graphical-session.target.wants",
                                           "default.target.wants" };
    char old[2][PATH_MAX];
    bool had_old = false;
    for (size_t i = 0; i < 2; ++i) {
        snprintf(old[i], sizeof(old[i]), "%s/%s/%s", dir, k_wants[i], GD_SERVICE_OLD);
        had_old = had_old || is_link(old[i]);
    }

    if (changed && !run_systemctl("daemon-reload", NULL, NULL, err, cap)) return false;
    if (!had_old) return true;

    /* Enable first: a failure keeps the old link, so the next call tries again. */
    if (!run_systemctl("enable", GD_SERVICE_UNIT, NULL, err, cap)) return false;
    for (size_t i = 0; i < 2; ++i) {
        if (is_link(old[i])) (void)unlink(old[i]);
    }
    return run_systemctl("daemon-reload", NULL, NULL, err, cap);
}

bool gd_service_start(bool again, char *err, size_t cap) {
    if (!gd_service_ensure(err, cap)) return false;
    /* A unit that failed too often refuses to start until it is reset. */
    (void)run_systemctl("reset-failed", GD_SERVICE_UNIT, NULL, NULL, 0);
    return run_systemctl(again ? "restart" : "start", GD_SERVICE_UNIT, NULL, err, cap);
}

bool gd_service_hand_over(void) {
    char unit[256];
    own_unit(unit, sizeof(unit));
    if (strcmp(unit, GD_SERVICE_OLD) != 0 || !gd_service_usable()) return false;
    char err[256] = "";
    if (!gd_service_ensure(err, sizeof(err))) {
        fprintf(stderr, "Staying in the old service: %s\n", err);
        return false;
    }

    /* Blocked before the request, so that the stop cannot end us in another way than with 0. */
    sigset_t term, before;
    sigemptyset(&term);
    sigaddset(&term, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &term, &before) != 0) return false;

    /* A transient unit of its own survives the stop of ours. */
    const char *argv[] = { "systemd-run", "--user", "--collect", "--quiet", "sh", "-c",
                           "systemctl --user stop " GD_SERVICE_OLD
                           "; systemctl --user start " GD_SERVICE_UNIT, NULL };
    char *out = NULL;
    size_t len = 0;
    int code = -1;
    bool ok = tr_proc_capture(argv, GD_SERVICE_TIMEOUT_MS, 64 * 1024, true, &out, &len, &code) == 0 &&
              code == 0;
    free(out);
    if (ok) {
        const struct timespec wait = { .tv_sec = 15, .tv_nsec = 0 };
        (void)sigtimedwait(&term, NULL, &wait);
    }
    (void)sigprocmask(SIG_SETMASK, &before, NULL);
    return ok;
}
