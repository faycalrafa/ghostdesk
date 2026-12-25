#include "tr_panel_drop.h"
#include "tr_panel_nearby.h"
#include "tr_panel_rows.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

#define URI_LIST "text/uri-list"
#define READ_MS 5000
#define READ_CAP (1024 * 1024)

/* ---- list of files ---- */

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)(c | 0x20);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool percent_decode(char *s) {
    char *out = s;
    for (; *s; ++s) {
        int c = (unsigned char)*s;
        if (c == '%') {
            int hi = hex(s[1]), lo = hi < 0 ? -1 : hex(s[2]);
            if (lo < 0 || hi + lo == 0) return false;
            c = hi * 16 + lo;
            s += 2;
        }
        *out++ = (char)c;
    }
    *out = '\0';
    return true;
}

const char *tr_panel_uri_list_parse(char *text, size_t len, tr_panel_uri_list_t *out) {
    static const char unreadable[] = "The list of files could not be read.";
    memset(out, 0, sizeof(*out));
    if (memchr(text, '\0', len)) return unreadable;
    text[len] = '\0';
    for (char *line = text, *next; line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        size_t n = strlen(line);
        if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
        if (!line[0] || line[0] == '#') continue;
        char *path = strncmp(line, "file:///", 8) == 0             ? line + 7
                     : strncmp(line, "file://localhost/", 17) == 0 ? line + 16
                                                                   : NULL;
        if (!path) {
            out->skipped++;
            continue;
        }
        if (out->count == sizeof(out->paths) / sizeof(out->paths[0])) {
            return "At most 256 files can be sent at once.";
        }
        if (!percent_decode(path)) return unreadable;
        out->paths[out->count++] = path;
    }
    return NULL;
}

/* ---- worker ---- */

struct tr_panel_drop_job {
    int fd, stop_fd, wake_fd;
    uint16_t port;
    char device[33];
    atomic_int stage; /* what the worker is done with */
    /* Written before the stage that follows, read after it. */
    bool read_ok;
    char transfer[17];
    char error[320];
};
enum { STAGE_READING, STAGE_SENDING, STAGE_DONE };

static void advance(struct tr_panel_drop_job *job, int stage) {
    uint64_t one = 1;
    int wake = job->wake_fd; /* the job may be gone once the stage is set */
    atomic_store(&job->stage, stage);
    if (wake >= 0) (void)!write(wake, &one, sizeof(one));
}

/* Until the other program closes its end; false on failure, limit or stop. */
static bool read_all(const struct tr_panel_drop_job *job, char *buf, size_t *len) {
    int64_t deadline = tr_panel_monotonic_ms() + READ_MS;
    for (*len = 0;;) {
        struct pollfd fds[] = {{.fd = job->fd, .events = POLLIN}, {.fd = job->stop_fd, .events = POLLIN}};
        int64_t left = deadline - tr_panel_monotonic_ms();
        if (left <= 0) return false;
        int r = poll(fds, 2, (int)left);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0 || fds[1].revents) return false;
        ssize_t n = read(job->fd, buf + *len, READ_CAP + 1 - *len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n == 0;
        *len += (size_t)n;
        if (*len > READ_CAP) return false;
    }
}

static const char *check(const tr_panel_uri_list_t *list) {
    if (list->skipped) return "Only files on this computer can be sent. Nothing was sent.";
    if (list->count == 0) return "There were no files to send.";
    for (size_t i = 0; i < list->count; ++i) {
        struct stat sb;
        if (stat(list->paths[i], &sb) == 0 && S_ISDIR(sb.st_mode)) return "Folders can't be sent yet";
    }
    return NULL;
}

static void *worker_main(void *arg) {
    struct tr_panel_drop_job *job = arg;
    tr_panel_uri_list_t *list = malloc(sizeof(*list));
    char *buf = malloc(READ_CAP + 2);
    size_t len = 0;
    job->read_ok = list && buf && read_all(job, buf, &len);
    close(job->fd);
    const char *problem = job->read_ok ? NULL : "The list of files could not be read.";
    advance(job, STAGE_SENDING);
    if (!problem) problem = tr_panel_uri_list_parse(buf, len, list);
    if (!problem) problem = check(list);
    if (problem) {
        snprintf(job->error, sizeof(job->error), "%s", problem);
    } else if (tr_panel_nearby_send(job->port, job->device, list->paths, list->count, job->transfer,
                                    job->error, sizeof(job->error))) {
        job->error[0] = '\0';
    }
    free(buf);
    free(list);
    advance(job, STAGE_DONE);
    return NULL;
}

