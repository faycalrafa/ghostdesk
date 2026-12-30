/* Whom to look for over the Internet (friends, own devices, a search by hand), the DHT lookups, and
 * knocks and their answers. */

#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_dir.h"
#include "gd_net.h"

#include "nearby/tr_nearby_text.h"
#include "nearby/tr_reach.h"

#include <openssl/rand.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SOURCES_MS 2000
#define TICK_MS 500
#define LOOKUP_MS (15 * 60 * 1000)
#define LOOKUP_SPREAD_MS (4 * 60 * 1000)
#define LOOKUP_AGAIN_MS 60000 /* wanted, and not found */
#define WANTED_MS 60000
#define SEARCH_MS 120000
#define KNOCK_FIRST_MS 30000
#define RELAY_FIRST_MS 1000
#define DIRECT_FIRST_MS 4000 /* so long a meeting without a relay is left alone when ours comes later */
#define KNOCK_LONGEST_MS (5 * 60 * 1000)
#define MEETING_MS 13000
#define HERE_WAIT_MS 5000

/* ---- targets ---- */

net_target_t *gd_net_target_by_id(struct gd_net *net, const char *id) {
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (t->used && t->kind != NET_FIND && strcmp(t->id, id) == 0) return t;
    }
    return NULL;
}

static net_target_t *slot(struct gd_net *net) {
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (!t->used && !t->looking) {
            memset(t, 0, sizeof(*t));
            t->net = net;
            return t;
        }
    }
    return NULL;
}

static void put_target(struct gd_net *net, int kind, const char *id, const char *person, const char *user,
                       const char *name) {
    if (!user[0] || !id[0] || strcmp(id, net->n->identity.id) == 0) return;
    net_target_t *t = gd_net_target_by_id(net, id);
    if (t && t->present) return; /* the first source counts: own, then friend, then asked */
    if (!t || strcmp(t->user, user) != 0) {
        if (!t && !(t = slot(net))) return;
        if (!gd_net_keys(user, id, &t->keys)) return;
        t->used = true;
        snprintf(t->id, sizeof(t->id), "%s", id);
        snprintf(t->code, sizeof(t->code), "%.16s", id);
        snprintf(t->user, sizeof(t->user), "%s", user);
        t->has_record = false;
        t->lookup_ms = 0;
    }
    t->kind = kind;
    t->present = true;
    snprintf(t->person, sizeof(t->person), "%s", person);
    if (name[0] && !t->name[0]) snprintf(t->name, sizeof(t->name), "%s", name);
}

/* Own devices, friends with every device on their card, and whom we asked. */
static void sources(struct gd_net *net, int64_t now) {
    for (size_t i = 0; i < NET_TARGETS; ++i) net->target[i].present = false;
    tr_nearby_paired_t *paired = calloc(TR_NEARBY_PAIRED_MAX, sizeof(*paired));
    size_t count = paired ? tr_nearby_trust_list(net->trust, paired) : 0;
    for (size_t i = 0; i < count; ++i) {
        put_target(net, NET_OWN, paired[i].id, "", net->own_user, paired[i].name);
    }
    if (paired) lo_wipe(paired, TR_NEARBY_PAIRED_MAX * sizeof(*paired));
    free(paired);
    tr_nearby_friends_t *friends = tr_nearby_friends_of(net->n);
    tr_nearby_friend_t *list = calloc(TR_NEARBY_FRIENDS_MAX, sizeof(*list));
    count = list ? tr_nearby_friends_list(friends, list) : 0;
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_friend_t *f = &list[i];
        put_target(net, NET_FRIEND, f->id, f->person, f->user, f->name);
        for (size_t k = 0; f->card && k < f->card->count; ++k) {
            put_target(net, NET_FRIEND, f->card->devices[k], f->person, f->user, f->name);
        }
    }
    tr_nearby_friends_list_free(list, count);
    free(list);
    tr_nearby_friend_t *asks = calloc(TR_NEARBY_REQUESTS_MAX, sizeof(*asks));
    count = asks ? tr_nearby_friends_requests(friends, TR_NEARBY_ASKS, asks) : 0;
    for (size_t i = 0; i < count; ++i) {
        put_target(net, NET_ASKS, asks[i].id, asks[i].person, asks[i].user, asks[i].name);
        net_target_t *t = gd_net_target_by_id(net, asks[i].id);
        if (t && t->kind == NET_ASKS) t->wanted_ms = now + WANTED_MS;
    }
    free(asks);
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (t->used && (t->kind == NET_FIND ? now >= t->wanted_ms : !t->present)) t->used = false;
    }
}

