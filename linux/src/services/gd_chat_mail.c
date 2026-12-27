/* The chat's messages through nodes (contract R8): when a message that waits is sealed and handed
 * to the nodes, what a job that arrives here does, and what `kept` and `done` change. */

#define TR_NEARBY_INTERNAL
#include "gd_chat_internal.h"
#include "gd_mail.h"
#include "gd_node.h"

#include "nearby/tr_nearby.h"
#include "nearby/tr_reach.h"
#include "net/gd_net.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define AFTER_MS 10000                  /* it waits this long for the person's own devices first */
#define AGAIN_MS (6 * 60 * 60 * 1000)   /* given once more, in case the nodes lost it */
#define RETRY_MS 60000                  /* after no node could be given it */
#define KEEP_S (7 * 24 * 3600)
#define TICK_MS 1000
#define WATCHED_MAX 256
#define PER_RUN 4 /* sealed with the chat locked */
#define RELAY_AFTER_MS 30000 /* without a `kept`; at once after AFTER_MS with no node in reach */
#define RELAY_RETRY_MS 30000
#define WANTED_MAX 16

#pragma weak gd_net_on
#pragma weak gd_net_want
#pragma weak gd_net_mail
#pragma weak gd_net_hooks

typedef struct {
    char job[GD_MAIL_JOB_LEN + 1];
    int64_t since_ms, given_ms; /* given_ms 0: not yet */
    int64_t relay_ms;           /* not before this through a relay; INT64_MAX: gone there */
    bool here;
} watched_t;

typedef struct {
    gd_chat_t *chat;
    gd_node_t *node;
    _Atomic(gd_net_t *) net;
    watched_t watched[WATCHED_MAX];
    size_t count;
} mail_t;

