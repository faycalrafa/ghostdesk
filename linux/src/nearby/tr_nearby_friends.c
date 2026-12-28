#define TR_NEARBY_FRIENDS_INTERNAL
#include "tr_nearby_friends.h"

#include "tr_nearby_account.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AGAIN_MS 30000
#define TELL_AGE (30 * 24 * 3600)

tr_card_t *tr_friends_card_copy(const tr_card_t *c) {
    tr_card_t *copy = c ? malloc(sizeof(*copy)) : NULL;
    if (copy) *copy = *c;
    return copy;
}

bool tr_friends_valid(const tr_nearby_friend_t *e) {
    char code[TR_NEARBY_CODE_LEN + 1], user[TR_NEARBY_USER_CAP];
    return tr_nearby_code(e->id, code) && e->name[0] && e->since >= 0 &&
           (strcmp(e->type, "desktop") == 0 || strcmp(e->type, "phone") == 0) &&
           (!e->user[0] || (tr_nearby_user_clean(e->user, user) && strcmp(user, e->user) == 0));
}

bool tr_friends_is(const tr_nearby_friend_t *e, const char *key) {
    return key && key[0] &&
           (strcmp(e->id, key) == 0 || strcmp(e->person, key) == 0 || (e->card && tr_card_names(e->card, key)));
}

bool tr_friends_same(const tr_nearby_friend_t *a, const tr_nearby_friend_t *b) {
    return (a->person[0] && strcmp(a->person, b->person) == 0) || tr_friends_is(a, b->id) || tr_friends_is(b, a->id);
}

bool tr_friends_live(const tr_nearby_friend_t *e, tr_nearby_friend_list_t of) {
    return !e->gone && (of == TR_NEARBY_FRIENDS || e->since + TR_FRIENDS_REQUEST_AGE > (int64_t)time(NULL));
}

/* Larger than before, and larger than what a device that forgot the entry would write. */
void tr_friends_bump(const tr_nearby_friends_t *f, tr_nearby_friend_t *e) {
    int64_t now = (int64_t)time(NULL);
    e->ver = e->ver >= now ? e->ver + 1 : now;
    memcpy(e->dev, f->own, sizeof(e->dev));
}

tr_friends_data_t *tr_friends_clone(const tr_friends_data_t *d) {
    tr_friends_data_t *copy = malloc(sizeof(*copy));
    if (!copy) return NULL;
    *copy = *d;
    bool ok = true;
    for (int of = 0; of < 3; ++of) {
        for (size_t i = 0; i < copy->count[of]; ++i) {
            tr_nearby_friend_t *e = &copy->list[of][i];
            const bool had = e->card != NULL;
            e->card = tr_friends_card_copy(e->card);
            ok = ok && (!had || e->card);
        }
    }
    if (ok) return copy;
    tr_friends_drop(copy);
    return NULL;
}

void tr_friends_drop(tr_friends_data_t *d) {
    if (!d) return;
    for (int of = 0; of < 3; ++of) {
        for (size_t i = 0; i < d->count[of]; ++i) free(d->list[of][i].card);
    }
    free(d);
}

bool tr_friends_commit(tr_nearby_friends_t *f, tr_friends_data_t *next, bool shared) {
    if (!next || f->unread || !tr_friends_save(f, next)) {
        tr_friends_drop(next);
        return false;
    }
    tr_friends_drop(f->data);
    f->data = next;
    if (shared) f->stamp++;
    return true;
}

void tr_friends_unlock(tr_nearby_friends_t *f, bool changed) {
    void (*fn)(void *) = changed ? f->on_change : NULL;
    void *user = f->user;
    pthread_mutex_unlock(&f->mu);
    if (fn) fn(user);
}

