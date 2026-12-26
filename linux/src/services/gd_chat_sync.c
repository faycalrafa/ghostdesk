/* The chat's side of the service `sync`: its changes as records for the owner's other devices, and
 * the merge of theirs. */

#include "gd_chat_internal.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BATCH 256
#define FRESH_MS (60 * 60 * 1000) /* an older message brings no notice */
#define NOTICE_GAP_MS 3000

/* ---- small files ---- */

bool gd_chat_media_here(const gd_chat_t *c, const char *sha) {
    char path[PATH_MAX];
    struct stat st;
    int n = snprintf(path, sizeof(path), "%s/%s", c->files.media, sha);
    return n > 0 && n < PATH_MAX && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static uint64_t media_total(const gd_chat_t *c) {
    uint64_t total = 0;
    DIR *d = opendir(c->files.media);
    for (struct dirent *e; d && (e = readdir(d));) {
        struct stat st;
        if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode)) {
            total += (uint64_t)st.st_size;
        }
    }
    if (d) closedir(d);
    return total;
}

bool gd_chat_media_missing(gd_chat_t *c, const char (*not)[65], size_t count, char sha[65], uint64_t *size) {
    bool found = false;
    pthread_mutex_lock(&c->mu);
    for (size_t t = 0; !found && t < c->count; ++t) {
        const gd_chat_log_t *log = &c->threads[t]->log;
        for (size_t i = log->count; !found && i-- > 0;) { /* the newest first */
            const gd_chat_file_t *f = log->msg[i].gone ? NULL : log->msg[i].file;
            if (!f || !f->sha[0]) continue;
            size_t k = 0;
            while (k < count && strcmp(not[k], f->sha) != 0) ++k;
            if (k < count || gd_chat_media_here(c, f->sha)) continue;
            memcpy(sha, f->sha, sizeof(f->sha));
            *size = f->size;
            found = true;
        }
    }
    pthread_mutex_unlock(&c->mu);
    /* A full folder drops its oldest files: they would be fetched again and again. */
    return found && media_total(c) + *size <= GD_MEDIA_LIMIT;
}

void gd_chat_media_got(gd_chat_t *c, const char *sha) {
    pthread_mutex_lock(&c->mu);
    for (size_t t = 0; t < c->count; ++t) {
        gd_chat_log_t *log = &c->threads[t]->log;
        bool names = false, lost = false;
        for (size_t i = 0; i < log->count; ++i) {
            gd_chat_msg_t *m = &log->msg[i];
            if (!m->file || strcmp(m->file->sha, sha) != 0) continue;
            names = true;
            lost = lost || m->lost;
            m->lost = false;
        }
        if (lost) (void)gd_chat_log_save(c->dir, log);
        if (names && gd_chat_waits(c, c->threads[t], true)) gd_chat_deliver(c, c->threads[t]);
    }
    gd_chat_media_limit(c);
    pthread_mutex_unlock(&c->mu);
}

/* ---- what goes out ---- */

void gd_chat_epoch(gd_chat_t *c, char out[17]) {
    pthread_mutex_lock(&c->mu);
    memcpy(out, gd_contacts_epoch(c->contacts), 17);
    pthread_mutex_unlock(&c->mu);
}

uint64_t gd_chat_clock(gd_chat_t *c) {
    pthread_mutex_lock(&c->mu);
    uint64_t clock = *gd_contacts_clock(c->contacts);
    pthread_mutex_unlock(&c->mu);
    return clock;
}

/* One change: a contact, or a message of `p`. */
typedef struct {
    uint64_t c;
    const gd_contact_t *contact;
    const gd_chat_msg_t *msg;
    const char *p;
} change_t;

/* Keeps the BATCH smallest numbers, sorted. */
static void consider(change_t *list, size_t *count, change_t x) {
    if (*count == BATCH && x.c >= list[BATCH - 1].c) return;
    size_t at = *count < BATCH ? (*count)++ : BATCH - 1;
    while (at > 0 && list[at - 1].c > x.c) list[at] = list[at - 1], --at;
    list[at] = x;
}

/* The record; NULL on no memory. */
static char *record_of(const change_t *x, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    if (x->contact) {
        gd_contact_json(&jb, x->contact, true);
        return tr_jb_take(&jb, len);
    }
    gd_chat_msg_t m = *x->msg; /* only looked at: it owns nothing */
    m.held = m.lost = false;   /* true of this device alone */
    gd_chat_msg_json(&jb, &m, GD_CHAT_TEXT_MAX, NULL);
    char *json = tr_jb_take(&jb, len), *whole = NULL;
    if (!json) return NULL;
    /* What the page does not get goes before the closing brace. */
    int n = asprintf(&whole, "%.*s,\"sort\":%lld%s,\"r\":\"m\",\"p\":\"%s\"}", (int)*len - 1, json, (long long)m.sort,
                     m.told ? ",\"told\":true" : "", x->p);
    free(json);
    if (n < 0) return NULL;
    *len = (size_t)n;
    return whole;
}

