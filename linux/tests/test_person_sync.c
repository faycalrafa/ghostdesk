/* The person between two own devices: removals, unions and what a hostile one may send. */
#include "test_person.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static tr_person_share_t share_of(tr_person_t *p) {
    tr_person_share_t s;
    tr_person_share(p, &s);
    return s;
}

static bool stays(const tr_person_share_t *a, const tr_person_share_t *b) {
    return tr_person_stays(a, b->id, b->since, b->gen);
}

static tr_person_t *fresh(const char *dir, const char *own) {
    char path[4200];
    snprintf(path, sizeof(path), "%s/person.json", dir);
    (void)unlink(path);
    tr_person_t *p = tr_person_open(dir, own);
    assert(p);
    return p;
}

/* `b` takes `a`'s key, whichever of the two would have won, by making `a`'s newer generation. */
static void twins(tr_person_t *a, tr_person_t *b) {
    tr_person_share_t sa = share_of(a), sb = share_of(b);
    tr_person_t *keeper = stays(&sa, &sb) ? a : b, *other = keeper == a ? b : a;
    tr_person_share_t won = share_of(keeper);
    assert(tr_person_adopt(other, &won));
    tr_person_share_t back = share_of(other);
    assert(tr_person_unite(keeper, &back));
    assert(strcmp(card_of(a).id, card_of(b).id) == 0);
}

/* A removal is never undone by a device that still has the old key. */
static void removal(const char *one_dir, const char *two_dir, bool reverse_first) {
    tr_person_t *a = fresh(one_dir, PHONE), *b = fresh(two_dir, DESK);
    const char paired[][TR_NEARBY_ID_LEN + 1] = {OTHER};
    assert(tr_person_refresh(a, "Karim", paired, 1) && tr_person_refresh(b, "Karim", paired, 1));
    twins(a, b);
    assert(tr_person_drop(a, OTHER) && tr_person_dropped(a, OTHER) && !tr_person_dropped(b, OTHER));
    tr_person_share_t newer = share_of(a), old = share_of(b);
    assert(newer.gen == old.gen + 1 && newer.since >= old.since);
    assert(stays(&newer, &old) && !stays(&old, &newer));
    old.since = 0; /* however old the other key says it is */
    assert(stays(&newer, &old));
    if (reverse_first) assert(!tr_person_adopt(a, &old));
    assert(tr_person_adopt(b, &newer));
    if (!reverse_first) assert(!tr_person_adopt(a, &old));
    assert(!tr_person_adopt(b, &newer)); /* the same key already */
    tr_card_t ca = card_of(a), cb = card_of(b);
    assert(strcmp(ca.id, cb.id) == 0 && tr_person_dropped(b, OTHER) && !tr_card_names(&cb, OTHER));
    /* What the other still says about it changes neither the key nor the card. */
    old.devices[0][0] = '0';
    assert(tr_person_unite(a, &old));
    assert(share_of(a).gen == newer.gen && !tr_card_names(&ca, OTHER) && tr_person_dropped(a, OTHER));

    /* Allowed again: no new key, back at the next refresh, and an old "removed" does not undo it. */
    int64_t at = card_of(a).at;
    tr_person_share_t removed = share_of(a);
    assert(tr_person_allow(a, OTHER) && !tr_person_dropped(a, OTHER) && card_of(a).at == at);
    assert(tr_person_allow(a, OTHER) && share_of(a).dropped[0].n == 2);
    assert(tr_person_refresh(a, "Karim", paired, 1));
    ca = card_of(a);
    assert(tr_card_names(&ca, OTHER) && share_of(a).gen == newer.gen);
    assert(tr_person_unite(a, &removed) && !tr_person_dropped(a, OTHER) && share_of(a).gen == newer.gen);
    /* A removal after that holds again, and is news to the other. */
    assert(tr_person_drop(a, OTHER) && share_of(a).dropped[0].n == 3 && share_of(a).gen == newer.gen + 1);
    assert(tr_person_unite(a, &removed) && tr_person_dropped(a, OTHER) && share_of(a).dropped[0].n == 3);
    tr_person_share_t again = share_of(a);
    assert(tr_person_adopt(b, &again) && tr_person_dropped(b, OTHER));
    tr_person_close(a);
    tr_person_close(b);
}

