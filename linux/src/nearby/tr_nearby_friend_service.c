#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The service `friend` of R4: asking, the answer at once or later, the end, and the cards. */

typedef size_t (*srv_get_fn)(void *user, char (*out_id)[33], char (*out_sig)[256], char (*out_api)[256],
                             char (*out_reg)[33], size_t max);
typedef void (*srv_got_fn)(void *user, const char *person_id, const tr_jv_t *servers);

static pthread_mutex_t g_srv_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    tr_nearby_t *n;
    srv_get_fn get;
    srv_got_fn got;
    void *user;
} g_srv_hooks[16];

void tr_nearby_friend_servers_hook(tr_nearby_t *n, srv_get_fn get, srv_got_fn got, void *user) {
    if (!n) return;
    pthread_mutex_lock(&g_srv_mu);
    size_t free_idx = 16;
    for (size_t i = 0; i < 16; ++i) {
        if (g_srv_hooks[i].n == n) {
            if (!get && !got) g_srv_hooks[i].n = NULL;
            g_srv_hooks[i].get = get;
            g_srv_hooks[i].got = got;
            g_srv_hooks[i].user = user;
            pthread_mutex_unlock(&g_srv_mu);
            return;
        }
        if (!g_srv_hooks[i].n && free_idx == 16) free_idx = i;
    }
    if ((get || got) && free_idx < 16) {
        g_srv_hooks[free_idx].n = n;
        g_srv_hooks[free_idx].get = get;
        g_srv_hooks[free_idx].got = got;
        g_srv_hooks[free_idx].user = user;
    }
    pthread_mutex_unlock(&g_srv_mu);
}