net_target_t *gd_net_target_search(struct gd_net *net, const char *user, const char *code, const lo_record_t *first) {
    net_target_t *t = NULL;
    for (size_t i = 0; i < NET_TARGETS && !t; ++i) {
        net_target_t *o = &net->target[i];
        if (o->used && o->kind == NET_FIND && strcmp(o->code, code) == 0 && tr_nearby_user_equal(o->user, user)) t = o;
    }
    if (!t) {
        if (!(t = slot(net)) || !gd_net_keys(user, code, &t->keys)) return NULL;
        t->used = true;
        t->kind = NET_FIND;
        snprintf(t->code, sizeof(t->code), "%s", code);
        snprintf(t->user, sizeof(t->user), "%s", user);
    }
    t->found = 0;
    t->has_record = false;
    t->answered_ms = t->lookup_ms = t->knock_ms = t->delay_ms = 0;
    t->wanted_ms = tr_nearby_now_ms() + SEARCH_MS;
    if (first) {
        snprintf(t->id, sizeof(t->id), "%s", first->id);
        memcpy(t->ep, first->ep, sizeof(t->ep));
        t->ep_count = first->ep_count;
        t->has_record = true;
        for (int i = 0; i < first->node_count; ++i) {
            net_target_t *node = gd_net_target_by_id(net, first->node[i].id);
            if (!node) continue;
            node->node = true;
            node->wanted_ms = t->wanted_ms;
        }
    }
    net->people_ms = 0;
    return t;
}

/* ---- lookups ---- */

static void mark_node(struct gd_net *net, const char *id) {
    net_target_t *t = gd_net_target_by_id(net, id);
    if (t) t->node = true;
}

static void looked_up(void *user, const lo_dht_result_t *result) {
    net_target_t *t = user;
    struct gd_net *net = t->net;
    t->looking = false;
    lo_record_t r;
    lo_signer_t signer = gd_net_signer(net);
    bool ok = result->value &&
              lo_record_open(result->value, result->len, t->keys.seal, NULL, (int64_t)time(NULL), &signer, &r) &&
              (t->id[0] ? strcmp(r.id, t->id) == 0 : strncmp(r.id, t->code, 16) == 0);
    if (!ok) {
        if (t->kind == NET_FIND && !t->found && !t->has_record) t->found = -1;
        else if (t->wanted_ms > tr_nearby_now_ms()) t->lookup_ms = tr_nearby_now_ms() + LOOKUP_AGAIN_MS;
        pthread_cond_broadcast(&net->cond);
        return;
    }
    memcpy(t->ep, r.ep, sizeof(t->ep));
    t->ep_count = r.ep_count;
    t->has_record = true;
    snprintf(t->id, sizeof(t->id), "%s", r.id);
    for (int i = 0; i < r.node_count; ++i) {
        if (strcmp(r.node[i].id, r.id) == 0) t->node = true;
        else mark_node(net, r.node[i].id);
    }
    net->people_ms = 0;
}

/* ---- knocks ---- */

/* A knock or a here for the device `id`, sealed with its keys: to its relays key and, for a knock
 * or an answer, to its DHT item. */
void gd_net_send_record(struct gd_net *net, const char *what, const lo_find_t *keys, const char *id,
                        const uint8_t n[8], const uint8_t *l_opt, bool item) {
    lo_record_t r = {.at = (int64_t)time(NULL)};
    snprintf(r.t, sizeof(r.t), "%s", what);
    memcpy(r.n, n, 8);
    if (strcmp(what, "ways") == 0 && l_opt) {
        memcpy(r.l, l_opt, 8);
        r.w = 0;
    } else {
        r.w = 1;
    }
    snprintf(r.id, sizeof(r.id), "%s", net->n->identity.id);
    uint8_t *der = NULL;
    int len = i2d_PUBKEY(net->n->identity.key, &der);
    if (len >= 65) memcpy(r.key, der + len - 65, 65);
    OPENSSL_free(der);
    r.ep_count = gd_net_endpoints(net, r.ep);
    snprintf(r.name, sizeof(r.name), "%s", tr_nearby_name(net->n));
    snprintf(r.user, sizeof(r.user), "%s", net->own_user);
    uint8_t nonce[24], sealed[LO_DHT_VALUE_MAX];
    if (RAND_bytes(nonce, sizeof(nonce)) != 1) return;
    lo_signer_t signer = gd_net_signer(net);
    size_t made = lo_record_seal(&r, id, &signer, keys->seal, nonce, sealed, sizeof(sealed));
    if (!made) return;
    gd_net_post(net, LO_NOSTR_KNOCK, keys->nostr_public, sealed, made);
    if (item) (void)lo_net_dht_put(net->lo, keys->sign_seed, "knock", sealed, made, r.at, NULL, NULL);
}

