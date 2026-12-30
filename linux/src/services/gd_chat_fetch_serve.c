/* The holder's side of large files: who may fetch one, the owner's pause, and what the page sees of it. */

#include "gd_chat_internal.h"
#include "gd_transfer_log.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#pragma weak gd_transfer_log_put
#pragma weak gd_services_transfers

#define SPEED_MS 500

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
    return gd_chat_offer_paused(c, m->id) ? "paused" : NULL;
}

/* ---- what the page sees ---- */

static void log_send(gd_chat_t *c, const gd_chat_send_t *s, const char *state) {
    char id[48];
    snprintf(id, sizeof(id), "sent:%s", s->message);
    gd_transfer_log_t *log = gd_transfer_log_put && gd_services_transfers ? gd_services_transfers(c->services) : NULL;
    const gd_transfer_t e = {.id = id, .kind = "chat", .out = true, .peer = s->device, .name = s->name, .count = 1,
                             .size = s->size, .done = s->done, .speed = s->speed, .state = state, .by = s->by,
                             .ref = s->contact};
    if (log) gd_transfer_log_put(log, &e);
}

static const char *state_of(const gd_chat_send_t *s) { return s->running ? "running" : s->by[0] ? "paused" : "waiting"; }

static gd_chat_send_t *send_of(gd_chat_t *c, const char *message) {
    for (size_t i = 0; i < GD_CHAT_SENDS; ++i) {
        if (strcmp(c->files.sends[i].message, message) == 0) return &c->files.sends[i];
    }
    return NULL;
}

static void begin(gd_chat_t *c, const gd_chat_msg_t *m, const char *contact, const tr_nearby_channel_t *ch, uint64_t from) {
    gd_chat_send_t *s = send_of(c, m->id);
    for (size_t i = 0; !s && i < GD_CHAT_SENDS; ++i) {
        if (!c->files.sends[i].message[0] || !c->files.sends[i].running) s = &c->files.sends[i];
    }
    if (!s) return; /* it is sent all the same */
    *s = (gd_chat_send_t){.size = m->file->size, .done = from, .told = from, .running = true,
                          .told_ms = gd_chat_clock_ms(CLOCK_MONOTONIC)};
    snprintf(s->message, sizeof(s->message), "%s", m->id);
    snprintf(s->contact, sizeof(s->contact), "%s", contact);
    snprintf(s->device, sizeof(s->device), "%s", tr_nearby_channel_device(ch));
    snprintf(s->channel, sizeof(s->channel), "%s", tr_nearby_channel_id(ch));
    snprintf(s->name, sizeof(s->name), "%s", m->file->name);
    log_send(c, s, "running");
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
        return;
    }
    begin(c, m, contact, ch, from);
}

static const gd_chat_job_t *job_of(const gd_chat_t *c, const gd_chat_send_t *s) {
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        const gd_chat_job_t *j = c->files.jobs[i];
        if (j && j->fetch && strcmp(j->id, s->message) == 0) return j;
    }
    return NULL;
}

bool gd_chat_sends_tick(gd_chat_t *c) {
    const int64_t now = gd_chat_clock_ms(CLOCK_MONOTONIC);
    bool changed = false;
    for (size_t i = 0; i < GD_CHAT_SENDS; ++i) {
        gd_chat_send_t *s = &c->files.sends[i];
        const gd_chat_job_t *j = s->message[0] && s->running ? job_of(c, s) : NULL;
        if (!j || !j->paced || now - s->told_ms < SPEED_MS) continue;
        s->done = atomic_load(&j->acked);
        const double cur = (double)(s->done - s->told) * 1000.0 / (double)(now - s->told_ms);
        s->speed = s->speed > 0 ? 0.5 * s->speed + 0.5 * cur : cur;
        s->told = s->done;
        s->told_ms = now;
        log_send(c, s, "running");
        changed = true;
    }
    return changed;
}

void gd_chat_sends_job(gd_chat_t *c, const gd_chat_job_t *j) {
    gd_chat_send_t *s = j->fetch ? send_of(c, j->id) : NULL;
    if (s && strcmp(s->channel, tr_nearby_channel_id(j->ch)) == 0) s->done = j->paced ? atomic_load(&j->acked) : j->size;
}

/* The thread of the bytes may have left before or may still be there. */
void gd_chat_sends_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason) {
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        if (c->files.jobs[i] && c->files.jobs[i]->ch == ch && c->files.jobs[i]->paced) gd_chat_sends_job(c, c->files.jobs[i]);
    }
    for (size_t i = 0; i < GD_CHAT_SENDS; ++i) {
        gd_chat_send_t *s = &c->files.sends[i];
        if (!s->message[0] || !s->running || strcmp(s->channel, tr_nearby_channel_id(ch)) != 0) continue;
        s->running = false;
        s->speed = 0;
        if (!s->by[0] && strcmp(reason, "paused") == 0) snprintf(s->by, sizeof(s->by), "them");
        const bool done = s->done >= s->size;
        log_send(c, s, done ? "done" : state_of(s));
        if (done) *s = (gd_chat_send_t){0};
        return;
    }
}

int gd_chat_send_pause(gd_chat_t *c, const char *message, bool pause, char *err, size_t cap) {
    if (!gd_chat_offer_pause(c, message, pause)) {
        snprintf(err, cap, "This file is not offered any more.");
        return 404;
    }
    gd_chat_send_t *s = send_of(c, message);
    if (!s) return 200;
    snprintf(s->by, sizeof(s->by), "%s", pause ? "me" : "");
    for (size_t i = 0; pause && i < GD_CHAT_JOBS; ++i) {
        gd_chat_job_t *j = c->files.jobs[i];
        if (!j || !j->fetch || strcmp(j->id, message) != 0) continue;
        tr_nearby_channel_close(j->ch, "paused");
        atomic_store(&j->stop, true);
    }
    if (!s->running) log_send(c, s, state_of(s));
    return 200;
}

void gd_chat_sends_json(const gd_chat_t *c, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "sends");
    for (size_t i = 0; i < GD_CHAT_SENDS; ++i) {
        const gd_chat_send_t *s = &c->files.sends[i];
        if (!s->message[0]) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "message", s->message);
        tr_jb_kv_uint(jb, "done", s->done);
        tr_jb_kv_uint(jb, "total", s->size);
        tr_jb_kv_uint(jb, "speed", s->running ? (uint64_t)s->speed : 0);
        tr_jb_kv_str(jb, "state", state_of(s));
        tr_jb_kv_str(jb, "by", s->by);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}