static bool find_srv_hook(tr_nearby_t *n, srv_get_fn *get, srv_got_fn *got, void **user) {
    pthread_mutex_lock(&g_srv_mu);
    bool found = false;
    for (size_t i = 0; i < 16; ++i) {
        if (g_srv_hooks[i].n == n) {
            if (get) *get = g_srv_hooks[i].get;
            if (got) *got = g_srv_hooks[i].got;
            if (user) *user = g_srv_hooks[i].user;
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_srv_mu);
    return found;
}

tr_nearby_friends_t *tr_nearby_friends_of(tr_nearby_t *n) { return n->friends; }

static bool removed(tr_nearby_t *n, const char *id) { return n->trust && tr_nearby_trust_removed(n->trust, id); }

bool tr_nearby_is_friend(tr_nearby_t *n, const char *id) {
    return !removed(n, id) && tr_nearby_friends_find(n->friends, id, NULL);
}

bool tr_nearby_lets_control(tr_nearby_t *n, const char *id) {
    tr_nearby_friend_t f;
    return !removed(n, id) && tr_nearby_friends_find(n->friends, id, &f) && f.remote;
}

/* A person with a paired device is no friend but the owner. A removed device only leaves the match, see
 * tr_nearby_is_friend: ending the friendship here would end it on the own device that made it later. */
void tr_nearby_friends_prune(tr_nearby_t *n) {
    tr_nearby_friends_set_own(n->friends, n->identity.id);
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    size_t count = tr_nearby_friends_list(n->friends, list);
    for (size_t i = 0; i < count; ++i) {
        const tr_card_t *card = list[i].card;
        bool over = tr_nearby_trusts(n, list[i].id);
        for (size_t k = 0; !over && card && k < card->count; ++k) over = tr_nearby_trusts(n, card->devices[k]);
        if (over) (void)tr_nearby_friends_remove(n->friends, list[i].id);
    }
    tr_nearby_friends_list_free(list, count);
}

static bool my_card(tr_nearby_t *n, tr_card_t *out) {
    tr_person_t *p = tr_nearby_person_of(n);
    if (p) tr_person_card(p, out);
    return p != NULL;
}

/* The card a device showed: only when it verifies and names it. */
static bool their_card(const tr_jv_t *args, const char *device, tr_card_t *out) {
    return tr_jv_i64(tr_jv_get(args, "v"), 0) == 2 && tr_card_parse(tr_jv_get(args, "person"), out) &&
           tr_card_names(out, device);
}

/* {"op":op,"v":2,"person":card,"state":state,"token":token}; without a card as an older version. */
static char *message(tr_nearby_t *n, const char *op, const char *state, const char *token) {
    tr_card_t mine;
    const bool card = my_card(n, &mine);
    tr_jb_t jb;
    tr_jb_init(&jb, card ? 4096 : 32);
    tr_jb_obj_begin(&jb);
    if (op) tr_jb_kv_str(&jb, "op", op);
    if (card) {
        tr_jb_kv_int(&jb, "v", 2);
        tr_jb_key(&jb, "person");
        tr_card_json(&jb, &mine);
    }
    if (state) tr_jb_kv_str(&jb, "state", state);
    if (token) tr_jb_kv_str(&jb, "token", token);
    if (!op || strcmp(op, "card") == 0) {
        srv_get_fn get = NULL;
        void *u = NULL;
        if (find_srv_hook(n, &get, NULL, &u) && get) {
            char sid[2][33], ssig[2][256], sapi[2][256], sreg[2][33];
            size_t sc = get(u, sid, ssig, sapi, sreg, 2);
            if (sc > 0) {
                tr_jb_kv_arr_begin(&jb, "servers");
                for (size_t i = 0; i < sc; ++i) {
                    tr_jb_obj_begin(&jb);
                    tr_jb_kv_str(&jb, "id", sid[i]);
                    tr_jb_kv_str(&jb, "signal_url", ssig[i]);
                    tr_jb_kv_str(&jb, "api_url", sapi[i]);
                    tr_jb_kv_str(&jb, "region", sreg[i]);
                    tr_jb_obj_end(&jb);
                }
                tr_jb_arr_end(&jb);
            }
        }
    }
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

static const char *op_of(const tr_nearby_service_ask_t *ask) { return tr_jv_str(tr_jv_get(ask->args, "op"), ""); }

/* The entry of the person, or else of the device. */
static bool known(tr_nearby_t *n, tr_nearby_friend_list_t of, const char *device, const tr_card_t *card) {
    return tr_nearby_friends_request_find(n->friends, of, device, NULL) ||
           (card && tr_nearby_friends_request_find(n->friends, of, card->id, NULL));
}

static bool no_room(tr_nearby_t *n, const char *id, const tr_card_t *card) {
    return !known(n, TR_NEARBY_FRIENDS, id, card) && tr_nearby_friends_count(n->friends) >= TR_NEARBY_FRIENDS_MAX;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    tr_nearby_t *n = user;
    const char *op = op_of(ask);
    const bool end = !strcmp(op, "end") || !strcmp(op, "no"), asks = !strcmp(op, "ask");
    const bool v2 = tr_jv_i64(tr_jv_get(ask->args, "v"), 0) == 2;
    tr_card_t card, mine;
    const bool have = their_card(ask->args, ask->id, &card), own = my_card(n, &mine);
    const tr_card_t *theirs = have ? &card : NULL;
    *reason = "invalid";
    if (ask->relation == TR_NEARBY_OWN || (!end && !asks && strcmp(op, "yes") && strcmp(op, "card"))) {
        return TR_NEARBY_TURN_AWAY;
    }
    if (end) return TR_NEARBY_LET_IN; /* giving something up needs no yes */
    if (!n->friends) *reason = "unavailable";
    else if (removed(n, ask->id)) *reason = "unpaired";
    else if (!asks) {
        /* "yes" only from whom an own device asked, "card" only between friends. */
        const tr_nearby_friend_list_t of = !strcmp(op, "yes") ? TR_NEARBY_ASKS : TR_NEARBY_FRIENDS;
        if (!theirs || !own || !(known(n, of, ask->id, theirs) || known(n, TR_NEARBY_FRIENDS, ask->id, theirs))) {
            return TR_NEARBY_TURN_AWAY;
        }
        *answer = message(n, NULL, NULL, NULL);
        return TR_NEARBY_LET_IN;
    } else if (no_room(n, ask->id, theirs)) *reason = "full";
    else if (v2 && !theirs) *reason = "invalid";
    else if (!v2 || !own) {
        return ask->relation == TR_NEARBY_FRIEND ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
    } else {
        const bool friends = ask->relation == TR_NEARBY_FRIEND || known(n, TR_NEARBY_FRIENDS, ask->id, theirs) ||
                             known(n, TR_NEARBY_ASKS, ask->id, theirs) ||
                             (tr_jv_get(ask->args, "token") && /* the one of a shown QR code */
                              tr_nearby_qr_take(&n->qr, TR_NEARBY_QR_FRIEND, tr_jv_str(tr_jv_get(ask->args, "token"), ""),
                                                tr_nearby_now_ms()));
        *answer = message(n, NULL, friends ? "friends" : "waiting", NULL);
        return TR_NEARBY_LET_IN;
    }
    return TR_NEARBY_TURN_AWAY;
}

static tr_nearby_friend_t entry_of(const tr_nearby_service_ask_t *ask, tr_card_t *card) {
    tr_nearby_friend_t d = {.since = (int64_t)time(NULL), .card = card};
    memcpy(d.id, ask->id, sizeof(d.id));
    snprintf(d.name, sizeof(d.name), "%s", ask->name[0] ? ask->name : "Lightsout");
    (void)tr_nearby_user_clean(ask->user, d.user);
    snprintf(d.type, sizeof(d.type), "%s", strcmp(ask->type, "phone") == 0 ? "phone" : "desktop");
    return d;
}

/* The tag of a channel: what is told, or the request that waits for our owner. */
static char g_told[] = "tell";
typedef struct {
    tr_nearby_friend_t who;
    tr_card_t card;
} pending_t;

/* The request is shown when the asker has closed, which it does once it stored its own side.
 * A "yes" that reached it before that would be turned away and never sent again. */
static bool hold(tr_nearby_channel_t *c, const tr_nearby_friend_t *who) {
    pending_t *p = malloc(sizeof(*p));
    if (!p) return false;
    p->who = *who;
    if (who->card) p->card = *who->card, p->who.card = &p->card;
    tr_nearby_channel_set_tag(c, p);
    return true;
}

/* Nothing is said over the channel: it was all in the request and its answer. */
static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    tr_nearby_t *n = user;
    const bool incoming = tr_nearby_channel_incoming(c);
    const char *op = op_of(ask);
    tr_card_t card;
    const bool have = their_card(incoming ? ask->args : answer, ask->id, &card);
    tr_nearby_friend_t d = entry_of(ask, have ? &card : NULL);
    const bool waiting = !strcmp(tr_jv_str(tr_jv_get(answer, "state"), ""), "waiting");
    bool saved = true, dropped = false;
    if (!strcmp(op, "ask") && waiting && incoming) {
        if (hold(c, &d)) return;
        saved = false;
    } else if (!strcmp(op, "ask") && waiting) {
        saved = tr_nearby_friends_request_add(n->friends, TR_NEARBY_ASKS, &d);
    } else if (!strcmp(op, "ask") || (incoming && (!strcmp(op, "yes") || !strcmp(op, "card")))) {
        saved = tr_nearby_friends_add(n->friends, &d);
    } else if (!incoming) {
        if (!strcmp(op, "card") && have) saved = tr_nearby_friends_add(n->friends, &d);
        tr_nearby_friends_told(n->friends, ask->id);
    } else {
        /* A "no" or an "end": the card only says who, and need not be there. */
        const char *keys[] = {ask->id, have ? card.id : NULL};
        for (size_t i = 0; i < 2 && keys[i]; ++i) {
            if (!strcmp(op, "no")) {
                (void)tr_nearby_friends_request_end(n->friends, TR_NEARBY_ASKS, keys[i]);
            } else {
                (void)tr_nearby_friends_request_end(n->friends, TR_NEARBY_ASKED, keys[i]);
                dropped = tr_nearby_friends_remove(n->friends, keys[i]) || dropped;
            }
        }
    }
    if (saved && !strcmp(op, "card") && have) {
        const tr_jv_t *srvs = tr_jv_get(incoming ? ask->args : answer, "servers");
        srv_got_fn got = NULL;
        void *u = NULL;
        if (srvs && find_srv_hook(n, NULL, &got, &u) && got) got(u, card.id, srvs);
    }
    tr_nearby_channel_close(c, saved ? "ended" : "unavailable"); /* before dropping, which would name another reason */
    if (dropped) tr_nearby_channel_drop_device(n, tr_nearby_channel_device(c));
    tr_nearby_devices_changed(n);
}

static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user, (void)c, (void)kind, (void)data, (void)len;
}

