/* Large files: a channel of its own for each, from the reader to the device that holds the
 * file. The holder serves it from a thread (gd_chat_blob.c); the reader saves it to Downloads. */

#include "gd_chat_internal.h"

#include "net/gd_net.h"
#include "transfer/tr_transfer_internal.h"

#pragma weak gd_net_want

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

/* ---- serving ---- */

/* The message this device holds for the asker, whose card was checked; NULL else. */
static const gd_chat_msg_t *held(gd_chat_t *c, const char *device, const tr_card_t *card, const char *id,
                                 char contact[GD_CHAT_ID_LEN + 1]) {
    if (!card || !gd_chat_id_ok(id) || !gd_contacts_find(c->contacts, card->id) ||
        !gd_chat_resolve(c, card->id, contact)) {
        return NULL;
    }
    const gd_contact_t *k = gd_contacts_find(c->contacts, contact);
    /* A key that was given up counts only if its successor names the device too. */
    if (!k || k->blocked ||
        (strcmp(contact, card->id) != 0 && (!k->card || !tr_card_names(k->card, device)))) {
        return NULL;
    }
    const thread_t *t = gd_chat_find(c, contact);
    for (size_t i = 0; t && i < t->log.count; ++i) {
        const gd_chat_msg_t *m = &t->log.msg[i];
        if (strcmp(m->id, id) != 0) continue;
        return m->out && !m->gone && m->file && m->file->size > GD_CHAT_SMALL &&
                       strcmp(m->file->holder, tr_nearby_id(c->n)) == 0
                   ? m
                   : NULL;
    }
    return NULL;
}

/* NULL to let the asker in, else why not. */
const char *gd_chat_fetch_refusal(gd_chat_t *c, const tr_nearby_service_ask_t *ask, const tr_card_t *card) {
    if (ask->via_bluetooth) return "slow";
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        const gd_chat_job_t *j = c->files.jobs[i];
        if (j && j->fetch && !atomic_load(&j->sent) && strcmp(tr_nearby_channel_device(j->ch), ask->id) == 0) {
            return "busy";
        }
    }
    char contact[GD_CHAT_ID_LEN + 1];
    const gd_chat_msg_t *m = held(c, ask->id, card, tr_jv_str(tr_jv_get(ask->args, "fetch"), ""), contact);
    if (!m) return "missing";
    const tr_jv_t *fv = tr_jv_get(ask->args, "from");
    int64_t fval = fv ? tr_jv_i64(fv, -1) : 0;
    if (fv && (fval < 0 || (uint64_t)fval >= m->file->size)) return "missing";
    int fd = gd_chat_offer_open(c, m->id, m->file->size);
    if (fd < 0) return "missing";
    close(fd);
    return NULL;
}

void gd_chat_fetch_serve(gd_chat_t *c, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                         const tr_card_t *card) {
    const char *why = gd_chat_fetch_refusal(c, ask, card);
    char contact[GD_CHAT_ID_LEN + 1];
    const gd_chat_msg_t *m =
        why ? NULL : held(c, ask->id, card, tr_jv_str(tr_jv_get(ask->args, "fetch"), ""), contact);
    const tr_jv_t *fv = tr_jv_get(ask->args, "from");
    uint64_t from = fv ? (uint64_t)tr_jv_i64(fv, 0) : 0;
    int fd = m ? gd_chat_offer_open(c, m->id, m->file->size) : -1;
    if (fd < 0 || !gd_chat_send_start(c, ch, contact, m->id, fd, m->file->size, true, from, fv != NULL)) {
        tr_nearby_channel_close(ch, why ? why : "missing");
    }
}

/* ---- fetching ---- */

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
        if (!f->name || f->failed || f->channel[0] || now < f->try_ms || !in_reach(c, f->holder)) continue;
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
    if (f) f->ch = tr_nearby_channel_ref(ch);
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
            if (len) f->tries = 0;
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
            return false;
        }
        f->writing = false;
        if (tr_transfer_finish_upload(c->files.transfer, &f->upload) != 0) {
            give_up(c, f, "storage");
        } else {
            gd_chat_saved_put(c, f->message, f->upload.full_path);
            remove_fetch(c, f);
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
    if (permanent) f->failed = "missing";
    else retry_later(f);
    gd_chat_fetch_pump(c);
}

void gd_chat_fetch_devices(gd_chat_t *c) { gd_chat_fetch_pump(c); }

void gd_chat_fetch_tick(gd_chat_t *c) {
    gd_chat_fetch_pump(c);
    int64_t now = fetch_now();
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
        if (f) remove_fetch(c, f);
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
    *f = (gd_chat_fetch_t){.name = name, .size = m->file->size};
    snprintf(f->message, sizeof(f->message), "%s", message);
    snprintf(f->contact, sizeof(f->contact), "%s", contact);
    snprintf(f->holder, sizeof(f->holder), "%s", m->file->holder);
    gd_chat_fetch_pump(c);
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

void gd_chat_fetch_free(gd_chat_t *c) {
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        if (c->files.fetch[i].name) remove_fetch(c, &c->files.fetch[i]);
    }
}
