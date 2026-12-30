/* Large files: a channel of its own for each, from the reader to the device that holds the
 * file. The holder serves it from a thread (gd_chat_blob.c); the reader saves it to Downloads. */

#include "gd_chat_internal.h"

#include "gd_transfer_log.h"
#include "net/gd_net.h"
#include "transfer/tr_transfer_internal.h"

#pragma weak gd_net_want
#pragma weak gd_transfer_log_put
#pragma weak gd_services_transfers

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define RUNNING_MAX 4
#define SPARE_SPACE (UINT64_C(64) << 20)
#define WANT_MS 30000
#define PROGRESS_MS 500
#define SAVE_MS 5000

#ifdef TR_NEARBY_TEST_HOOKS
typedef int64_t (*fetch_clock_fn)(void);
static _Atomic fetch_clock_fn g_fetch_clock;
void gd_chat_fetch_test_clock(int64_t (*fn)(void)) { atomic_store(&g_fetch_clock, fn); }
#endif

static int64_t fetch_now(void) {
#ifdef TR_NEARBY_TEST_HOOKS
    fetch_clock_fn fn = atomic_load(&g_fetch_clock);
    if (fn) return fn();
#endif
    return gd_chat_clock_ms(CLOCK_MONOTONIC);
}

static void retry_later(gd_chat_fetch_t *f) {
    if (f->tries < 6) f->tries++;
    f->try_ms = fetch_now() + (f->tries >= 6 ? 60 : (int64_t)(1 << f->tries)) * 1000;
    f->speed = 0, f->told = f->done, f->told_ms = 0;
}

/* ---- fetching ---- */

const char *gd_chat_fetch_state(const gd_chat_fetch_t *f) {
    return f->failed ? "failed" : f->channel[0] && !f->by[0] ? "running" : f->by[0] ? "paused" : "waiting";
}

void gd_chat_fetch_log(gd_chat_t *c, const gd_chat_fetch_t *f, const char *state, const char *where) {
    char id[48];
    snprintf(id, sizeof(id), "chat:%s", f->message);
    gd_transfer_log_t *log = gd_transfer_log_put && gd_services_transfers ? gd_services_transfers(c->services) : NULL;
    const gd_transfer_t e = {.id = id, .kind = "chat", .peer = f->holder, .name = f->name, .count = 1, .size = f->size,
                             .done = where ? f->size : f->done, .speed = f->speed, .state = state ? state : gd_chat_fetch_state(f),
                             .by = f->by, .why = f->failed, .where = where, .ref = f->contact};
    if (log && f->name) gd_transfer_log_put(log, &e);
}

static void drop_upload(gd_chat_t *c, gd_chat_fetch_t *f) {
    if (f->writing) tr_transfer_abort_upload(c->files.transfer, &f->upload);
    f->writing = f->paced = false;
    f->done = f->told = 0, f->told_ms = 0, f->speed = 0;
}

static void remove_fetch(gd_chat_t *c, gd_chat_fetch_t *f) {
    if (f->busy) {
        f->gone = true;
        f->failed = "removed";
        if (f->ch) tr_nearby_channel_close(f->ch, "ended");
        return;
    }
    drop_upload(c, f);
    if (f->ch) tr_nearby_channel_close(f->ch, "ended");
    tr_nearby_channel_unref(f->ch);
    free(f->name);
    *f = (gd_chat_fetch_t){0};
}

static void give_up(gd_chat_t *c, gd_chat_fetch_t *f, const char *why) {
    if (f->busy) {
        f->gone = true;
        if (!f->failed || strcmp(f->failed, "removed") != 0) f->failed = why;
        if (f->ch) tr_nearby_channel_close(f->ch, "ended");
        return;
    }
    drop_upload(c, f);
    f->failed = why;
    f->channel[0] = '\0';
    if (f->ch) tr_nearby_channel_close(f->ch, "ended");
    tr_nearby_channel_unref(f->ch);
    f->ch = NULL;
    f->by[0] = '\0';
    gd_chat_fetch_log(c, f, NULL, NULL);
    gd_chat_fetch_save(c);
}

static bool in_reach(gd_chat_t *c, const char *device) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(devices[i].id, device) == 0) return true;
    }
    return false;
}

