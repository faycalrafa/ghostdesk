#include "gd_chat_internal.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The chat as the hub page sees it: the threads, the open one, and what can be done, also with
 * files. */

void gd_chat_state(void *self, tr_jb_t *jb) {
    gd_chat_t *c = self;
    pthread_mutex_lock(&c->mu);
    c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
    tr_jb_kv_arr_begin(jb, "threads");
    for (size_t i = 0; i < c->count; ++i) {
        const thread_t *t = c->threads[i];
        const gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
        if (!k || k->to[0] || (!t->log.count && !k->blocked) || (!k->card && gd_chat_own(c, k->id))) continue;
        size_t unread = 0;
        for (size_t m = 0; m < t->log.count; ++m) {
            unread += t->log.msg[m].state == GD_CHAT_NEW && t->log.msg[m].kind != GD_KIND_REACT;
        }
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", k->id);
        tr_jb_kv_str(jb, "name", k->name);
        tr_jb_kv_uint(jb, "unread", unread);
        tr_jb_kv_bool(jb, "blocked", k->blocked);
        tr_jb_key(jb, "last");
        if (t->log.count) gd_chat_msg_json(jb, &t->log.msg[t->log.count - 1], NOTICE_POINTS);
        else tr_jb_null(jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    char id[GD_CHAT_ID_LEN + 1];
    const thread_t *t = c->open[0] && gd_chat_resolve(c, c->open, id) ? gd_chat_find(c, id) : NULL;
    tr_jb_kv_obj_begin(jb, "open");
    tr_jb_kv_str(jb, "id", c->open);
    tr_jb_kv_arr_begin(jb, "messages");
    size_t from = t && t->log.count > OPEN_MESSAGES ? t->log.count - OPEN_MESSAGES : 0;
    for (size_t i = from; t && i < t->log.count; ++i) gd_chat_msg_json(jb, &t->log.msg[i], GD_CHAT_TEXT_MAX);
    tr_jb_arr_end(jb);
    tr_jb_obj_end(jb);
    pthread_mutex_unlock(&c->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* The device's name, or else what the contact or the lists call it; false when nobody knows it. */
static bool known(gd_chat_t *c, const char *id, char name[64]) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(devices[i].id, id) != 0) continue;
        snprintf(name, 64, "%s", devices[i].name);
        return true;
    }
    const gd_contact_t *k = gd_contacts_find(c->contacts, id);
    tr_nearby_paired_t paired;
    tr_nearby_friend_t f;
    name[0] = '\0';
    if (k && k->name[0]) snprintf(name, 64, "%s", k->name);
    else if (tr_nearby_trust_find(c->trust, id, &paired)) snprintf(name, 64, "%s", paired.name);
    else if (tr_nearby_friends_find(tr_nearby_friends_of(c->n), id, &f)) snprintf(name, 64, "%s", f.name);
    return name[0] != '\0';
}

static void mark_read(gd_chat_t *c, thread_t *t) {
    bool any = false;
    for (size_t i = 0; t && i < t->log.count; ++i) {
        if (t->log.msg[i].state != GD_CHAT_NEW) continue;
        t->log.msg[i].state = GD_CHAT_READ;
        t->log.msg[i].c = ++*t->log.clock;
        any = true;
    }
    if (!any) return;
    (void)gd_chat_log_save(c->dir, &t->log);
    gd_chat_deliver(c, t); /* so that they learn it was seen */
}

static int send_text(gd_chat_t *c, const char *given, const tr_jv_t *text, char *err, size_t cap) {
    char *clean = tr_jv_is_str(text) ? malloc(text->u.str.len + 1) : NULL;
    if (!clean || !gd_chat_text_clean(text->u.str.s, text->u.str.len, clean)) {
        free(clean);
        return fail(400, "A message is 1 to 4000 characters.", err, cap);
    }
    int status = 200;
    char id[GD_CHAT_ID_LEN + 1], name[64], msg[GD_CHAT_ID_LEN + 1];
    unsigned char raw[GD_CHAT_ID_LEN / 2];
    bool other = gd_chat_resolve(c, given, id);
    bool there = other && (known(c, given, name) || gd_contacts_find(c->contacts, id));
    gd_contact_t *k = there ? gd_chat_contact(c, id) : NULL;
    thread_t *t = k ? gd_chat_thread_of(c, id) : NULL;
    if (!other) {
        status = fail(409, "That is one of your own devices.", err, cap);
    } else if (!there) {
        status = fail(404, "That device is not known.", err, cap);
    } else if (k && k->blocked) {
        status = fail(409, "You blocked this device.", err, cap);
    } else if (!t || RAND_bytes(raw, sizeof(raw)) != 1) {
        status = fail(503, "This message could not be saved.", err, cap);
    } else {
        for (size_t i = 0; i < sizeof(raw); ++i) snprintf(msg + 2 * i, 3, "%02x", raw[i]);
        /* A person keeps the name of their card. */
        if (!k->card && known(c, given, name) && strcmp(k->name, name) != 0) {
            tr_card_clean_name(name, k->name);
            gd_contacts_changed(c->contacts, k);
        }
        (void)gd_chat_save(c);
        gd_chat_msg_t m = {.out = true, .state = GD_CHAT_WAITING, .at = gd_chat_clock_ms(CLOCK_REALTIME), .text = clean};
        memcpy(m.id, msg, sizeof(m.id));
        if (!gd_chat_log_add(c->dir, &t->log, &m)) {
            status = fail(503, "This message could not be saved.", err, cap);
        } else {
            gd_chat_deliver(c, t);
        }
    }
    free(clean);
    return status;
}

/* Removes what is there, and keeps the older messages of other own devices away too. */
static int clear(gd_chat_t *c, const char *id, char *err, size_t cap) {
    gd_contact_t *k = gd_contacts_find(c->contacts, id);
    thread_t *t = gd_chat_find(c, id);
    if (!k || !t || !t->log.count) return 200;
    int64_t last = t->log.msg[t->log.count - 1].sort;
    if (last > k->cleared) k->cleared = last;
    gd_contacts_changed(c->contacts, k);
    if (!gd_chat_save(c) || !gd_chat_log_cut(c->dir, &t->log, k->cleared)) {
        return fail(503, "The history could not be removed.", err, cap);
    }
    return 200;
}

void gd_chat_end(gd_chat_t *c, const char *contact) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->links[i].ch && strcmp(c->links[i].contact, contact) == 0) tr_nearby_channel_close(c->links[i].ch, "ended");
    }
}

