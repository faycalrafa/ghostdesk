/* Receiving half of gd_chat_mail: opening sealed jobs from nodes, masters or Nostr relays, and
 * validating signed `done` replies. */

#define TR_NEARBY_INTERNAL
#include "gd_chat_mail_internal.h"

#include "nearby/tr_nearby.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Blocked under any id that the card shows. */
static bool blocked(const gd_chat_t *c, const tr_card_t *card) {
    char ids[1 + TR_PERSON_WAS_MAX + TR_PERSON_DEVICES_MAX][GD_CHAT_ID_LEN + 1];
    size_t count = 0;
    memcpy(ids[count++], card->id, sizeof(ids[0]));
    for (size_t i = 0; i < card->was_count; ++i) count += tr_card_id(card->was[i].key, ids[count]);
    for (size_t i = 0; i < card->count; ++i) memcpy(ids[count++], card->devices[i], sizeof(ids[0]));
    for (size_t i = 0; i < count; ++i) {
        char to[GD_CHAT_ID_LEN + 1];
        gd_chat_follow(c, ids[i], to);
        const gd_contact_t *k = gd_contacts_find(c->contacts, to);
        if (k && k->blocked) return true;
    }
    return false;
}

/* The bytes of a small file, written before the message is stored. */
static bool take_media(gd_chat_t *c, const gd_chat_file_t *f, const uint8_t *data, size_t len) {
    if (!f || f->size > GD_CHAT_SMALL) return true;
    if (len != f->size) return false;
    if (gd_chat_media_here(c, f->sha)) return true;
    gd_media_t *media = gd_media_begin(c->files.media, f->sha, f->size);
    if (!media) return false;
    (void)gd_media_write(media, data, len); /* finish() tells */
    return gd_media_finish(media);
}

/* The contact of the writer, with what its card teaches; NULL when there is no room. */
static gd_contact_t *writer_of(gd_chat_t *c, const tr_card_t *card) {
    gd_contact_t *k = gd_chat_contact(c, card->id);
    if (!k) return NULL;
    if (!k->card || tr_card_replaces(card, k->card)) (void)gd_chat_keep_card(c, k, card);
    for (size_t i = 0; i < card->was_count; ++i) { /* signed by the key it was */
        char old[GD_CHAT_ID_LEN + 1];
        const gd_contact_t *o = tr_card_id(card->was[i].key, old) ? gd_contacts_find(c->contacts, old) : NULL;
        if (o && !o->to[0] && strcmp(old, card->id) != 0) gd_chat_join(c, old, card->id);
    }
    k = gd_contacts_find(c->contacts, card->id);
    if (k && strcmp(card->name, TR_CARD_NO_NAME) != 0 && strcmp(k->name, card->name) != 0) {
        tr_card_clean_name(card->name, k->name);
        gd_contacts_changed(c->contacts, k);
    }
    return k;
}

/* True: it is taken, and `done` is given. False: it does not open, or could not be stored. */
static bool take(gd_chat_t *c, const gd_mail_t *mail, char name[64], char **notice) {
    tr_card_t mine;
    char now[GD_CHAT_ID_LEN + 1];
    if (!gd_chat_my_card(c, &mine) || strcmp(mine.id, mail->card.id) == 0) return false;
    if (blocked(c, &mail->card)) return true;
    gd_chat_follow(c, mail->card.id, now);
    /* A key that was given up: what it sealed waits for its writer to come with the new one. */
    if (strcmp(now, mail->card.id) != 0) return false;
    const gd_contact_t *before = gd_contacts_find(c->contacts, mail->card.id);
    bool known = (before && before->accepted) || gd_chat_friends_person(c, &mail->card);
    /* A stranger is heard only where a stranger could ask. */
    if (!known && tr_nearby_trust_who(c->trust) != TR_NEARBY_WHO_EVERYONE) return true;
    const char *id = tr_jv_str(tr_jv_get(mail->msg, "id"), "");
    if (!gd_chat_id_ok(id) || !tr_jv_is_int(tr_jv_get(mail->msg, "at"))) return false;
    gd_chat_msg_t m;
    int read = gd_chat_msg_take(mail->msg, true, &m);
    if (read <= 0) return read == 0;
    gd_contact_t *k = writer_of(c, &mail->card);
    bool ok = k && take_media(c, m.file, mail->media, mail->media_len) && gd_chat_save(c) &&
              gd_chat_keep(c, mail->card.id, &m, name, notice);
    gd_chat_msg_free(&m);
    if (ok) {
        gd_chat_media_limit(c);
        const thread_t *t = gd_chat_find(c, mail->card.id);
        if (t) gd_chat_deliver(c, t); /* read as it arrived: they learn it */
    }
    return ok;
}