static void drop_offer(struct wl_data_offer **offer) {
    if (*offer) wl_data_offer_destroy(*offer);
    *offer = NULL;
}

void tr_panel_drop_poll(tr_wl_panel_t *p) {
    struct tr_panel_drop_job *job = p->drop.job;
    if (!job) return;
    int stage = atomic_load(&job->stage);
    if (stage >= STAGE_SENDING && p->drop.dropped) {
        /* Only now: the other program may forget the files once told. */
        if (job->read_ok && wl_data_offer_get_version(p->drop.dropped) >= WL_DATA_OFFER_FINISH_SINCE_VERSION) {
            wl_data_offer_finish(p->drop.dropped);
        }
        drop_offer(&p->drop.dropped);
    }
    if (stage != STAGE_DONE) return;
    pthread_join(p->drop.thread, NULL);
    p->drop.job = NULL;
    if (job->error[0]) {
        tr_panel_show_toast(p, job->error, 5000);
    } else {
        tr_panel_nearby_follow(&p->state, job->transfer);
        tr_panel_invalidate_refresh(p);
        tr_panel_start_refresh_async(p);
    }
    close(job->stop_fd);
    free(job);
}

/* Takes over `offer`, also on failure. */
static void start_worker(tr_wl_panel_t *p, struct wl_data_offer *offer, const char *device) {
    int fds[2] = {-1, -1};
    struct tr_panel_drop_job *job = calloc(1, sizeof(*job));
    if (!job || pipe2(fds, O_CLOEXEC) != 0) goto fail;
    job->stop_fd = eventfd(0, EFD_CLOEXEC);
    if (job->stop_fd < 0) goto fail;
    job->fd = fds[0];
    job->wake_fd = p->wake_evfd;
    job->port = p->state.host_running ? p->state.host_port : 0;
    snprintf(job->device, sizeof(job->device), "%s", device);
    if (pthread_create(&p->drop.thread, NULL, worker_main, job) != 0) {
        close(job->stop_fd);
        goto fail;
    }
    p->drop.job = job;
    p->drop.dropped = offer;
    wl_data_offer_receive(offer, URI_LIST, fds[1]);
    wl_display_flush(p->display);
    close(fds[1]); /* the request holds its own copy */
    return;
fail:
    if (fds[0] >= 0) close(fds[0]);
    if (fds[1] >= 0) close(fds[1]);
    free(job);
    drop_offer(&offer);
    tr_panel_show_toast(p, "The files could not be sent.", 4000);
}

/* ---- dragging ---- */

/* Chooses the device under the pointer and tells the other program. */
static void set_target(tr_wl_panel_t *p, const char *device, bool force) {
    if (!force && strcmp(p->state.nearby_drop_id, device) == 0) return;
    snprintf(p->state.nearby_drop_id, sizeof(p->state.nearby_drop_id), "%s", device);
    p->dirty = true;
    if (!p->drop.drag) return;
    wl_data_offer_accept(p->drop.drag, p->drop.serial, device[0] ? URI_LIST : NULL);
    if (wl_data_offer_get_version(p->drop.drag) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
        uint32_t action = device[0] ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
        wl_data_offer_set_actions(p->drop.drag, action, action);
    }
}

static void track(tr_wl_panel_t *p, wl_fixed_t sx, wl_fixed_t sy, bool force) {
    double pad = (double)p->state.shadow_pad;
    tr_hit_t h = tr_panel_hit_test(&p->layout, &p->state, p->scroll_y, wl_fixed_to_double(sx) - pad,
                                   wl_fixed_to_double(sy) - pad);
    /* The whole row of a device takes files, its button included. */
    bool on_device = p->drop.drag && p->drop.drag_files && (h.kind == TR_HIT_NEARBY_ROW || h.kind == TR_HIT_NEARBY_PAIR ||
                     h.kind == TR_HIT_NEARBY_CONNECT || h.kind == TR_HIT_NEARBY_CANCEL || h.kind == TR_HIT_NEARBY_MORE ||
                     h.kind == TR_HIT_SESSION_DISCONNECT);
    const char *device = on_device ? tr_panel_rows_device_at(&p->layout, &p->state, p->scroll_y,
                                                             wl_fixed_to_double(sy) - pad)
                                   : "";
    set_target(p, device, force);
}