/* A device that will not take what we have to tell is not told again. */
static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) {
    tr_nearby_t *n = user;
    void *tag = tr_nearby_channel_tag(c);
    if (tag == g_told) {
        if (!strcmp(reason, "invalid") || !strcmp(reason, "unavailable")) {
            tr_nearby_friends_told(n->friends, tr_nearby_channel_device(c));
        }
    } else if (tag) {
        pending_t *p = tag;
        if (!removed(n, p->who.id)) (void)tr_nearby_friends_request_add(n->friends, TR_NEARBY_ASKED, &p->who);
        free(p);
        tr_nearby_devices_changed(n);
    }
}

bool tr_nearby_friend_service_add(tr_nearby_t *n) {
    const tr_nearby_service_t service = {.name = "friend", .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = n};
    tr_nearby_friends_set_own(n->friends, n->identity.id);
    return tr_nearby_service_add(n, &service);
}

/* ---- the owner's part ---- */

static bool listed(void *user, const char *id) {
    tr_nearby_target_t to;
    char name[64], type[8], who[64];
    return tr_nearby_target(user, id, &to, name, type, who);
}

/* `tag`: what is told, so that a refusal ends the telling. */
static void say(tr_nearby_t *n, const char *device, const char *op, void *tag) {
    char id[17], err[320];
    char *args = message(n, op, NULL, NULL);
    if (args) (void)tr_nearby_channel_open(n, device, "friend", args, tag, id, err, sizeof(err));
    free(args);
}

