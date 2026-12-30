/* The chat as others see it: the hub page's state, a picture of a message, and what a live talk
 * needs to know of a contact. What can be done is in gd_chat_actions.c. */

#include "gd_chat_internal.h"

#include "gd_voice.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The devices of this contact that are in reach. */
static size_t in_reach(gd_chat_t *c, const gd_contact_t *k, const tr_nearby_device_t *devices, size_t count,
                       char (*ids)[GD_CHAT_ID_LEN + 1]) {
    size_t n = 0;
    char id[GD_CHAT_ID_LEN + 1];
    for (size_t d = 0; d < count; ++d) {
        const char *device = devices[d].id;
        if (gd_chat_own(c, device) ||
            (strcmp(k->id, device) != 0 && (!k->card || !tr_card_names(k->card, device)) &&
             (!gd_chat_contact_of(c, device, id) || strcmp(id, k->id) != 0))) {
            continue;
        }
        memcpy(ids[n++], device, GD_CHAT_ID_LEN + 1);
    }
    return n;
}

/* The contact's id and every device that is known to be it, in reach or not: none of them is
 * somebody new to write to. */
static void ids_json(const gd_chat_t *c, const gd_contact_t *k, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "ids");
    tr_jb_str(jb, k->id);
    for (size_t i = 0; k->card && i < k->card->count; ++i) tr_jb_str(jb, k->card->devices[i]);
    for (size_t i = 0; i < c->contacts->count; ++i) {
        if (!strcmp(c->contacts->list[i]->to, k->id)) tr_jb_str(jb, c->contacts->list[i]->id);
    }
    tr_jb_arr_end(jb);
}

static bool version_2(const gd_chat_t *c, const gd_contact_t *k, const thread_t *t) {
    bool v2 = k->card != NULL;
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        v2 = v2 || (c->links[i].ch && c->links[i].v2 && strcmp(c->links[i].contact, k->id) == 0);
    }
    return v2 && !t->old;
}