/* Removed by the other: a new person that drops nobody and gives way to the key it had. */
static void parted(const char *one_dir) {
    tr_person_t *p = fresh(one_dir, PHONE);
    const char paired[][TR_NEARBY_ID_LEN + 1] = {OTHER, THIRD};
    assert(tr_person_refresh(p, "Karim", paired, 2));
    tr_person_share_t old = share_of(p), now;
    assert(!tr_person_parted(p, DESK, TR_NEARBY_PARTED_THERE) && !tr_person_parted(p, OTHER, TR_NEARBY_PARTED_ACCOUNT));
    assert(strcmp(share_of(p).id, old.id) == 0);
    assert(tr_person_parted(p, OTHER, TR_NEARBY_PARTED_THERE));
    now = share_of(p);
    assert(strcmp(now.id, old.id) != 0 && now.gen == 0 && !now.dropped_count && !now.was_count && now.count == 1);
    assert(stays(&old, &now) && !stays(&now, &old) && now.since > old.since);
    assert(tr_person_refresh(p, "Karim", paired, 2) && tr_person_parted(p, THIRD, TR_NEARBY_PARTED_LEFT));
    assert(share_of(p).gen == 1 && tr_person_dropped(p, THIRD) && share_of(p).was_count == 1);
    tr_person_close(p);
}

/* Each removes another device while apart. */
static void apart(const char *one_dir, const char *two_dir) {
    tr_person_t *a = fresh(one_dir, PHONE), *b = fresh(two_dir, DESK);
    const char paired[][TR_NEARBY_ID_LEN + 1] = {OTHER, THIRD};
    assert(tr_person_refresh(a, "Karim", paired, 2) && tr_person_refresh(b, "Karim", paired, 2));
    tr_card_t first = card_of(a);
    /* At one generation the smaller (since, id) stays; a larger generation beats both. */
    const tr_person_share_t x = share_of(a);
    assert(tr_person_stays(&x, DESK, x.since + 1, x.gen) && !tr_person_stays(&x, DESK, x.since - 1, x.gen));
    assert(!tr_person_stays(&x, DESK, x.since + 1, x.gen + 1) && tr_person_stays(&x, x.id, 0, x.gen + 1));
    twins(a, b);
    assert(tr_person_drop(a, OTHER) && tr_person_drop(b, THIRD));
    tr_person_share_t sa = share_of(a), sb = share_of(b);
    assert(sa.gen == sb.gen && stays(&sa, &sb) != stays(&sb, &sa));
    tr_person_t *keeper = stays(&sa, &sb) ? a : b, *other = keeper == a ? b : a;
    tr_person_share_t won = share_of(keeper), lost = share_of(other);
    tr_card_t winning = card_of(keeper), losing = card_of(other);
    assert(!tr_person_adopt(keeper, &lost));
    assert(tr_person_adopt(other, &won));
    tr_person_share_t back = share_of(other);
    assert(tr_person_unite(keeper, &back)); /* news: once more a new key */
    tr_card_t end = card_of(keeper);
    tr_person_share_t ended = share_of(keeper);
    assert(ended.gen > sa.gen && ended.gen > sb.gen);
    assert(tr_card_replaces(&end, &losing) && tr_card_replaces(&end, &winning) && tr_card_replaces(&end, &first));
    roundtrip(&end);
    assert(tr_person_adopt(other, &ended));
    back = share_of(other);
    assert(tr_person_unite(keeper, &back) && card_of(keeper).at == end.at); /* nothing new */
    tr_card_t theirs = card_of(other);
    roundtrip(&theirs);
    assert(strcmp(theirs.id, end.id) == 0 && theirs.was_count == end.was_count);
    assert(tr_person_dropped(a, OTHER) && tr_person_dropped(a, THIRD));
    assert(tr_person_dropped(b, OTHER) && tr_person_dropped(b, THIRD));
    assert(!tr_card_names(&theirs, OTHER) && !tr_card_names(&theirs, THIRD));
    assert(tr_card_names(&theirs, PHONE) && tr_card_names(&theirs, DESK));
    tr_person_close(a);
    tr_person_close(b);
}

/* Refused by both calls, and nothing changes. */
static void refused_share(tr_person_t *p, const tr_person_share_t *bad) {
    tr_person_share_t before = share_of(p);
    tr_card_t card = card_of(p), after;
    assert(!tr_person_adopt(p, bad) && !tr_person_unite(p, bad));
    tr_person_share_t now = share_of(p);
    after = card_of(p);
    assert(memcmp(&now, &before, sizeof(now)) == 0 && memcmp(&after, &card, sizeof(card)) == 0);
}

#define REFUSE(...) \
    do { \
        bad = good; \
        __VA_ARGS__; \
        refused_share(a, &bad); \
    } while (0)

