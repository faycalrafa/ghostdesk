#include "gd_sync_internal.h"

#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* First both sides come to one person key and one card, then each sends the other what changed in
 * its chat since they last met, and last the small files that are missing. */

#define SERVICE "sync"
#define QUIET_MS 15000
#define TRIES 5 /* channels in a row that end because something changed meanwhile */
#define AGAIN "busy" /* the reason then: another channel begins with the present state */

static tr_person_t *person_of(const gd_sync_t *s) { return tr_nearby_person_of(s->n); }

bool gd_sync_allowed(const gd_sync_t *s, const char *device) {
    return tr_nearby_trust_find(s->trust, device, NULL) && !tr_person_dropped(person_of(s), device);
}

/* The present key and card; every change of either gives another one. */
static void stamp_of(const gd_sync_t *s, char id[TR_NEARBY_ID_LEN + 1], char stamp[64]) {
    tr_card_t card;
    tr_person_card(person_of(s), &card);
    memcpy(id, card.id, TR_NEARBY_ID_LEN + 1);
    snprintf(stamp, 64, "%s:%lld", card.id, (long long)card.at);
}

sync_link_t *gd_sync_link(gd_sync_t *s, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (s->links[i].ch == ch) return &s->links[i];
    }
    return NULL;
}

/* With the lock too. */
static sync_link_t *link_to(gd_sync_t *s, const char *device) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (s->links[i].ch && strcmp(s->links[i].device, device) == 0) return &s->links[i];
    }
    return NULL;
}

/* Made when there is none; one that is away gives up its place. */
static peer_t *peer_of(gd_sync_t *s, const char *device) {
    peer_t *spare = NULL;
    for (size_t i = 0; i < TR_NEARBY_PAIRED_MAX; ++i) {
        peer_t *p = &s->peers[i];
        if (strcmp(p->id, device) == 0) return p;
        if (!p->id[0] || (!spare && !p->here && !p->pending)) spare = !spare || spare->id[0] ? p : spare;
    }
    if (spare) {
        *spare = (peer_t){0};
        snprintf(spare->id, sizeof(spare->id), "%s", device);
    }
    return spare;
}

static char *args_json(const gd_sync_t *s) {
    tr_person_share_t p;
    tr_person_share(person_of(s), &p);
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "epoch", s->epoch);
    tr_jb_kv_obj_begin(&jb, "person");
    tr_jb_kv_str(&jb, "id", p.id);
    tr_jb_kv_int(&jb, "since", p.since);
    tr_jb_kv_uint(&jb, "gen", p.gen);
    tr_jb_obj_end(&jb);
    tr_jb_obj_end(&jb);
    OPENSSL_cleanse(&p, sizeof(p));
    return tr_jb_take(&jb, NULL);
}

/* ---- the person ---- */

static void send_person(tr_nearby_channel_t *ch, const char *type, const tr_person_share_t *p, bool secret) {
    size_t len = 0;
    char *json = gd_sync_person_json(type, p, secret, &len);
    if (json) (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, json, len, false);
    if (json) OPENSSL_cleanse(json, len);
    free(json);
}

/* Removed on another own device: removed here too. Without any lock, as others are told. */
static void remove_dropped(gd_sync_t *s, const tr_person_share_t *before, const tr_person_share_t *now) {
    for (size_t i = 0; i < now->dropped_count; ++i) {
        const tr_person_drop_t *d = &now->dropped[i];
        size_t k = 0;
        while (before && k < before->dropped_count && strcmp(before->dropped[k].id, d->id) != 0) ++k;
        if (d->n % 2 == 0 || (before && k < before->dropped_count && before->dropped[k].n % 2 == 1)) continue;
        if (!tr_nearby_unpair(s->n, d->id)) (void)tr_nearby_trust_block(s->trust, d->id); /* never paired here */
    }
}