bool tr_friends_place(tr_friends_data_t *d, tr_nearby_friend_list_t of, const bool drop[TR_FRIENDS_SLOTS],
                      tr_nearby_friend_t *who) {
    tr_nearby_friend_t *list = d->list[of];
    size_t kept = 0, at = TR_FRIENDS_SLOTS;
    for (size_t i = 0; i < d->count[of]; ++i) {
        if (drop && drop[i]) {
            free(list[i].card);
            if (at == TR_FRIENDS_SLOTS) at = kept;
        } else {
            list[kept++] = list[i];
        }
    }
    if (kept == TR_FRIENDS_SLOTS) { /* the oldest that is gone gives way */
        size_t old = TR_FRIENDS_SLOTS;
        for (size_t i = 0; i < kept; ++i) {
            if (!tr_friends_live(&list[i], of) && (old == TR_FRIENDS_SLOTS || list[i].ver < list[old].ver)) old = i;
        }
        if (old < kept) {
            free(list[old].card);
            memmove(list + old, list + old + 1, (--kept - old) * sizeof(*list));
        }
    }
    const bool room = kept < TR_FRIENDS_SLOTS;
    if (at > kept) at = kept;
    if (room) {
        memmove(list + at + 1, list + at, (kept - at) * sizeof(*list));
        list[at] = *who;
        kept++;
    } else {
        free(who->card);
    }
    who->card = NULL;
    d->count[of] = kept;
    return room;
}

void tr_friends_end_requests(tr_nearby_friends_t *f, tr_friends_data_t *d, const tr_nearby_friend_t *who) {
    for (int of = TR_NEARBY_ASKED; of <= TR_NEARBY_ASKS; ++of) {
        for (size_t i = 0; i < d->count[of]; ++i) {
            tr_nearby_friend_t *e = &d->list[of][i];
            if (e->gone || !tr_friends_same(e, who)) continue;
            e->gone = true;
            free(e->card);
            e->card = NULL;
            tr_friends_bump(f, e);
        }
    }
}

static size_t live_count(const tr_friends_data_t *d, tr_nearby_friend_list_t of) {
    size_t n = 0;
    for (size_t i = 0; i < d->count[of]; ++i) n += tr_friends_live(&d->list[of][i], of);
    return n;
}

static const tr_nearby_friend_t *find(const tr_friends_data_t *d, tr_nearby_friend_list_t of, const char *key) {
    for (size_t i = 0; i < d->count[of]; ++i) {
        if (tr_friends_live(&d->list[of][i], of) && tr_friends_is(&d->list[of][i], key)) return &d->list[of][i];
    }
    return NULL;
}

static bool equal(const tr_nearby_friend_t *a, const tr_nearby_friend_t *b) {
    return a->gone == b->gone && a->remote == b->remote && a->since == b->since && !strcmp(a->id, b->id) &&
           !strcmp(a->name, b->name) && !strcmp(a->user, b->user) && !strcmp(a->type, b->type) &&
           !strcmp(a->person, b->person) && !a->card == !b->card && (!a->card || !strcmp(a->card->sig, b->card->sig));
}