static char *fetch_args(gd_chat_t *c, const char *message, uint64_t from) {
    tr_card_t mine;
    if (!gd_chat_my_card(c, &mine)) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &mine);
    tr_jb_kv_str(&jb, "fetch", message);
    tr_jb_kv_uint(&jb, "from", from);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

/* Starts what waits: at most four, and one from each holder. */
void gd_chat_fetch_pump(gd_chat_t *c) {
    int64_t now = fetch_now();
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        if (!f->name || f->failed || f->channel[0] || strcmp(f->by, "me") == 0 || now < f->try_ms || !in_reach(c, f->holder)) continue;
        size_t running = 0;
        bool same = false;
        for (size_t k = 0; k < GD_CHAT_FETCHES; ++k) {
            const gd_chat_fetch_t *o = &c->files.fetch[k];
            if (!o->channel[0]) continue;
            running++;
            same = same || strcmp(o->holder, f->holder) == 0;
        }
        if (running >= RUNNING_MAX || same) continue;
        char *args = fetch_args(c, f->message, f->done), err[320];
        if (!args || !tr_nearby_channel_open(c->n, f->holder, "chat", args, c, f->channel, err, sizeof(err))) {
            f->channel[0] = '\0';
        }
        free(args);
    }
}

static gd_chat_fetch_t *fetch_of(gd_chat_t *c, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        if (f->channel[0] && strcmp(f->channel, tr_nearby_channel_id(ch)) == 0) return f;
    }
    return NULL;
}

void gd_chat_fetch_open(gd_chat_t *c, tr_nearby_channel_t *ch) {
    gd_chat_fetch_t *f = fetch_of(c, ch);
    if (f) f->ch = tr_nearby_channel_ref(ch), gd_chat_fetch_log(c, f, NULL, NULL);
    else tr_nearby_channel_close(ch, "ended"); /* stopped meanwhile */
}

static bool fits(uint64_t size) {
    char dir[PATH_MAX];
    struct statvfs fs;
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", dir, sizeof(dir));
    uint64_t free_bytes;
    if (statvfs(dir, &fs) != 0 ||
        __builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &free_bytes)) {
        return false;
    }
    return free_bytes > size + SPARE_SPACE;
}

static int write_all(int fd, const uint8_t *p, size_t len) {
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n < 0 && errno ? errno : EIO;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static bool begin_upload(gd_chat_t *c, gd_chat_fetch_t *f, bool paced) {
    if (!fits(f->size)) {
        give_up(c, f, "space");
        return false;
    }
    if (gd_chat_download_begin(c, f->name, &f->upload) != 0) {
        give_up(c, f, "storage");
        return false;
    }
    f->writing = true;
    f->paced = paced;
    return true;
}

/* True when the packet belonged to a file that is fetched here. */
bool gd_chat_fetch_packet(gd_chat_t *c, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len,
                          const tr_jv_t *root) {
    if (kind == 0x71) {
        if (len == 8) {
            uint64_t total = 0;
            for (int i = 0; i < 8; ++i) total = (total << 8) | data[i];
            gd_chat_job_got(c, ch, total);
        }
        return true;
    }
    gd_chat_fetch_t *f = fetch_of(c, ch);
    if (!f) return false;
    if (kind == TR_NEARBY_PACKET_JSON && strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "blob") == 0) {
        f->by[0] = '\0'; /* whoever paused it lets it go on */
        const tr_jv_t *fv = tr_jv_get(root, "from");
        if ((uint64_t)tr_jv_i64(tr_jv_get(root, "size"), 0) != f->size) {
            give_up(c, f, "missing");
        } else if (fv) {
            int64_t from = tr_jv_i64(fv, -1);
            if (from < 0 || (uint64_t)from != f->done) give_up(c, f, "missing");
            else if (f->writing) f->paced = true;
            else if (from == 0) (void)begin_upload(c, f, true);
            else give_up(c, f, "missing");
        } else {
            drop_upload(c, f);
            (void)begin_upload(c, f, false);
        }
    } else if (kind == 0x70 && f->writing) {
        if (len > f->size - f->done) {
            give_up(c, f, "missing");
            return true;
        }
        int fd = f->upload.fd;
        f->busy = true;
        pthread_mutex_unlock(&c->mu);
        int err = write_all(fd, data, len);
        pthread_mutex_lock(&c->mu);
        f->busy = false;
        if (!err) {
            f->done += len;
            if (len) f->tries = 0, f->saved_at = gd_chat_clock_ms(CLOCK_REALTIME);
        }
        if (f->gone) {
            const char *why = f->failed;
            f->gone = false;
            f->failed = NULL;
            if (why && strcmp(why, "removed") == 0) remove_fetch(c, f);
            else if (err) give_up(c, f, err == ENOSPC ? "space" : "storage");
            else if (why) give_up(c, f, why);
            else {
                retry_later(f);
                gd_chat_fetch_pump(c);
            }
            return false;
        }
        if (err) {
            give_up(c, f, err == ENOSPC ? "space" : "storage");
            return false;
        }
        if (f->paced && f->ch) {
            uint8_t be[8];
            for (int i = 7; i >= 0; --i) be[i] = (uint8_t)(f->done >> ((7 - i) * 8));
            (void)tr_nearby_channel_send(f->ch, 0x71, be, sizeof(be), false);
        }
        if (f->done < f->size) {
            int64_t now = fetch_now();
            if (f->told_ms && now - f->told_ms < PROGRESS_MS) return true;
            if (f->told_ms) {
                double cur = (double)(f->done - f->told) * 1000.0 / (double)(now - f->told_ms);
                f->speed = f->speed > 0 ? 0.5 * f->speed + 0.5 * cur : cur;
            }
            f->told_ms = now, f->told = f->done;
            gd_chat_fetch_log(c, f, NULL, NULL);
            return false;
        }
        f->writing = false;
        if (tr_transfer_finish_upload(c->files.transfer, &f->upload) != 0) {
            give_up(c, f, "storage");
        } else {
            gd_chat_saved_put(c, f->message, f->upload.full_path);
            gd_chat_fetch_log(c, f, "done", f->upload.full_path);
            remove_fetch(c, f);
            gd_chat_fetch_save(c);
            gd_chat_fetch_pump(c);
        }
        return false;
    }
    return true;
}