static void hostile_share(const char *one_dir, const char *two_dir) {
    tr_person_t *a = fresh(one_dir, PHONE), *b = fresh(two_dir, DESK);
    assert(tr_person_drop(b, OTHER));
    const tr_person_share_t good = share_of(b); /* it would win: a later generation */
    tr_person_share_t bad;
    REFUSE(bad.count = 65);
    REFUSE(bad.was_count = TR_PERSON_WAS_MAX + 1;);
    REFUSE(bad.dropped_count = 65;);
    REFUSE(memset(bad.devices[0], 'a', sizeof(bad.devices[0])););
    REFUSE(memset(bad.dropped[0].id, 'a', sizeof(bad.dropped[0].id)););
    REFUSE(memset(bad.id, 'a', sizeof(bad.id)););
    REFUSE(bad.dropped[0].n = 0;);
    REFUSE(bad.gen = 0x80000000u;);
    REFUSE(bad.since = -1;);
    REFUSE(bad.was[0].sig[20] = bad.was[0].sig[20] == '1' ? '2' : '1';);
    REFUSE(memset(bad.was[0].sig, 'a', sizeof(bad.was[0].sig)););

    /* A secret that is none, or not the one of the id. */
    bad = good;
    memset(bad.secret, 'a', sizeof(bad.secret));
    assert(!tr_person_adopt(a, &bad));
    memset(bad.secret, '0', 64);
    bad.secret[64] = '\0';
    assert(!tr_person_adopt(a, &bad));
    bad = good;
    bad.id[0] = bad.id[0] == '1' ? '2' : '1';
    assert(!tr_person_adopt(a, &bad));

    /* This device is never removed from outside, whatever the list says. */
    bad = good;
    memcpy(bad.dropped[0].id, PHONE, sizeof(PHONE));
    bad.dropped_count = 1;
    tr_card_t before = card_of(a);
    tr_person_share_t was = share_of(a);
    bad.count = 0;
    bad.was_count = 0;
    assert(tr_person_unite(a, &bad) && !tr_person_dropped(a, PHONE));
    tr_card_t after = card_of(a);
    assert(memcmp(&after, &before, sizeof(after)) == 0 && share_of(a).dropped_count == 0 && share_of(a).gen == was.gen);
    assert(tr_person_adopt(a, &bad) && !tr_person_dropped(a, PHONE));
    after = card_of(a);
    assert(tr_card_names(&after, PHONE) && !tr_person_drop(a, PHONE));

    /* A full list gives up an allowed entry first, then the oldest. */
    char id[TR_NEARBY_ID_LEN + 1];
    tr_person_share_t full = good;
    full.was_count = full.count = 0;
    full.dropped_count = TR_PERSON_DROPPED_MAX;
    for (size_t i = 0; i < TR_PERSON_DROPPED_MAX; ++i) {
        snprintf(full.dropped[i].id, sizeof(full.dropped[i].id), "%032zx", i + 100);
        full.dropped[i].n = i == 5 ? 2 : 1;
    }
    tr_person_close(b);
    b = fresh(two_dir, DESK);
    assert(tr_person_unite(b, &full) && share_of(b).dropped_count == TR_PERSON_DROPPED_MAX);
    snprintf(id, sizeof(id), "%032x", 105);
    assert(tr_person_drop(b, OTHER) && share_of(b).dropped_count == TR_PERSON_DROPPED_MAX);
    for (size_t i = 0; i < TR_PERSON_DROPPED_MAX; ++i) assert(strcmp(share_of(b).dropped[i].id, id) != 0);
    snprintf(id, sizeof(id), "%032x", 100);
    assert(tr_person_dropped(b, id) && tr_person_drop(b, THIRD) && !tr_person_dropped(b, id));
    /* It is all there after a restart. */
    tr_person_share_t kept = share_of(b);
    tr_person_close(b);
    b = tr_person_open(two_dir, DESK);
    assert(b);
    tr_person_share_t read = share_of(b);
    assert(memcmp(&read, &kept, sizeof(read)) == 0);
    tr_person_close(a);
    tr_person_close(b);
}

void merged(const char *one_dir, const char *two_dir) {
    removal(one_dir, two_dir, true);
    removal(one_dir, two_dir, false);
    parted(one_dir);
    apart(one_dir, two_dir);
    hostile_share(one_dir, two_dir);
    char path[4200];
    snprintf(path, sizeof(path), "%s/person.json", one_dir);
    assert(unlink(path) == 0);
    snprintf(path, sizeof(path), "%s/person.json", two_dir);
    assert(unlink(path) == 0);
}
