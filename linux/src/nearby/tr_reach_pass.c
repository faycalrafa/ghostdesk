#define TR_NEARBY_INTERNAL
#define TR_REACH_INTERNAL
#include "tr_reach.h"
#include "tr_nearby_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* For others: the list of who can be reached through us, passing a stream on, and the speed
 * limit for strangers (R3). Also the streams that come over the Internet (R3 c). */

#define LIST_EVERY_MS 2000

/* Streams this channel asked to be passed on for a stranger. */
static int limited_count(const reach_link_t *l) {
    int count = 0;
    for (int i = 0; i < REACH_STREAMS_MAX; ++i) {
        const reach_stream_t *st = &l->st[i];
        count += st->state != REACH_FREE && st->limited && (st->s & 1) != (l->next_s & 1);
    }
    return count;
}

/* `from_close`, `to_close`: that end is an own device or a friend. */
void tr_reach_pass_locked(reach_link_t *from, uint32_t s, const char *to, bool from_close, bool to_close) {
    struct tr_reach *r = from->r;
    bool close_ones = from_close && to_close;
    const char *why = NULL;
    reach_link_t *next = tr_reach_link_locked(r, to);
    int a = tr_reach_slot_locked(from), b = next ? tr_reach_slot_locked(next) : -1;
    if (!r->node && !close_ones) why = "limit"; /* no node: only between our own and friends */
    else if (!next || next == from) why = "gone";
    else if (a < 0 || b < 0 || (!close_ones && limited_count(from) >= REACH_STRANGER_STREAMS)) why = "limit";
    if (why) {
        tr_reach_say_locked(from, "shut", s, "why", why);
        return;
    }
    uint32_t onward = next->next_s;
    next->next_s += 2;
    from->st[a] = (reach_stream_t){
        .state = REACH_OPENING, .s = s, .fd = -1, .other = next, .other_at = b, .limited = !close_ones};
    next->st[b] = (reach_stream_t){
        .state = REACH_OPENING, .s = onward, .fd = -1, .other = from, .other_at = a, .limited = !close_ones};
    tr_reach_say_locked(next, "open", onward, "from", from->device);
    memcpy(r->passed_from, from->device, sizeof(r->passed_from));
}

/* How many of `want` bytes may go now, for both directions of what `l` asked for. */
size_t tr_reach_tokens_locked(reach_link_t *l, size_t want) {
    int64_t now = tr_nearby_now_ms(), passed = now - l->tokens_ms;
    if (passed > 0) {
        size_t more = passed >= 1000 ? REACH_STRANGER_RATE : (size_t)passed * REACH_STRANGER_RATE / 1000;
        l->tokens = l->tokens + more > REACH_CHUNK ? REACH_CHUNK : l->tokens + more;
        l->tokens_ms = now;
    }
    size_t got = want < l->tokens ? want : l->tokens;
    if (got < 1024 && got < want) return 0; /* not worth a packet */
    l->tokens -= got;
    return got;
}

/* ---- the list ---- */

void tr_reach_send_lists(struct tr_reach *r) {
    int64_t now = tr_nearby_now_ms();
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        reach_link_t *l = r->links[i];
        if (!l || l->dead || l->dup || l->far || (l->listed_ms && now - l->listed_ms < LIST_EVERY_MS)) continue;
        tr_jb_t jb;
        tr_jb_init(&jb, 512);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "list");
        tr_jb_kv_arr_begin(&jb, "devices");
        size_t count = 0;
        for (size_t k = 0; k < REACH_LINKS_MAX && count < REACH_CLAIMS_MAX; ++k) {
            const reach_link_t *o = r->links[k];
            if (!o || o == l || o->dead || o->dup || o->far || !o->all) continue;
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "id", o->device);
            tr_jb_kv_str(&jb, "name", o->name);
            tr_jb_kv_str(&jb, "user", o->user);
            tr_jb_kv_str(&jb, "type", o->type);
            tr_jb_kv_bool(&jb, "node", o->node);
            tr_jb_obj_end(&jb);
            count++;
        }
        /* A node also lists what other nodes saw. */
        for (size_t k = 0; r->node && k < r->registry_count && count < REACH_CLAIMS_MAX; ++k) {
            const tr_reach_peer_t *e = &r->registry[k];
            if (strcmp(e->id, l->device) == 0 || tr_reach_link_locked(r, e->id)) continue;
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "id", e->id);
            tr_jb_kv_str(&jb, "name", e->name);
            tr_jb_kv_str(&jb, "user", e->user);
            tr_jb_kv_str(&jb, "type", e->type);
            tr_jb_kv_bool(&jb, "node", false);
            tr_jb_obj_end(&jb);
            count++;
        }
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
        size_t len = 0;
        char *json = tr_jb_take(&jb, &len);
        uint64_t hash = 14695981039346656037u;
        for (size_t k = 0; json && k < len; ++k) hash = (hash ^ (uint8_t)json[k]) * 1099511628211u;
        if (json && hash != l->list_hash &&
            tr_nearby_channel_send(l->ch, TR_NEARBY_PACKET_JSON, json, len, false)) {
            l->list_hash = hash;
            l->listed_ms = now;
        }
        free(json);
    }
    pthread_mutex_unlock(&r->mu);
}

