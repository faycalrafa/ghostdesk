/* The bytes of files. On a chat channel the reader of a message with a small file asks for it
 * (`want`) before it stores and acknowledges the message; the writer answers `blob`, packets
 * 0x70 and `end`, or `none`. The thread that sends bytes is used for large files too. */

#include "gd_chat_internal.h"
#include "gd_chat_pace.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define WAIT_MS 20000 /* without a packet of the file */
#define BACKLOG_MAX (1u << 20)
#define CHUNK 65536u
#define LINGER_MS 180000 /* an unpaced fetched file: the reader ends the channel */
#define STALL_MS 60000   /* a paced fetch without a receipt */

/* ---- sending ---- */

static void nap_ms(int ms) {
    const struct timespec ts = {.tv_nsec = (long)ms * 1000 * 1000};
    nanosleep(&ts, NULL);
}

static void say_full(tr_nearby_channel_t *ch, const char *type, const char *id, uint64_t size, bool has_from,
                     uint64_t from) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    tr_jb_kv_str(&jb, "id", id);
    if (size) tr_jb_kv_uint(&jb, "size", size);
    if (has_from) tr_jb_kv_uint(&jb, "from", from);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

static void say(tr_nearby_channel_t *ch, const char *type, const char *id, uint64_t size) {
    say_full(ch, type, id, size, false, 0);
}

static void send_paced(gd_chat_job_t *j) {
    gd_pace_t pace;
    gd_pace_init(&pace, j->from);
    size_t max_chunk = tr_nearby_channel_via_bluetooth(j->ch) ? TR_NEARBY_BT_CHUNK : 65536u;
    size_t qmax = tr_nearby_channel_queue_limit(j->ch);
    uint8_t *buf = malloc(max_chunk);
    say_full(j->ch, "blob", j->id, j->size, true, j->from);
    uint64_t sent = j->from, last_acked = j->from;
    int64_t last_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
    while (buf && !atomic_load(&j->stop)) {
        int64_t now = gd_chat_clock_ms(CLOCK_MONOTONIC);
        uint64_t acked = atomic_load(&j->acked);
        if (acked > last_acked) {
            gd_pace_got(&pace, acked, now);
            last_acked = acked;
            last_ms = now;
        }
        if (last_acked >= j->size || now - last_ms >= STALL_MS) break;
        if (sent >= j->size) {
            nap_ms(5);
            continue;
        }
        size_t pkt = gd_pace_packet(&pace);
        if (pkt > max_chunk) pkt = max_chunk;
        uint64_t left = j->size - sent;
        size_t want = left < pkt ? (size_t)left : pkt;
        size_t room = gd_pace_room(&pace);
        if (room < want && room >= 4096u) want = room;
        if (room < want || (qmax && tr_nearby_channel_backlog(j->ch) + want + 1 >= qmax)) {
            nap_ms(5);
            continue;
        }
        ssize_t n = read(j->fd, buf, want);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || !tr_nearby_channel_send(j->ch, 0x70, buf, (size_t)n, false)) break;
        gd_pace_sent(&pace, (size_t)n, now);
        sent += (uint64_t)n;
    }
    free(buf);
    close(j->fd);
    atomic_store(&j->sent, true);
    tr_nearby_channel_close(j->ch, "ended");
}

/* Runs without the lock, and takes it only to leave. */
static void *send_bytes(void *arg) {
    gd_chat_job_t *j = arg;
    gd_chat_t *c = j->chat;
    if (j->paced) {
        send_paced(j);
    } else {
        size_t chunk = tr_nearby_channel_via_bluetooth(j->ch) ? TR_NEARBY_BT_CHUNK
                       : j->fetch                             ? TR_NEARBY_PACKET_MAX - 1
                                                              : CHUNK;
        size_t limit = tr_nearby_channel_queue_limit(j->ch) / 2;
        if (limit > BACKLOG_MAX || !limit) limit = BACKLOG_MAX;
        uint8_t *buf = malloc(chunk);
        say(j->ch, "blob", j->id, j->size);
        uint64_t left = j->size;
        while (buf && left && !atomic_load(&j->stop)) {
            if (tr_nearby_channel_backlog(j->ch) >= limit) {
                nap_ms(20);
                continue;
            }
            ssize_t n = read(j->fd, buf, left < chunk ? (size_t)left : chunk);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0 || !tr_nearby_channel_send(j->ch, 0x70, buf, (size_t)n, false)) break;
            left -= (uint64_t)n;
        }
        free(buf);
        close(j->fd);
        atomic_store(&j->sent, true); /* before `end`: the reader may ask again right after it */
        if (!j->fetch) {
            say(j->ch, "end", j->id, 0);
        } else {
            for (int ms = 0; !left && ms < LINGER_MS && !atomic_load(&j->stop); ms += 20) nap_ms(20);
            tr_nearby_channel_close(j->ch, "ended");
        }
    }
    pthread_mutex_lock(&c->mu);
    gd_chat_sends_job(c, j);
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        if (c->files.jobs[i] == j) c->files.jobs[i] = NULL;
    }
    tr_nearby_channel_unref(j->ch);
    free(j);
    if (--c->files.running == 0) pthread_cond_broadcast(&c->files.idle);
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

