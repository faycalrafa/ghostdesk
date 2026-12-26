/* The person key and card: the shared vectors, hostile fields, and the stored person. */
#include "test_person.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    assert(f);
    char *buf = calloc(1, 65536);
    assert(buf);
    *len = fread(buf, 1, 65535, f);
    assert(*len > 0 && *len < 65535 && !ferror(f));
    fclose(f);
    return buf;
}

static void spill(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0);
    assert(fclose(f) == 0);
}

/* The card written and read again is the same card. */
void roundtrip(const tr_card_t *c) {
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_card_json(&jb, c);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    assert(json);
    tr_jv_t *v = tr_json_parse(json, len);
    tr_card_t again;
    assert(tr_card_parse(v, &again));
    assert(memcmp(&again, c, sizeof(again)) == 0);
    tr_json_free(v);
    free(json);
}

static tr_card_t parsed(const tr_jv_t *entry) {
    tr_card_t c;
    assert(tr_card_parse(tr_jv_get(entry, "card"), &c));
    return c;
}

/* Puts `len` bytes in the string node and expects a refusal; then restores it. */
static void refuse_text(const tr_jv_t *card, const tr_jv_t *node, const char *text, size_t len) {
    tr_jv_t *v = (tr_jv_t *)node;
    tr_jv_t saved = *v;
    char *copy = calloc(1, len + 1);
    assert(copy);
    memcpy(copy, text, len);
    v->u.str.s = copy;
    v->u.str.len = len;
    tr_card_t c;
    assert(!tr_card_parse(card, &c) && !c.key[0] && !c.count);
    free(copy);
    *v = saved;
}

/* Truncated, oversized, empty, with a NUL byte, and not a string at all. */
static void mangle(const tr_jv_t *card, const tr_jv_t *node) {
    assert(tr_jv_is_str(node));
    const char *s = node->u.str.s;
    size_t len = node->u.str.len;
    char *big = calloc(1, 100000);
    assert(big);
    memset(big, 'a', 99999);
    memcpy(big, s, len);
    refuse_text(card, node, s, len - 1);
    refuse_text(card, node, s, len > 2 ? len - 2 : 0);
    refuse_text(card, node, "", 0);
    refuse_text(card, node, big, len + 2);
    refuse_text(card, node, big, 99999);
    refuse_text(card, node, big, len + 1); /* a NUL or one more byte */
    memcpy(big, s, len);
    big[len] = '\0';
    refuse_text(card, node, big, len + 2); /* an embedded NUL */
    free(big);
    tr_jv_t *v = (tr_jv_t *)node, saved = *v;
    v->type = TR_JV_NULL;
    tr_card_t c;
    assert(!tr_card_parse(card, &c));
    *v = saved;
}

static void refused(const tr_jv_t *card) {
    tr_card_t c;
    assert(!tr_card_parse(card, &c));
}

static void hostile(const tr_jv_t *card) {
    const tr_jv_t *devices = tr_jv_get(card, "devices"), *was = tr_jv_get(card, "was");
    assert(tr_jv_len(devices) == 2 && tr_jv_len(was) == 2);
    mangle(card, tr_jv_get(card, "key"));
    mangle(card, tr_jv_get(card, "sig"));
    mangle(card, tr_jv_at(devices, 0));
    mangle(card, tr_jv_get(tr_jv_at(was, 0), "key"));
    mangle(card, tr_jv_get(tr_jv_at(was, 1), "to"));
    mangle(card, tr_jv_get(tr_jv_at(was, 1), "sig"));

    const tr_jv_t *name = tr_jv_get(card, "name");
    char long_name[65];
    memset(long_name, 'a', sizeof(long_name));
    refuse_text(card, name, "", 0);
    refuse_text(card, name, long_name, 64);
    refuse_text(card, name, "Ka\0rim", 6);
    refuse_text(card, name, "Ka\xff", 3);
    refuse_text(card, name, "Ka\xc0\x8a", 4);
    refuse_text(card, name, "Ka\xed\xa0\x80", 5);
    refuse_text(card, name, "Ka\xe2\x80\xa8", 5);
    refuse_text(card, name, "Kar\xc3", 4);

    /* The times and counts. */
    tr_jv_t *at = (tr_jv_t *)tr_jv_get(card, "at"), saved_at = *at;
    at->u.num.i = -1;
    refused(card);
    at->u.num.i = INT64_MAX;
    refused(card);
    at->u.num.is_int = false;
    refused(card);
    *at = saved_at;
    const tr_jv_t *lists[] = {devices, was};
    for (size_t i = 0; i < 2; ++i) {
        tr_jv_t *list = (tr_jv_t *)lists[i], saved = *list;
        const size_t counts[] = {0, 1, 5, 65, 100000};
        tr_jv_t **items = calloc(100000, sizeof(*items));
        assert(items);
        for (size_t j = 0; j < 100000; ++j) items[j] = saved.u.arr.items[j % saved.u.arr.count];
        list->u.arr.items = items;
        for (size_t j = 0; j < sizeof(counts) / sizeof(counts[0]); ++j) {
            list->u.arr.count = counts[j];
            /* The card's signature does not cover `was`: without it the card only proves less. */
            if (counts[j] || list == devices) refused(card);
        }
        *list = saved;
        free(items);
    }
    /* A missing field, and one too many. */
    tr_jv_t *object = (tr_jv_t *)card;
    size_t fields = object->u.obj.count;
    object->u.obj.count = fields - 1;
    refused(card);
    object->u.obj.count = fields;
    tr_jv_t *extra = tr_json_parse("{\"a\":1,\"b\":1,\"c\":1,\"d\":1,\"e\":1,\"f\":1,\"g\":1}", 43);
    assert(extra);
    refused(extra);
    refused(NULL);
    refused(devices);
    tr_json_free(extra);
    tr_card_t c;
    assert(tr_card_parse(card, &c)); /* everything was restored */
}

