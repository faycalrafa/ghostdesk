#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_nearby_receive_files.h"

#include "transfer/tr_transfer_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* The files of an offer: room for them, the owner's answer, and saving them. */

/* A sender that brings less than this within the idle limit counts as idle. */
#define PROGRESS_MIN 1024
#define SPARE_SPACE (UINT64_C(64) << 20)

typedef struct {
    tr_nearby_state_t state;
    const char *reason;
} outcome_t;

/* ---- asking ---- */

/* NULL when `total` fits in the Downloads folder with room to spare. */
const char *tr_nearby_space_problem(uint64_t total) {
    char dir[PATH_MAX];
    struct statvfs fs;
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", dir, sizeof(dir));
    if (statvfs(dir, &fs) != 0) return "storage";
    uint64_t available;
    if (__builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &available)) {
        available = UINT64_MAX;
    }
    return available > total + SPARE_SPACE ? NULL : "space";
}

static int take_answer(tr_nearby_t *n, tr_nearby_entry_t *e) {
    pthread_mutex_lock(&n->mu);
    int answer = e->answer;
    if (answer == TR_NEARBY_ANSWER_NONE) e->answer = TR_NEARBY_ANSWER_LATE;
    pthread_mutex_unlock(&n->mu);
    return answer;
}

/* ACTIVE when accepted. The sender must stay silent, so any byte ends the request. */
static outcome_t wait_for_answer(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t) {
    int64_t deadline = tr_nearby_now_ms() + n->answer_timeout_ms;
    for (;;) {
        tr_nearby_io_t io = tr_nearby_tls_peek(t);
        if (io == TR_NEARBY_IO_OK) return (outcome_t){TR_NEARBY_FAILED, "invalid"};
        if (io != TR_NEARBY_IO_TIMEOUT) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
        io = tr_nearby_tls_wait(t, POLLIN, e->answer_fd, deadline);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
        switch (take_answer(n, e)) { /* one given at the last moment still counts */
        case TR_NEARBY_ANSWER_YES:
            return (outcome_t){TR_NEARBY_ACTIVE, NULL};
        case TR_NEARBY_ANSWER_NO:
            return (outcome_t){TR_NEARBY_REFUSED, "declined"};
        default:
            return (outcome_t){TR_NEARBY_REFUSED, "timeout"};
        }
    }
}

/* ---- saving ---- */

static outcome_t broken_off(tr_nearby_io_t io) {
    if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
    bool closed = io == TR_NEARBY_IO_CLOSED || io == TR_NEARBY_IO_CUT;
    return (outcome_t){TR_NEARBY_FAILED, closed ? "size" : "connection"};
}

static const char *write_file(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t w = write(fd, buf, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return (w < 0 && (errno == ENOSPC || errno == EDQUOT)) ? "space" : "storage";
        buf += w;
        len -= (size_t)w;
    }
    return NULL;
}

/* tr_transfer decodes percent signs, which here are ordinary characters. */
static void escape_percent(const char *name, char out[256 * 3]) {
    size_t o = 0;
    for (; *name; ++name) {
        out[o++] = *name;
        if (*name == '%') {
            out[o++] = '2';
            out[o++] = '5';
        }
    }
    out[o] = '\0';
}

/* How a transfer moves on. Across files, or many small ones would seem slow. */
typedef struct {
    uint64_t done;
    uint64_t mark;    /* `done` when the time was last extended */
    int64_t deadline;
} pace_t;

