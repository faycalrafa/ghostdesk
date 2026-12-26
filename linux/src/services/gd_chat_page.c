#include "gd_chat_internal.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The chat as the hub page sees it: the threads, the open one, and what can be done. */

void gd_chat_state(void *self, tr_jb_t *jb) {
    gd_chat_t *c = self;
    pthread_mutex_lock(&c->mu);
    c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
    tr_jb_kv_arr_begin(jb, "threads");
    for (size_t i = 0; i < c->count; ++i) {
        const thread_t *t = c->threads[i];
        bool blocked = gd_chat_has(&c->blocked, t->log.device);
        if (!t->log.count && !blocked) continue;
        size_t unread = 0;
        for (size_t k = 0; k < t->log.count; ++k) unread += t->log.msg[k].state == GD_CHAT_NEW;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", t->log.device);
        tr_jb_kv_str(jb, "name", t->name);
        tr_jb_kv_uint(jb, "unread", unread);
        tr_jb_kv_bool(jb, "blocked", blocked);
        tr_jb_key(jb, "last");
        if (t->log.count) gd_chat_msg_json(jb, &t->log.msg[t->log.count - 1], NOTICE_POINTS);
        else tr_jb_null(jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    const thread_t *t = gd_chat_find(c, c->open);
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

static void mark_read(gd_chat_t *c, thread_t *t) {
    bool any = false;
    for (size_t i = 0; t && i < t->log.count; ++i) {
        if (t->log.msg[i].state != GD_CHAT_NEW) continue;
        t->log.msg[i].state = GD_CHAT_READ;
        any = true;
    }
    if (any) (void)gd_chat_log_save(c->dir, &t->log);
}

static int send_text(gd_chat_t *c, const char *id, const tr_jv_t *text, char *err, size_t cap) {
    char *clean = tr_jv_is_str(text) ? malloc(text->u.str.len + 1) : NULL;
    if (!clean || !gd_chat_text_clean(text->u.str.s, text->u.str.len, clean)) {
        free(clean);
        return fail(400, "A message is 1 to 4000 characters.", err, cap);
    }
    int status = 200;
    char name[64], msg[GD_CHAT_ID_LEN + 1];
    unsigned char raw[GD_CHAT_ID_LEN / 2];
    bool listed, there = gd_chat_known(c, id, name, &listed);
    thread_t *t = there || gd_chat_find(c, id) ? gd_chat_thread_of(c, id) : NULL;
    if (gd_chat_has(&c->blocked, id)) {
        status = fail(409, "You blocked this device.", err, cap);
    } else if (!there && !t) {
        status = fail(404, "That device is not known.", err, cap);
    } else if (!t || RAND_bytes(raw, sizeof(raw)) != 1) {
        status = fail(503, "This message could not be saved.", err, cap);
    } else {
        for (size_t i = 0; i < sizeof(raw); ++i) snprintf(msg + 2 * i, 3, "%02x", raw[i]);
        if (name[0] && strcmp(t->name, name) != 0) {
            memcpy(t->name, name, sizeof(t->name));
            (void)gd_chat_save(c);
        }
        t->listed = listed;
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

static int set_blocked(gd_chat_t *c, const char *id, bool on, char *err, size_t cap) {
    ids_t blocked = c->blocked, accepted = c->accepted;
    if (!on) {
        gd_chat_forget(&c->blocked, id);
    } else if (!gd_chat_has(&c->blocked, id)) {
        if (c->blocked.count == PEERS_MAX) return fail(409, "Too many devices are blocked.", err, cap);
        memcpy(c->blocked.id[c->blocked.count++], id, GD_CHAT_ID_LEN + 1);
        gd_chat_forget(&c->accepted, id);
        char name[64];
        bool listed;
        thread_t *t = gd_chat_thread_of(c, id); /* so that it can be unblocked from the list */
        if (t && gd_chat_known(c, id, name, &listed) && name[0]) memcpy(t->name, name, sizeof(t->name));
    }
    if (!gd_chat_save(c)) {
        c->blocked = blocked;
        c->accepted = accepted;
        return fail(503, "This setting could not be saved.", err, cap);
    }
    for (size_t i = 0; on && i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->channels[i] && strcmp(tr_nearby_channel_device(c->channels[i]), id) == 0) {
            tr_nearby_channel_close(c->channels[i], "ended");
        }
    }
    return 200;
}

void gd_chat_block(gd_chat_t *c, const char *id, const char *name) {
    char err[64];
    pthread_mutex_lock(&c->mu);
    thread_t *t = gd_chat_thread_of(c, id);
    if (t && !t->name[0]) snprintf(t->name, sizeof(t->name), "%s", name);
    if (set_blocked(c, id, true, err, sizeof(err)) != 200) fprintf(stderr, "Chat: %s\n", err);
    pthread_mutex_unlock(&c->mu);
}

int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_chat_t *c = self;
    (void)out;
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *id = tr_jv_str(v, "");
    bool none = strcmp(what, "open") == 0 && tr_jv_is_str(v) && v->u.str.len == 0; /* the page left the thread */
    if (!none && (!gd_chat_id_ok(id) || v->u.str.len != GD_CHAT_ID_LEN)) return fail(400, "Invalid request.", err, cap);
    int status = 200;
    pthread_mutex_lock(&c->mu);
    thread_t *t = gd_chat_find(c, id);
    if (strcmp(what, "open") == 0) {
        snprintf(c->open, sizeof(c->open), "%s", id);
        c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
        mark_read(c, t);
    } else if (strcmp(what, "read") == 0) {
        mark_read(c, t);
    } else if (strcmp(what, "send") == 0) {
        status = send_text(c, id, tr_jv_get(body, "text"), err, cap);
    } else if (strcmp(what, "clear") == 0) {
        if (t && !gd_chat_log_delete(c->dir, &t->log)) status = fail(503, "The history could not be removed.", err, cap);
    } else if (strcmp(what, "block") == 0 || strcmp(what, "unblock") == 0) {
        status = set_blocked(c, id, what[0] == 'b', err, cap);
    } else {
        status = fail(404, "Endpoint not implemented", err, cap);
    }
    pthread_mutex_unlock(&c->mu);
    if (status == 200) gd_services_changed(c->services);
    return status;
}