void gd_chat_fetch_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason) {
    gd_chat_fetch_t *f = fetch_of(c, ch);
    if (!f) return;
    bool permanent = strcmp(reason, "missing") == 0 || strcmp(reason, "hidden") == 0;
    if (strcmp(reason, "paused") == 0 && !f->by[0]) snprintf(f->by, sizeof(f->by), "them");
    if (strcmp(f->by, "them") == 0) f->tries = 6; /* asks again after a minute */
    if (f->busy) {
        tr_nearby_channel_unref(f->ch);
        f->ch = NULL;
        f->channel[0] = '\0';
        f->gone = true;
        if (!f->failed && permanent) f->failed = "missing";
        return;
    }
    if (permanent) drop_upload(c, f);
    tr_nearby_channel_unref(f->ch);
    f->ch = NULL;
    f->channel[0] = '\0';
    if (permanent) f->failed = "missing", f->by[0] = '\0';
    else retry_later(f);
    gd_chat_fetch_log(c, f, NULL, NULL);
    gd_chat_fetch_save(c);
    gd_chat_fetch_pump(c);
}

void gd_chat_fetch_devices(gd_chat_t *c) { gd_chat_fetch_pump(c); }

void gd_chat_fetch_tick(gd_chat_t *c) {
    gd_chat_fetch_pump(c);
    int64_t now = fetch_now();
    const int64_t wall = gd_chat_clock_ms(CLOCK_REALTIME);
    bool moves = false;
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        moves = moves || (f->name && f->channel[0]);
        if (f->name && !f->failed && f->saved_at && wall - f->saved_at > GD_CHAT_FETCH_KEEP_MS) give_up(c, f, "missing");
    }
    if (moves && now - c->files.saved_ms >= SAVE_MS) {
        c->files.saved_ms = now;
        gd_chat_fetch_save(c);
    }
    char want[GD_CHAT_FETCHES][GD_CHAT_ID_LEN + 1];
    size_t nwant = 0;
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        if (!f->name || f->failed || f->channel[0] || in_reach(c, f->holder) || now < f->want_ms) continue;
        f->want_ms = now + WANT_MS;
        size_t k = 0;
        while (k < nwant && strcmp(want[k], f->holder) != 0) ++k;
        if (k == nwant) memcpy(want[nwant++], f->holder, sizeof(want[0]));
    }
    gd_net_t *net = nwant && gd_net_want ? gd_services_net(c->services) : NULL;
    if (!net) return;
    pthread_mutex_unlock(&c->mu);
    for (size_t i = 0; i < nwant; ++i) (void)gd_net_want(net, want[i]);
    pthread_mutex_lock(&c->mu);
}

