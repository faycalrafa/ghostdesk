#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "tr_isolated_session.h"
#include "tr_kde_power.h"
#include "tr_proc.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_sess_mu = PTHREAD_MUTEX_INITIALIZER;
static gd_session_state_t g_sess = {
    .mode = GD_SESSION_OPEN_PHYSICAL,
    .isolated_running = false,
    .isolated_pid = -1,
};

bool gd_session_mode_parse(const char *raw, gd_session_mode_t *out) {
    if (!raw || !raw[0] || !out) return false;
    if (strcasecmp(raw, "open_physical") == 0 || strcasecmp(raw, "open") == 0 ||
        strcasecmp(raw, "physical") == 0) {
        *out = GD_SESSION_OPEN_PHYSICAL;
        return true;
    }
    if (strcasecmp(raw, "open_virtual_privacy") == 0 || strcasecmp(raw, "virtual") == 0 ||
        strcasecmp(raw, "privacy") == 0 || strcasecmp(raw, "screen_off") == 0) {
        *out = GD_SESSION_OPEN_VIRTUAL_PRIVACY;
        return true;
    }
    if (strcasecmp(raw, "new_isolated") == 0 || strcasecmp(raw, "new") == 0 ||
        strcasecmp(raw, "isolated") == 0) {
        *out = GD_SESSION_NEW_ISOLATED;
        return true;
    }
    return false;
}

const char *gd_session_mode_str(gd_session_mode_t mode) {
    switch (mode) {
        case GD_SESSION_OPEN_VIRTUAL_PRIVACY: return "open_virtual_privacy";
        case GD_SESSION_NEW_ISOLATED: return "new_isolated";
        case GD_SESSION_OPEN_PHYSICAL:
        default: return "open_physical";
    }
}

static bool pid_alive_locked(void) {
    if (g_sess.isolated_pid <= 0) {
        g_sess.isolated_running = false;
        return false;
    }
    int st = 0;
    pid_t r = waitpid(g_sess.isolated_pid, &st, WNOHANG);
    if (r == g_sess.isolated_pid || (r < 0 && errno == ECHILD)) {
        g_sess.isolated_pid = -1;
        g_sess.isolated_running = false;
        g_sess.isolated_socket[0] = '\0';
        return false;
    }
    g_sess.isolated_running = true;
    return true;
}

void gd_session_get_state(gd_session_state_t *out) {
    if (!out) return;
    pthread_mutex_lock(&g_sess_mu);
    (void)pid_alive_locked();
    *out = g_sess;
    pthread_mutex_unlock(&g_sess_mu);
}

static void stop_isolated_locked(void) {
    if (g_sess.isolated_pid > 0) {
        pid_t pid = g_sess.isolated_pid;
        (void)kill(-pid, SIGTERM);
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 25000000L };
        for (int i = 0; i < 20; ++i) {
            int st = 0;
            if (waitpid(pid, &st, WNOHANG) == pid) {
                g_sess.isolated_pid = -1;
                g_sess.isolated_running = false;
                g_sess.isolated_socket[0] = '\0';
                return;
            }
            nanosleep(&ts, NULL);
        }
        (void)kill(-pid, SIGKILL);
        int st = 0;
        (void)waitpid(pid, &st, 0);
    }
    g_sess.isolated_pid = -1;
    g_sess.isolated_running = false;
    g_sess.isolated_socket[0] = '\0';
}

void gd_session_stop_isolated(void) {
    pthread_mutex_lock(&g_sess_mu);
    stop_isolated_locked();
    if (g_sess.mode == GD_SESSION_NEW_ISOLATED) {
        g_sess.mode = GD_SESSION_OPEN_PHYSICAL;
    }
    pthread_mutex_unlock(&g_sess_mu);
}

static bool wait_for_wayland_socket(const char *sock_name, int timeout_ms) {
    const char *xdg_rt = getenv("XDG_RUNTIME_DIR");
    if (!xdg_rt || !xdg_rt[0] || !sock_name || !sock_name[0]) return false;
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", xdg_rt, sock_name);
    struct timespec ts = { .tv_sec = 0, .tv_nsec = 50000000L };
    int tries = timeout_ms / 50;
    if (tries < 1) tries = 1;
    for (int i = 0; i < tries; ++i) {
        struct stat st;
        if (stat(path, &st) == 0) return true;
        nanosleep(&ts, NULL);
    }
    return false;
}