char *gd_chat_records(gd_chat_t *c, uint64_t since, size_t room, uint64_t *last) {
    change_t list[BATCH];
    size_t count = 0, len = 0;
    char *out = NULL;
    FILE *f = NULL;
    pthread_mutex_lock(&c->mu);
    *last = *gd_contacts_clock(c->contacts);
    for (size_t i = 0; i < c->contacts->count; ++i) {
        const gd_contact_t *k = c->contacts->list[i];
        if (k->c > since && k->ver) consider(list, &count, (change_t){.c = k->c, .contact = k});
    }
    for (size_t t = 0; t < c->count; ++t) {
        const gd_chat_log_t *log = &c->threads[t]->log;
        for (size_t i = 0; i < log->count; ++i) {
            if (log->msg[i].c <= since) continue;
            consider(list, &count, (change_t){.c = log->msg[i].c, .msg = &log->msg[i], .p = log->device});
        }
    }
    if (count) f = open_memstream(&out, &len);
    size_t used = 0;
    for (size_t i = 0; f && i < count; ++i) {
        size_t n = 0;
        char *json = record_of(&list[i], &n);
        if (!json || (i && used + n + 2 > room)) {
            free(json);
            break;
        }
        fprintf(f, "%s%s", i ? "," : "[", json);
        free(json);
        used += n + 1;
        *last = list[i].c;
    }
    pthread_mutex_unlock(&c->mu);
    if (f && used) fputc(']', f);
    if (f && (fclose(f) != 0 || !used)) {
        free(out);
        out = NULL;
    }
    return out;
}

/* ---- what comes in ---- */

/* What one call of gd_chat_merge() did. */
typedef struct {
    bool changed, failed, blocked;
    size_t skipped;
    struct {
        char name[64], *text;
    } *notice;
    size_t notices;
} merge_t;

static void merge_contact(gd_chat_t *c, const tr_jv_t *record, merge_t *r) {
    const gd_contact_t *k = gd_contacts_find(c->contacts, tr_jv_str(tr_jv_get(record, "id"), ""));
    bool was_blocked = k && k->blocked, changed = false;
    if (!gd_contacts_merge(c->contacts, record, &changed)) {
        r->skipped++;
        return;
    }
    if (!changed) return;
    r->changed = true;
    k = gd_contacts_find(c->contacts, tr_jv_str(tr_jv_get(record, "id"), ""));
    if (k->blocked && !was_blocked) {
        r->blocked = true;
        gd_chat_end(c, k->id);
    }
    thread_t *t = gd_chat_thread_of(c, k->id);
    if (!t || !gd_chat_log_cut(c->dir, &t->log, k->cleared)) r->failed = true;
}

/* Contacts that another device joined: their messages here go the same way. After all contacts of
 * the packet, so that the one they go to is known. */
static void follow_joins(gd_chat_t *c, const tr_jv_t *list) {
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        const gd_contact_t *k = strcmp(tr_jv_str(tr_jv_get(v, "r"), ""), "c") == 0
                                    ? gd_contacts_find(c->contacts, tr_jv_str(tr_jv_get(v, "id"), ""))
                                    : NULL;
        const thread_t *t = k && k->to[0] ? gd_chat_find(c, k->id) : NULL;
        if (!t) continue;
        char from[GD_CHAT_ID_LEN + 1], to[GD_CHAT_ID_LEN + 1];
        memcpy(from, k->id, sizeof(from));
        gd_chat_follow(c, from, to);
        if (t->log.count && strcmp(from, to) != 0) gd_chat_join(c, from, to);
        else gd_chat_forget_thread(c, from);
    }
}

static void note(gd_chat_t *c, thread_t *t, const char *text, merge_t *r) {
    const gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
    int64_t tick = gd_chat_clock_ms(CLOCK_MONOTONIC);
    if (!k || k->blocked || (t->noticed_ms && tick - t->noticed_ms < NOTICE_GAP_MS)) return;
    void *grown = realloc(r->notice, (r->notices + 1) * sizeof(*r->notice));
    if (!grown) return;
    r->notice = grown;
    if (!(r->notice[r->notices].text = strndup(text, gd_chat_text_cut(text, NOTICE_POINTS)))) return;
    memcpy(r->notice[r->notices++].name, k->name, sizeof(k->name));
    t->noticed_ms = tick;
}