void tr_reach_take_list(struct tr_reach *r, tr_nearby_channel_t *c, const tr_jv_t *devices) {
    reach_claim_t *next = calloc(REACH_CLAIMS_MAX, sizeof(*next));
    if (!next || !tr_jv_is_arr(devices)) {
        free(next);
        return;
    }
    size_t count = 0;
    for (size_t i = 0; i < tr_jv_len(devices) && count < REACH_CLAIMS_MAX; ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        const char *id = tr_jv_str(tr_jv_get(d, "id"), "");
        char code[TR_NEARBY_CODE_LEN + 1];
        if (!tr_nearby_code(id, code) || strcmp(id, r->n->identity.id) == 0) continue;
        reach_claim_t *k = &next[count++];
        snprintf(k->id, sizeof(k->id), "%s", id);
        tr_nearby_display_name(tr_jv_str(tr_jv_get(d, "name"), ""), k->name, sizeof(k->name));
        (void)tr_nearby_user_clean(tr_jv_str(tr_jv_get(d, "user"), ""), k->user);
        snprintf(k->type, sizeof(k->type), "%s",
                 strcmp(tr_jv_str(tr_jv_get(d, "type"), ""), "phone") == 0 ? "phone" : "desktop");
        k->node = tr_jv_bool(tr_jv_get(d, "node"), false);
    }
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_of_locked(r, c);
    if (l) {
        for (size_t i = 0; i < count; ++i) {
            for (size_t k = 0; k < l->claim_count; ++k) {
                if (strcmp(next[i].id, l->claims[k].id) != 0) continue;
                next[i].proved = l->claims[k].proved;
                next[i].tried_ms = l->claims[k].tried_ms;
            }
        }
        memcpy(l->claims, next, count * sizeof(*next));
        l->claim_count = count;
    }
    pthread_mutex_unlock(&r->mu);
    free(next);
}

/* ---- for the node (R7) ---- */

size_t tr_reach_peers(tr_nearby_t *n, tr_reach_peer_t *out, size_t cap) {
    struct tr_reach *r = n->reach;
    if (!r) return 0;
    size_t count = 0;
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX && count < cap; ++i) {
        const reach_link_t *l = r->links[i];
        if (!l || l->dead || l->dup) continue;
        tr_reach_peer_t *p = &out[count++];
        *p = (tr_reach_peer_t){.node = l->node, .all = l->all};
        memcpy(p->id, l->device, sizeof(p->id));
        memcpy(p->name, l->name, sizeof(p->name));
        memcpy(p->user, l->user, sizeof(p->user));
        memcpy(p->type, l->type, sizeof(p->type));
    }
    pthread_mutex_unlock(&r->mu);
    return count;
}

void tr_reach_registry(tr_nearby_t *n, const tr_reach_peer_t *list, size_t count) {
    struct tr_reach *r = n->reach;
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->registry_count = count < 64 ? count : 64;
    if (r->registry_count) memcpy(r->registry, list, r->registry_count * sizeof(*list));
    pthread_mutex_unlock(&r->mu);
}

void tr_reach_nodes(tr_nearby_t *n, const char (*ids)[TR_NEARBY_ID_LEN + 1], size_t count) {
    struct tr_reach *r = n->reach;
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->node_count = count < 16 ? count : 16;
    if (r->node_count) memcpy(r->nodes, ids, r->node_count * sizeof(ids[0]));
    pthread_mutex_unlock(&r->mu);
}

