#include "gd_chat_internal.h"

#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Who is who, and the channels. A conversation belongs to a person: the key of a card that verifies
 * and names the device at the other end. Without one it belongs to that device alone, and nothing
 * else in a message says whose it is. */

#define SERVICE "chat"
#define QUIET_MS 15000      /* a channel nobody writes over closes */

int64_t gd_chat_clock_ms(clockid_t id) {
    struct timespec ts;
    clock_gettime(id, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- contacts ---- */

bool gd_chat_my_card(gd_chat_t *c, tr_card_t *out) {
    tr_person_t *p = tr_nearby_person_of(c->n);
    if (p) tr_person_card(p, out);
    return p != NULL;
}

bool gd_chat_own(gd_chat_t *c, const char *device_id) {
    if (strcmp(device_id, tr_nearby_id(c->n)) == 0 || tr_nearby_trust_find(c->trust, device_id, NULL)) return true;
    tr_card_t mine;
    return gd_chat_my_card(c, &mine) && tr_card_names(&mine, device_id) &&
           !tr_person_dropped(tr_nearby_person_of(c->n), device_id);
}

void gd_chat_follow(const gd_chat_t *c, const char *id, char out[GD_CHAT_ID_LEN + 1]) {
    snprintf(out, GD_CHAT_ID_LEN + 1, "%s", id);
    const gd_contact_t *k;
    for (int i = 0; i <= TR_PERSON_WAS_MAX && (k = gd_contacts_find(c->contacts, out)) && k->to[0]; ++i) {
        memcpy(out, k->to, GD_CHAT_ID_LEN + 1);
    }
}

bool gd_chat_contact_of(gd_chat_t *c, const char *device_id, char out[GD_CHAT_ID_LEN + 1]) {
    out[0] = '\0';
    if (gd_chat_own(c, device_id)) return false;
    gd_chat_follow(c, device_id, out);
    if (gd_contacts_find(c->contacts, device_id)) return true;
    const gd_contact_t *claim = NULL;
    for (size_t i = 0; i < c->contacts->count; ++i) {
        const gd_contact_t *k = c->contacts->list[i];
        if (k->to[0] || !k->card || !tr_card_names(k->card, device_id)) continue;
        if (claim) return true; /* two say it is theirs: it has to show a card itself */
        claim = k;
    }
    if (claim) memcpy(out, claim->id, GD_CHAT_ID_LEN + 1);
    return true;
}

bool gd_chat_resolve(gd_chat_t *c, const char *id, char out[GD_CHAT_ID_LEN + 1]) {
    if (!gd_contacts_find(c->contacts, id)) return gd_chat_contact_of(c, id, out);
    gd_chat_follow(c, id, out);
    return true;
}

gd_contact_t *gd_chat_contact(gd_chat_t *c, const char *id) {
    gd_contact_t *k = gd_contacts_find(c->contacts, id);
    if (!k && (k = gd_contacts_get(c->contacts, id))) gd_contacts_changed(c->contacts, k);
    return k;
}

bool gd_chat_keep_card(gd_chat_t *c, gd_contact_t *k, const tr_card_t *card) {
    if (!k->card && !(k->card = malloc(sizeof(*k->card)))) return false;
    *k->card = *card;
    gd_contacts_changed(c->contacts, k);
    return true;
}

bool gd_chat_save(const gd_chat_t *c) { return gd_contacts_save(c->contacts); }
thread_t *gd_chat_find(const gd_chat_t *c, const char *contact) {
    for (size_t i = 0; i < c->count; ++i) {
        if (strcmp(c->threads[i]->log.device, contact) == 0) return c->threads[i];
    }
    return NULL;
}

thread_t *gd_chat_thread_of(gd_chat_t *c, const char *contact) {
    thread_t *t = gd_chat_find(c, contact);
    if (t) return t;
    thread_t **grown = realloc(c->threads, (c->count + 1) * sizeof(*grown));
    if (grown) c->threads = grown;
    t = grown ? calloc(1, sizeof(*t)) : NULL;
    if (t && !gd_chat_log_load(c->dir, contact, gd_contacts_clock(c->contacts), &t->log)) {
        free(t);
        t = NULL;
    }
    if (t) c->threads[c->count++] = t;
    return t;
}

void gd_chat_forget_thread(gd_chat_t *c, const char *contact) {
    for (size_t i = 0; i < c->count; ++i) {
        if (strcmp(c->threads[i]->log.device, contact) != 0) continue;
        gd_chat_log_free(&c->threads[i]->log);
        free(c->threads[i]);
        c->threads[i] = c->threads[--c->count];
        return;
    }
}

void gd_chat_join(gd_chat_t *c, const char *from, const char *to) {
    gd_chat_forget_thread(c, from);
    gd_chat_forget_thread(c, to);
    if (!gd_contacts_join(c->contacts, from, to)) return;
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (strcmp(c->links[i].contact, from) == 0) snprintf(c->links[i].contact, sizeof(c->links[i].contact), "%s", to);
    }
    (void)gd_chat_thread_of(c, to);
}

static bool is_friend(const gd_chat_t *c, const char *device) {
    return tr_nearby_friends_find(tr_nearby_friends_of(c->n), device, NULL);
}
/* The card a device showed with a request or an answer: only when it verifies and names it. */
static bool read_card(gd_chat_t *c, const tr_jv_t *args, const char *device, tr_card_t *out) {
    return tr_nearby_person_of(c->n) && tr_jv_i64(tr_jv_get(args, "v"), 0) == 2 &&
           tr_card_parse(tr_jv_get(args, "person"), out) && tr_card_names(out, device);
}

/* Whose channel this is, keeping what the card teaches. False when the contact cannot be kept. */
static bool meet(gd_chat_t *c, const char *device, const tr_card_t *card, link_t *l) {
    gd_chat_follow(c, device, l->contact);
    l->v2 = false;
    if (!card) return gd_chat_contact(c, l->contact) != NULL;
    char person[GD_CHAT_ID_LEN + 1];
    gd_chat_follow(c, card->id, person);
    if (strcmp(person, card->id) != 0) {
        /* A key that was given up: it counts only if its successor names the device too. */
        const gd_contact_t *next = gd_contacts_find(c->contacts, person);
        if (!next || !next->card || !tr_card_names(next->card, device)) {
            return gd_chat_contact(c, l->contact) != NULL;
        }
    }
    gd_contact_t *k = gd_chat_contact(c, person);
    if (!k) return gd_chat_contact(c, l->contact) != NULL;
    memcpy(l->contact, person, sizeof(person));
    l->v2 = true;
    bool current = strcmp(person, card->id) == 0;
    if (current && (!k->card || tr_card_replaces(card, k->card))) (void)gd_chat_keep_card(c, k, card);
    for (size_t i = 0; current && i < card->was_count; ++i) { /* signed by the key it was */
        char old[GD_CHAT_ID_LEN + 1];
        const gd_contact_t *o = tr_card_id(card->was[i].key, old) ? gd_contacts_find(c->contacts, old) : NULL;
        if (o && !o->to[0] && strcmp(old, person) != 0) gd_chat_join(c, old, person);
    }
    gd_contact_t *d = gd_contacts_find(c->contacts, device);
    if (d && !d->to[0] && strcmp(device, person) != 0) {
        gd_chat_join(c, device, person);
    } else if (d && d->to[0] && strcmp(d->to, person) != 0 && is_friend(c, device)) {
        memcpy(d->to, person, sizeof(person)); /* the device is another person's now */
        gd_contacts_changed(c->contacts, d);
    } else if (!d && is_friend(c, device) && gd_chat_contact(c, device)) {
        gd_chat_join(c, device, person); /* remembered: this friend device is theirs */
    }
    return true;
}

/* A friend who never had a channel: the friendship's card names them and says version 2. */
void gd_chat_adopt(gd_chat_t *c, const char *device) {
    tr_card_t card;
    char now[GD_CHAT_ID_LEN + 1];
    link_t l;
    bool kept = tr_nearby_friends_card(tr_nearby_friends_of(c->n), TR_NEARBY_FRIENDS, device, &card);
    if (!kept || !tr_card_names(&card, device)) return;
    gd_chat_follow(c, device, now);
    const gd_contact_t *had = gd_contacts_find(c->contacts, now);
    if ((had && had->card) || !meet(c, device, &card, &l) || !l.v2) return;
    gd_contact_t *k = gd_contacts_find(c->contacts, l.contact);
    if (!k) return;
    if (strcmp(card.name, TR_CARD_NO_NAME) != 0) tr_card_clean_name(card.name, k->name);
    (void)(gd_contacts_changed(c->contacts, k), gd_chat_save(c));
}

/* Is a friend device known to be on this person's card? It has to have shown that card itself. */
bool gd_chat_friends_person(const gd_chat_t *c, const tr_card_t *card) {
    for (size_t i = 0; i < card->count; ++i) {
        const gd_contact_t *d = gd_contacts_find(c->contacts, card->devices[i]);
        if (d && d->to[0] && strcmp(d->to, card->id) == 0 && is_friend(c, d->id)) return true;
    }
    return false;
}

/* The welcome hook: a device on the stored card of a friend's person, for `chat` only. */
static bool welcomed(void *user, const char *device_id) {
    gd_chat_t *c = user;
    tr_nearby_friend_t friends[TR_NEARBY_FRIENDS_MAX];
    size_t count = tr_nearby_friends_list(tr_nearby_friends_of(c->n), friends);
    bool yes = false;
    pthread_mutex_lock(&c->mu);
    for (size_t i = 0; !yes && i < count; ++i) {
        const gd_contact_t *d = gd_contacts_find(c->contacts, friends[i].id);
        const gd_contact_t *p = d && d->to[0] ? gd_contacts_find(c->contacts, d->to) : NULL;
        yes = p && !p->blocked && p->card && tr_card_names(p->card, device_id) &&
              tr_card_names(p->card, friends[i].id);
    }
    pthread_mutex_unlock(&c->mu);
    tr_nearby_friends_list_free(friends, count);
    return yes;
}

/* ---- channels ---- */

static bool blocked_id(const gd_chat_t *c, const char *id) {
    char to[GD_CHAT_ID_LEN + 1];
    gd_chat_follow(c, id, to);
    const gd_contact_t *k = gd_contacts_find(c->contacts, to);
    return k && k->blocked;
}

static bool accepted_id(const gd_chat_t *c, const char *id) {
    char to[GD_CHAT_ID_LEN + 1];
    gd_chat_follow(c, id, to);
    const gd_contact_t *k = gd_contacts_find(c->contacts, to);
    return k && k->accepted;
}

/* Blocked, or accepted, under any id that is proven to be the asker's. */
static bool any_id(gd_chat_t *c, const char *device, const tr_card_t *card,
                   bool (*test)(const gd_chat_t *, const char *)) {
    char id[GD_CHAT_ID_LEN + 1];
    bool yes = test(c, device) || (card && test(c, card->id));
    for (size_t i = 0; !yes && card && i < card->was_count; ++i) {
        yes = tr_card_id(card->was[i].key, id) && test(c, id);
    }
    return yes;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_chat_t *c = user;
    pthread_mutex_lock(&c->mu);
    tr_card_t card, mine;
    const tr_card_t *theirs = read_card(c, ask->args, ask->id, &card) ? &card : NULL;
    char claimed[GD_CHAT_ID_LEN + 1];
    bool blocked = any_id(c, ask->id, theirs, blocked_id) ||
                   (!theirs && gd_chat_contact_of(c, ask->id, claimed) && blocked_id(c, claimed));
    bool own = ask->relation == TR_NEARBY_OWN || gd_chat_own(c, ask->id) ||
               (theirs && gd_chat_my_card(c, &mine) && strcmp(mine.id, theirs->id) == 0);
    tr_nearby_verdict_t verdict = TR_NEARBY_TURN_AWAY;
    if (blocked) {
        *reason = "hidden";
    } else if (own) {
        *reason = "invalid";
    } else if (tr_jv_get(ask->args, "fetch")) { /* never a question to the owner */
        if (!(*reason = gd_chat_fetch_refusal(c, ask, theirs))) {
            verdict = TR_NEARBY_LET_IN;
            *answer_args = gd_chat_args(c);
        }
    } else {
        bool in = ask->relation == TR_NEARBY_FRIEND || any_id(c, ask->id, theirs, accepted_id) ||
                  (theirs && gd_chat_friends_person(c, theirs));
        verdict = in ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
        /* Also when the owner is asked: after a yes this is judged again, and the answer kept. */
        *answer_args = gd_chat_args(c);
        if (!in && theirs) {
            size_t i = 0;
            while (i < ASKED_MAX && strcmp(c->asked[i].device, ask->id) != 0) ++i;
            if (i == ASKED_MAX) i = c->asked_next++ % ASKED_MAX;
            snprintf(c->asked[i].device, sizeof(c->asked[i].device), "%s", ask->id);
            c->asked[i].card = card;
        }
    }
    pthread_mutex_unlock(&c->mu);
    return verdict;
}

static void settle(gd_chat_t *c, const char *device) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (strcmp(c->pending[i], device) == 0) c->pending[i][0] = '\0';
    }
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_chat_t *c = user;
    bool incoming = tr_nearby_channel_incoming(ch);
    const char *device = tr_nearby_channel_device(ch);
    pthread_mutex_lock(&c->mu);
    if (!incoming && tr_nearby_channel_tag(ch)) { /* a large file, asked from here */
        gd_chat_fetch_open(c, ch);
        pthread_mutex_unlock(&c->mu);
        return;
    }
    if (!incoming) settle(c, device);
    tr_card_t card, mine;
    bool v2 = read_card(c, incoming ? ask->args : answer_args, device, &card);
    if (incoming && tr_jv_get(ask->args, "fetch")) {
        gd_chat_fetch_serve(c, ch, ask, v2 ? &card : NULL);
        pthread_mutex_unlock(&c->mu);
        return;
    }
    link_t l = {0};
    size_t i = 0;
    while (i < TR_NEARBY_CHANNELS_MAX && c->links[i].ch) ++i;
    if (i == TR_NEARBY_CHANNELS_MAX || gd_chat_own(c, device) ||
        (v2 && gd_chat_my_card(c, &mine) && strcmp(mine.id, card.id) == 0) || !meet(c, device, v2 ? &card : NULL, &l)) {
        tr_nearby_channel_close(ch, "ended");
        pthread_mutex_unlock(&c->mu);
        return;
    }
    gd_contact_t *k = gd_contacts_find(c->contacts, l.contact);
    if (k && k->blocked) {
        tr_nearby_channel_close(ch, "ended");
    } else if (k) {
        l.ch = tr_nearby_channel_ref(ch);
        c->links[i] = l;
        /* A stranger comes this far only after the owner said yes, now or before. */
        bool changed = incoming && ask->relation == TR_NEARBY_STRANGER && !k->accepted &&
                       !(v2 && gd_chat_friends_person(c, &card));
        if (changed) k->accepted = true;
        const char *name = l.v2 && strcmp(card.name, TR_CARD_NO_NAME) != 0 ? card.name : ask->name;
        if (name[0] && strcmp(k->name, name) != 0) {
            tr_card_clean_name(name, k->name);
            changed = true;
        }
        if (changed) gd_contacts_changed(c->contacts, k);
        (void)gd_chat_save(c);
        thread_t *t = gd_chat_thread_of(c, l.contact);
        if (t) t->old = !l.v2;
        if (t) gd_chat_flush(c, t, &l);
    }
    pthread_mutex_unlock(&c->mu);
    gd_services_changed(c->services);
}