static void vectors(void) {
    size_t len = 0;
    char *text = slurp(FIXTURES "/person-cards.json", &len);
    tr_jv_t *root = tr_json_parse(text, len);
    assert(root);
    const tr_jv_t *valid = tr_jv_get(root, "valid"), *moved = tr_jv_get(root, "moved");
    const tr_jv_t *invalid = tr_jv_get(root, "invalid");
    assert(tr_jv_len(valid) == 4 && tr_jv_len(moved) == 2 && tr_jv_len(invalid) == 9);
    for (size_t i = 0; i < tr_jv_len(valid); ++i) {
        const tr_jv_t *e = tr_jv_at(valid, i);
        tr_card_t c = parsed(e);
        assert(tr_card_names(&c, tr_jv_str(tr_jv_get(e, "peer"), "")));
        assert(!tr_card_names(&c, OTHER) && !tr_card_names(&c, ""));
        assert(strcmp(c.id, tr_jv_str(tr_jv_get(e, "person"), "")) == 0);
        assert(!tr_card_replaces(&c, &c));
        roundtrip(&c);
    }
    tr_card_t plain = parsed(tr_jv_at(valid, 0));
    for (size_t i = 0; i < tr_jv_len(moved); ++i) {
        const tr_jv_t *e = tr_jv_at(moved, i);
        tr_card_t c = parsed(e);
        assert(strcmp(c.id, tr_jv_str(tr_jv_get(e, "new"), "")) == 0);
        assert(strcmp(plain.id, tr_jv_str(tr_jv_get(e, "old"), "")) == 0);
        assert(strcmp(c.was[0].key, plain.key) == 0);
        assert(tr_card_replaces(&c, &plain) && !tr_card_replaces(&plain, &c));
    }
    for (size_t i = 0; i < tr_jv_len(invalid); ++i) {
        const tr_jv_t *e = tr_jv_at(invalid, i);
        tr_card_t c;
        bool ok = tr_card_parse(tr_jv_get(e, "card"), &c) && tr_card_names(&c, tr_jv_str(tr_jv_get(e, "peer"), ""));
        if (ok) fprintf(stderr, "accepted: %s\n", tr_jv_str(tr_jv_get(e, "why"), "?"));
        assert(!ok);
    }
    hostile(tr_jv_get(tr_jv_at(moved, 1), "card"));
    tr_json_free(root);
    free(text);
}

tr_card_t card_of(tr_person_t *p) {
    tr_card_t c;
    tr_person_card(p, &c);
    return c;
}