/* DONE when the file is saved under its final name; otherwise nothing is left of it. */
static outcome_t save_file(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                           const tr_nearby_file_t *file, bool last, char *buf, pace_t *pace) {
    char name[256 * 3];
    escape_percent(file->name, name);
    tr_upload_handle_t h;
    int status = 0;
    char err[128];
    if (tr_transfer_begin_upload(n->transfer, name, "downloads", NULL, NULL, NULL, false, &h,
                                 &status, err, sizeof(err)) != 0) {
        return (outcome_t){TR_NEARBY_FAILED, "storage"};
    }
    outcome_t out = {TR_NEARBY_DONE, NULL};
    for (uint64_t left = file->size; left > 0 && out.state == TR_NEARBY_DONE;) {
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(
            t, buf, left < TR_NEARBY_CHUNK ? (size_t)left : TR_NEARBY_CHUNK, &got,
            pace->deadline);
        if (io != TR_NEARBY_IO_OK) {
            out = broken_off(io);
            break;
        }
        int64_t before = tr_nearby_now_ms();
        const char *problem = write_file(h.fd, buf, got);
        if (problem) out = (outcome_t){TR_NEARBY_FAILED, problem};
        left -= got;
        pace->done += got;
        if (pace->done - pace->mark >= PROGRESS_MIN) {
            pace->mark = pace->done;
            pace->deadline = tr_nearby_now_ms() + n->idle_ms;
        } else {
            pace->deadline += tr_nearby_now_ms() - before; /* a slow disk is not the sender's fault */
        }
        tr_nearby_transfer_progress(n, e, pace->done);
    }
    if (out.state == TR_NEARBY_DONE && last && tr_nearby_tls_peek(t) == TR_NEARBY_IO_OK) {
        out = (outcome_t){TR_NEARBY_FAILED, "size"};
    }
    if (out.state != TR_NEARBY_DONE) {
        tr_transfer_abort_upload(n->transfer, &h);
    } else if (tr_transfer_finish_upload(n->transfer, &h) != 0) {
        out = (outcome_t){TR_NEARBY_FAILED, "storage"};
    }
    return out;
}

static outcome_t save_all(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                          const tr_nearby_offer_t *offer) {
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_reply_build("accept", NULL, 0),
                                              TR_NEARBY_IDLE_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io);
    char *buf = malloc(TR_NEARBY_CHUNK);
    if (!buf) return (outcome_t){TR_NEARBY_FAILED, "storage"};
    outcome_t out = {TR_NEARBY_DONE, NULL};
    pace_t pace = {.deadline = tr_nearby_now_ms() + n->idle_ms};
    for (size_t i = 0; i < offer->count && out.state == TR_NEARBY_DONE; ++i) {
        out = save_file(n, e, t, &offer->files[i], i + 1 == offer->count, buf, &pace);
    }
    free(buf);
    return out;
}

/* Runs an offer that passed every check, up to the last message. `direct`: without asking. */
void tr_nearby_run_request(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t,
                        tr_nearby_entry_t *e, const tr_nearby_offer_t *offer, bool direct) {
    outcome_t out = {TR_NEARBY_ACTIVE, NULL};
    if (!direct) {
        tr_nearby_transfer_announce(n, e);
        out = wait_for_answer(n, e, t);
    }
    /* A withdrawn request counts too, or repeating it would never be stopped. */
    bool strike = out.state != TR_NEARBY_ACTIVE;
    if (strike) {
        pthread_mutex_lock(&n->mu);
        tr_nearby_guard_strike(&n->guard, c->addr, tr_nearby_now_ms());
        pthread_mutex_unlock(&n->mu);
    } else {
        tr_nearby_transfer_activate(n, e);
        out = save_all(n, e, t, offer);
    }
    tr_nearby_transfer_finish(n, e, t, out.state, out.reason);

    char *reply = NULL;
    if (out.state == TR_NEARBY_DONE) {
        reply = tr_nearby_reply_build("done", NULL, (int64_t)offer->count);
    } else if (out.reason) { /* none was accepted yet when `strike` is set */
        reply = tr_nearby_reply_build(strike ? "refuse" : "error", out.reason, 0);
    }
    /* No reply when cancelled or lost: closing says it all. */
    if (reply) (void)tr_nearby_frame_write(t, reply, TR_NEARBY_HANDSHAKE_MS);
    tr_nearby_tls_close(t, true);
}