/* chat/fetch and chat/fetch-stop. */
int gd_chat_fetch_ask(gd_chat_t *c, const char *contact, const char *message, bool start, char *err, size_t cap) {
    gd_chat_fetch_t *f = NULL, *empty = NULL;
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *o = &c->files.fetch[i];
        if (o->name && strcmp(o->message, message) == 0) f = o;
        else if (!o->name && !empty) empty = o;
    }
    if (!start) {
        if (f) {
            gd_chat_fetch_log(c, f, "cancelled", NULL);
            remove_fetch(c, f);
            gd_chat_fetch_save(c);
        }
        gd_chat_fetch_pump(c);
        return 200;
    }
    if (f && (!f->failed || f->busy)) return 200;
    const thread_t *t = gd_chat_find(c, contact);
    const gd_chat_msg_t *m = NULL;
    for (size_t i = 0; t && i < t->log.count; ++i) {
        if (strcmp(t->log.msg[i].id, message) == 0) m = &t->log.msg[i];
    }
    if (!m || !m->file || !m->file->holder[0] || strcmp(m->file->holder, tr_nearby_id(c->n)) == 0) {
        snprintf(err, cap, "This file cannot be fetched.");
        return 404;
    }
    if (f) remove_fetch(c, f);
    else f = empty;
    char *name = f ? strdup(m->file->name) : NULL;
    if (!name) {
        snprintf(err, cap, "Too many files wait.");
        return 503;
    }
    *f = (gd_chat_fetch_t){.name = name, .size = m->file->size, .saved_at = gd_chat_clock_ms(CLOCK_REALTIME)};
    snprintf(f->message, sizeof(f->message), "%s", message);
    snprintf(f->contact, sizeof(f->contact), "%s", contact);
    snprintf(f->holder, sizeof(f->holder), "%s", m->file->holder);
    gd_chat_fetch_log(c, f, NULL, NULL);
    gd_chat_fetch_pump(c);
    gd_chat_fetch_save(c);
    return 200;
}

/* A contact was blocked: nothing goes to it or comes from it any more. */
void gd_chat_files_recheck(gd_chat_t *c) {
    pthread_mutex_lock(&c->mu);
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        gd_chat_job_t *j = c->files.jobs[i];
        const gd_contact_t *k = j ? gd_contacts_find(c->contacts, j->contact) : NULL;
        if (!k || !k->blocked) continue;
        atomic_store(&j->stop, true);
        tr_nearby_channel_close(j->ch, "ended");
    }
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        const gd_contact_t *k = f->name ? gd_contacts_find(c->contacts, f->contact) : NULL;
        if (k && k->blocked) remove_fetch(c, f);
    }
    pthread_mutex_unlock(&c->mu);
}

/* The part stays open while it is paused; only the channel ends. */
int gd_chat_fetch_pause(gd_chat_t *c, const char *message, bool pause, char *err, size_t cap) {
    gd_chat_fetch_t *f = NULL;
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *o = &c->files.fetch[i];
        if (o->name && !o->failed && strcmp(o->message, message) == 0) f = o;
    }
    if (!f) {
        snprintf(err, cap, "This file is not on its way.");
        return 404;
    }
    snprintf(f->by, sizeof(f->by), "%s", pause ? "me" : "");
    if (pause) {
        f->speed = 0, f->told_ms = 0;
        if (f->ch) tr_nearby_channel_close(f->ch, "paused");
        if (!f->busy) { /* else closed() and the writer deal with it */
            tr_nearby_channel_unref(f->ch);
            f->ch = NULL;
            f->channel[0] = '\0';
        }
    } else {
        f->try_ms = 0;
        f->tries = 0;
        gd_chat_fetch_pump(c);
    }
    gd_chat_fetch_log(c, f, NULL, NULL);
    gd_chat_fetch_save(c);
    return 200;
}

void gd_chat_fetch_free(gd_chat_t *c) {
    gd_chat_fetch_save(c);
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        if (!f->name) continue;
        if (f->writing) tr_transfer_keep_upload(&f->upload);
        if (f->ch) tr_nearby_channel_close(f->ch, "ended");
        tr_nearby_channel_unref(f->ch);
        free(f->name);
        *f = (gd_chat_fetch_t){0};
    }
}