/* The messages of one contact, written once. Takes what they own. */
static void merge_messages(gd_chat_t *c, const char *contact, gd_chat_msg_t *msg, size_t count, merge_t *r) {
    gd_contact_t *k = gd_contacts_get(c->contacts, contact); /* its own record may come later */
    thread_t *t = k ? gd_chat_thread_of(c, contact) : NULL;
    if (!t) {
        /* No room for another contact is lasting: the messages are skipped, not asked for again. */
        if (k) r->failed = true;
        else r->skipped += count;
        for (size_t i = 0; i < count; ++i) gd_chat_msg_free(&msg[i]);
        return;
    }
    const bool shown = gd_chat_viewed(c, contact);
    const int64_t fresh = gd_chat_clock_ms(CLOCK_REALTIME) - FRESH_MS;
    char *text = NULL;
    int64_t newest = 0;
    size_t kept = 0;
    for (size_t i = 0; i < count; ++i) {
        gd_chat_msg_t m = msg[i];
        bool known = false;
        for (size_t j = 0; !known && j < t->log.count; ++j) known = strcmp(t->log.msg[j].id, m.id) == 0;
        const gd_chat_msg_t *first = t->log.count >= GD_CHAT_KEEP ? &t->log.msg[0] : NULL;
        if (m.sort <= k->cleared || /* or older than all of a full contact */
            (!known && first && (m.sort < first->sort || (m.sort == first->sort && strcmp(m.id, first->id) < 0)))) {
            gd_chat_msg_free(&m);
            continue;
        }
        if (!known && m.state == GD_CHAT_NEW && !m.gone) {
            if (shown) {
                m.state = GD_CHAT_READ;
            } else if (m.kind != GD_KIND_REACT && m.text[0] && m.sort > fresh && m.sort >= newest) {
                newest = m.sort;
                free(text);
                text = strdup(m.text);
            }
        }
        msg[kept++] = m;
    }
    const uint64_t before = *t->log.clock;
    gd_chat_log_t in = {.msg = msg, .count = kept};
    if (!gd_chat_log_take(c->dir, &t->log, &in, k->cleared)) r->failed = true;
    if (*t->log.clock != before) {
        r->changed = true;
        if (text && !r->failed) note(c, t, text, r);
    }
    free(text);
    for (size_t i = 0; i < kept; ++i) gd_chat_msg_free(&msg[i]);
}

bool gd_chat_merge(gd_chat_t *c, const tr_jv_t *list, bool *changed, size_t *skipped) {
    merge_t r = {0};
    const size_t count = tr_jv_len(list);
    gd_chat_msg_t *all = calloc(count + 1, sizeof(*all)), *some = calloc(count + 1, sizeof(*some));
    char (*to)[GD_CHAT_ID_LEN + 1] = calloc(count + 1, sizeof(*to));
    *changed = false;
    *skipped = 0;
    if (!all || !some || !to) {
        free(all), free(some), free(to);
        return false;
    }
    pthread_mutex_lock(&c->mu);
    for (size_t i = 0; i < count; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        const char *type = tr_jv_str(tr_jv_get(v, "r"), "");
        if (strcmp(type, "c") == 0) merge_contact(c, v, &r);
        else if (strcmp(type, "m") != 0) r.skipped++;
    }
    follow_joins(c, list);
    for (size_t i = 0; i < count; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        const char *p = tr_jv_str(tr_jv_get(v, "p"), "");
        if (strcmp(tr_jv_str(tr_jv_get(v, "r"), ""), "m") != 0) continue;
        if (!gd_chat_id_ok(p) || !gd_chat_msg_parse(v, &all[i])) {
            r.skipped++;
            continue;
        }
        all[i].held = all[i].lost = false;
        gd_chat_follow(c, p, to[i]);
    }
    for (size_t i = 0; i < count; ++i) {
        if (!to[i][0]) continue;
        char contact[GD_CHAT_ID_LEN + 1];
        memcpy(contact, to[i], sizeof(contact));
        size_t n = 0;
        for (size_t j = i; j < count; ++j) {
            if (strcmp(to[j], contact) != 0) continue;
            some[n++] = all[j];
            to[j][0] = '\0';
        }
        merge_messages(c, contact, some, n, &r);
    }
    if (r.changed && !gd_chat_save(c)) r.failed = true;
    for (size_t i = 0; r.changed && i < c->count; ++i) {
        if (gd_chat_waits(c, c->threads[i], true)) gd_chat_deliver(c, c->threads[i]);
    }
    pthread_mutex_unlock(&c->mu);
    if (r.blocked) gd_chat_files_recheck(c);
    for (size_t i = 0; i < r.notices; ++i) {
        tr_nearby_notify_text(c->notify, r.notice[i].name[0] ? r.notice[i].name : "Lightsout", r.notice[i].text);
        free(r.notice[i].text);
    }
    free(r.notice);
    free(all), free(some), free(to);
    *changed = r.changed;
    *skipped = r.skipped;
    return !r.failed;
}

bool gd_chat_held(gd_chat_t *c, uint64_t upto) {
    bool any = false;
    pthread_mutex_lock(&c->mu);
    for (size_t t = 0; t < c->count; ++t) {
        gd_chat_log_t *log = &c->threads[t]->log;
        bool here = false;
        for (size_t i = 0; i < log->count; ++i) {
            gd_chat_msg_t *m = &log->msg[i];
            if (!m->out || m->state != GD_CHAT_WAITING || m->held || m->gone || m->c > upto) continue;
            m->held = here = true; /* no new number: nobody else is told */
        }
        if (here) (void)gd_chat_log_save(c->dir, log);
        any = any || here;
    }
    pthread_mutex_unlock(&c->mu);
    return any;
}