static void knock(struct gd_net *net, net_target_t *t, int64_t now) {
    uint8_t n[8];
    if (RAND_bytes(n, sizeof(n)) != 1) return;
    net_link_t *l = gd_net_link_new(net, n, t->id, true);
    if (!l) return;
    snprintf(l->name, sizeof(l->name), "%s", t->name);
    snprintf(l->user, sizeof(l->user), "%s", t->user);
    if (t->has_record) {
        lo_record_t r = {.ep_count = t->ep_count};
        memcpy(r.ep, t->ep, sizeof(r.ep));
        gd_net_link_meet(net, l, &r);
    }
    l->plain = !gd_net_relay_ready(net);
    gd_net_send_record(net, "knock", &t->keys, t->id, n, NULL, true);
    t->delay_ms = t->delay_ms ? t->delay_ms * 2 : KNOCK_FIRST_MS;
    if (t->delay_ms > KNOCK_LONGEST_MS) t->delay_ms = KNOCK_LONGEST_MS;
    t->knock_ms = now + t->delay_ms;
}

/* Who may reach us: with `paired` our own devices and friends, with `nobody` none. */
static bool answers(struct gd_net *net, const char *id) {
    tr_nearby_who_t who = tr_nearby_trust_who(net->trust);
    if (who == TR_NEARBY_WHO_NOBODY) return false;
    const net_target_t *t = gd_net_target_by_id(net, id);
    return who == TR_NEARBY_WHO_EVERYONE || t || tr_nearby_trusts(net->n, id) || tr_nearby_is_friend(net->n, id);
}

static bool ep_public_v4(const lo_addr_t *a) {
    if (!a || !a->port) return false;
    const uint8_t *p = a->ip;
    if (p[0] == 0 || p[0] == 10 || p[0] == 127 || p[0] >= 224) return false;
    if ((p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168)) return false;
    return !(p[0] == 169 && p[1] == 254) && !(p[0] == 100 && (p[1] & 0xc0) == 64);
}

static net_link_t *link_of(struct gd_net *net, const uint8_t n[8]) {
    for (size_t i = 0; i < NET_LINKS; ++i) {
        if (net->link[i].used && !net->link[i].dead && memcmp(net->link[i].n, n, 8) == 0) return &net->link[i];
    }
    return NULL;
}

/* Answers the knocks whose time has come, and knocks again where the first one came before our relay. */
static void answer_due(struct gd_net *net, int64_t now) {
    const bool ready = gd_net_relay_ready(net);
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (!l->used || l->dead) continue;
        if (l->here_ms && (ready || now >= l->here_ms)) {
            l->here_ms = 0;
            lo_find_t keys;
            lo_record_t r = {.ep_count = l->ep_count};
            memcpy(r.ep, l->ep, sizeof(r.ep));
            if (!gd_net_keys(l->user, l->id, &keys)) continue;
            gd_net_link_meet(net, l, &r);
            gd_net_send_record(net, "here", &keys, l->id, l->n, NULL, true);
            lo_wipe(&keys, sizeof(keys));
        } else if (l->plain && ready && !l->stream && now - l->made_ms >= DIRECT_FIRST_MS) {
            net_target_t *t = gd_net_target_by_id(net, l->id);
            gd_net_link_drop(l);
            if (t) t->knock_ms = t->delay_ms = 0;
            net->people_ms = 0;
        }
    }
}

