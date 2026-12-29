/* The chat's messages through nodes (contract R8): when a message that waits is sealed and handed
 * to the nodes, what a job that arrives here does, and what `kept` and `done` change. */

#define TR_NEARBY_INTERNAL
#include "gd_chat_mail_internal.h"

#include "nearby/tr_nearby.h"
#include "nearby/tr_reach.h"
#include "net/gd_dir_jobs.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define AFTER_MS 10000                  /* it waits this long for the person's own devices first */
#define AGAIN_MS (6 * 60 * 60 * 1000)   /* given once more, in case the nodes lost it */
#define RETRY_MS 60000                  /* after no node could be given it */
#define KEEP_S GD_NODE_KEEP_S
#define TICK_MS 1000
#define PER_RUN 4 /* sealed with the chat locked */
#define RELAY_AFTER_MS 30000 /* without a `kept`; at once after AFTER_MS with no node in reach */
#define RELAY_RETRY_MS 30000
#define MASTER_AGAIN_MS 90000 /* past the 10 s job_go + 60 s job_kept window */
#define WANTED_MAX 16

#pragma weak gd_net_on
#pragma weak gd_net_want
#pragma weak gd_net_mail
#pragma weak gd_net_hooks
#pragma weak gd_net_dir
#pragma weak gd_dir_status
#pragma weak gd_dir_give
#pragma weak gd_dir_jobs_hooks

/* A sealed job that goes out once the lock is free. */
typedef struct {
    char job[GD_MAIL_JOB_LEN + 1], to[GD_NODE_TO_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count, len;
    int64_t till_s;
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
    out_t *out = calloc(3 * PER_RUN, sizeof(*out));
    out_t *far = out ? out + PER_RUN : NULL, *to_master = out ? out + 2 * PER_RUN : NULL;
    size_t due = 0, relayed = 0, master_n = 0, wanted = 0;
    char want[WANTED_MAX][TR_NEARBY_ID_LEN + 1];
    if (!out) return;
    gd_net_t *net = m->net;
    bool online = net && gd_net_on && gd_net_on(net);
    gd_dir_t *dir = online && gd_net_dir ? gd_net_dir(net) : NULL;
    bool dir_ready = dir && gd_dir_status && gd_dir_status(dir) == GD_DIR_READY;
    bool no_node = online && !node_in_reach(c->n);
    int64_t now_s = gd_chat_clock_ms(CLOCK_REALTIME) / 1000;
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
            bool expired = w->till_s && now_s >= w->till_s;
            bool due_far = age >= RELAY_AFTER_MS || (no_node && age >= AFTER_MS);
            if (online && !expired && due_far) {
                if (dir_ready && !msg->held && master_n < PER_RUN && now_ms >= w->master_ms) {
                    if (!w->till_s) w->till_s = now_s + KEEP_S;
                    if (seal(c, k, msg, &to_master[master_n])) to_master[master_n++].till_s = w->till_s;
                    else w->master_ms = now_ms + RELAY_RETRY_MS;
                }
                if (relayed < PER_RUN && (!msg->held || w->by_master) && now_ms >= w->relay_ms &&
                    seal(c, k, msg, &far[relayed])) {
                    ++relayed;
                }
            }
            if (due == PER_RUN || msg->held || expired || now_ms - w->since_ms < AFTER_MS ||
                (w->given_ms && now_ms - w->given_ms < AGAIN_MS)) {
                continue;
            }
            if (!w->till_s) w->till_s = now_s + KEEP_S;
            w->given_ms = now_ms; /* also when it cannot be sealed: not every second */
            if (seal(c, k, msg, &out[due])) out[due++].till_s = w->till_s;
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < m->count; ++i) {
        if (m->watched[i].here) m->watched[kept++] = m->watched[i];
    }
    m->count = kept;
    pthread_mutex_unlock(&c->mu);
    for (size_t i = 0; i < due; ++i) {
        if (!gd_node_give(m->node, out[i].job, (const char (*)[TR_NEARBY_ID_LEN + 1])out[i].to, out[i].count,
                          out[i].till_s, out[i].data, out[i].len)) {
            watched_t *w = watched_of(m, out[i].job);
            if (w) w->given_ms = now_ms - AGAIN_MS + RETRY_MS;
        }
        free(out[i].data);
    }
    for (size_t i = 0; i < master_n; ++i) {
        bool sent = gd_dir_give &&
                    gd_dir_give(dir, to_master[i].job, (const char (*)[TR_NEARBY_ID_LEN + 1])to_master[i].to,
                                to_master[i].count, to_master[i].till_s, to_master[i].data, to_master[i].len);
        watched_t *w = watched_of(m, to_master[i].job);
        if (w) w->master_ms = now_ms + (sent ? MASTER_AGAIN_MS : RELAY_RETRY_MS);
        free(to_master[i].data);
    }
    for (size_t i = 0; i < wanted; ++i) (void)gd_net_want(net, want[i]); /* knock: a message waits */
    relay(m, net, far, relayed, now_ms);
    free(out);
}

/* ---- kept and done ---- */

/* The waiting message of this job, with the lock held. */
gd_chat_msg_t *gd_chat_mail_message_of(gd_chat_t *c, const char *job, thread_t **thread, size_t *index) {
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

void gd_chat_mail_changed(gd_chat_t *c, const char *job, bool done) {
    thread_t *t = NULL;
    size_t i = 0;
    pthread_mutex_lock(&c->mu);
    gd_chat_msg_t *m = gd_chat_mail_message_of(c, job, &t, &i);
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
    gd_chat_mail_changed(((mail_t *)user)->chat, job, false);
}

static void on_done(void *user, const char *job, const char *device) {
    gd_chat_t *c = ((mail_t *)user)->chat;
    thread_t *t = NULL;
    size_t i = 0;
    pthread_mutex_lock(&c->mu);
    const gd_contact_t *k =
        gd_chat_mail_message_of(c, job, &t, &i) ? gd_contacts_find(c->contacts, t->log.device) : NULL;
    bool theirs = k && k->card && tr_card_names(k->card, device);
    pthread_mutex_unlock(&c->mu);
    if (theirs) gd_chat_mail_changed(c, job, true);
}

static void on_master_kept(void *user, const char *job) {
    mail_t *m = user;
    pthread_mutex_lock(&m->chat->mu);
    watched_t *w = watched_of(m, job);
    if (w) w->by_master = true;
    pthread_mutex_unlock(&m->chat->mu);
    gd_chat_mail_changed(m->chat, job, false);
}

void gd_chat_mail_net(gd_chat_t *c, gd_net_t *net) {
    mail_t *m = c->mail;
    if (!m || !gd_net_hooks) return;
    gd_net_hooks(net, gd_chat_mail_on_net_mail, gd_chat_mail_on_net_done, m);
    gd_dir_t *dir = gd_net_dir ? gd_net_dir(net) : NULL;
    if (dir && gd_dir_jobs_hooks) {
        gd_dir_jobs_hooks(dir, gd_chat_mail_on_net_mail, on_master_kept, gd_chat_mail_on_net_done, m);
    }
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
    gd_node_hooks(node, gd_chat_mail_on_receive, on_kept, on_done, m);
    if (!tr_nearby_spawn(c->n, tick, m)) fprintf(stderr, "Chat: no thread for the nodes\n");
}
