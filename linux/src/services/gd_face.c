/* The service "face": who is asked, what is told and taken, and what the hub page does. */

#include "gd_face.h"

#include "nearby/tr_nearby_friends.h"
#include "tr_settings.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define SERVICE "face"
#define DATA 0xA8
#define PART_MAX (64u * 1024)
#define QUIET_MS 15000
#define LOOK_MS 5000

/* One channel; only its own thread touches it. */
typedef struct {
    char device[TR_NEARBY_ID_LEN + 1];
    char person[TR_NEARBY_ID_LEN + 1]; /* whose head is taken from there, "" for nobody's */
    char mine[65], have[65];           /* what was told: the own sha, and the one held of theirs */
    bool expect;
    gd_face_head_t theirs; /* while its picture is on the way */
    size_t got;
    uint8_t data[GD_FACE_MAX];
} link_face_t;

struct gd_face {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_people_t people;
    pthread_t thread;
    bool threaded;
    pthread_mutex_t mu; /* guards what follows; never held while the services or the chat are called */
    pthread_cond_t cond;
    bool quit, woken;
    uint64_t gen;
    gd_face_peers_t peers;
    gd_face_store_t *store;
};

static int64_t clock_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- people ---- */

static bool my_card(const gd_face_t *f, tr_card_t *out) {
    tr_person_t *p = tr_nearby_person_of(f->n);
    if (p) tr_person_card(p, out);
    return p && out->id[0];
}

/* The person of a device of this relation into `person`, "" when unknown. NULL, or why nothing is
 * said to it. */
static const char *who(const gd_face_t *f, const char *device, tr_nearby_relation_t relation,
                       char person[TR_NEARBY_ID_LEN + 1]) {
    person[0] = '\0';
    if (relation == TR_NEARBY_OWN) {
        tr_card_t mine;
        if (my_card(f, &mine)) snprintf(person, TR_NEARBY_ID_LEN + 1, "%s", mine.id);
        return NULL;
    }
    char contact[TR_NEARBY_ID_LEN + 1] = "", ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    if (f->people.talk_of) (void)f->people.talk_of(f->people.user, device, contact);
    if (contact[0] && f->people.devices_of && f->people.devices_of(f->people.user, contact, ids) == -2) {
        return "hidden";
    }
    if (relation == TR_NEARBY_FRIEND) {
        tr_nearby_friend_t e;
        if (tr_nearby_friends_find(tr_nearby_friends_of(f->n), device, &e)) {
            snprintf(person, TR_NEARBY_ID_LEN + 1, "%s", e.person);
        }
        return NULL;
    }
    if (!f->people.knows || !f->people.knows(f->people.user, device)) return "unpaired";
    snprintf(person, TR_NEARBY_ID_LEN + 1, "%s", contact);
    return NULL;
}

/* After the store changed; without the lock. A new own picture is told to everybody again. */
static void changed(gd_face_t *f, bool own) {
    if (own) {
        pthread_mutex_lock(&f->mu);
        f->gen++;
        f->woken = true;
        pthread_cond_signal(&f->cond);
        pthread_mutex_unlock(&f->mu);
    }
    gd_services_changed(f->services);
}

/* ---- what is told and taken ---- */

