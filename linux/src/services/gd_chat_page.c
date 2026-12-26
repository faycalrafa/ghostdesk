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
    for (size_t i = 0; on && i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->links[i].ch && strcmp(c->links[i].contact, id) == 0) tr_nearby_channel_close(c->links[i].ch, "ended");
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
}

int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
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