/* Adds to any list: the entries of the same person become one. */
static bool put(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const tr_nearby_friend_t *who) {
    if (!f || !who || !tr_friends_valid(who)) return false;
    tr_nearby_friend_t e = *who;
    e.gone = false;
    /* A card that came with this: no other exchange is due today. */
    e.carded = of == TR_NEARBY_FRIENDS && e.card ? (int64_t)time(NULL) : 0;
    e.ver = 0;
    if (e.card) memcpy(e.person, e.card->id, sizeof(e.person));
    pthread_mutex_lock(&f->mu);
    tr_friends_data_t *d = f->data;
    bool drop[TR_FRIENDS_SLOTS] = {false};
    const tr_card_t *card = e.card;
    size_t live = 0, matches = 0;
    const tr_nearby_friend_t *only = NULL;
    for (size_t i = 0; i < d->count[of]; ++i) {
        const tr_nearby_friend_t *old = &d->list[of][i];
        if (!tr_friends_same(old, &e)) continue;
        drop[i] = true;
        matches++;
        if (old->ver > e.ver) e.ver = old->ver;
        if (old->carded > e.carded) e.carded = old->carded;
        if (!tr_friends_live(old, of)) continue;
        if (!live++) e.since = old->since, e.remote = old->remote;
        else {
            if (old->since < e.since) e.since = old->since;
            e.remote = e.remote || old->remote;
        }
        only = old;
        if (old->card && (!card || tr_card_replaces(old->card, card))) card = old->card;
    }
    e.card = (tr_card_t *)card;
    if (card) memcpy(e.person, card->id, sizeof(e.person));
    else if (only) memcpy(e.person, only->person, sizeof(e.person));
    const size_t max = of == TR_NEARBY_FRIENDS ? TR_NEARBY_FRIENDS_MAX : TR_NEARBY_REQUESTS_MAX;
    const bool full = !live && live_count(d, of) >= max;
    const bool same = matches == 1 && only && equal(only, &e);
    if (same) d->list[of][only - d->list[of]].carded = e.carded;
    if (same || (full && of == TR_NEARBY_FRIENDS)) {
        pthread_mutex_unlock(&f->mu);
        return same;
    }
    if (full) { /* the oldest request gives way */
        size_t old = TR_FRIENDS_SLOTS;
        for (size_t i = 0; i < d->count[of]; ++i) {
            if (tr_friends_live(&d->list[of][i], of) &&
                (old == TR_FRIENDS_SLOTS || d->list[of][i].since < d->list[of][old].since)) old = i;
        }
        if (old < TR_FRIENDS_SLOTS) drop[old] = true;
    }
    e.card = tr_friends_card_copy(card);
    tr_friends_data_t *next = card && !e.card ? NULL : tr_friends_clone(d);
    bool ok = next != NULL;
    tr_friends_bump(f, &e);
    if (ok) ok = tr_friends_place(next, of, drop, &e);
    else free(e.card);
    if (ok && of == TR_NEARBY_FRIENDS) {
        tr_nearby_friend_t ended = *who;
        if (who->card) memcpy(ended.person, who->card->id, sizeof(ended.person));
        tr_friends_end_requests(f, next, &ended);
        /* A friend again: an earlier "no" or "end" must not arrive any more. */
        size_t kept = 0;
        for (size_t i = 0; i < next->tell_count; ++i) {
            const tr_nearby_tell_t *t = &next->tells[i];
            const bool moot = strcmp(t->op, "yes") != 0 &&
                              (tr_friends_is(who, t->id) || (who->card && !strcmp(t->person, who->card->id)));
            if (!moot) next->tells[kept++] = *t;
        }
        next->tell_count = kept;
    }
    if (ok) ok = tr_friends_commit(f, next, true);
    else tr_friends_drop(next);
    tr_friends_unlock(f, ok);
    return ok;
}

bool tr_nearby_friends_add(tr_nearby_friends_t *f, const tr_nearby_friend_t *who) {
    return put(f, TR_NEARBY_FRIENDS, who);
}

bool tr_nearby_friends_request_add(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const tr_nearby_friend_t *who) {
    return of != TR_NEARBY_FRIENDS && put(f, of, who);
}

static bool end_entries(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    bool ok = find(f->data, of, key) != NULL;
    tr_friends_data_t *next = ok ? tr_friends_clone(f->data) : NULL;
    for (size_t i = 0; next && i < next->count[of]; ++i) {
        tr_nearby_friend_t *e = &next->list[of][i];
        if (!tr_friends_live(&f->data->list[of][i], of) || !tr_friends_is(&f->data->list[of][i], key)) continue;
        for (size_t k = 0; of == TR_NEARBY_FRIENDS && k < next->tell_count;) { /* a "yes" that is not one */
            const tr_nearby_tell_t *t = &next->tells[k];
            if (!strcmp(t->op, "yes") && tr_friends_is(e, t->id)) next->tells[k] = next->tells[--next->tell_count];
            else ++k;
        }
        e->gone = true;
        e->remote = false;
        free(e->card);
        e->card = NULL;
        tr_friends_bump(f, e);
    }
    ok = ok && tr_friends_commit(f, next, true);
    tr_friends_unlock(f, ok);
    return ok;
}