bool tr_reach_passed(tr_nearby_t *n, char from[TR_NEARBY_ID_LEN + 1]) {
    struct tr_reach *r = n->reach;
    if (!r) return false;
    pthread_mutex_lock(&r->mu);
    bool passed = r->passed_from[0] != '\0';
    memcpy(from, r->passed_from, sizeof(r->passed_from));
    r->passed_from[0] = '\0';
    pthread_mutex_unlock(&r->mu);
    return passed;
}

size_t tr_reach_passing(tr_nearby_t *n, tr_reach_pass_t *out, size_t cap) {
    struct tr_reach *r = n ? n->reach : NULL;
    if (!r || !out || !cap) return 0;
    size_t count = 0;
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX && count < cap; ++i) {
        const reach_link_t *l = r->links[i];
        if (!l || l->dead || l->dup) continue;
        for (int s = 0; s < REACH_STREAMS_MAX && count < cap; ++s) {
            const reach_stream_t *st = &l->st[s];
            if (st->state != REACH_OPEN || !st->other || (st->s & 1) == (l->next_s & 1)) continue;
            const reach_stream_t *p = &st->other->st[st->other_at];
            tr_reach_pass_t *row = &out[count++];
            memcpy(row->from, l->device, sizeof(row->from));
            memcpy(row->to, st->other->device, sizeof(row->to));
            row->bytes = st->bytes + p->bytes;
        }
    }
    pthread_mutex_unlock(&r->mu);
    return count;
}

/* ---- datagrams ---- */

void tr_reach_dgram_listen(tr_nearby_t *n, tr_reach_dgram_fn fn, void *user) {
    struct tr_reach *r = n->reach;
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->dgram_fn = fn;
    r->dgram_user = user;
    pthread_mutex_unlock(&r->mu);
}

bool tr_reach_dgram_open(tr_nearby_t *n, const char *to, int64_t deadline) {
    struct tr_reach *r = n->reach;
    if (!r) return false;
    char through[TR_NEARBY_ID_LEN + 1] = "";
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, to);
    if (d) snprintf(through, sizeof(through), "%s", d->routes[TR_NEARBY_REACH].via);
    pthread_mutex_unlock(&n->mu);
    pthread_mutex_lock(&r->mu);
    if (tr_reach_link_locked(r, to)) through[0] = '\0'; /* its own channel */
    pthread_mutex_unlock(&r->mu);
    return tr_reach_dgram_dial(n, through, to, deadline);
}

bool tr_reach_dgram_send(tr_nearby_t *n, const char *to, const uint8_t *data, size_t len) {
    struct tr_reach *r = n->reach;
    if (!r || !len || len > REACH_DGRAM_MAX) return false;
    uint8_t frame[4 + REACH_DGRAM_MAX];
    memcpy(frame + 4, data, len);
    pthread_mutex_lock(&r->mu);
    reach_link_t *link = NULL;
    uint32_t s = 0;
    bool ours = false;
    for (size_t k = 0; k < REACH_LINKS_MAX && !ours; ++k) {
        reach_link_t *l = r->links[k];
        for (int i = 0; l && !l->dead && i < REACH_STREAMS_MAX && !ours; ++i) {
            const reach_stream_t *st = &l->st[i];
            if (st->state != REACH_OPEN || !st->dgram || st->gone || strcmp(st->peer, to) != 0) continue;
            link = l;
            s = st->s;
            ours = (st->s & 1) == (l->next_s & 1);
        }
    }
    if (link) {
        for (int i = 0; i < 4; ++i) frame[i] = (uint8_t)(s >> (24 - 8 * i));
        (void)tr_nearby_channel_send(link->ch, REACH_DGRAM, frame, len + 4, true);
    }
    pthread_mutex_unlock(&r->mu);
    return link != NULL;
}

void tr_reach_dgram_close(tr_nearby_t *n, const char *to) {
    struct tr_reach *r = n->reach;
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    for (size_t k = 0; k < REACH_LINKS_MAX; ++k) {
        reach_link_t *l = r->links[k];
        for (int i = 0; l && !l->dead && i < REACH_STREAMS_MAX; ++i) {
            reach_stream_t *st = &l->st[i];
            if (st->state != REACH_OPEN || !st->dgram || strcmp(st->peer, to) != 0) continue;
            if (!st->gone) tr_reach_say_locked(l, "shut", st->s, "why", "ended");
            tr_reach_release_locked(st);
        }
    }
    pthread_mutex_unlock(&r->mu);
}

/* ---- streams over the Internet ---- */

static void forget_given_locked(reach_given_t *g) {
    if (g->until_ms && g->fd >= 0) close(g->fd);
    *g = (reach_given_t){.fd = -1};
}