static void stored(const char *dir) {
    char path[4200], aside[4300];
    snprintf(path, sizeof(path), "%s/person.json", dir);
    snprintf(aside, sizeof(aside), "%s.damaged", path);
    assert(!tr_person_open(dir, "nope") && !tr_person_open("", PHONE));

    tr_person_t *p = tr_person_open(dir, PHONE);
    assert(p);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    tr_card_t first = card_of(p);
    assert(first.count == 1 && tr_card_names(&first, PHONE) && !first.was_count);
    roundtrip(&first);

    const char paired[][TR_NEARBY_ID_LEN + 1] = {DESK, OTHER, DESK, "not an id"};
    assert(tr_person_refresh(p, "Karim", paired, 4));
    tr_card_t named = card_of(p);
    assert(named.count == 3 && strcmp(named.devices[0], OTHER) == 0 && strcmp(named.name, "Karim") == 0);
    assert(named.at > first.at && tr_card_replaces(&named, &first) && !tr_card_replaces(&first, &named));
    assert(!tr_person_refresh(p, "Karim", paired, 4) && !tr_person_refresh(p, "Karim", NULL, 0));
    roundtrip(&named);

    /* Any name becomes one that a card may hold. */
    assert(tr_person_refresh(p, "  A\n\x01\xff\xed\xa0\x80\xc2\x85\xe2\x80\xa8"
                                "B \xc3\xa9 ", NULL, 0));
    tr_card_t clean = card_of(p);
    assert(strcmp(clean.name, "AB \xc3\xa9") == 0);
    roundtrip(&clean);
    char wide[200] = "";
    for (int i = 0; i < 30; ++i) strcat(wide, "\xe2\x82\xac");
    assert(tr_person_refresh(p, wide, NULL, 0));
    clean = card_of(p);
    assert(strlen(clean.name) == 63);
    roundtrip(&clean);
    assert(tr_person_refresh(p, "Karim", NULL, 0));
    named = card_of(p);

    /* Kept across a restart. */
    tr_person_close(p);
    p = tr_person_open(dir, PHONE);
    assert(p);
    tr_card_t again = card_of(p);
    assert(memcmp(&again, &named, sizeof(again)) == 0);

    /* A removed device: a new key that the old one vouches for. */
    assert(!tr_person_drop(p, PHONE) && !tr_person_drop(p, "x") && tr_person_drop(p, DESK));
    tr_card_t dropped = card_of(p);
    assert(strcmp(dropped.id, named.id) != 0 && dropped.was_count == 1 && strcmp(dropped.was[0].key, named.key) == 0);
    assert(!tr_card_names(&dropped, DESK) && tr_card_names(&dropped, OTHER));
    assert(tr_card_replaces(&dropped, &named) && !tr_card_replaces(&named, &dropped));
    assert(!tr_person_refresh(p, "Karim", paired, 1)); /* it stays dropped */
    roundtrip(&dropped);
    assert(tr_person_drop(p, OTHER) && tr_person_drop(p, THIRD));
    tr_card_t third = card_of(p);
    assert(third.was_count == 3 && strcmp(third.was[0].key, named.key) == 0 && tr_card_replaces(&third, &named));
    roundtrip(&third);
    assert(tr_person_drop(p, DESK) && card_of(p).at == third.at); /* removed already: no new key */
    assert(tr_person_drop(p, "00000000000000000000000000000003") &&
           tr_person_drop(p, "00000000000000000000000000000004"));
    tr_card_t fifth = card_of(p);
    assert(fifth.was_count == TR_PERSON_WAS_MAX && !tr_card_replaces(&fifth, &named));
    assert(tr_card_replaces(&fifth, &third));
    roundtrip(&fifth);

    assert(tr_person_renew(p));
    tr_card_t renewed = card_of(p);
    assert(!renewed.was_count && renewed.count == 1 && strcmp(renewed.id, fifth.id) != 0);
    assert(!tr_card_replaces(&renewed, &fifth));
    assert(tr_person_refresh(p, "Karim", paired, 1) && card_of(p).count == 2); /* nothing stays dropped */

    /* A failed write changes nothing. */
    tr_card_t before = card_of(p);
    assert(unlink(path) == 0 && mkdir(path, 0700) == 0);
    assert(!tr_person_refresh(p, "Someone", NULL, 0) && !tr_person_drop(p, DESK) && !tr_person_renew(p));
    again = card_of(p);
    assert(memcmp(&again, &before, sizeof(again)) == 0);
    assert(rmdir(path) == 0);
    tr_person_close(p);

    /* A damaged file is set aside and a new key made. */
    const char *bad[] = {"not json", "{}", "{\"v\":1,\"secret\":\"00\"}"};
    char last[TR_NEARBY_ID_LEN + 1];
    snprintf(last, sizeof(last), "%s", before.id);
    for (size_t i = 0; i < 3; ++i) {
        spill(path, bad[i]);
        p = tr_person_open(dir, PHONE);
        assert(p && access(aside, F_OK) == 0);
        assert(strcmp(card_of(p).id, last) != 0);
        snprintf(last, sizeof(last), "%s", card_of(p).id);
        tr_person_close(p);
    }
    /* So is one whose secret does not belong to its card. */
    size_t len = 0;
    char *json = slurp(path, &len);
    char *secret = strstr(json, "\"secret\":\"");
    assert(secret);
    secret[10 + 40] = secret[10 + 40] == '1' ? '2' : '1';
    spill(path, json);
    free(json);
    p = tr_person_open(dir, PHONE);
    assert(p && strcmp(card_of(p).id, last) != 0);
    snprintf(last, sizeof(last), "%s", card_of(p).id);
    tr_person_close(p);
    /* And one of the form before `gen`. */
    json = slurp(path, &len);
    char *gen = strstr(json, "\"gen\"");
    assert(gen);
    gen[3] = 'm';
    spill(path, json);
    free(json);
    p = tr_person_open(dir, PHONE);
    assert(p && strcmp(card_of(p).id, last) != 0);
    tr_person_close(p);
    assert(unlink(path) == 0 && unlink(aside) == 0);
}

static void clear(const char *dir) {
    char path[4200];
    snprintf(path, sizeof(path), "%s/person.json.lock", dir);
    (void)unlink(path);
    assert(rmdir(dir) == 0);
}

int main(void) {
    vectors();
    char one[] = "/tmp/test-person-XXXXXX", two[] = "/tmp/test-person-XXXXXX";
    assert(mkdtemp(one) && mkdtemp(two));
    stored(one);
    merged(one, two);
    clear(one);
    clear(two);
    puts("person: ok");
    return 0;
}
