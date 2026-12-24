#include "tr_input.h"
#include "tr_proc.h"

#include "ext-data-control-v1-client-protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

enum {
    TR_CLIP_TIMEOUT_MS = 1500,
    TR_CLIP_MAX_BYTES  = 16 * 1024 * 1024,
    TR_CLIP_TYPES_CAP  = 8192,
    TR_CLIP_MAX_MIMES  = 64,
    TR_CLIP_MIME_CAP   = 128,
};

static int64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

static void set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void set_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFD, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

static void reap_child_with_timeout(pid_t pid, int timeout_ms, int *exit_code_out) {
    if (exit_code_out) *exit_code_out = -1;
    if (pid <= 0) return;
    int status = 0;
    const int64_t deadline = monotonic_ms() + timeout_ms;
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            if (exit_code_out && WIFEXITED(status)) *exit_code_out = WEXITSTATUS(status);
            return;
        }
        if (r < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (monotonic_ms() >= deadline) {
            (void)kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            return;
        }
        struct timespec nap = { .tv_sec = 0, .tv_nsec = 5 * 1000 * 1000 };
        nanosleep(&nap, NULL);
    }
}

static int run_capture_stdout(const char *const argv[], int timeout_ms, size_t max_bytes,
                              uint8_t **buf_out, size_t *len_out) {
    char *buf = NULL;
    size_t len = 0;
    int exit_code = -1;
    if (tr_proc_capture(argv, timeout_ms, max_bytes, false, &buf, &len, &exit_code) != 0 ||
        exit_code != 0) {
        free(buf);
        *buf_out = NULL;
        *len_out = 0;
        return -1;
    }
    *buf_out = (uint8_t *)buf;
    *len_out = len;
    return 0;
}

static bool mime_list_contains(const char *list, const char *target) {
    if (!list || !target) return false;
    const size_t tlen = strlen(target);
    const char *p = list;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t line_len = nl ? (size_t)(nl - p) : strlen(p);
        while (line_len > 0 && (p[line_len - 1] == '\r' || p[line_len - 1] == ' ')) --line_len;
        if (line_len == tlen && strncmp(p, target, tlen) == 0) return true;
        if (!nl) break;
        p = nl + 1;
    }
    return false;
}

/* --- Native ext-data-control-v1 fast-path (no popup / no focus steal) --- */
typedef struct {
    struct ext_data_control_offer_v1 *offer;
    char mimes[TR_CLIP_MAX_MIMES][TR_CLIP_MIME_CAP];
    size_t mime_count;
} ext_offer_t;

typedef struct {
    struct wl_display *dpy;
    struct wl_registry *reg;
    struct wl_seat *seat;
    struct ext_data_control_manager_v1 *mgr;
    struct ext_data_control_device_v1 *dev;
    ext_offer_t *sel;
} ext_ctx_t;

static void ext_offer_free(ext_offer_t *o) {
    if (!o) return;
    if (o->offer) ext_data_control_offer_v1_destroy(o->offer);
    free(o);
}

static void ext_on_mime(void *data, struct ext_data_control_offer_v1 *offer, const char *mime) {
    (void)offer;
    ext_offer_t *o = (ext_offer_t *)data;
    if (!o || !mime || !mime[0] || o->mime_count >= TR_CLIP_MAX_MIMES) return;
    snprintf(o->mimes[o->mime_count++], TR_CLIP_MIME_CAP, "%s", mime);
}

static const struct ext_data_control_offer_v1_listener g_ext_offer_ls = { .offer = ext_on_mime };

static void ext_on_data_offer(void *data, struct ext_data_control_device_v1 *dev,
                              struct ext_data_control_offer_v1 *id) {
    (void)data; (void)dev;
    if (!id) return;
    ext_offer_t *o = (ext_offer_t *)calloc(1, sizeof(*o));
    if (!o) return;
    o->offer = id;
    ext_data_control_offer_v1_add_listener(id, &g_ext_offer_ls, o);
}

static void ext_on_sel(void *data, struct ext_data_control_device_v1 *dev,
                       struct ext_data_control_offer_v1 *id) {
    (void)dev;
    ext_ctx_t *c = (ext_ctx_t *)data;
    if (c->sel) {
        ext_offer_free(c->sel);
        c->sel = NULL;
    }
    if (!id) return;
    ext_offer_t *o = (ext_offer_t *)ext_data_control_offer_v1_get_user_data(id);
    if (!o) {
        ext_data_control_offer_v1_destroy(id);
        return;
    }
    c->sel = o;
}