/* {"v":1,"head":H|null,"have":sha}; `mine` and `have` are what was said. */
static char *offer(gd_face_t *f, const char *person, char mine[65], char have[65]) {
    tr_card_t card;
    const bool carded = my_card(f, &card);
    tr_jb_t jb;
    tr_jb_init(&jb, 768);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    pthread_mutex_lock(&f->mu);
    const gd_face_entry_t *own = carded ? gd_face_store_find(f->store, card.id) : NULL;
    const gd_face_entry_t *held = person[0] ? gd_face_store_find(f->store, person) : NULL;
    tr_jb_key(&jb, "head");
    if (own) gd_face_head_json(&jb, &own->head);
    else tr_jb_null(&jb);
    snprintf(mine, 65, "%s", own ? own->head.sha : "");
    snprintf(have, 65, "%s", held ? held->head.sha : "");
    pthread_mutex_unlock(&f->mu);
    tr_jb_kv_str(&jb, "have", have);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

/* The own picture, when the other side holds another one. */
static void give(gd_face_t *f, tr_nearby_channel_t *ch, const link_face_t *l, const char *their_have) {
    tr_card_t card;
    if (!l->mine[0] || strcmp(l->mine, their_have) == 0 || !my_card(f, &card)) return;
    uint8_t *data = NULL;
    size_t len = 0;
    pthread_mutex_lock(&f->mu);
    const gd_face_entry_t *own = gd_face_store_find(f->store, card.id);
    if (own && strcmp(own->head.sha, l->mine) == 0) data = gd_face_store_read(f->store, card.id, &len);
    pthread_mutex_unlock(&f->mu);
    if (!data) return;
    static const char end[] = "{\"t\":\"end\"}";
    for (size_t at = 0, part; at < len; at += part) {
        part = len - at < PART_MAX ? len - at : PART_MAX;
        (void)tr_nearby_channel_send(ch, DATA, data + at, part, false);
    }
    (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, end, sizeof(end) - 1, false);
    free(data);
}

/* Stores a head that is newer than the held one. True when it did. With `jpeg` NULL only when
 * the picture is not needed. */
static bool keep(gd_face_t *f, const gd_face_head_t *h, const uint8_t *jpeg, size_t len, bool *wants) {
    tr_card_t card;
    gd_face_entry_t e = {.head = *h, .own = my_card(f, &card) && strcmp(card.id, h->person) == 0};
    e.friend_ = !e.own && tr_nearby_friends_find(tr_nearby_friends_of(f->n), h->person, NULL);
    bool stored = false;
    pthread_mutex_lock(&f->mu);
    const gd_face_entry_t *old = gd_face_store_find(f->store, h->person);
    if (!old || h->at > old->head.at) {
        if (!h->sha[0] || jpeg || (old && strcmp(old->head.sha, h->sha) == 0)) {
            stored = gd_face_store_put(f->store, &e, jpeg, len);
        } else if (wants) {
            *wants = true;
        }
    }
    pthread_mutex_unlock(&f->mu);
    if (stored) changed(f, e.own);
    return stored;
}

/* Their head, as the request or the answer holds it. */
static void consider(gd_face_t *f, link_face_t *l, const tr_jv_t *head) {
    gd_face_head_t h;
    if (!l->person[0] || !gd_face_head_parse(head, (int64_t)time(NULL), &h) || strcmp(h.person, l->person) != 0) {
        return;
    }
    l->theirs = h;
    (void)keep(f, &h, NULL, 0, &l->expect);
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_face_t *f = user;
    char person[TR_NEARBY_ID_LEN + 1], mine[65], have[65];
    if (tr_jv_i64(tr_jv_get(ask->args, "v"), 0) != 1) *reason = "invalid";
    else if (ask->via_bluetooth) *reason = "limit";
    else *reason = who(f, ask->id, ask->relation, person);
    if (*reason) return TR_NEARBY_TURN_AWAY;
    *answer_args = offer(f, person, mine, have);
    return TR_NEARBY_LET_IN;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_face_t *f = user;
    const bool incoming = tr_nearby_channel_incoming(ch);
    link_face_t *l = tr_nearby_channel_tag(ch);
    const tr_jv_t *theirs = incoming ? ask->args : answer_args;
    if (incoming) {
        if (!(l = calloc(1, sizeof(*l))) || who(f, ask->id, ask->relation, l->person)) {
            free(l);
            tr_nearby_channel_close(ch, "unpaired");
            return;
        }
        snprintf(l->device, sizeof(l->device), "%s", ask->id);
        snprintf(l->mine, sizeof(l->mine), "%s", tr_jv_str(tr_jv_get(tr_jv_get(answer_args, "head"), "sha"), ""));
        snprintf(l->have, sizeof(l->have), "%s", tr_jv_str(tr_jv_get(answer_args, "have"), ""));
        tr_nearby_channel_set_tag(ch, l);
    }
    if (!l) return;
    give(f, ch, l, tr_jv_str(tr_jv_get(theirs, "have"), ""));
    consider(f, l, tr_jv_get(theirs, "head"));
    if (!incoming && !l->expect) tr_nearby_channel_close(ch, "ended"); /* what is queued still goes */
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_face_t *f = user;
    link_face_t *l = tr_nearby_channel_tag(ch);
    if (!l || !l->expect) return;
    if (kind == DATA) {
        if (len > PART_MAX || len > sizeof(l->data) - l->got) {
            l->expect = false;
            tr_nearby_channel_close(ch, "invalid");
            return;
        }
        memcpy(l->data + l->got, data, len);
        l->got += len;
        return;
    }
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const bool end = strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "end") == 0;
    tr_json_free(root);
    if (!end) return;
    l->expect = false;
    char sha[65] = "";
    if (gd_face_jpeg_ok(l->data, l->got)) gd_face_digest(l->data, l->got, sha);
    if (sha[0] && strcmp(sha, l->theirs.sha) == 0) (void)keep(f, &l->theirs, l->data, l->got, NULL);
    if (!tr_nearby_channel_incoming(ch)) tr_nearby_channel_close(ch, "ended");
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_face_t *f = user;
    link_face_t *l = tr_nearby_channel_tag(ch);
    if (!l) return;
    /* A connection that broke is tried again soon; an answer is one, whatever it says. */
    if (!tr_nearby_channel_incoming(ch) &&
        (!strcmp(reason, "connection") || !strcmp(reason, "quiet") || !strcmp(reason, "busy"))) {
        pthread_mutex_lock(&f->mu);
        gd_face_retry(&f->peers, l->device, clock_ms());
        pthread_mutex_unlock(&f->mu);
    }
    free(l);
}