/* A sealed job that goes out once the lock is free. */
typedef struct {
    char job[GD_MAIL_JOB_LEN + 1], to[GD_NODE_TO_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count, len;
    uint8_t *data;
} out_t;

/* ---- what goes out ---- */

static watched_t *watched_of(mail_t *m, const char *job) {
    for (size_t i = 0; i < m->count; ++i) {
        if (strcmp(m->watched[i].job, job) == 0) return &m->watched[i];
    }
    return NULL;
}

static uint8_t *media_of(const gd_chat_t *c, const gd_chat_file_t *f, size_t *len) {
    int fd = gd_media_open(c->files.media, f->sha);
    uint8_t *data = fd >= 0 && f->size <= GD_CHAT_SMALL ? malloc((size_t)f->size) : NULL;
    size_t got = 0;
    for (ssize_t n = 1; data && got < f->size && n > 0; got += n > 0 ? (size_t)n : 0) {
        n = read(fd, data + got, (size_t)f->size - got);
    }
    if (fd >= 0) close(fd);
    if (data && got != f->size) {
        free(data);
        data = NULL;
    }
    *len = data ? got : 0;
    return data;
}

/* The message as a channel carries it, sealed for the person of the contact. */
static bool seal(gd_chat_t *c, const gd_contact_t *k, const gd_chat_msg_t *msg, out_t *out) {
    for (size_t i = 0; i < k->card->count && out->count < GD_NODE_TO_MAX; ++i) {
        if (!gd_chat_own(c, k->card->devices[i])) {
            memcpy(out->to[out->count++], k->card->devices[i], sizeof(out->to[0]));
        }
    }
    if (!out->count) return false;
    uint8_t *media = NULL;
    size_t media_len = 0;
    /* A large file goes as its offer only. */
    if (msg->file && msg->file->sha[0] && !(media = media_of(c, msg->file, &media_len))) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    gd_chat_msg_wire(&jb, msg, true);
    char *json = tr_jb_take(&jb, NULL);
    if (json) {
        out->data = gd_mail_seal(tr_nearby_person_of(c->n), k->card, msg->id, json, media, media_len, out->job,
                                 &out->len);
    }
    free(json);
    free(media);
    if (out->data && out->len <= GD_NODE_DATA_MAX) return true;
    free(out->data);
    out->data = NULL;
    return false;
}

/* Who may be written to through nodes: a person with a card who is here and not blocked. */
static bool reachable(gd_chat_t *c, const gd_contact_t *k) {
    return k && !k->blocked && !k->to[0] && k->card && !gd_chat_own(c, k->id);
}

static bool node_in_reach(tr_nearby_t *n) {
    tr_reach_peer_t peers[16];
    size_t count = tr_reach_peers(n, peers, 16);
    for (size_t i = 0; i < count; ++i) {
        if (peers[i].node) return true;
    }
    return false;
}

/* R8 step 3: the sealed jobs that no node kept go through the relays, once each. */
static void relay(mail_t *m, gd_net_t *net, out_t *out, size_t count, int64_t now_ms) {
    for (size_t i = 0; i < count; ++i) {
        watched_t *w = watched_of(m, out[i].job);
        bool gone = out[i].len > GD_NET_MAIL_MAX ||
                    gd_net_mail(net, out[i].job, (const char (*)[TR_NEARBY_ID_LEN + 1])out[i].to, out[i].count,
                                out[i].data, out[i].len);
        if (w) w->relay_ms = gone ? INT64_MAX : now_ms + RELAY_RETRY_MS;
        free(out[i].data);
    }
}

/* One step of R8 at `now_ms`, on the caller's clock; it takes the lock itself. */
static void run(mail_t *m, int64_t now_ms) {
    gd_chat_t *c = m->chat;
    out_t *out = calloc(2 * PER_RUN, sizeof(*out)), *far = out ? out + PER_RUN : NULL;
    size_t due = 0, relayed = 0, wanted = 0;
    char want[WANTED_MAX][TR_NEARBY_ID_LEN + 1];
    if (!out) return;
    gd_net_t *net = m->net;
    bool online = net && gd_net_on && gd_net_on(net);
    bool no_node = online && !node_in_reach(c->n);
    pthread_mutex_lock(&c->mu);
    tr_card_t mine;
    bool person = gd_chat_my_card(c, &mine);
    for (size_t i = 0; i < m->count; ++i) m->watched[i].here = false;
    for (size_t t = 0; person && t < c->count; ++t) {
        const thread_t *th = c->threads[t];
        const gd_contact_t *k = gd_contacts_find(c->contacts, th->log.device);
        if (!reachable(c, k)) continue;
        for (size_t i = 0; i < th->log.count; ++i) {
            const gd_chat_msg_t *msg = &th->log.msg[i];
            char job[GD_MAIL_JOB_LEN + 1];
            if (!gd_chat_may_go(c, msg, true) || !gd_mail_job_id(mine.id, k->card->id, msg->id, job)) continue;
            watched_t *w = watched_of(m, job);
            if (!w) {
                if (m->count == WATCHED_MAX) continue;
                w = &m->watched[m->count++];
                *w = (watched_t){.since_ms = now_ms};
                memcpy(w->job, job, sizeof(job));
            }
            w->here = true;
            if (online && wanted < WANTED_MAX && (!wanted || strcmp(want[wanted - 1], k->card->id) != 0)) {
                memcpy(want[wanted++], k->card->id, sizeof(want[0]));
            }
            int64_t age = now_ms - w->since_ms;
            if (online && relayed < PER_RUN && !msg->held && now_ms >= w->relay_ms &&
                (age >= RELAY_AFTER_MS || (no_node && age >= AFTER_MS)) && seal(c, k, msg, &far[relayed])) {
                ++relayed;
            }
            if (due == PER_RUN || now_ms - w->since_ms < AFTER_MS || (w->given_ms && now_ms - w->given_ms < AGAIN_MS)) {
                continue;
            }
            w->given_ms = now_ms; /* also when it cannot be sealed: not every second */
            if (seal(c, k, msg, &out[due])) ++due;
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < m->count; ++i) {
        if (m->watched[i].here) m->watched[kept++] = m->watched[i];
    }
    m->count = kept;
    pthread_mutex_unlock(&c->mu);
    int64_t till = gd_chat_clock_ms(CLOCK_REALTIME) / 1000 + KEEP_S;
    for (size_t i = 0; i < due; ++i) {
        if (!gd_node_give(m->node, out[i].job, (const char (*)[TR_NEARBY_ID_LEN + 1])out[i].to, out[i].count, till,
                          out[i].data, out[i].len)) {
            watched_t *w = watched_of(m, out[i].job);
            if (w) w->given_ms = now_ms - AGAIN_MS + RETRY_MS;
        }
        free(out[i].data);
    }
    for (size_t i = 0; i < wanted; ++i) (void)gd_net_want(net, want[i]); /* knock: a message waits */
    relay(m, net, far, relayed, now_ms);
    free(out);
}

/* ---- kept and done ---- */

/* The waiting message of this job, with the lock held. */
static gd_chat_msg_t *message_of(gd_chat_t *c, const char *job, thread_t **thread, size_t *index) {
    tr_card_t mine;
    if (!gd_chat_my_card(c, &mine)) return NULL;
    for (size_t t = 0; t < c->count; ++t) {
        thread_t *th = c->threads[t];
        const gd_contact_t *k = gd_contacts_find(c->contacts, th->log.device);
        if (!reachable(c, k)) continue;
        for (size_t i = 0; i < th->log.count; ++i) {
            gd_chat_msg_t *m = &th->log.msg[i];
            char id[GD_MAIL_JOB_LEN + 1];
            if (!m->out || m->state != GD_CHAT_WAITING || m->gone) continue;
            bool is = gd_mail_job_id(mine.id, k->card->id, m->id, id) && strcmp(id, job) == 0;
            for (size_t w = 0; !is && w < k->card->was_count; ++w) { /* sealed before their key moved */
                char old[GD_CHAT_ID_LEN + 1];
                is = tr_card_id(k->card->was[w].key, old) && gd_mail_job_id(mine.id, old, m->id, id) &&
                     strcmp(id, job) == 0;
            }
            if (!is) continue;
            *thread = th;
            *index = i;
            return m;
        }
    }
    return NULL;
}

static void changed(gd_chat_t *c, const char *job, bool done) {
    thread_t *t = NULL;
    size_t i = 0;
    pthread_mutex_lock(&c->mu);
    gd_chat_msg_t *m = message_of(c, job, &t, &i);
    bool news = m && (done || !m->held);
    if (news && done) {
        m->state = GD_CHAT_DELIVERED;
        (void)gd_chat_log_set(c->dir, &t->log, i);
    } else if (news) {
        m->held = true; /* no new number: it is true of this device alone */
        (void)gd_chat_log_save(c->dir, &t->log);
    }
    pthread_mutex_unlock(&c->mu);
    if (news) gd_services_changed(c->services);
}

static void on_kept(void *user, const char *job, const char *device) {
    (void)device;
    changed(((mail_t *)user)->chat, job, false);
}

static void on_done(void *user, const char *job, const char *device) {
    (void)device;
    changed(((mail_t *)user)->chat, job, true);
}

/* ---- a job that came for us ---- */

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

static bool on_receive(void *user, const char *from, const char *job, const uint8_t *data, size_t len) {
    (void)from; /* the node that carried it says nothing about who wrote it */
    size_t count = 0;
    return receive(((mail_t *)user)->chat, job, data, len, NULL, 0, &count);
}

/* ---- through a relay ---- */

/* A job that came through a relay: taken as one of a node, with a signed `done` to send back. */
static bool on_net_mail(void *user, const char *job, const uint8_t *data, size_t len,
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
static void on_net_done(void *user, const tr_jv_t *v) {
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
    const gd_contact_t *k = message_of(c, d.job, &t, &i) ? gd_contacts_find(c->contacts, t->log.device) : NULL;
    bool theirs = k && k->card && tr_card_names(k->card, d.by);
    pthread_mutex_unlock(&c->mu);
    if (theirs) changed(c, d.job, true);
}

void gd_chat_mail_net(gd_chat_t *c, gd_net_t *net) {
    mail_t *m = c->mail;
    if (!m || !gd_net_hooks) return;
    gd_net_hooks(net, on_net_mail, on_net_done, m);
    m->net = net;
}

/* ---- life ---- */

/* The clock of R8; it ends with the engine, before the node and the chat are freed. `m` is the
 * chat's: the hooks may still hold it until then. */
static void *tick(void *arg) {
    mail_t *m = arg;
    tr_nearby_t *engine = m->chat->n;
    for (;;) {
        struct pollfd p = {.fd = engine->stop_fd, .events = POLLIN};
        (void)poll(&p, 1, TICK_MS);
        if (p.revents) break;
        run(m, gd_chat_clock_ms(CLOCK_MONOTONIC));
    }
    tr_nearby_worker_done(engine);
    return NULL;
}

void gd_chat_mail_start(gd_chat_t *c, gd_node_t *node) {
    mail_t *m = !c->mail && node ? calloc(1, sizeof(*m)) : NULL;
    if (!m) return;
    m->chat = c;
    m->node = node;
    c->mail = m;
    gd_node_hooks(node, on_receive, on_kept, on_done, m);
    if (!tr_nearby_spawn(c->n, tick, m)) fprintf(stderr, "Chat: no thread for the nodes\n");
}