void gd_chat_job_got(gd_chat_t *c, const tr_nearby_channel_t *ch, uint64_t total) {
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        gd_chat_job_t *j = c->files.jobs[i];
        if (!j || j->ch != ch || !j->paced || total > j->size) continue;
        if (total > atomic_load(&j->acked)) atomic_store(&j->acked, total);
        return;
    }
}

bool gd_chat_send_start(gd_chat_t *c, tr_nearby_channel_t *ch, const char *contact, const char *id, int fd,
                        uint64_t size, bool fetch, uint64_t from, bool paced) {
    if (from > 0 && lseek(fd, (off_t)from, SEEK_SET) != (off_t)from) {
        close(fd);
        return false;
    }
    size_t at = 0;
    while (at < GD_CHAT_JOBS && c->files.jobs[at]) ++at;
    gd_chat_job_t *j = at < GD_CHAT_JOBS ? calloc(1, sizeof(*j)) : NULL;
    if (!j) {
        close(fd);
        return false;
    }
    *j = (gd_chat_job_t){.chat = c, .ch = tr_nearby_channel_ref(ch), .fd = fd, .size = size,
                         .fetch = fetch, .from = from, .paced = paced};
    atomic_init(&j->acked, from);
    snprintf(j->id, sizeof(j->id), "%s", id);
    snprintf(j->contact, sizeof(j->contact), "%s", contact);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    bool ok = pthread_create(&thread, &attr, send_bytes, j) == 0;
    pthread_attr_destroy(&attr);
    if (ok) {
        c->files.jobs[at] = j;
        c->files.running++;
    } else {
        close(fd);
        tr_nearby_channel_unref(j->ch);
        free(j);
    }
    return ok;
}

/* `want`: only a small file of a message that was written to this contact. */
static void serve(gd_chat_t *c, const link_t *l, const char *id) {
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        const gd_chat_job_t *j = c->files.jobs[i];
        if (j && j->ch == l->ch && !atomic_load(&j->sent)) return; /* one at a time */
    }
    const thread_t *t = gd_chat_find(c, l->contact);
    for (size_t i = 0; l->v2 && t && i < t->log.count; ++i) {
        const gd_chat_msg_t *m = &t->log.msg[i];
        if (!m->out || m->gone || !m->file || !m->file->sha[0] || strcmp(m->id, id) != 0) continue;
        int fd = gd_media_open(c->files.media, m->file->sha);
        struct stat st;
        if (fd >= 0 && (fstat(fd, &st) != 0 || (uint64_t)st.st_size != m->file->size)) {
            close(fd);
            fd = -1;
        }
        if (fd < 0 || !gd_chat_send_start(c, l->ch, l->contact, id, fd, m->file->size, false, 0, false)) break;
        return;
    }
    say(l->ch, "none", id, 0);
}

/* ---- receiving ---- */

static gd_chat_want_t *want_of(gd_chat_t *c, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->files.want[i].ch == ch) return &c->files.want[i];
    }
    return NULL;
}

void gd_chat_want_drop(gd_chat_want_t *w) {
    gd_media_drop(w->media);
    gd_chat_msg_free(&w->msg);
    tr_nearby_channel_unref(w->ch);
    *w = (gd_chat_want_t){0};
}

static void ask(gd_chat_want_t *w) {
    w->tries++;
    w->deadline = gd_chat_clock_ms(CLOCK_MONOTONIC) + WAIT_MS;
    say(w->ch, "want", w->msg.id, 0);
}

/* The message is stored, with its bytes or as `lost`, and then acknowledged. `answer`: the
 * channel still takes packets. */
static void finish(gd_chat_t *c, gd_chat_want_t *w, bool lost, bool answer, char name[64], char **notice) {
    w->msg.lost = lost;
    if (gd_chat_keep(c, w->contact, &w->msg, name, notice) && answer) say(w->ch, "ack", w->msg.id, 0);
    gd_chat_want_drop(w);
    gd_chat_media_limit(c);
}