/* ---- the thread ---- */

/* The friendships that ended lose their pictures; a new own key signs the own head anew. */
static void tidy(gd_face_t *f) {
    tr_nearby_friend_t friends[TR_NEARBY_FRIENDS_MAX];
    const size_t count = tr_nearby_friends_list(tr_nearby_friends_of(f->n), friends);
    tr_card_t card;
    const bool carded = my_card(f, &card);
    bool own = false;
    pthread_mutex_lock(&f->mu);
    const bool told = gd_face_store_tidy(f->store, tr_nearby_person_of(f->n), carded ? &card : NULL, friends, count,
                                         &own);
    pthread_mutex_unlock(&f->mu);
    tr_nearby_friends_list_free(friends, count);
    if (told) changed(f, own);
}

static bool due(gd_face_t *f, const char *id, const char *person) {
    pthread_mutex_lock(&f->mu);
    const bool yes = gd_face_due(&f->peers, id, person, f->gen, clock_ms());
    pthread_mutex_unlock(&f->mu);
    return yes;
}

/* Own devices and friends that are in reach. */
static void look(gd_face_t *f) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    const size_t count = tr_nearby_devices(f->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_device_t *d = &devices[i];
        if (d->via_bluetooth || (!d->paired && !d->friend_)) continue;
        char person[TR_NEARBY_ID_LEN + 1], channel[17], err[128];
        if (who(f, d->id, d->paired ? TR_NEARBY_OWN : TR_NEARBY_FRIEND, person) || !person[0] ||
            !due(f, d->id, person)) {
            continue;
        }
        link_face_t *l = calloc(1, sizeof(*l));
        if (!l) return;
        snprintf(l->device, sizeof(l->device), "%s", d->id);
        snprintf(l->person, sizeof(l->person), "%s", person);
        char *args = offer(f, person, l->mine, l->have);
        if (!args || !tr_nearby_channel_open(f->n, d->id, SERVICE, args, l, channel, err, sizeof(err))) free(l);
        free(args);
    }
}

static void *run(void *arg) {
    gd_face_t *f = arg;
    int64_t next = clock_ms() + 1000; /* the registry is complete by then */
    pthread_mutex_lock(&f->mu);
    while (!f->quit) {
        if (!f->woken && clock_ms() < next) {
            const struct timespec ts = {.tv_sec = next / 1000, .tv_nsec = next % 1000 * 1000000};
            (void)pthread_cond_timedwait(&f->cond, &f->mu, &ts);
            continue;
        }
        f->woken = false;
        pthread_mutex_unlock(&f->mu);
        tidy(f);
        look(f);
        next = clock_ms() + LOOK_MS;
        pthread_mutex_lock(&f->mu);
    }
    pthread_mutex_unlock(&f->mu);
    return NULL;
}

/* ---- the page ---- */

void gd_face_sha(gd_face_t *f, const char *person, char sha[65]) {
    tr_card_t card;
    sha[0] = '\0';
    if (!person && !my_card(f, &card)) return;
    pthread_mutex_lock(&f->mu);
    const gd_face_entry_t *e = gd_face_store_find(f->store, person ? person : card.id);
    if (e) snprintf(sha, 65, "%s", e->head.sha);
    pthread_mutex_unlock(&f->mu);
}