/* A listed device of a friend, or NULL. */
static const char *in_reach(tr_nearby_t *n, const tr_nearby_friend_t *e) {
    if (listed(n, e->id) && !removed(n, e->id)) return e->id;
    for (size_t i = 0; e->card && i < e->card->count; ++i) {
        const char *id = e->card->devices[i];
        if (strcmp(id, n->identity.id) && !tr_nearby_trusts(n, id) && !removed(n, id) && listed(n, id)) return id;
    }
    return NULL;
}

void tr_nearby_friends_flush(tr_nearby_t *n) {
    if (!n->friends) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    tr_nearby_tell_t due[TR_NEARBY_CHANNELS_PER_DEVICE];
    size_t count = tr_nearby_friends_due(n->friends, (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + 1, due,
                                         sizeof(due) / sizeof(due[0]), listed, n);
    for (size_t i = 0; i < count; ++i) say(n, due[i].id, due[i].op, g_told);
    tr_card_t mine;
    if (!my_card(n, &mine)) return;
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    count = tr_nearby_friends_list(n->friends, list);
    /* Also with a card: a device the friend pairs later is learned this way. */
    for (size_t i = 0; i < count; ++i) {
        const char *to = in_reach(n, &list[i]);
        if (to && tr_nearby_friends_card_due(n->friends, list[i].id)) say(n, to, "card", NULL);
    }
    tr_nearby_friends_list_free(list, count);
}

/* Every device of the person, but for ours. */
static void tell_person(tr_nearby_t *n, const char *op, const char *device, const tr_card_t *card) {
    for (size_t i = 0; card && i < card->count; ++i) {
        const char *id = card->devices[i];
        if (strcmp(id, device) && strcmp(id, n->identity.id) && !tr_nearby_trusts(n, id)) {
            tr_nearby_friends_tell(n->friends, op, id, card->id);
        }
    }
    tr_nearby_friends_tell(n->friends, op, device, card ? card->id : "");
}

/* Ends a request, or the friendship, and tells the person. */
static bool finish(tr_nearby_t *n, tr_nearby_friend_list_t of, const char *key, const char *op, bool accept) {
    tr_nearby_friend_t e;
    tr_card_t card;
    if (!n->friends || !tr_nearby_friends_request_find(n->friends, of, key, &e)) return false;
    const tr_card_t *theirs = tr_nearby_friends_card(n->friends, of, key, &card) ? &card : NULL;
    if (accept) {
        if (no_room(n, e.id, theirs)) return false;
        tr_nearby_friend_t d = e;
        d.card = (tr_card_t *)theirs;
        d.since = (int64_t)time(NULL);
        if (!tr_nearby_friends_add(n->friends, &d)) return false;
    } else if (of == TR_NEARBY_FRIENDS) {
        if (!tr_nearby_friends_remove(n->friends, key)) return false;
        for (size_t i = 0; theirs && i < theirs->count; ++i) tr_nearby_channel_drop_device(n, theirs->devices[i]);
        tr_nearby_channel_drop_device(n, e.id);
    } else if (!tr_nearby_friends_request_end(n->friends, of, key)) {
        return false;
    }
    tell_person(n, op, e.id, theirs);
    tr_nearby_devices_changed(n);
    tr_nearby_friends_flush(n);
    return true;
}

bool tr_nearby_friend_accept(tr_nearby_t *n, const char *key) {
    return finish(n, TR_NEARBY_ASKED, key, "yes", true);
}

bool tr_nearby_friend_refuse(tr_nearby_t *n, const char *key) {
    return finish(n, TR_NEARBY_ASKED, key, "no", false);
}

bool tr_nearby_friend_cancel(tr_nearby_t *n, const char *key) {
    return finish(n, TR_NEARBY_ASKS, key, "end", false);
}

bool tr_nearby_friend_end(tr_nearby_t *n, const char *key) {
    return finish(n, TR_NEARBY_FRIENDS, key, "end", false);
}

static bool ask_with(tr_nearby_t *n, const char *device_id, const char *token, char out_id[17], char *err,
                     size_t err_cap) {
    const char *why = NULL;
    if (!n->friends) why = "Friends are not available.";
    else if (tr_nearby_trusts(n, device_id)) why = "That is already one of your devices.";
    else if (removed(n, device_id)) why = "You removed that device. Allow it again first.";
    else if (no_room(n, device_id, NULL)) why = "You already have 64 friends. Remove one and try again.";
    char *args = why ? NULL : message(n, "ask", NULL, token);
    if (!why && !args) why = "Not enough memory.";
    if (!why) {
        const bool ok = tr_nearby_channel_open(n, device_id, "friend", args, NULL, out_id, err, err_cap);
        free(args);
        return ok;
    }
    out_id[0] = '\0';
    if (err_cap) snprintf(err, err_cap, "%s", why);
    return false;
}

bool tr_nearby_friend_ask(tr_nearby_t *n, const char *device_id, char out_id[17], char *err, size_t err_cap) {
    return ask_with(n, device_id, NULL, out_id, err, err_cap);
}

bool tr_nearby_friend_ask_code(tr_nearby_t *n, const char *device_id, const char *token, char out_id[17], char *err,
                               size_t err_cap) {
    return ask_with(n, device_id, token, out_id, err, err_cap);
}