static void on_offer_type(void *data, struct wl_data_offer *offer, const char *mime) {
    tr_wl_panel_t *p = data;
    if (offer == p->drop.fresh && strcmp(mime, URI_LIST) == 0) p->drop.fresh_files = true;
}
static void on_offer_source_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static void on_offer_action(void *data, struct wl_data_offer *offer, uint32_t action) {
    tr_wl_panel_t *p = data;
    if (offer == p->drop.drag) p->drop.action = action;
}
static const struct wl_data_offer_listener k_offer_listener = {
    .offer = on_offer_type,
    .source_actions = on_offer_source_actions,
    .action = on_offer_action,
};

static void on_data_offer(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    (void)dev;
    tr_wl_panel_t *p = data;
    drop_offer(&p->drop.fresh);
    p->drop.fresh = offer;
    p->drop.fresh_files = false;
    wl_data_offer_add_listener(offer, &k_offer_listener, p);
}

static void on_leave(void *data, struct wl_data_device *dev) {
    (void)dev;
    tr_wl_panel_t *p = data;
    drop_offer(&p->drop.drag);
    set_target(p, "", false);
}

static void on_enter(void *data, struct wl_data_device *dev, uint32_t serial, struct wl_surface *surface,
                     wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *offer) {
    (void)surface;
    tr_wl_panel_t *p = data;
    on_leave(p, dev);
    if (!offer || offer != p->drop.fresh) return;
    p->drop.drag = offer;
    p->drop.fresh = NULL;
    p->drop.drag_files = p->drop.fresh_files;
    p->drop.serial = serial;
    p->drop.action = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
    track(p, x, y, true);
}

static void on_motion(void *data, struct wl_data_device *dev, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
    (void)dev; (void)time;
    track(data, x, y, false);
}

static void on_drop(void *data, struct wl_data_device *dev) {
    (void)dev;
    tr_wl_panel_t *p = data;
    struct wl_data_offer *offer = p->drop.drag;
    char device[33];
    snprintf(device, sizeof(device), "%s", p->state.nearby_drop_id);
    bool wanted = offer && device[0] &&
                  (wl_data_offer_get_version(offer) < WL_DATA_OFFER_ACTION_SINCE_VERSION ||
                   p->drop.action == WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    p->drop.drag = NULL;
    set_target(p, "", false);
    if (wanted && !p->drop.job && tr_panel_nearby_device(&p->state, device)) {
        start_worker(p, offer, device);
        return;
    }
    drop_offer(&offer);
    if (wanted) {
        tr_panel_show_toast(p, p->drop.job ? "The previous files are still being prepared. Try again."
                                           : "That device is no longer nearby.", 4000);
    }
}

static void on_selection(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    (void)dev;
    tr_wl_panel_t *p = data;
    /* The clipboard: not used here. */
    if (offer && offer == p->drop.fresh) drop_offer(&p->drop.fresh);
}

static const struct wl_data_device_listener k_device_listener = {
    .data_offer = on_data_offer,
    .enter = on_enter,
    .leave = on_leave,
    .motion = on_motion,
    .drop = on_drop,
    .selection = on_selection,
};

/* ---- life cycle ---- */

void tr_panel_drop_bind(tr_wl_panel_t *p, struct wl_registry *reg, uint32_t name, uint32_t version) {
    if (p->drop.ddm) return;
    p->drop.ddm = wl_registry_bind(reg, name, &wl_data_device_manager_interface, version < 3 ? version : 3);
}

void tr_panel_drop_attach(tr_wl_panel_t *p) {
    if (!p->drop.ddm || !p->seat || p->drop.device) return;
    p->drop.device = wl_data_device_manager_get_data_device(p->drop.ddm, p->seat);
    if (p->drop.device) wl_data_device_add_listener(p->drop.device, &k_device_listener, p);
}

void tr_panel_drop_detach(tr_wl_panel_t *p) {
    struct tr_panel_drop_job *job = p->drop.job;
    if (job) {
        uint64_t one = 1;
        (void)!write(job->stop_fd, &one, sizeof(one));
        pthread_join(p->drop.thread, NULL);
        close(job->stop_fd);
        free(job);
        p->drop.job = NULL;
    }
    drop_offer(&p->drop.fresh);
    drop_offer(&p->drop.drag);
    drop_offer(&p->drop.dropped);
    if (p->drop.device && wl_data_device_get_version(p->drop.device) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION) {
        wl_data_device_release(p->drop.device);
    } else if (p->drop.device) {
        wl_data_device_destroy(p->drop.device);
    }
    p->drop.device = NULL;
    if (p->drop.ddm) wl_data_device_manager_destroy(p->drop.ddm);
    p->drop.ddm = NULL;
}