static const link_t *link_of(const gd_chat_t *c, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->links[i].ch == ch) return &c->links[i];
    }
    return NULL;
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_chat_t *c = user;
    if (kind != TR_NEARBY_PACKET_JSON && kind != 0x70 && kind != 0x71) return;
    tr_jv_t *root = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    const char *type = tr_jv_str(tr_jv_get(root, "t"), "");
    char name[64] = "", *notice = NULL;
    pthread_mutex_lock(&c->mu);
    const link_t *l = link_of(c, ch);
    thread_t *t = l ? gd_chat_find(c, l->contact) : NULL;
    bool quiet = false; /* a piece of a file: the page has nothing new */
    if (!l) {
        quiet = gd_chat_fetch_packet(c, ch, kind, data, len, root) && kind == 0x70;
    } else if (gd_chat_blob_packet(c, l, kind, data, len, root, name, &notice)) {
        quiet = kind == 0x70;
    } else if (strcmp(type, "msg") == 0) {
        gd_chat_receive(c, l, root, name, &notice);
    } else if (strcmp(type, "ack") == 0) {
        gd_chat_acknowledged(c, t, l, tr_jv_str(tr_jv_get(root, "id"), ""));
    } else if (strcmp(type, "seen") == 0 || strcmp(type, "seenok") == 0) {
        gd_chat_seen(c, t, l, root, type[4] == '\0');
    }
    pthread_mutex_unlock(&c->mu);
    tr_json_free(root);
    if (!quiet) gd_services_changed(c->services);
    if (notice) tr_nearby_notify_text(c->notify, name[0] ? name : "Lightsout", notice);
    free(notice);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_chat_t *c = user;
    pthread_mutex_lock(&c->mu);
    char name[64] = "", *notice = NULL;
    gd_chat_blob_closed(c, ch, reason, name, &notice);
    if (!tr_nearby_channel_incoming(ch)) {
        if (tr_nearby_channel_tag(ch)) gd_chat_fetch_closed(c, ch, reason);
        else settle(c, tr_nearby_channel_device(ch));
    }
    thread_t *t = NULL;
    bool v2 = false;
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->links[i].ch != ch) continue;
        t = gd_chat_find(c, c->links[i].contact);
        v2 = c->links[i].v2;
        tr_nearby_channel_unref(ch);
        c->links[i] = (link_t){0};
    }
    /* A message written while it closed for being quiet goes at once. After any other end it waits
     * until the device appears or a channel opens, or two devices could reconnect without end. */
    if (t && strcmp(reason, "quiet") == 0 && gd_chat_waits(c, t, v2)) gd_chat_deliver(c, t);
    pthread_mutex_unlock(&c->mu);
    gd_services_changed(c->services);
    if (notice) tr_nearby_notify_text(c->notify, name[0] ? name : "Lightsout", notice);
    free(notice);
}