void gd_net_people_heard(struct gd_net *net, const uint8_t *sealed, size_t len) {
    lo_record_t r;
    lo_signer_t signer = gd_net_signer(net);
    if (!lo_net_knock_open(net->lo, tr_nearby_now_ms(), sealed, len, net->own.seal, net->n->identity.id, &signer,
                           &r)) {
        return;
    }
    char name[64], user[TR_NEARBY_USER_CAP];
    tr_nearby_display_name(r.name, name, sizeof(name));
    if (!tr_nearby_user_clean(r.user, user) || strcmp(r.id, net->n->identity.id) == 0) return;
    gd_net_relay_allow_eps(net, r.ep, (size_t)r.ep_count);
    if (strcmp(r.t, "ways") == 0) {
        net_link_t *wl = link_of(net, r.l);
        if (wl && wl->stream && !wl->dead && strcmp(wl->id, r.id) == 0) {
            lo_addr_t ways[LO_EP_MAX * 2];
            size_t wn = 0;
            bool local_ok = gd_net_test_servers() != NULL;
            for (int i = 0; i < r.ep_count && wn < LO_EP_MAX * 2; ++i) ways[wn++] = r.ep[i];
            if (net->relay.slot > 0) {
                for (int i = 0; i < r.ep_count && wn < LO_EP_MAX * 2; ++i) {
                    if (r.ep[i].via != 0 || !r.ep[i].port) continue;
                    if (!local_ok && !ep_public_v4(&r.ep[i])) continue;
                    lo_addr_t via_r = r.ep[i];
                    via_r.via = (uint8_t)net->relay.slot;
                    ways[wn++] = via_r;
                }
            }
            lo_stream_ways(wl->stream, ways, wn);
        }
        return;
    }
    net_link_t *l = link_of(net, r.n);
    if (strcmp(r.t, "knock") == 0) {
        lo_find_t keys;
        if (l || !answers(net, r.id) || !gd_net_keys(user, r.id, &keys)) return;
        gd_net_relay_need(net);
        if ((l = gd_net_link_new(net, r.n, r.id, false))) {
            snprintf(l->name, sizeof(l->name), "%s", name);
            snprintf(l->user, sizeof(l->user), "%s", user);
            l->peer_many = r.w != 0;
            l->ep_count = r.ep_count <= LO_EP_MAX ? r.ep_count : LO_EP_MAX;
            memcpy(l->ep, r.ep, (size_t)l->ep_count * sizeof(l->ep[0]));
            /* Our relay's address belongs into the answer: it gets a moment to come. */
            l->here_ms = tr_nearby_now_ms() + (gd_net_relay_wait(net) ? RELAY_FIRST_MS : 0);
            answer_due(net, tr_nearby_now_ms());
        }
        lo_wipe(&keys, sizeof(keys));
        return;
    }
    if (!l || !l->knocker || strcmp(l->id, r.id) != 0) return;
    snprintf(l->name, sizeof(l->name), "%s", name);
    snprintf(l->user, sizeof(l->user), "%s", user);
    l->answered = true;
    size_t at = 0; /* its own place, or the oldest */
    for (size_t i = 0; i < NET_KNOCKED; ++i) {
        if (strcmp(net->knocked[i].id, l->id) == 0) {
            at = i;
            break;
        }
        if (net->knocked[i].ms < net->knocked[at].ms) at = i;
    }
    snprintf(net->knocked[at].id, sizeof(net->knocked[at].id), "%s", l->id);
    net->knocked[at].ms = tr_nearby_now_ms();
    if (!l->stream) {
        l->peer_many = r.w != 0;
        gd_net_link_meet(net, l, &r);
    }
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (!t->used || strcmp(t->id, r.id) != 0) continue;
        snprintf(t->name, sizeof(t->name), "%s", name);
        if (!t->answered_ms) t->answered_ms = tr_nearby_now_ms();
    }
}

/* ---- the clock ---- */

static const tr_nearby_device_t *listed(const tr_nearby_device_t *list, size_t count, const char *id) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, id) == 0) return &list[i];
    }
    return NULL;
}

static bool linking(const struct gd_net *net, const char *id) {
    for (size_t i = 0; i < NET_LINKS; ++i) {
        if (net->link[i].used && !net->link[i].dead && strcmp(net->link[i].id, id) == 0) return true;
    }
    return false;
}

