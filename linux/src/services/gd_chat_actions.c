/* What the hub page can do in the chat (C3, K8). */

#include "gd_chat_internal.h"
#include "gd_transfer_log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GONE "This chat is no longer here."

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* ---- what is done with a message ---- */

static int play(gd_chat_t *c, const char *id, const char *message, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *on = tr_jv_get(body, "on");
    if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, cap);
    if (!tr_jv_bool(on, false)) {
        gd_chat_voice_stop(c->voice, message);
        return 200;
    }
    const gd_chat_msg_t *m = gd_chat_message_of(gd_chat_find(c, id), message);
    int fd = m && m->kind == GD_KIND_VOICE && m->file ? gd_media_open(c->files.media, m->file->sha) : -1;
    if (fd < 0) return fail(404, "This file is not here.", err, cap);
    size_t size = (size_t)m->file->size;
    uint8_t *data = malloc(size);
    bool ok = data && read(fd, data, size) == (ssize_t)size;
    close(fd);
    if (!ok) free(data);
    if (!ok || !gd_chat_voice_play(c->voice, message, data, size)) {
        return fail(409, "Voice messages need libopus on this computer.", err, cap);
    }
    return 200;
}

/* Deleted here: the line stays, without what it said. */
static int remove_message(gd_chat_t *c, const char *id, const char *message, char *err, size_t cap) {
    thread_t *t = gd_chat_find(c, id);
    gd_chat_msg_t *m = gd_chat_message_of(t, message);
    if (!m) return fail(404, "This message is no longer here.", err, cap);
    gd_chat_voice_stop(c->voice, message);
    (void)gd_chat_fetch_ask(c, id, message, false, err, cap);
    m->gone = true;
    m->text[0] = '\0';
    if (m->file) {
        free(m->file->name);
        free(m->file->thumb);
        free(m->file);
        m->file = NULL;
    }
    if (m->state == GD_CHAT_NEW) m->state = GD_CHAT_READ;
    return gd_chat_log_set(c->dir, &t->log, (size_t)(m - t->log.msg))
               ? 200
               : fail(503, "This message could not be removed.", err, cap);
}