/* ---- life ---- */

static bool files_start(gd_chat_t *c) {
    snprintf(c->files.media, sizeof(c->files.media), "%s/media", c->dir);
    gd_media_sweep(c->files.media);
    pthread_cond_init(&c->files.idle, NULL);
    pthread_cond_init(&c->files.tick, NULL);
    if ((c->files.transfer = tr_transfer_create())) gd_chat_fetch_load(c);
    c->files.watching = c->files.transfer && pthread_create(&c->files.watcher, NULL, gd_chat_watch, c) == 0;
    return c->files.watching;
}

/* After every channel ended. */
static void files_stop(gd_chat_t *c) {
    pthread_mutex_lock(&c->mu);
    c->files.quit = true;
    pthread_cond_broadcast(&c->files.tick);
    for (size_t i = 0; i < GD_CHAT_JOBS; ++i) {
        if (c->files.jobs[i]) atomic_store(&c->files.jobs[i]->stop, true);
    }
    while (c->files.running) pthread_cond_wait(&c->files.idle, &c->mu);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->files.want[i].ch) gd_chat_want_drop(&c->files.want[i]);
    }
    gd_chat_fetch_free(c);
    pthread_mutex_unlock(&c->mu);
    if (c->files.watching) pthread_join(c->files.watcher, NULL);
    if (c->files.transfer) tr_transfer_destroy(c->files.transfer);
    pthread_cond_destroy(&c->files.idle);
    pthread_cond_destroy(&c->files.tick);
}

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_chat_t *c = self;
    gd_chat_voice_free(c->voice); /* first: its thread calls into the chat */
    if (c->files.watching) files_stop(c);
    tr_nearby_notify_stop(c->notify);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) tr_nearby_channel_unref(c->links[i].ch);
    for (size_t i = 0; i < c->count; ++i) {
        gd_chat_log_free(&c->threads[i]->log);
        free(c->threads[i]);
    }
    free(c->threads);
    gd_contacts_close(c->contacts);
    free(c->mail);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