/* Their lists, and their key when it is the one that stays. False when the channel ended. */
static bool take_person(gd_sync_t *s, sync_link_t *l, const tr_jv_t *root) {
    tr_person_t *p = person_of(s);
    tr_person_share_t theirs, before, now;
    const step_t step = l->step;
    if (!gd_sync_person_parse(root, &theirs) || (step == WAIT_SECRET) != (theirs.secret[0] != '\0')) {
        OPENSSL_cleanse(&theirs, sizeof(theirs));
        tr_nearby_channel_close(l->ch, "invalid");
        return false;
    }
    char id[TR_NEARBY_ID_LEN + 1], stamp[64];
    pthread_mutex_lock(&s->mu);
    l->moving = true;
    pthread_mutex_unlock(&s->mu);
    tr_person_share(p, &before);
    stamp_of(s, id, stamp);
    bool ok = strcmp(id, l->person) == 0, same = strcmp(stamp, l->stamp) == 0;
    ok = ok && (step == WAIT_SECRET ? tr_person_adopt(p, &theirs) : tr_person_unite(p, &theirs));
    OPENSSL_cleanse(&theirs, sizeof(theirs));
    stamp_of(s, id, stamp); /* first: what changes after it is told again */
    tr_person_share(p, &now);
    /* A removal that was news made another key: begin again with that one. */
    ok = ok && strcmp(id, now.id) == 0 && (step == WAIT_SECRET || strcmp(id, l->person) == 0);
    pthread_mutex_lock(&s->mu);
    memcpy(l->person, id, sizeof(l->person));
    if (ok) l->step = READY;
    peer_t *peer = ok ? peer_of(s, l->device) : NULL;
    if (peer && (same || step == WAIT_SECRET)) memcpy(peer->stamp, stamp, sizeof(stamp));
    uint64_t since = gd_sync_store_since(&s->store, l->device, l->epoch);
    l->moving = false;
    pthread_mutex_unlock(&s->mu);
    if (ok && step == WAIT_SECRET) send_person(l->ch, "moved", &now, false);
    if (ok) {
        tr_jb_t jb;
        tr_jb_init(&jb, 96);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "have");
        tr_jb_kv_str(&jb, "epoch", l->epoch);
        tr_jb_kv_uint(&jb, "since", since);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(l->ch, &jb);
    } else {
        tr_nearby_channel_close(l->ch, AGAIN);
    }
    remove_dropped(s, &before, &now);
    OPENSSL_cleanse(&before, sizeof(before));
    OPENSSL_cleanse(&now, sizeof(now));
    gd_services_changed(s->services);
    return ok;
}