/* Small media to Downloads. */
static int save(gd_chat_t *c, const char *id, const char *message, char *err, size_t cap) {
    const gd_chat_msg_t *m = gd_chat_message_of(gd_chat_find(c, id), message);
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

/* ---- what is done with a conversation ---- */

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

/* Removes what is there, and keeps the older messages of other own devices away too. */
static int clear(gd_chat_t *c, const char *id, char *err, size_t cap) {
    gd_contact_t *k = gd_contacts_find(c->contacts, id);
    thread_t *t = gd_chat_find(c, id);
    if (!t || !t->log.count) return 200;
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
    if (!k) return fail(409, "Too many devices are blocked.", err, cap);
    bool blocked = k->blocked, accepted = k->accepted;
    k->blocked = on;
    if (on) k->accepted = false;
    char name[64];
    if (on && !k->name[0] && gd_chat_known(c, id, name)) tr_card_clean_name(name, k->name);
    gd_contacts_changed(c->contacts, k);
    if (!gd_chat_save(c)) {
        k->blocked = blocked;
        k->accepted = accepted;
        return fail(503, "This setting could not be saved.", err, cap);
    }
    if (on) {
        size_t len = 0;
        int64_t ms = 0;
        (void)gd_chat_thread_of(c, id); /* so that it can be unblocked from the list */
        gd_chat_end(c, id);
        free(gd_chat_voice_take(c->voice, id, false, &len, &ms));
    }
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

static int set_talk(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const char *value = tr_jv_str(tr_jv_get(body, "talk"), "");
    gd_talk_t talk = !strcmp(value, "on") ? GD_TALK_ON : !strcmp(value, "off") ? GD_TALK_OFF : GD_TALK_ASK;
    if (talk == GD_TALK_ASK && strcmp(value, "ask") != 0) return fail(400, "Invalid request.", err, cap);
    gd_contact_t *k = gd_chat_reach(c, given, id);
    if (!k) return fail(404, GONE, err, cap);
    gd_talk_t was = k->talk;
    k->talk = talk;
    gd_contacts_changed(c->contacts, k);
    if (gd_chat_save(c)) return 200;
    k->talk = was;
    return fail(503, "This setting could not be saved.", err, cap);
}

/* ---- the actions ---- */

/* With the lock held; `id` is the contact of `given`, "" for an own device. */
static int act(gd_chat_t *c, const char *what, const char *given, const char *id, const tr_jv_t *body, char *err,
               size_t cap) {
    const char *message = tr_jv_str(tr_jv_get(body, "message"), "");
    bool open = !strcmp(what, "open");
    if (open || !strcmp(what, "read")) {
        if (open) {
            const tr_jv_t *limit = tr_jv_get(body, "limit");
            int64_t n = tr_jv_i64(limit, OPEN_MESSAGES);
            if (limit && (n < OPEN_MESSAGES || n > GD_CHAT_KEEP)) return fail(400, "Invalid request.", err, cap);
            snprintf(c->open, sizeof(c->open), "%s", given);
            c->limit = (size_t)n;
            c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
        }
        mark_read(c, gd_chat_find(c, id));
        return 200;
    }
    static const char *const actions[] = {"send",  "file",   "record", "talk",  "block",       "react",       "remove",
                                          "fetch", "save",   "play",   "clear", "fetch-stop",  "fetch-pause", "fetch-go",
                                          "unblock", "ask",    "send-pause", "send-go"};
    size_t a = 0, total = sizeof(actions) / sizeof(*actions);
    while (a < total && strcmp(actions[a], what) != 0) ++a;
    if (a == total) return fail(404, "Endpoint not implemented", err, cap);
    bool of_message = !strcmp(what, "react") || !strcmp(what, "remove") || !strcmp(what, "play") ||
                      !strcmp(what, "save") || !strncmp(what, "fetch", 5);
    if (of_message && !gd_chat_id_ok(message)) return fail(400, "Invalid request.", err, cap);
    if (!id[0]) return fail(409, "That is one of your own devices.", err, cap);
    if (!strcmp(what, "send")) return gd_chat_send_text(c, given, id, body, err, cap);
    if (!strcmp(what, "ask")) return gd_chat_send_ask(c, given, id, body, err, cap);
    if (!strcmp(what, "file")) return gd_chat_send_file(c, given, id, body, err, cap);
    if (!strcmp(what, "record")) return gd_chat_record(c, given, id, body, err, cap);
    if (!strcmp(what, "react")) return gd_chat_react(c, given, id, message, body, err, cap);
    if (!strcmp(what, "talk")) return set_talk(c, given, id, body, err, cap);
    char name[64];
    /* All that is left is about a chat that is here; a device may be blocked before it is one. */
    if (!gd_contacts_find(c->contacts, id) && (strcmp(what, "block") != 0 || !gd_chat_known(c, given, name))) {
        return fail(404, GONE, err, cap);
    }
    if (!strcmp(what, "block")) return set_blocked(c, id, true, err, cap);
    if (!strcmp(what, "unblock")) return set_blocked(c, id, false, err, cap);
    if (!strcmp(what, "clear")) return clear(c, id, err, cap);
    if (!strcmp(what, "remove")) return remove_message(c, id, message, err, cap);
    if (!strcmp(what, "play")) return play(c, id, message, body, err, cap);
    if (!strcmp(what, "save")) return save(c, id, message, err, cap);
    if (!strcmp(what, "fetch-pause")) return gd_chat_fetch_pause(c, message, true, err, cap);
    if (!strcmp(what, "fetch-go")) return gd_chat_fetch_pause(c, message, false, err, cap);
    if (!strcmp(what, "send-pause")) return gd_chat_send_pause(c, message, true, err, cap);
    if (!strcmp(what, "send-go")) return gd_chat_send_pause(c, message, false, err, cap);
    return gd_chat_fetch_ask(c, id, message, !strcmp(what, "fetch"), err, cap);
}

int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_chat_t *c = self;
    (void)out;
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *given = tr_jv_str(v, "");
    bool none = !strcmp(what, "open") && tr_jv_is_str(v) && v->u.str.len == 0; /* the page left the thread */
    if (!none && (!gd_chat_id_ok(given) || v->u.str.len != GD_CHAT_ID_LEN)) {
        return fail(400, "Invalid request.", err, cap);
    }
    char id[GD_CHAT_ID_LEN + 1] = "";
    pthread_mutex_lock(&c->mu);
    if (!none) gd_chat_adopt(c, given);
    if (!none && !gd_chat_resolve(c, given, id)) id[0] = '\0';
    int status = act(c, what, given, id, body, err, cap);
    pthread_mutex_unlock(&c->mu);
    if (status == 200 && !strcmp(what, "block")) gd_chat_files_recheck(c);
    if (status == 200) gd_services_changed(c->services);
    return status;
}

/* What the list of transfers asks for: its id is "chat:" or "sent:" and the message, `ref` the contact. */
int gd_chat_transfer(void *user, const char *what, const gd_transfer_t *t, char *err, size_t cap) {
    gd_chat_t *c = user;
    const char *message = strlen(t->id) > 5 ? t->id + 5 : "", *contact = t->ref ? t->ref : "";
    const bool pause = !strcmp(what, "pause");
    if (!gd_chat_id_ok(message)) return fail(404, "That transfer is not in the list.", err, cap);
    int status;
    pthread_mutex_lock(&c->mu);
    if (t->out) {
        status = pause || !strcmp(what, "resume") ? gd_chat_send_pause(c, message, pause, err, cap)
                                                  : fail(409, "The other device ends this download.", err, cap);
    } else if (pause || !strcmp(what, "resume")) {
        status = gd_chat_fetch_pause(c, message, pause, err, cap);
    } else {
        status = gd_chat_fetch_ask(c, contact, message, !strcmp(what, "again"), err, cap);
    }
    pthread_mutex_unlock(&c->mu);
    return status;
}