bool tr_nearby_friends_remove(tr_nearby_friends_t *f, const char *key) {
    return end_entries(f, TR_NEARBY_FRIENDS, key);
}

bool tr_nearby_friends_request_end(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key) {
    return of != TR_NEARBY_FRIENDS && end_entries(f, of, key);
}

bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *key, bool remote) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    const tr_nearby_friend_t *e = find(f->data, TR_NEARBY_FRIENDS, key);
    const bool same = e && e->remote == remote;
    tr_friends_data_t *next = e && !same ? tr_friends_clone(f->data) : NULL;
    if (next) {
        tr_nearby_friend_t *to = &next->list[TR_NEARBY_FRIENDS][e - f->data->list[TR_NEARBY_FRIENDS]];
        to->remote = remote;
        tr_friends_bump(f, to);
    }
    bool ok = next && tr_friends_commit(f, next, true);
    tr_friends_unlock(f, ok);
    return ok || same;
}

bool tr_nearby_friends_request_find(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key,
                                    tr_nearby_friend_t *out) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    const tr_nearby_friend_t *e = find(f->data, of, key);
    const bool ok = e != NULL;
    if (ok && out) *out = *e, out->card = NULL;
    pthread_mutex_unlock(&f->mu);
    return ok;
}

bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *key, tr_nearby_friend_t *out) {
    return tr_nearby_friends_request_find(f, TR_NEARBY_FRIENDS, key, out);
}

bool tr_nearby_friends_card(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key, tr_card_t *out) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    const tr_nearby_friend_t *e = find(f->data, of, key);
    const bool ok = e && e->card;
    if (ok) *out = *e->card;
    pthread_mutex_unlock(&f->mu);
    return ok;
}

static size_t copy(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, tr_nearby_friend_t *out, size_t cap) {
    if (!f) return 0;
    size_t n = 0;
    pthread_mutex_lock(&f->mu);
    for (size_t i = 0; i < f->data->count[of] && n < cap; ++i) {
        if (!tr_friends_live(&f->data->list[of][i], of)) continue;
        out[n] = f->data->list[of][i];
        out[n].card = tr_friends_card_copy(out[n].card);
        n++;
    }
    pthread_mutex_unlock(&f->mu);
    return n;
}

size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]) {
    return copy(f, TR_NEARBY_FRIENDS, out, TR_NEARBY_FRIENDS_MAX);
}

size_t tr_nearby_friends_requests(tr_nearby_friends_t *f, tr_nearby_friend_list_t of,
                                  tr_nearby_friend_t out[TR_NEARBY_REQUESTS_MAX]) {
    return copy(f, of, out, TR_NEARBY_REQUESTS_MAX);
}

void tr_nearby_friends_list_free(tr_nearby_friend_t *list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(list[i].card);
        list[i].card = NULL;
    }
}

size_t tr_nearby_friends_count(tr_nearby_friends_t *f) {
    if (!f) return 0;
    pthread_mutex_lock(&f->mu);
    const size_t n = live_count(f->data, TR_NEARBY_FRIENDS);
    pthread_mutex_unlock(&f->mu);
    return n;
}

void tr_nearby_friends_set_own(tr_nearby_friends_t *f, const char *id) {
    if (!f) return;
    pthread_mutex_lock(&f->mu);
    snprintf(f->own, sizeof(f->own), "%s", id);
    pthread_mutex_unlock(&f->mu);
}

void tr_nearby_friends_on_change(tr_nearby_friends_t *f, void (*fn)(void *user), void *user) {
    if (!f) return;
    pthread_mutex_lock(&f->mu);
    f->on_change = fn;
    f->user = user;
    pthread_mutex_unlock(&f->mu);
}

uint64_t tr_nearby_friends_stamp(tr_nearby_friends_t *f) {
    if (!f) return 0;
    pthread_mutex_lock(&f->mu);
    const uint64_t stamp = f->stamp;
    pthread_mutex_unlock(&f->mu);
    return stamp;
}