/* ---- channels ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_sync_t *s = user;
    *reason = "unpaired";
    if (ask->relation != TR_NEARBY_OWN || !person_of(s) || !gd_sync_allowed(s, ask->id)) return TR_NEARBY_TURN_AWAY;
    *answer_args = args_json(s);
    return *answer_args ? TR_NEARBY_LET_IN : TR_NEARBY_TURN_AWAY;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_sync_t *s = user;
    const bool incoming = tr_nearby_channel_incoming(ch);
    const char *device = tr_nearby_channel_device(ch);
    const tr_jv_t *args = incoming ? ask->args : answer_args, *who = tr_jv_get(args, "person");
    const tr_jv_t *mine = tr_jv_get(incoming ? answer_args : ask->args, "person");
    const char *epoch = tr_jv_str(tr_jv_get(args, "epoch"), ""), *id = tr_jv_str(tr_jv_get(who, "id"), "");
    int64_t since = tr_jv_i64(tr_jv_get(who, "since"), -1), gen = tr_jv_i64(tr_jv_get(who, "gen"), -1);
    const char *end = tr_jv_i64(tr_jv_get(args, "v"), 0) != 1 || !gd_sync_epoch_ok(epoch) || !tr_card_is_id(id) ||
                              since < 0 || gen < 0 || gen > TR_PERSON_GEN_MAX
                          ? "invalid" : ask->relation != TR_NEARBY_OWN || !gd_sync_allowed(s, device) ? "unpaired" : NULL;
    sync_link_t l = {.ch = ch, .computer = strcmp(ask->type, "desktop") == 0};
    snprintf(l.device, sizeof(l.device), "%s", device);
    snprintf(l.epoch, sizeof(l.epoch), "%s", epoch);
    stamp_of(s, l.person, l.stamp);
    tr_person_share_t ours;
    tr_person_share(person_of(s), &ours);
    /* Both have to decide from what was exchanged when the channel was opened. */
    if (!end && (strcmp(l.person, ours.id) != 0 || strcmp(ours.id, tr_jv_str(tr_jv_get(mine, "id"), "")) != 0)) end = AGAIN;
    const bool equal = strcmp(ours.id, id) == 0;
    const bool stays = !end && tr_person_stays(&ours, id, since, (uint32_t)gen);
    l.step = equal ? WAIT_PERSON : stays ? WAIT_MOVED : WAIT_SECRET;

    pthread_mutex_lock(&s->mu);
    peer_t *peer = peer_of(s, device);
    if (peer && !incoming) peer->pending = false;
    sync_link_t *other = link_to(s, device), *empty = gd_sync_link(s, NULL);
    if (!end && other && tr_nearby_channel_incoming(other->ch) != incoming &&
        (strcmp(device, tr_nearby_id(s->n)) < 0) != incoming) {
        end = AGAIN; /* both asked at once: the channel of the smaller id stays, on both sides */
    }
    if (!end && !empty) end = "limit";
    if (!end) {
        if (other) tr_nearby_channel_close(other->ch, AGAIN);
        l.ch = tr_nearby_channel_ref(ch);
        *empty = l;
    }
    pthread_mutex_unlock(&s->mu);
    if (end) tr_nearby_channel_close(ch, end);
    else if (l.step != WAIT_SECRET) send_person(ch, "person", &ours, l.step == WAIT_MOVED);
    OPENSSL_cleanse(&ours, sizeof(ours));
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_sync_t *s = user;
    pthread_mutex_lock(&s->mu);
    sync_link_t *l = gd_sync_link(s, ch); /* it stays until on_close, which runs on this thread */
    pthread_mutex_unlock(&s->mu);
    if (!l || (kind != TR_NEARBY_PACKET_JSON && kind != 0x70)) return;
    if (!gd_sync_allowed(s, l->device)) {
        tr_nearby_channel_close(ch, "unpaired");
        return;
    }
    if (kind == 0x70) {
        if (l->media) (void)gd_media_write(l->media, data, len); /* finish() tells */
        return;
    }
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *type = tr_jv_str(tr_jv_get(root, "t"), "");
    if (l->step != READY) {
        /* The only packet that may hold a secret: nothing of it stays in the buffer. */
        OPENSSL_cleanse((void *)(uintptr_t)data, len);
        if (strcmp(type, l->step == WAIT_MOVED ? "moved" : "person") != 0) tr_nearby_channel_close(ch, "invalid");
        else (void)take_person(s, l, root);
    } else {
        gd_sync_packet(s, l, type, root);
    }
    tr_json_free(root);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_sync_t *s = user;
    const char *device = tr_nearby_channel_device(ch);
    const bool again = strcmp(reason, AGAIN) == 0, quiet = strcmp(reason, "quiet") == 0;
    const uint64_t clock = gd_chat_clock(s->chat);
    pthread_mutex_lock(&s->mu);
    sync_link_t *l = gd_sync_link(s, ch);
    peer_t *p = peer_of(s, device);
    if (p && !l && !tr_nearby_channel_incoming(ch)) p->pending = false;
    if (p && quiet) p->tries = 0;
    /* Something changed as it closed. */
    bool more = l && quiet && l->heard && l->done != clock;
    if (l) {
        tr_nearby_channel_unref(ch);
        gd_media_drop(l->media);
        free(l->asked);
        *l = (sync_link_t){0};
    }
    if (p && !link_to(s, device) && (more || (again && p->tries++ < TRIES))) p->want = true;
    pthread_mutex_unlock(&s->mu);
    gd_sync_changed(s);
}