void gd_chat_want(gd_chat_t *c, const link_t *l, gd_chat_msg_t *m, char name[64], char **notice) {
    int fd = gd_media_open(c->files.media, m->file->sha);
    struct stat st;
    bool here = fd >= 0 && fstat(fd, &st) == 0 && (uint64_t)st.st_size == m->file->size;
    if (fd >= 0) close(fd);
    if (here) {
        if (gd_chat_keep(c, l->contact, m, name, notice)) say(l->ch, "ack", m->id, 0);
        gd_chat_msg_free(m);
        return;
    }
    gd_chat_want_t *w = want_of(c, l->ch), *empty = w ? NULL : want_of(c, NULL);
    if (!empty) { /* one is on its way: this one comes again */
        gd_chat_msg_free(m);
        return;
    }
    *empty = (gd_chat_want_t){.ch = tr_nearby_channel_ref(l->ch), .msg = *m};
    memcpy(empty->contact, l->contact, sizeof(empty->contact));
    memset(m, 0, sizeof(*m));
    ask(empty);
}

bool gd_chat_blob_packet(gd_chat_t *c, const link_t *l, uint8_t kind, const uint8_t *data, size_t len,
                         const tr_jv_t *root, char name[64], char **notice) {
    gd_chat_want_t *w = want_of(c, l->ch);
    if (kind == 0x70) {
        if (w && w->media) {
            (void)gd_media_write(w->media, data, len); /* finish() tells */
            w->deadline = gd_chat_clock_ms(CLOCK_MONOTONIC) + WAIT_MS;
        }
        return true;
    }
    const char *type = tr_jv_str(tr_jv_get(root, "t"), ""), *id = tr_jv_str(tr_jv_get(root, "id"), "");
    if (strcmp(type, "want") == 0) {
        if (gd_chat_id_ok(id)) serve(c, l, id);
        return true;
    }
    bool blob = !strcmp(type, "blob"), end = !strcmp(type, "end"), none = !strcmp(type, "none");
    if (!blob && !end && !none) return false;
    if (!w || strcmp(w->msg.id, id) != 0) return true;
    w->deadline = gd_chat_clock_ms(CLOCK_MONOTONIC) + WAIT_MS;
    if (none) {
        finish(c, w, true, true, name, notice);
    } else if (blob) {
        gd_media_drop(w->media);
        w->media = NULL;
        if ((uint64_t)tr_jv_i64(tr_jv_get(root, "size"), 0) != w->msg.file->size) {
            finish(c, w, true, true, name, notice);
        } else {
            w->media = gd_media_begin(c->files.media, w->msg.file->sha, w->msg.file->size);
        }
    } else {
        bool right = w->media && gd_media_finish(w->media);
        w->media = NULL;
        if (right || w->tries > 1) finish(c, w, !right, true, name, notice);
        else ask(w);
    }
    return true;
}

void gd_chat_blob_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason, char name[64],
                         char **notice) {
    gd_chat_sends_closed(c, ch, reason);
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        if (c->files.jobs[i] && c->files.jobs[i]->ch == ch) atomic_store(&c->files.jobs[i]->stop, true);
    }
    gd_chat_want_t *w = want_of(c, ch);
    if (!w) return;
    /* Closed for being quiet: nothing came for as long as a channel lives without packets. */
    if (strcmp(reason, "quiet") == 0) finish(c, w, true, false, name, notice);
    else gd_chat_want_drop(w); /* the message comes again */
}

/* ---- the folder's limit and the clock ---- */

static bool waited_for(const char *sha, void *user) {
    const gd_chat_t *c = user;
    for (size_t t = 0; t < c->count; ++t) {
        const gd_chat_log_t *log = &c->threads[t]->log;
        for (size_t i = 0; i < log->count; ++i) {
            if (log->msg[i].state == GD_CHAT_WAITING && log->msg[i].file &&
                strcmp(log->msg[i].file->sha, sha) == 0) {
                return true;
            }
        }
    }
    return false;
}

void gd_chat_media_limit(gd_chat_t *c) { gd_media_trim(c->files.media, GD_MEDIA_LIMIT, waited_for, c); }

void *gd_chat_watch(void *arg) {
    gd_chat_t *c = arg;
    pthread_mutex_lock(&c->mu);
    while (!c->files.quit) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 1;
        (void)pthread_cond_timedwait(&c->files.tick, &c->mu, &until);
        if (c->files.quit) break;
        gd_chat_fetch_tick(c);
        char name[64] = "", *notice = NULL;
        bool changed = gd_chat_sends_tick(c);
        for (size_t i = 0; !c->files.quit && !notice && i < TR_NEARBY_CHANNELS_MAX; ++i) {
            gd_chat_want_t *w = &c->files.want[i];
            if (!w->ch || gd_chat_clock_ms(CLOCK_MONOTONIC) < w->deadline) continue;
            finish(c, w, true, true, name, &notice);
            changed = true;
        }
        if (!changed) continue;
        pthread_mutex_unlock(&c->mu);
        gd_services_changed(c->services);
        if (notice) tr_nearby_notify_text(c->notify, name[0] ? name : "Lightsout", notice);
        free(notice);
        pthread_mutex_lock(&c->mu);
    }
    pthread_mutex_unlock(&c->mu);
    return NULL;
}