static void ext_on_prim(void *data, struct ext_data_control_device_v1 *dev,
                        struct ext_data_control_offer_v1 *id) {
    (void)data; (void)dev;
    if (!id) return;
    ext_offer_t *o = (ext_offer_t *)ext_data_control_offer_v1_get_user_data(id);
    if (o) ext_offer_free(o);
    else ext_data_control_offer_v1_destroy(id);
}

static void ext_on_fin(void *data, struct ext_data_control_device_v1 *dev) {
    (void)data; (void)dev;
}

static const struct ext_data_control_device_v1_listener g_ext_dev_ls = {
    .data_offer        = ext_on_data_offer,
    .selection         = ext_on_sel,
    .finished          = ext_on_fin,
    .primary_selection = ext_on_prim,
};

static void ext_on_global(void *data, struct wl_registry *reg, uint32_t name,
                          const char *iface, uint32_t version) {
    (void)version;
    ext_ctx_t *c = (ext_ctx_t *)data;
    if (!c->seat && strcmp(iface, wl_seat_interface.name) == 0) {
        c->seat = (struct wl_seat *)wl_registry_bind(reg, name, &wl_seat_interface, 1);
    } else if (!c->mgr && strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
        c->mgr = (struct ext_data_control_manager_v1 *)wl_registry_bind(
            reg, name, &ext_data_control_manager_v1_interface, 1);
    }
}

static void ext_on_remove(void *data, struct wl_registry *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener g_ext_reg_ls = {
    .global        = ext_on_global,
    .global_remove = ext_on_remove,
};

static bool ext_open(ext_ctx_t *c) {
    memset(c, 0, sizeof(*c));
    c->dpy = wl_display_connect(NULL);
    if (!c->dpy) return false;
    c->reg = wl_display_get_registry(c->dpy);
    wl_registry_add_listener(c->reg, &g_ext_reg_ls, c);
    (void)wl_display_roundtrip(c->dpy);
    if (!c->seat || !c->mgr) return false;
    c->dev = ext_data_control_manager_v1_get_data_device(c->mgr, c->seat);
    if (!c->dev) return false;
    ext_data_control_device_v1_add_listener(c->dev, &g_ext_dev_ls, c);
    (void)wl_display_roundtrip(c->dpy);
    return true;
}

static void ext_close(ext_ctx_t *c) {
    if (c->sel) ext_offer_free(c->sel);
    if (c->dev) ext_data_control_device_v1_destroy(c->dev);
    if (c->mgr) ext_data_control_manager_v1_destroy(c->mgr);
    if (c->seat) wl_seat_destroy(c->seat);
    if (c->reg) wl_registry_destroy(c->reg);
    if (c->dpy) wl_display_disconnect(c->dpy);
    memset(c, 0, sizeof(*c));
}

static bool ext_has(const ext_offer_t *o, const char *target) {
    for (size_t i = 0; i < o->mime_count; ++i) {
        if (strcmp(o->mimes[i], target) == 0) return true;
    }
    return false;
}

static int ext_read_pipe(ext_ctx_t *c, const char *mime, uint8_t **data_out, size_t *len_out) {
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return -1;
    ext_data_control_offer_v1_receive(c->sel->offer, mime, pfd[1]);
    (void)wl_display_flush(c->dpy);
    close(pfd[1]);
    set_nonblock(pfd[0]);

    size_t cap = 4096, len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) { close(pfd[0]); return -1; }
    int64_t deadline = monotonic_ms() + TR_CLIP_TIMEOUT_MS;
    bool ok = false;
    for (;;) {
        int64_t rem = deadline - monotonic_ms();
        if (rem <= 0) break;
        struct pollfd f = { .fd = pfd[0], .events = POLLIN, .revents = 0 };
        int pr = poll(&f, 1, (int)rem);
        if (pr < 0) { if (errno == EINTR) continue; break; }
        if (pr == 0) break;
        if (len + 4096 >= cap) {
            if (cap >= TR_CLIP_MAX_BYTES) break;
            size_t ncap = cap * 2;
            if (ncap > TR_CLIP_MAX_BYTES + 1) ncap = TR_CLIP_MAX_BYTES + 1;
            uint8_t *nb = (uint8_t *)realloc(buf, ncap);
            if (!nb) break;
            buf = nb; cap = ncap;
        }
        ssize_t n = read(pfd[0], buf + len, cap - 1 - len);
        if (n > 0) len += (size_t)n;
        else if (n == 0) { ok = true; break; }
        else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
    }
    close(pfd[0]);
    if (!ok) { free(buf); return -1; }
    buf[len] = '\0';
    *data_out = buf;
    *len_out = len;
    return 0;
}