void gd_sync_changed(gd_sync_t *s) {
    if (!person_of(s)) return;
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    char id[TR_NEARBY_ID_LEN + 1], stamp[64], open[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    tr_nearby_channel_t *told[TR_NEARBY_DEVICES_MAX];
    size_t opens = 0, tells = 0, own = 0;
    size_t count = tr_nearby_devices(s->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (gd_sync_allowed(s, devices[i].id)) devices[own++] = devices[i];
    }
    /* Both only grow, so their sum tells of a change of either. */
    const uint64_t clock = gd_chat_clock(s->chat) + tr_nearby_friends_stamp(tr_nearby_friends_of(s->n));
    stamp_of(s, id, stamp);
    pthread_mutex_lock(&s->mu);
    for (size_t i = 0; i < TR_NEARBY_PAIRED_MAX; ++i) {
        size_t d = 0;
        while (d < own && strcmp(devices[d].id, s->peers[i].id) != 0) ++d;
        if (d == own) s->peers[i].here = false;
    }
    for (size_t d = 0; d < own; ++d) {
        peer_t *p = peer_of(s, devices[d].id);
        if (!p) continue;
        if (!p->here) p->want = true, p->tries = 0;
        p->here = true;
        if (strcmp(p->stamp, stamp) != 0) p->want = true;
        sync_link_t *l = link_to(s, p->id);
        if (l && !l->moving && strcmp(l->person, id) != 0) {
            tr_nearby_channel_close(l->ch, AGAIN);
        } else if (l && clock != p->clock) {
            p->clock = clock;
            told[tells++] = tr_nearby_channel_ref(l->ch);
        } else if (!l && !p->pending && (p->want || clock != p->clock)) {
            p->pending = true;
            p->want = false;
            p->clock = clock;
            memcpy(p->stamp, stamp, sizeof(stamp));
            memcpy(open[opens++], p->id, sizeof(open[0]));
        }
    }
    pthread_mutex_unlock(&s->mu);
    for (size_t i = 0; i < tells; ++i) {
        gd_sync_push(s, told[i]);
        tr_nearby_channel_unref(told[i]);
    }
    char *args = opens ? args_json(s) : NULL;
    for (size_t i = 0; i < opens; ++i) {
        char channel[17], err[320];
        if (args && tr_nearby_channel_open(s->n, open[i], SERVICE, args, NULL, channel, err, sizeof(err))) continue;
        pthread_mutex_lock(&s->mu);
        peer_t *p = peer_of(s, open[i]);
        if (p) p->pending = false, p->want = true; /* at the next change of anything */
        pthread_mutex_unlock(&s->mu);
    }
    free(args);
}

/* ---- life ---- */

gd_sync_t *gd_sync_new(gd_services_t *services, tr_nearby_trust_t *trust, gd_chat_t *chat) {
    gd_sync_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->services = services;
    s->n = gd_services_nearby(services);
    s->trust = trust;
    s->chat = chat;
    gd_chat_epoch(chat, s->epoch);
    gd_sync_store_load(&s->store, chat->dir, s->epoch);
    pthread_mutex_init(&s->mu, NULL);
    return s;
}

void gd_sync_serve(gd_sync_t *s) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                         .on_close = on_close, .user = s, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(s->n, &service)) fprintf(stderr, "Sync: the service could not be added\n");
    if (!person_of(s)) return;
    /* What a crash left between the note of a removal and the removal. */
    tr_person_share_t now;
    tr_nearby_paired_t paired;
    tr_person_share(person_of(s), &now);
    for (size_t i = 0; i < now.dropped_count; ++i) {
        const char *id = now.dropped[i].id;
        if (now.dropped[i].n % 2 && tr_nearby_trust_find(s->trust, id, &paired)) (void)tr_nearby_unpair(s->n, id);
    }
    OPENSSL_cleanse(&now, sizeof(now));
    OPENSSL_cleanse(&paired, sizeof(paired));
}

void gd_sync_free(gd_sync_t *s) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        sync_link_t *l = &s->links[i];
        tr_nearby_channel_unref(l->ch);
        gd_media_drop(l->media);
        free(l->asked);
    }
    pthread_mutex_destroy(&s->mu);
    free(s);
}