/* `writers` (at most `cap`) gets the devices on the writer's card, when asked for. */
static bool receive(gd_chat_t *c, const char *job, const uint8_t *data, size_t len,
                    char (*writers)[TR_NEARBY_ID_LEN + 1], size_t cap, size_t *count) {
    gd_mail_t mail;
    if (!gd_mail_open(tr_nearby_person_of(c->n), data, len, job, &mail)) return false;
    char name[64] = "", *notice = NULL;
    pthread_mutex_lock(&c->mu);
    bool ok = take(c, &mail, name, &notice);
    pthread_mutex_unlock(&c->mu);
    for (size_t i = 0; writers && i < mail.card.count && *count < cap; ++i) {
        memcpy(writers[(*count)++], mail.card.devices[i], sizeof(writers[0]));
    }
    gd_mail_close(&mail);
    if (ok) gd_services_changed(c->services);
    if (notice) tr_nearby_notify_text(c->notify, name[0] ? name : "Lightsout", notice);
    free(notice);
    return ok;
}

bool gd_chat_mail_on_receive(void *user, const char *from, const char *job, const uint8_t *data, size_t len) {
    (void)from; /* the node that carried it says nothing about who wrote it */
    size_t count = 0;
    return receive(((mail_t *)user)->chat, job, data, len, NULL, 0, &count);
}

/* A job that came through a relay or master: taken as one of a node, with a signed `done` to send back. */
bool gd_chat_mail_on_net_mail(void *user, const char *job, const uint8_t *data, size_t len,
                              char (*writers)[TR_NEARBY_ID_LEN + 1], size_t *count, tr_jb_t *done) {
    gd_chat_t *c = ((mail_t *)user)->chat;
    gd_node_done_t d;
    if (!receive(c, job, data, len, writers, GD_NET_WRITERS_MAX, count) ||
        !gd_node_done_make(&c->n->identity, job, gd_chat_clock_ms(CLOCK_REALTIME) / 1000, &d)) {
        return false;
    }
    tr_jb_obj_begin(done);
    tr_jb_kv_str(done, "job", d.job);
    tr_jb_kv_str(done, "by", d.by);
    tr_jb_kv_str(done, "key", d.key);
    tr_jb_kv_int(done, "at", d.at);
    tr_jb_kv_str(done, "sig", d.sig);
    tr_jb_obj_end(done);
    return true;
}

/* A `done` that came back: it counts when a device on the receiver's card signed it. */
void gd_chat_mail_on_net_done(void *user, const tr_jv_t *v) {
    gd_chat_t *c = ((mail_t *)user)->chat;
    gd_node_done_t d = {.at = tr_jv_i64(tr_jv_get(v, "at"), 0)};
    const char *job = tr_jv_str(tr_jv_get(v, "job"), ""), *by = tr_jv_str(tr_jv_get(v, "by"), "");
    const char *key = tr_jv_str(tr_jv_get(v, "key"), ""), *sig = tr_jv_str(tr_jv_get(v, "sig"), "");
    if (strlen(job) >= sizeof(d.job) || strlen(by) >= sizeof(d.by) || strlen(key) >= sizeof(d.key) ||
        strlen(sig) >= sizeof(d.sig)) {
        return;
    }
    snprintf(d.job, sizeof(d.job), "%s", job);
    snprintf(d.by, sizeof(d.by), "%s", by);
    snprintf(d.key, sizeof(d.key), "%s", key);
    snprintf(d.sig, sizeof(d.sig), "%s", sig);
    if (!gd_node_done_check(&d)) return;
    thread_t *t = NULL;
    size_t i = 0;
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k =
        gd_chat_mail_message_of(c, d.job, &t, &i) ? gd_contacts_find(c->contacts, t->log.device) : NULL;
    bool theirs = k && k->card && tr_card_names(k->card, d.by);
    pthread_mutex_unlock(&c->mu);
    if (theirs) gd_chat_mail_changed(c, d.job, true);
}