/* The entry of the device `id`, or with NULL a free one. */
static reach_given_t *given_locked(struct tr_reach *r, const char *id) {
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) {
        reach_given_t *g = &r->given[i];
        if (id ? g->until_ms && strcmp(g->peer.id, id) == 0 : !g->until_ms) return g;
    }
    return NULL;
}

void tr_reach_forget_locked(struct tr_reach *r, const char *id) {
    reach_given_t *g = given_locked(r, id);
    if (g) forget_given_locked(g);
}

/* True when there was a stream of `id`, which ends. */
bool tr_reach_drop_given(struct tr_reach *r, const char *id) {
    pthread_mutex_lock(&r->mu);
    reach_given_t *g = given_locked(r, id);
    if (g) forget_given_locked(g);
    pthread_mutex_unlock(&r->mu);
    return g != NULL;
}

/* Those that no channel took in time; and who became or ceased to be close. */
void tr_reach_review(struct tr_reach *r) {
    char ids[REACH_LINKS_MAX][TR_NEARBY_ID_LEN + 1];
    bool close_to[REACH_LINKS_MAX];
    size_t count = 0;
    bool news = false;
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) {
        if (!r->given[i].until_ms || tr_nearby_now_ms() < r->given[i].until_ms) continue;
        forget_given_locked(&r->given[i]);
    }
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        const reach_link_t *l = r->links[i];
        if (l && l->wan) memcpy(ids[count++], l->device, sizeof(ids[0]));
    }
    pthread_mutex_unlock(&r->mu);
    for (size_t i = 0; i < count; ++i) close_to[i] = tr_nearby_trusts(r->n, ids[i]) || tr_nearby_is_friend(r->n, ids[i]);
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < count; ++i) {
        reach_link_t *l = tr_reach_link_locked(r, ids[i]);
        if (!l || !l->wan || l->far == !close_to[i]) continue;
        l->far = !close_to[i];
        l->hidden = l->far && l->incoming;
        l->list_hash = 0;
        news = true;
    }
    pthread_mutex_unlock(&r->mu);
    if (news) tr_reach_sync_routes(r);
}

bool tr_reach_given_target(tr_nearby_t *n, const char *id, tr_nearby_target_t *to, char name[64], char type[8],
                           char user[64]) {
    struct tr_reach *r = n->reach;
    if (!r || !id) return false;
    int64_t now = tr_nearby_now_ms();
    pthread_mutex_lock(&r->mu);
    const reach_given_t *g = given_locked(r, id);
    bool ok = g && g->fd >= 0 && now < g->until_ms;
    if (ok) {
        *to = (tr_nearby_target_t){0};
        snprintf(to->id, sizeof(to->id), "%s", g->peer.id);
        to->routes[TR_NEARBY_REACH] = (tr_nearby_route_t){.seen_ms = now, .given = true};
        snprintf(name, 64, "%s", g->peer.name);
        snprintf(type, 8, "%s", strcmp(g->peer.type, "phone") == 0 ? "phone" : "desktop");
        snprintf(user, 64, "%s", g->peer.user);
    }
    pthread_mutex_unlock(&r->mu);
    return ok;
}

bool tr_reach_link(tr_nearby_t *n, const tr_reach_peer_t *peer, int fd) {
    struct tr_reach *r = n->reach;
    if (!r) {
        close(fd);
        return false;
    }
    pthread_mutex_lock(&r->mu);
    reach_given_t *g = given_locked(r, peer->id);
    if (g) forget_given_locked(g); /* the newer stream */
    else g = given_locked(r, NULL);
    if (g) *g = (reach_given_t){.peer = *peer, .fd = fd, .until_ms = tr_nearby_now_ms() + REACH_GIVEN_MS};
    pthread_mutex_unlock(&r->mu);
    if (!g) {
        close(fd);
        return false;
    }
    char args[64], id[17], err[96];
    tr_reach_args_text(r, args);
    if (tr_nearby_channel_open(n, peer->id, "reach", args, NULL, id, err, sizeof(err))) return true;
    (void)tr_reach_drop_given(r, peer->id);
    return false;
}

bool tr_reach_is_node(tr_nearby_t *n) {
    struct tr_reach *r = n->reach;
    if (!r) return false;
    pthread_mutex_lock(&r->mu);
    bool node = r->node;
    pthread_mutex_unlock(&r->mu);
    return node;
}