static void look(struct gd_net *net, int64_t now) {
    tr_nearby_device_t *list = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*list));
    if (!list) return;
    size_t count = tr_nearby_devices(net->n, list, TR_NEARBY_DEVICES_MAX), looking = 0, relays = 0, resolving = 0;
    tr_reach_peer_t peers[16];
    size_t peer_count = tr_reach_peers(net->n, peers, 16);
    for (size_t i = 0; i < peer_count; ++i) {
        if (peers[i].node) mark_node(net, peers[i].id);
    }
    for (size_t i = 0; i < net->ws_count; ++i) relays += gd_net_ws_open(net->ws[i]);
    for (size_t i = 0; i < NET_SERVERS; ++i) resolving += net->server[i].name != NULL;
    for (size_t i = 0; i < NET_TARGETS; ++i) looking += net->target[i].looking;
    bool ready = !resolving && now - net->since_ms > 1000; /* the start nodes are known */
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (!t->used) continue;
        const tr_nearby_device_t *d = t->id[0] ? listed(list, count, t->id) : NULL;
        if (t->kind == NET_FIND && !t->found) {
            if (d && d->name[0]) snprintf(t->name, sizeof(t->name), "%s", d->name);
            if (d || (t->answered_ms && now - t->answered_ms >= HERE_WAIT_MS)) {
                t->found = 1;
                pthread_cond_broadcast(&net->cond);
            }
        }
        if (d) { /* a way there: nothing to do */
            t->delay_ms = t->knock_ms = 0;
            continue;
        }
        if (t->kind == NET_FIND && t->found < 0) continue;
        if (ready && !t->looking && now >= t->lookup_ms && looking < NET_LOOKUPS) {
            uint32_t spread = 0;
            (void)RAND_bytes((uint8_t *)&spread, sizeof(spread));
            if (lo_net_dht_get(net->lo, t->keys.sign_public, "ep", looked_up, t)) {
                t->looking = true;
                looking++;
                t->lookup_ms = now + LOOKUP_MS - LOOKUP_SPREAD_MS / 2 + spread % LOOKUP_SPREAD_MS;
            }
        }
        bool wanted = t->wanted_ms > now || t->node;
        if (wanted && !d && !linking(net, t->id)) gd_net_relay_need(net);
        bool known = t->id[0] && (t->kind != NET_FIND || t->has_record);
        bool srv_open = gd_dir_any_server_open(net->dir);
        /* The record says where to send; without one we wait for its lookup unless a server is connected (R23). */
        bool looked = t->has_record || srv_open || (ready && !t->looking);
        if (wanted && known && looked && now >= t->knock_ms && !linking(net, t->id) &&
            (relays || srv_open || now - net->since_ms > 5000)) {
            if (gd_net_relay_wait(net)) {
                if (!t->relay_wait) {
                    t->relay_wait = true;
                    t->relay_wait_ms = now + 1000;
                    gd_net_relay_need(net);
                }
                if (now < t->relay_wait_ms) continue;
            }
            t->relay_wait = false;
            knock(net, t, now);
        }
    }
    free(list);
}

void gd_net_people_tick(struct gd_net *net, int64_t now) {
    if (now >= net->sources_ms) {
        net->sources_ms = now + SOURCES_MS;
        sources(net, now);
    }
    answer_due(net, now);
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (!l->used || l->dead || !l->knocker || l->stream || l->answered || now < l->resend_ms ||
            now - l->made_ms >= MEETING_MS - 1000) {
            continue;
        }
        l->resend_ms = now + NET_RESEND_MS;
        for (size_t k = 0; k < NET_TARGETS; ++k) {
            net_target_t *t = &net->target[k];
            if (!t->used || strcmp(t->id, l->id) != 0) continue;
            gd_net_send_record(net, "knock", &t->keys, t->id, l->n, NULL, false);
            break;
        }
    }
    if (now >= net->people_ms) {
        net->people_ms = now + TICK_MS;
        look(net, now);
    }
}

/* ---- from other threads ---- */

bool gd_net_want(gd_net_t *net, const char *id) {
    if (!net || !id || !id[0]) return false;
    bool any = false, news = false;
    pthread_mutex_lock(&net->mu);
    int64_t now = tr_nearby_now_ms();
    if (net->active) sources(net, now);
    for (size_t i = 0; net->active && i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (!t->used || t->kind == NET_FIND || (strcmp(t->id, id) != 0 && strcmp(t->person, id) != 0)) continue;
        news = news || t->wanted_ms <= now;
        t->wanted_ms = now + WANTED_MS;
        any = true;
    }
    pthread_mutex_unlock(&net->mu);
    if (news) gd_net_wake(net);
    return any;
}