int tr_clipboard_list_types(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';

    ext_ctx_t c;
    if (ext_open(&c)) {
        size_t off = 0;
        if (c.sel) {
            for (size_t i = 0; i < c.sel->mime_count; ++i) {
                size_t ml = strlen(c.sel->mimes[i]);
                if (off + ml + 2 >= cap) break;
                memcpy(out + off, c.sel->mimes[i], ml);
                off += ml;
                out[off++] = '\n';
            }
            out[off] = '\0';
        }
        ext_close(&c);
        return 0;
    }
    ext_close(&c);

    const char *list_argv[] = { "wl-paste", "--list-types", NULL };
    uint8_t *types_buf = NULL;
    size_t types_len = 0;
    if (run_capture_stdout(list_argv, 1000, TR_CLIP_TYPES_CAP, &types_buf, &types_len) != 0 ||
        !types_buf) {
        free(types_buf);
        return -1;
    }
    size_t n = types_len < cap - 1 ? types_len : cap - 1;
    memcpy(out, types_buf, n);
    out[n] = '\0';
    free(types_buf);
    return 0;
}

int tr_clipboard_read(char *mime_out, size_t mime_cap, uint8_t **data_out, size_t *len_out) {
    if (!data_out || !len_out) return -1;
    *data_out = NULL;
    *len_out = 0;

    ext_ctx_t c;
    if (ext_open(&c)) {
        int rc = -1;
        if (c.sel && !ext_has(c.sel, "x-kde-passwordManagerHint")) {
            const char *chosen = NULL;
            if (mime_out && mime_cap > 0 && mime_out[0] && ext_has(c.sel, mime_out)) chosen = mime_out;
            else if (ext_has(c.sel, "text/plain;charset=utf-8")) chosen = "text/plain;charset=utf-8";
            else if (ext_has(c.sel, "text/plain")) chosen = "text/plain";
            else if (ext_has(c.sel, "UTF8_STRING")) chosen = "UTF8_STRING";
            else if (ext_has(c.sel, "image/png")) chosen = "image/png";
            else if (ext_has(c.sel, "image/jpeg")) chosen = "image/jpeg";
            else if (ext_has(c.sel, "image/webp")) chosen = "image/webp";
            else if (ext_has(c.sel, "text/uri-list")) chosen = "text/uri-list";
            if (chosen) {
                rc = ext_read_pipe(&c, chosen, data_out, len_out);
                if (rc == 0 && mime_out && mime_cap > 0) {
                    const char *norm = (strcmp(chosen, "UTF8_STRING") == 0 || strcmp(chosen, "text/plain") == 0)
                                       ? "text/plain;charset=utf-8" : chosen;
                    snprintf(mime_out, mime_cap, "%s", norm);
                }
            }
        }
        ext_close(&c);
        return rc;
    }
    ext_close(&c);

    const char *list_argv[] = { "wl-paste", "--list-types", NULL };
    uint8_t *types_buf = NULL;
    size_t types_len = 0;
    const char *chosen_mime = NULL;

    if (run_capture_stdout(list_argv, 1000, TR_CLIP_TYPES_CAP, &types_buf, &types_len) == 0 &&
        types_buf != NULL) {
        const char *ts = (const char *)types_buf;
        if (mime_list_contains(ts, "x-kde-passwordManagerHint")) {
            free(types_buf);
            return -1;
        }
        if (mime_out && mime_cap > 0 && mime_out[0] && mime_list_contains(ts, mime_out)) chosen_mime = mime_out;
        else if (mime_list_contains(ts, "text/plain;charset=utf-8")) chosen_mime = "text/plain;charset=utf-8";
        else if (mime_list_contains(ts, "text/plain")) chosen_mime = "text/plain";
        else if (mime_list_contains(ts, "UTF8_STRING")) chosen_mime = "UTF8_STRING";
        else if (mime_list_contains(ts, "image/png")) chosen_mime = "image/png";
        else if (mime_list_contains(ts, "image/jpeg")) chosen_mime = "image/jpeg";
        else if (mime_list_contains(ts, "image/webp")) chosen_mime = "image/webp";
        else if (mime_list_contains(ts, "text/uri-list")) chosen_mime = "text/uri-list";
    }
    char mime_copy[128] = { 0 };
    if (chosen_mime) snprintf(mime_copy, sizeof(mime_copy), "%s", chosen_mime);
    free(types_buf);
    if (!mime_copy[0]) {
        snprintf(mime_copy, sizeof(mime_copy), "%s",
                 (mime_out && mime_cap > 0 && mime_out[0]) ? mime_out : "text/plain;charset=utf-8");
    }

    const bool is_text = (strncmp(mime_copy, "text/", 5) == 0 && strcmp(mime_copy, "text/uri-list") != 0) ||
                         strcmp(mime_copy, "UTF8_STRING") == 0;
    int rc = -1;
    if (is_text) {
        const char *argv[] = { "wl-paste", "--no-newline", "--type", mime_copy, NULL };
        rc = run_capture_stdout(argv, TR_CLIP_TIMEOUT_MS, TR_CLIP_MAX_BYTES, data_out, len_out);
        if (rc != 0) {
            const char *fb[] = { "wl-paste", "--no-newline", NULL };
            rc = run_capture_stdout(fb, TR_CLIP_TIMEOUT_MS, TR_CLIP_MAX_BYTES, data_out, len_out);
            if (rc == 0) snprintf(mime_copy, sizeof(mime_copy), "%s", "text/plain;charset=utf-8");
        }
    } else {
        const char *argv[] = { "wl-paste", "--type", mime_copy, NULL };
        rc = run_capture_stdout(argv, TR_CLIP_TIMEOUT_MS, TR_CLIP_MAX_BYTES, data_out, len_out);
    }
    if (rc == 0 && mime_out && mime_cap > 0) {
        const char *norm = (strcmp(mime_copy, "UTF8_STRING") == 0 || strcmp(mime_copy, "text/plain") == 0)
                           ? "text/plain;charset=utf-8" : mime_copy;
        snprintf(mime_out, mime_cap, "%s", norm);
    }
    return rc;
}

