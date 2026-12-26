#pragma once

/* The devices of test_chat: starting them, what their page does and what it shows. */

#include "test_nearby_util.h"

#include "nearby/tr_person.h"
#include "services/gd_chat_store.h" /* GD_CHAT_ID_LEN */
#include "services/gd_services.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define PEER "0123456789abcdef0123456789abcdef" /* nobody */

/* ---- the devices ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
    tr_person_t *person;
    bool old; /* version 1: without a person */
    char id[33], who[33]; /* device and person, kept while it is stopped */
} side_t;

static side_t g_a, g_b, g_c, g_e;

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_changed(atomic_load(&s->services));
}

/* As the host does it. */
static void on_unpaired(void *user, const char *id, tr_nearby_parted_t why) {
    side_t *s = user;
    (void)tr_person_parted(s->person, id, why);
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    char ids[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1];
    size_t n = tr_nearby_trust_list(s->trust, paired);
    for (size_t i = 0; i < n; ++i) memcpy(ids[i], paired[i].id, sizeof(ids[i]));
    (void)tr_person_refresh(s->person, s->name, (const char (*)[TR_NEARBY_ID_LEN + 1])ids, n);
    gd_services_changed(atomic_load(&s->services));
}

static void start_side(side_t *s) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .on_unpaired = on_unpaired, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    snprintf(s->id, sizeof(s->id), "%s", tr_nearby_id(s->n));
    if (!s->old) {
        assert((s->person = tr_person_open(s->config, s->id)));
        tr_nearby_set_person(s->n, s->person);
        tr_card_t card;
        tr_person_card(s->person, &card);
        snprintf(s->who, sizeof(s->who), "%s", card.id);
    }
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
    tr_person_close(s->person);
    s->person = NULL;
}

/* A new device of its own for this test. */
static void fresh(side_t *s, const char *name) {
    *s = (side_t){.name = name};
    start_side(s);
}

static void pair(const side_t *s, const side_t *other) {
    tr_nearby_paired_t d = {.user = "Karim", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", other->name);
    memcpy(d.id, other->id, sizeof(d.id));
    assert(tr_nearby_trust_add(s->trust, &d));
}

static void befriend(const side_t *s, const side_t *other) {
    tr_nearby_friend_t f = {.user = "Lea", .type = "desktop"};
    snprintf(f.name, sizeof(f.name), "%s", other->name);
    memcpy(f.id, other->id, sizeof(f.id));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(s->n), &f));
}

/* Two devices of one person: paired, and with one key. */
static void same_person(side_t *s, side_t *t) {
    pair(s, t);
    pair(t, s);
    tr_person_share_t of_s, of_t;
    tr_person_share(s->person, &of_s);
    tr_person_share(t->person, &of_t);
    assert(tr_person_adopt(t->person, &of_s) || tr_person_adopt(s->person, &of_t));
    char ids[2][33];
    memcpy(ids[0], s->id, 33);
    memcpy(ids[1], t->id, 33);
    (void)tr_person_refresh(s->person, s->name, (const char (*)[33])ids, 2);
    (void)tr_person_refresh(t->person, s->name, (const char (*)[33])ids, 2);
    tr_card_t card;
    tr_person_card(s->person, &card);
    memcpy(s->who, card.id, 33);
    memcpy(t->who, card.id, 33);
}

static int act(side_t *s, const char *action, const char *id, const char *text) {
    tr_jb_t jb, out;
    tr_jb_init(&jb, 256);
    tr_jb_init(&out, 16);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", id);
    if (text) tr_jb_kv_str(&jb, "text", text);
    tr_jb_obj_end(&jb);
    char *json = tr_jb_take(&jb, NULL), err[128] = "";
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    int status = gd_services_action(s->services, "chat", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    free(json);
    return status;
}

/* "chat" of the state; the caller frees the whole tree. */
static const tr_jv_t *chat_state(side_t *s, tr_jv_t **root) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    assert((*root = tr_json_parse(json, strlen(json))));
    free(json);
    return tr_jv_get(tr_jv_get(*root, "services"), "chat");
}

/* Messages in the open thread of `s` whose `key` is `value`. */
static size_t having(side_t *s, const char *key, const char *value) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(tr_jv_get(chat_state(s, &root), "open"), "messages");
    size_t n = 0;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        n += strcmp(tr_jv_str(tr_jv_get(tr_jv_at(list, i), key), ""), value) == 0;
    }
    tr_json_free(root);
    return n;
}

static size_t count(side_t *s, const char *state) { return having(s, "state", state); }
static size_t said(side_t *s, const char *text) { return having(s, "text", text); }

/* What was written and arrived, seen or not. */
static size_t arrived(side_t *s) { return count(s, "delivered") + count(s, "seen"); }

static size_t threads(side_t *s) {
    tr_jv_t *root;
    size_t n = tr_jv_len(tr_jv_get(chat_state(s, &root), "threads"));
    tr_json_free(root);
    return n;
}

static bool stored_for(const side_t *s, const char *contact) {
    char path[600];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", s->config, contact);
    struct stat st;
    return stat(path, &st) == 0 && st.st_size > 0;
}

static size_t unread(side_t *s) {
    tr_jv_t *root;
    size_t n = (size_t)tr_jv_i64(tr_jv_get(tr_jv_at(tr_jv_get(chat_state(s, &root), "threads"), 0), "unread"), 0);
    tr_json_free(root);
    return n;
}

static size_t notices(void) {
    FILE *f = fopen(in_root("notices"), "r");
    size_t n = 0;
    for (int ch; f && (ch = getc(f)) != EOF;) n += ch == '\n';
    if (f) fclose(f);
    return n;
}