static void threads_json(gd_chat_t *c, tr_jb_t *jb) {
    static const char *const talks[] = {"ask", "on", "off"};
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    char ids[TR_NEARBY_DEVICES_MAX][GD_CHAT_ID_LEN + 1];
    tr_jb_kv_arr_begin(jb, "threads");
    for (size_t i = 0; i < c->count; ++i) {
        const thread_t *t = c->threads[i];
        const gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
        if (!k || k->to[0] || (!t->log.count && !k->blocked) || (!k->card && gd_chat_own(c, k->id))) continue;
        size_t unread = 0, last = 0;
        for (size_t m = 0; m < t->log.count; ++m) {
            if (t->log.msg[m].kind == GD_KIND_REACT) continue;
            unread += t->log.msg[m].state == GD_CHAT_NEW;
            last = m + 1;
        }
        size_t near = in_reach(c, k, devices, count, ids);
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", k->id);
        tr_jb_kv_str(jb, "name", k->name);
        gd_services_face_kv(c->services, jb, k->id);
        tr_jb_kv_uint(jb, "unread", unread);
        tr_jb_kv_bool(jb, "blocked", k->blocked);
        tr_jb_kv_str(jb, "talk", talks[k->talk]);
        tr_jb_kv_bool(jb, "online", near > 0);
        tr_jb_kv_arr_begin(jb, "devices");
        for (size_t d = 0; d < near; ++d) tr_jb_str(jb, ids[d]);
        tr_jb_arr_end(jb);
        ids_json(c, k, jb);
        tr_jb_kv_bool(jb, "v2", version_2(c, k, t));
        tr_jb_key(jb, "last");
        if (last) gd_chat_msg_json(jb, &t->log.msg[last - 1], NOTICE_POINTS, NULL);
        else tr_jb_null(jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

/* The bytes are on this device: small media in the folder, a large file that it holds or saved. */
static void message_json(gd_chat_t *c, tr_jb_t *jb, const thread_t *t, const gd_chat_msg_t *m, const tr_jv_t *saved) {
    gd_chat_view_t view = {.mine = "", .theirs = ""};
    for (size_t i = 0; i < t->log.count; ++i) { /* in order: the last one counts */
        const gd_chat_msg_t *r = &t->log.msg[i];
        if (r->kind != GD_KIND_REACT || r->gone || strcmp(r->reply, m->id) != 0) continue;
        if (r->out) view.mine = r->text;
        else view.theirs = r->text;
    }
    if (m->file) {
        struct stat st;
        const char *path = tr_jv_str(tr_jv_get(saved, m->id), "");
        view.saved = path[0] && stat(path, &st) == 0;
        view.here = m->file->sha[0] ? gd_chat_media_here(c, m->file->sha)
                                    : view.saved || strcmp(m->file->holder, tr_nearby_id(c->n)) == 0;
    }
    gd_chat_msg_json(jb, m, GD_CHAT_TEXT_MAX, &view);
}

static void open_json(gd_chat_t *c, tr_jb_t *jb) {
    char id[GD_CHAT_ID_LEN + 1];
    const thread_t *t = c->open[0] && gd_chat_resolve(c, c->open, id) ? gd_chat_find(c, id) : NULL;
    size_t from = t ? t->log.count : 0, listed = 0, limit = c->limit ? c->limit : OPEN_MESSAGES;
    while (from > 0 && listed < limit) listed += t->log.msg[--from].kind != GD_KIND_REACT;
    bool more = false;
    for (size_t i = 0; i < from; ++i) more = more || t->log.msg[i].kind != GD_KIND_REACT;
    tr_jv_t *saved = t ? gd_chat_saved_read(c) : NULL;
    tr_jb_kv_obj_begin(jb, "open");
    tr_jb_kv_str(jb, "id", c->open);
    tr_jb_kv_bool(jb, "more", more);
    tr_jb_kv_arr_begin(jb, "messages");
    for (size_t i = from; t && i < t->log.count; ++i) {
        if (t->log.msg[i].kind != GD_KIND_REACT) message_json(c, jb, t, &t->log.msg[i], saved);
    }
    tr_jb_arr_end(jb);
    tr_jb_obj_end(jb);
    tr_json_free(saved);
}

static void fetches_json(const gd_chat_t *c, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "fetches");
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        const gd_chat_fetch_t *f = &c->files.fetch[i];
        if (!f->name) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "message", f->message);
        tr_jb_kv_uint(jb, "done", f->done);
        tr_jb_kv_uint(jb, "total", f->size);
        tr_jb_kv_str(jb, "state", gd_chat_fetch_state(f));
        tr_jb_kv_str(jb, "why", f->failed ? f->failed : "");
        tr_jb_kv_uint(jb, "speed", !f->failed && f->channel[0] ? (uint64_t)f->speed : 0);
        tr_jb_kv_str(jb, "by", f->by);
        tr_jb_kv_bool(jb, "again", f->again);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

void gd_chat_state(void *self, tr_jb_t *jb) {
    gd_chat_t *c = self;
    pthread_mutex_lock(&c->mu);
    c->looked_ms = gd_chat_clock_ms(CLOCK_MONOTONIC);
    threads_json(c, jb);
    open_json(c, jb);
    gd_chat_voice_json(c->voice, jb);
    fetches_json(c, jb);
    gd_chat_sends_json(c, jb);
    tr_jb_kv_bool(jb, "voice", gd_voice_available());
    pthread_mutex_unlock(&c->mu);
}

bool gd_chat_media_read(gd_chat_t *c, const char *contact, const char *message, gd_chat_media_fn fn, void *user) {
    if (!gd_chat_id_ok(contact) || !gd_chat_id_ok(message)) return false;
    char id[GD_CHAT_ID_LEN + 1], mime[101] = "";
    uint8_t *data = NULL;
    size_t size = 0, got = 0;
    pthread_mutex_lock(&c->mu);
    const thread_t *t = gd_chat_resolve(c, contact, id) ? gd_chat_find(c, id) : NULL;
    for (size_t i = 0; t && i < t->log.count; ++i) {
        const gd_chat_msg_t *m = &t->log.msg[i];
        if (strcmp(m->id, message) != 0 || m->gone || !m->file || !m->file->sha[0]) continue;
        int fd = gd_media_open(c->files.media, m->file->sha);
        size = (size_t)m->file->size;
        data = fd >= 0 ? malloc(size) : NULL;
        ssize_t n;
        while (data && got < size && ((n = read(fd, data + got, size - got)) > 0 || (n < 0 && errno == EINTR))) {
            if (n > 0) got += (size_t)n;
        }
        if (fd >= 0) close(fd);
        memcpy(mime, m->file->mime, sizeof(mime));
        break;
    }
    pthread_mutex_unlock(&c->mu); /* not held while it is sent */
    bool ok = data && got == size && fn(user, mime, data, size);
    free(data);
    return ok;
}

/* ---- for the live talk (gd_walkie) ---- */

gd_talk_t gd_chat_talk_of(gd_chat_t *c, const char *device_id, char contact[GD_CHAT_ID_LEN + 1]) {
    pthread_mutex_lock(&c->mu);
    if (!gd_chat_contact_of(c, device_id, contact)) contact[0] = '\0';
    const gd_contact_t *k = contact[0] ? gd_contacts_find(c->contacts, contact) : NULL;
    gd_talk_t talk = !k ? GD_TALK_ASK : k->blocked ? GD_TALK_OFF : k->talk;
    pthread_mutex_unlock(&c->mu);
    return talk;
}

static gd_talk_t talk_of(void *user, const char *device_id, char contact[GD_CHAT_ID_LEN + 1]) {
    return gd_chat_talk_of(user, device_id, contact);
}

static bool knows(void *user, const char *device_id) {
    gd_chat_t *c = user;
    char id[GD_CHAT_ID_LEN + 1];
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k = gd_chat_contact_of(c, device_id, id) ? gd_contacts_find(c->contacts, id) : NULL;
    bool yes = k && !k->blocked && k->card && tr_card_names(k->card, device_id) &&
               (k->accepted || gd_chat_friends_person(c, k->card));
    pthread_mutex_unlock(&c->mu);
    return yes;
}

static int devices_of(void *user, const char *contact, char (*ids)[GD_CHAT_ID_LEN + 1]) {
    gd_chat_t *c = user;
    char id[GD_CHAT_ID_LEN + 1];
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k = gd_chat_resolve(c, contact, id) ? gd_contacts_find(c->contacts, id) : NULL;
    int n = !k ? -1 : k->blocked ? -2 : (int)in_reach(c, k, devices, count, ids);
    pthread_mutex_unlock(&c->mu);
    return n;
}

/* No lock of the chat: the walkie-talkie calls this with its own held. */
static void busy(void *user, bool recording, bool talking) {
    gd_chat_voice_walkie(((gd_chat_t *)user)->voice, recording, talking);
}

/* ---- for calls (gd_call) ---- */

static void name_of(void *user, const char *contact, char out[64]) {
    gd_chat_t *c = user;
    char id[GD_CHAT_ID_LEN + 1];
    out[0] = '\0';
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k = gd_chat_resolve(c, contact, id) ? gd_contacts_find(c->contacts, id) : NULL;
    if (k) snprintf(out, 64, "%s", k->name);
    pthread_mutex_unlock(&c->mu);
}

/* "Call · 3 min", "Missed call", "Declined call" or "No answer": what an app shows that does not
 * know the kind `call`. Never sent to the other side; the id is the same on every own device that
 * tells of this call. */
static void call_line(void *user, const char *contact, const char *call, bool out, int64_t ms, const char *why) {
    gd_chat_t *c = user;
    char id[GD_CHAT_ID_LEN + 1], text[48];
    if (ms > 0) snprintf(text, sizeof(text), "Call · %lld min", (long long)((ms + 59999) / 60000));
    else snprintf(text, sizeof(text), "%s", out ? "No answer" : strcmp(why, "declined") ? "Missed call" : "Declined call");
    gd_chat_msg_t m = {.out = out, .kind = GD_KIND_CALL, .told = true, .ms = ms, .text = text,
                       .at = gd_chat_clock_ms(CLOCK_REALTIME)};
    m.sort = m.at;
    snprintf(m.id, sizeof(m.id), "%.16s%.16s", call, call);
    snprintf(m.why, sizeof(m.why), "%s", why);
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k = gd_chat_resolve(c, contact, id) ? gd_chat_reach(c, contact, id) : NULL;
    thread_t *t = k && !k->blocked ? gd_chat_thread_of(c, k->id) : NULL;
    if (t && !gd_chat_message_of(t, m.id)) {
        bool missed = !out && ms == 0 && strcmp(why, "declined") != 0 && !gd_chat_viewed(c, k->id);
        m.state = out ? GD_CHAT_DELIVERED : missed ? GD_CHAT_NEW : GD_CHAT_READ;
        (void)gd_chat_log_add(c->dir, &t->log, &m);
        (void)gd_chat_save(c);
    }
    pthread_mutex_unlock(&c->mu);
}

gd_walkie_people_t gd_chat_people(gd_chat_t *c) {
    return (gd_walkie_people_t){.talk_of = talk_of, .knows = knows, .devices_of = devices_of, .busy = busy,
                                .name_of = name_of, .call_line = call_line, .user = c};
}