bool gd_face_read(gd_face_t *f, const char *person, gd_chat_media_fn fn, void *user) {
    size_t len = 0;
    tr_card_t card;
    if (strcmp(person, "self") == 0) { /* a window on this computer need not know its person id */
        if (!my_card(f, &card)) return false;
        person = card.id;
    }
    pthread_mutex_lock(&f->mu);
    uint8_t *data = gd_face_store_read(f->store, person, &len);
    pthread_mutex_unlock(&f->mu); /* not held while it is sent */
    const bool ok = data && fn(user, "image/jpeg", data, len);
    free(data);
    return ok;
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* Signs and stores the own head; `jpeg` NULL: the picture is removed. */
static int set_own(gd_face_t *f, const uint8_t *jpeg, size_t len, char *err, size_t cap) {
    tr_card_t card;
    char sha[65] = "";
    if (!my_card(f, &card)) return fail(503, "This could not be saved.", err, cap);
    if (jpeg) gd_face_digest(jpeg, len, sha);
    gd_face_entry_t e = {.own = true};
    int64_t at = (int64_t)time(NULL);
    pthread_mutex_lock(&f->mu);
    const gd_face_entry_t *old = gd_face_store_find(f->store, card.id);
    if (old && old->head.at >= at) at = old->head.at + 1;
    const bool none = !jpeg && (!old || !old->head.sha[0]);
    const bool ok = none || (gd_face_head_sign(tr_nearby_person_of(f->n), &card, sha, at, &e.head) &&
                             gd_face_store_put(f->store, &e, jpeg, len));
    pthread_mutex_unlock(&f->mu);
    if (!ok) return fail(503, "This could not be saved.", err, cap);
    if (!none) changed(f, true);
    return 200;
}

static int action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_face_t *f = self;
    (void)out;
    if (strcmp(what, "clear") == 0) return set_own(f, NULL, 0, err, cap);
    if (strcmp(what, "set") != 0) return fail(404, "Endpoint not implemented", err, cap);
    size_t len = 0;
    uint8_t *raw = gd_face_decode(tr_jv_get(body, "data"), &len);
    const int status = raw && gd_face_jpeg_ok(raw, len) ? set_own(f, raw, len, err, cap)
                                                       : fail(400, "This picture cannot be used.", err, cap);
    free(raw);
    return status;
}

/* ---- the life ---- */

/* The engine is about to stop: the thread may not look at it any more. */
static void quiet(void *user) {
    gd_face_t *f = user;
    pthread_mutex_lock(&f->mu);
    const bool join = f->threaded;
    f->threaded = false;
    f->quit = true;
    pthread_cond_signal(&f->cond);
    pthread_mutex_unlock(&f->mu);
    if (join) pthread_join(f->thread, NULL);
}

static void stop(void *self) {
    gd_face_t *f = self;
    quiet(f);
    gd_face_store_close(f->store);
    pthread_cond_destroy(&f->cond);
    pthread_mutex_destroy(&f->mu);
    free(f);
}

gd_face_t *gd_face_new(gd_services_t *s, tr_nearby_trust_t *trust, gd_people_t people) {
    char config[PATH_MAX - 128], dir[PATH_MAX - 64];
    gd_face_t *f = calloc(1, sizeof(*f));
    if (!f || !tr_settings_config_dir(config, sizeof(config))) {
        free(f);
        return NULL;
    }
    (void)mkdir(config, 0700);
    snprintf(dir, sizeof(dir), "%s/faces", config);
    if (!(f->store = gd_face_store_open(dir))) {
        free(f);
        return NULL;
    }
    f->services = s;
    f->n = gd_services_nearby(s);
    f->trust = trust;
    f->people = people;
    pthread_mutex_init(&f->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&f->cond, &attr);
    pthread_condattr_destroy(&attr);
    const gd_service_ops_t ops = {.name = SERVICE, .action = action, .stop = stop};
    if (!gd_services_add(s, &ops, f)) {
        stop(f);
        return NULL;
    }
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                         .on_close = on_close, .on_stop = quiet, .user = f, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(f->n, &service)) fprintf(stderr, "Pictures: the service could not be added\n");
    else f->threaded = pthread_create(&f->thread, NULL, run, f) == 0;
    return f;
}