static int set_blocked(gd_chat_t *c, const char *id, bool on, char *err, size_t cap) {
    gd_contact_t *k = on ? gd_chat_contact(c, id) : gd_contacts_find(c->contacts, id);
    if (!k) return on ? fail(409, "Too many devices are blocked.", err, cap) : 200;
    bool blocked = k->blocked, accepted = k->accepted;
    k->blocked = on;
    if (on) k->accepted = false;
    char name[64];
    if (on && !k->name[0] && known(c, id, name)) tr_card_clean_name(name, k->name);
    gd_contacts_changed(c->contacts, k);
    if (!gd_chat_save(c)) {
        k->blocked = blocked;
        k->accepted = accepted;
        return fail(503, "This setting could not be saved.", err, cap);
    }
    if (on) (void)gd_chat_thread_of(c, id); /* so that it can be unblocked from the list */
    if (on) gd_chat_end(c, id);
    return 200;
}

void gd_chat_block(gd_chat_t *c, const char *device_id, const char *name) {
    char err[64], id[GD_CHAT_ID_LEN + 1];
    pthread_mutex_lock(&c->mu);
    if (gd_chat_contact_of(c, device_id, id)) {
        /* The card it asked with names it: block the person, so that their other devices are too. */
        for (size_t i = 0; i < ASKED_MAX; ++i) {
            if (strcmp(c->asked[i].device, device_id) != 0) continue;
            gd_contact_t *k = gd_chat_contact(c, c->asked[i].card.id);
            if (!k) continue;
            if (!k->card) (void)gd_chat_keep_card(c, k, &c->asked[i].card);
            memcpy(id, k->id, sizeof(id));
        }
        gd_contact_t *k = gd_chat_contact(c, id);
        if (k && !k->name[0] && name[0]) tr_card_clean_name(name, k->name);
        if (set_blocked(c, id, true, err, sizeof(err)) != 200) fprintf(stderr, "Chat: %s\n", err);
    }
    pthread_mutex_unlock(&c->mu);
    gd_chat_files_recheck(c); /* what is being sent or fetched ends too */
}