int tr_clipboard_write(const char *mime, const uint8_t *data, size_t len) {
    if (!data && len > 0) return -1;
    if (len > TR_CLIP_MAX_BYTES) return -1;
    char mime_buf[128];
    snprintf(mime_buf, sizeof(mime_buf), "%s", (mime && mime[0]) ? mime : "text/plain;charset=utf-8");

    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    set_cloexec(pipefd[0]);
    set_cloexec(pipefd[1]);
    pid_t pid = fork();
    if (pid < 0) { close(pipefd[0]); close(pipefd[1]); return -1; }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        (void)dup2(pipefd[0], STDIN_FILENO);
        close(pipefd[0]); close(pipefd[1]);
        tr_proc_close_fds_from(3);
        char *argv[] = { "wl-copy", "--type", mime_buf, NULL };
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pipefd[0]);
    set_nonblock(pipefd[1]);
    sigset_t sigpipe_set, old_mask;
    sigemptyset(&sigpipe_set);
    sigaddset(&sigpipe_set, SIGPIPE);
    const bool masked = (pthread_sigmask(SIG_BLOCK, &sigpipe_set, &old_mask) == 0);
    const int64_t deadline = monotonic_ms() + TR_CLIP_TIMEOUT_MS;
    size_t written = 0;
    bool write_ok = true;
    while (written < len) {
        int64_t rem = deadline - monotonic_ms();
        if (rem <= 0) { write_ok = false; break; }
        struct pollfd pfd = { .fd = pipefd[1], .events = POLLOUT, .revents = 0 };
        int pr = poll(&pfd, 1, (int)rem);
        if (pr < 0) { if (errno == EINTR) continue; write_ok = false; break; }
        if (pr == 0) { write_ok = false; break; }
        if (pfd.revents & POLLOUT) {
            ssize_t n = write(pipefd[1], data + written, len - written);
            if (n > 0) written += (size_t)n;
            else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) { write_ok = false; break; }
        } else if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) { write_ok = false; break; }
    }
    close(pipefd[1]);
    if (masked) {
#ifdef __linux__
        struct timespec zero = { 0, 0 };
        while (sigtimedwait(&sigpipe_set, NULL, &zero) > 0) {}
#endif
        (void)pthread_sigmask(SIG_SETMASK, &old_mask, NULL);
    }
    if (!write_ok) {
        (void)kill(pid, SIGKILL);
        reap_child_with_timeout(pid, 200, NULL);
        return -1;
    }
    int exit_code = -1;
    int64_t rem = deadline - monotonic_ms();
    reap_child_with_timeout(pid, rem > 100 ? (int)rem : 100, &exit_code);
    return (exit_code == 0) ? 0 : -1;
}