static int start_isolated_locked(int width, int height, char *err_out, size_t err_cap) {
    if (pid_alive_locked()) {
        g_sess.mode = GD_SESSION_NEW_ISOLATED;
        return 0;
    }
    if (width < 640 || width > 3840) width = 1280;
    if (height < 480 || height > 2160) height = 720;

    char sock[96];
    snprintf(sock, sizeof(sock), "ghostdesk-iso-%ld", (long)getpid());
    char wbuf[16], hbuf[16];
    snprintf(wbuf, sizeof(wbuf), "%d", width);
    snprintf(hbuf, sizeof(hbuf), "%d", height);

    bool use_kwin = tr_proc_find_in_path("kwin_wayland");
    bool use_sway = !use_kwin && tr_proc_find_in_path("sway");
    if (!use_kwin && !use_sway) {
        snprintf(g_sess.last_error, sizeof(g_sess.last_error),
                 "No headless Wayland compositor found (kwin_wayland or sway).");
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "%s", g_sess.last_error);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        snprintf(g_sess.last_error, sizeof(g_sess.last_error), "fork() failed for isolated session.");
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "%s", g_sess.last_error);
        return -1;
    }
    if (pid == 0) {
        (void)setpgid(0, 0);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            (void)dup2(dn, STDIN_FILENO);
            (void)dup2(dn, STDOUT_FILENO);
            (void)dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        tr_proc_close_fds_from(3);
        if (use_kwin) {
            const char *shell_cmd = tr_proc_find_in_path("startplasma-wayland")
                ? "startplasma-wayland"
                : (tr_proc_find_in_path("konsole") ? "konsole" : "true");
            char *argv[] = {
                "kwin_wayland",
                "--virtual",
                "--width", wbuf,
                "--height", hbuf,
                "--socket", sock,
                "--no-lockscreen",
                "--no-global-shortcuts",
                "--no-kactivities",
                "--exit-with-session", (char *)shell_cmd,
                NULL
            };
            execvp(argv[0], argv);
        } else {
            setenv("WLR_BACKENDS", "headless", 1);
            setenv("WLR_LIBINPUT_NO_DEVICES", "1", 1);
            char *argv[] = {"sway", NULL};
            execvp(argv[0], argv);
        }
        _exit(127);
    }

    g_sess.isolated_pid = pid;
    g_sess.isolated_running = true;
    snprintf(g_sess.isolated_socket, sizeof(g_sess.isolated_socket), "%s", sock);
    g_sess.last_error[0] = '\0';

    if (use_kwin && !wait_for_wayland_socket(sock, 3000)) {
        if (!pid_alive_locked()) {
            snprintf(g_sess.last_error, sizeof(g_sess.last_error),
                     "Isolated kwin_wayland session exited during startup.");
            if (err_out && err_cap > 0) snprintf(err_out, err_cap, "%s", g_sess.last_error);
            return -1;
        }
    }

    g_sess.mode = GD_SESSION_NEW_ISOLATED;
    return 0;
}

int gd_session_set_mode(gd_session_mode_t mode, int width, int height,
                        char *err_out, size_t err_cap) {
    if (err_out && err_cap > 0) err_out[0] = '\0';
    int rc = 0;

    pthread_mutex_lock(&g_sess_mu);
    if (mode == GD_SESSION_OPEN_PHYSICAL) {
        stop_isolated_locked();
        g_sess.mode = GD_SESSION_OPEN_PHYSICAL;
        g_sess.last_error[0] = '\0';
        pthread_mutex_unlock(&g_sess_mu);
        (void)gd_power_set_screen_dpms(true);
        return 0;
    }
    if (mode == GD_SESSION_OPEN_VIRTUAL_PRIVACY) {
        stop_isolated_locked();
        g_sess.mode = GD_SESSION_OPEN_VIRTUAL_PRIVACY;
        g_sess.last_error[0] = '\0';
        pthread_mutex_unlock(&g_sess_mu);
        /* Blank physical monitor so the open session runs privately on virtual display. */
        (void)gd_power_set_screen_dpms(false);
        return 0;
    }
    if (mode == GD_SESSION_NEW_ISOLATED) {
        rc = start_isolated_locked(width, height, err_out, err_cap);
        pthread_mutex_unlock(&g_sess_mu);
        return rc;
    }
    pthread_mutex_unlock(&g_sess_mu);
    return -1;
}