static int text_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_chat_t *c = self;
    (void)out;
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *given = tr_jv_str(v, "");
    bool none = strcmp(what, "open") == 0 && tr_jv_is_str(v) && v->u.str.len == 0; /* the page left the thread */
    if (!none && (!gd_chat_id_ok(given) || v->u.str.len != GD_CHAT_ID_LEN)) {
        return fail(400, "Invalid request.", err, cap);
    }
    int status = 200;
    char id[GD_CHAT_ID_LEN + 1] = "";
    pthread_mutex_lock(&c->mu);
    if (!none && !gd_chat_resolve(c, given, id)) id[0] = '\0';
    thread_t *t = gd_chat_find(c, id);
    if (strcmp(what, "open") == 0) {
        snprintf(c->open, sizeof(c->open), "%s", given);
        c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
        mark_read(c, t);
    } else if (strcmp(what, "read") == 0) {
        mark_read(c, t);
    } else if (strcmp(what, "send") == 0) {
        status = send_text(c, given, tr_jv_get(body, "text"), err, cap);
    } else if (strcmp(what, "clear") == 0) {
        status = clear(c, id, err, cap);
    } else if (strcmp(what, "block") == 0 || strcmp(what, "unblock") == 0) {
        status = id[0] ? set_blocked(c, id, what[0] == 'b', err, cap)
                       : fail(409, "That is one of your own devices.", err, cap);
    } else {
        status = fail(404, "Endpoint not implemented", err, cap);
    }
    pthread_mutex_unlock(&c->mu);
    if (status == 200) gd_services_changed(c->services);
    return status;
}

/* ---- chat/save and chat/file ---- */

/* Small media to Downloads. */
static int save(gd_chat_t *c, const char *contact, const char *message, char *err, size_t cap) {
    const thread_t *t = gd_chat_find(c, contact);
    const gd_chat_msg_t *m = NULL;
    for (size_t i = 0; t && i < t->log.count; ++i) {
        if (strcmp(t->log.msg[i].id, message) == 0) m = &t->log.msg[i];
    }
    int fd = m && m->file ? gd_media_open(c->files.media, m->file->sha) : -1;
    if (fd < 0) return fail(404, "This file is not here.", err, cap);
    tr_upload_handle_t h;
    bool ok = gd_chat_download_begin(c, m->file->name, &h) == 0;
    if (ok) {
        char buf[16384];
        ssize_t n;
        while ((n = read(fd, buf, sizeof(buf))) > 0 && write(h.fd, buf, (size_t)n) == n) {
        }
        if (n != 0) tr_transfer_abort_upload(c->files.transfer, &h), ok = false;
        else ok = tr_transfer_finish_upload(c->files.transfer, &h) == 0;
    }
    close(fd);
    if (ok) gd_chat_saved_put(c, m->id, h.full_path);
    return ok ? 200 : fail(503, "This file could not be saved.", err, cap);
}

/* The contact to write to: one that is known, or a device in reach. */
static gd_contact_t *writable(gd_chat_t *c, const char *given, const char *id) {
    char name[64];
    gd_contact_t *k = gd_contacts_find(c->contacts, id);
    if (!known(c, given, name)) return k;
    if (!k) k = gd_chat_contact(c, id);
    if (k && !k->card && !k->name[0]) tr_card_clean_name(name, k->name);
    return k;
}

static const char *mime_of(const char *name, bool photo) {
    static const char *const known[][2] = {{"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"png", "image/png"},
                                           {"webp", "image/webp"}, {"gif", "image/gif"}, {"pdf", "application/pdf"},
                                           {"txt", "text/plain"},  {"mp4", "video/mp4"}};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof(known) / sizeof(*known); ++i) {
        if (strcasecmp(dot + 1, known[i][0]) == 0) return known[i][1];
    }
    return photo ? "image/jpeg" : "application/octet-stream";
}