/* ---- what has to be told ---- */

static size_t tell_at(const tr_friends_data_t *d, const char *id) {
    size_t i = 0;
    while (i < d->tell_count && strcmp(d->tells[i].id, id) != 0) ++i;
    return i;
}

void tr_nearby_friends_tell(tr_nearby_friends_t *f, const char *op, const char *id, const char *person) {
    if (!f) return;
    pthread_mutex_lock(&f->mu);
    tr_friends_data_t *next = tr_friends_clone(f->data);
    if (next) {
        size_t i = tell_at(next, id);
        if (i == TR_NEARBY_TELLS_MAX) {
            memmove(next->tells, next->tells + 1, --i * sizeof(*next->tells));
            next->tell_count--;
        }
        tr_nearby_tell_t *t = &next->tells[i];
        *t = (tr_nearby_tell_t){.at = (int64_t)time(NULL)};
        snprintf(t->op, sizeof(t->op), "%s", op);
        snprintf(t->id, sizeof(t->id), "%s", id);
        snprintf(t->person, sizeof(t->person), "%s", person ? person : "");
        if (i == next->tell_count) next->tell_count++;
        (void)tr_friends_commit(f, next, false);
    }
    pthread_mutex_unlock(&f->mu);
}

/* Not too old, and not tried just now. */
static bool is_due(const tr_nearby_tell_t *t, int64_t now, int64_t now_ms) {
    return t->at + TELL_AGE >= now && (!t->tried || now_ms - t->tried >= AGAIN_MS);
}

/* `listed` asks the nearby engine, which looks up friends while it holds its own lock: it is
 * called without ours, or the two threads would wait for each other for ever. */
size_t tr_nearby_friends_due(tr_nearby_friends_t *f, int64_t now_ms, tr_nearby_tell_t *out, size_t cap,
                             bool (*listed)(void *user, const char *id), void *user) {
    if (!f) return 0;
    const int64_t now = (int64_t)time(NULL);
    tr_nearby_tell_t all[TR_NEARBY_TELLS_MAX];
    size_t n = 0;
    pthread_mutex_lock(&f->mu);
    const size_t count = f->data->tell_count;
    memcpy(all, f->data->tells, count * sizeof(*all));
    pthread_mutex_unlock(&f->mu);
    for (size_t i = 0; i < count && n < cap; ++i) {
        if (!is_due(&all[i], now, now_ms) || !listed(user, all[i].id)) continue;
        pthread_mutex_lock(&f->mu);
        const size_t at = tell_at(f->data, all[i].id);
        if (at < f->data->tell_count && is_due(&f->data->tells[at], now, now_ms)) {
            f->data->tells[at].tried = now_ms;
            out[n++] = f->data->tells[at];
        }
        pthread_mutex_unlock(&f->mu);
    }
    return n;
}

void tr_nearby_friends_told(tr_nearby_friends_t *f, const char *id) {
    if (!f) return;
    pthread_mutex_lock(&f->mu);
    const size_t i = tell_at(f->data, id);
    tr_friends_data_t *next = i < f->data->tell_count ? tr_friends_clone(f->data) : NULL;
    if (next) {
        next->tells[i] = next->tells[--next->tell_count];
        (void)tr_friends_commit(f, next, false);
    }
    pthread_mutex_unlock(&f->mu);
}

bool tr_nearby_friends_card_due(tr_nearby_friends_t *f, const char *key) {
    if (!f) return false;
    const int64_t now = (int64_t)time(NULL);
    pthread_mutex_lock(&f->mu);
    const tr_nearby_friend_t *e = find(f->data, TR_NEARBY_FRIENDS, key);
    const bool due = e && now - e->carded >= 24 * 3600;
    if (due) f->data->list[TR_NEARBY_FRIENDS][e - f->data->list[TR_NEARBY_FRIENDS]].carded = now;
    pthread_mutex_unlock(&f->mu);
    return due;
}