/* NULL when the history cannot be opened: then nothing may be written. */
static gd_contacts_t *open_contacts(const gd_chat_t *c) {
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX]; /* none when the trust list could not be read */
    char ids[TR_NEARBY_PAIRED_MAX][GD_CHAT_ID_LEN + 1];
    size_t count = tr_nearby_trust_list(c->trust, paired);
    for (size_t i = 0; i < count; ++i) memcpy(ids[i], paired[i].id, sizeof(ids[i]));
    return gd_contacts_open(c->dir, tr_nearby_id(c->n), (const char (*)[GD_CHAT_ID_LEN + 1])ids, count);
}

gd_chat_t *gd_chat_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_chat_t *c = calloc(1, sizeof(*c));
    char config[PATH_MAX - 128];
    if (!c || !tr_settings_config_dir(config, sizeof(config))) {
        free(c);
        return NULL;
    }
    snprintf(c->dir, sizeof(c->dir), "%s/chat", config);
    (void)mkdir(config, 0700);
    c->services = s;
    c->n = gd_services_nearby(s);
    c->trust = trust;
    if (!(c->contacts = open_contacts(c))) {
        fprintf(stderr, "Chat: not started, and nothing is written\n");
        free(c);
        return NULL;
    }
    (void)chmod(c->dir, 0700);
    pthread_mutex_init(&c->mu, NULL);
    /* The list may gain no entry here, but loading numbers lines, and blocked ones are listed. */
    for (size_t i = 0; i < c->contacts->count; ++i) {
        if (!c->contacts->list[i]->to[0]) (void)gd_chat_thread_of(c, c->contacts->list[i]->id);
    }
    if (!files_start(c) || !(c->voice = gd_chat_voice_new(s))) {
        stop(c);
        return NULL;
    }
    static const tr_nearby_notify_actions_t none = {0};
    c->notify = tr_nearby_notify_start("", &none);
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_chat_state, .action = gd_chat_action, .stop = stop};
    if (!gd_services_add(s, &ops, c)) {
        stop(c);
        return NULL;
    }
    return c;
}

void gd_chat_serve(gd_chat_t *c) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = c, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(c->n, &service)) fprintf(stderr, "Chat: the service could not be added\n");
    tr_nearby_set_welcome_hook(c->n, welcomed, c);
}