/* The message as a line of the store, so that the rules of a received one hold here too. */
static bool build(gd_chat_t *c, const tr_jv_t *body, const char *path, const struct stat *st, gd_chat_msg_t *m) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char sha[65] = "", id[GD_CHAT_ID_LEN + 1];
    unsigned char raw[GD_CHAT_ID_LEN / 2];
    uint64_t size = (uint64_t)st->st_size;
    bool small = size <= GD_CHAT_SMALL;
    if ((small && !gd_media_add(c->files.media, path, sha, &size)) || RAND_bytes(raw, sizeof(raw)) != 1) {
        return false;
    }
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(id + 2 * i, 3, "%02x", raw[i]);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", id);
    tr_jb_kv_bool(&jb, "out", true);
    tr_jb_kv_str(&jb, "state", "waiting");
    tr_jb_kv_int(&jb, "at", gd_chat_clock_ms(CLOCK_REALTIME));
    tr_jb_kv_str(&jb, "kind", "file");
    tr_jb_kv_str(&jb, "text", tr_jv_str(tr_jv_get(body, "text"), ""));
    tr_jb_kv_obj_begin(&jb, "file");
    tr_jb_kv_str(&jb, "name", base);
    tr_jb_kv_str(&jb, "mime",
                 tr_jv_str(tr_jv_get(body, "mime"), mime_of(base, tr_jv_bool(tr_jv_get(body, "photo"), false))));
    tr_jb_kv_uint(&jb, "size", size);
    if (small) tr_jb_kv_str(&jb, "sha", sha);
    else tr_jb_kv_str(&jb, "holder", tr_nearby_id(c->n));
    static const char *const sides[] = {"w", "h"};
    for (size_t i = 0; i < 2; ++i) {
        const tr_jv_t *v = tr_jv_get(body, sides[i]);
        if (v) tr_jb_kv_int(&jb, sides[i], tr_jv_i64(v, -1));
    }
    const char *thumb = tr_jv_str(tr_jv_get(body, "thumb"), "");
    if (thumb[0]) tr_jb_kv_str(&jb, "thumb", thumb);
    tr_jb_obj_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tr_jv_t *line = json ? tr_json_parse(json, len) : NULL;
    bool ok = line && gd_chat_msg_parse(line, m);
    tr_json_free(line);
    free(json);
    return ok;
}

static int send_file(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const char *path = tr_jv_str(tr_jv_get(body, "path"), "");
    struct stat st;
    if (path[0] != '/' || stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        return fail(400, "This file cannot be sent.", err, cap);
    }
    gd_contact_t *k = writable(c, given, id);
    if (!k) return fail(404, "That device is not known.", err, cap);
    if (k->blocked) return fail(409, "You blocked this device.", err, cap);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->links[i].ch && !c->links[i].v2 && strcmp(c->links[i].contact, k->id) == 0) {
            snprintf(err, cap, "Update the app on %s's device.", k->name);
            return 409;
        }
    }
    thread_t *t = gd_chat_thread_of(c, k->id);
    gd_chat_msg_t m;
    if (!t || !build(c, body, path, &st, &m)) return fail(400, "This file cannot be sent.", err, cap);
    bool ok = m.file->size <= GD_CHAT_SMALL || gd_chat_offer_put(c, m.id, path, &st);
    (void)gd_chat_save(c);
    ok = ok && gd_chat_log_add(c->dir, &t->log, &m);
    gd_chat_msg_free(&m);
    if (!ok) return fail(503, "This message could not be saved.", err, cap);
    gd_chat_media_limit(c);
    gd_chat_deliver(c, t);
    return 200;
}

/* The service's actions: what concerns files here, the rest above. */
int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_chat_t *c = self;
    bool file = !strcmp(what, "file"), copy = !strcmp(what, "save"), get = !strcmp(what, "fetch"),
         halt = !strcmp(what, "fetch-stop");
    if (!file && !copy && !get && !halt) {
        int status = text_action(self, what, body, out, err, cap);
        if (status == 200 && !strcmp(what, "block")) gd_chat_files_recheck(c);
        return status;
    }
    const char *given = tr_jv_str(tr_jv_get(body, "id"), ""), *message = tr_jv_str(tr_jv_get(body, "message"), "");
    if (!gd_chat_id_ok(given) || (!file && !gd_chat_id_ok(message))) return fail(400, "Invalid request.", err, cap);
    char id[GD_CHAT_ID_LEN + 1];
    pthread_mutex_lock(&c->mu);
    int status = !gd_chat_resolve(c, given, id) ? fail(409, "That is one of your own devices.", err, cap)
                 : file                         ? send_file(c, given, id, body, err, cap)
                 : copy                         ? save(c, id, message, err, cap)
                                                : gd_chat_fetch_ask(c, id, message, get, err, cap);
    pthread_mutex_unlock(&c->mu);
    if (status == 200) gd_services_changed(c->services);
    return status;
}
