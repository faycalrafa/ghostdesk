/* The sync service: the devices of one owner come to one person key and one history. A and C (and
 * D, E) are the owner's, B is a friend. */
#pragma GCC diagnostic ignored "-Wunused-function" /* not every helper of the header is used */
#include "test_chat_sides.h"

#include "nearby/tr_nearby_direct.h" /* the service of a channel */

static side_t g_d;

static void meet(side_t *s, side_t *t) { introduce(s->n, t->n), introduce(t->n, s->n); }

static void own(side_t *s, side_t *t) { pair(s, t), pair(t, s); }

static void friends(side_t *s, side_t *t) { befriend(s, t), befriend(t, s); }

/* Reads the present person id into `who`. */
static const char *key_of(side_t *s) {
    tr_card_t card;
    tr_person_card(s->person, &card);
    memcpy(s->who, card.id, sizeof(s->who));
    return s->who;
}
static bool one_key(side_t *s, side_t *t) { return strcmp(key_of(s), key_of(t)) == 0; }
static bool names(side_t *s, const side_t *t) {
    tr_card_t card;
    tr_person_card(s->person, &card);
    return tr_card_names(&card, t->id);
}

static tr_nearby_service_t *service(side_t *s, const char *name) {
    size_t i = 0;
    while (strcmp(s->n->services[i].name, name) != 0) assert(++i < s->n->service_count);
    return &s->n->services[i];
}
static tr_nearby_channel_t *channel_to(side_t *s, const side_t *t, const char *name) {
    tr_nearby_channel_t *found = NULL;
    pthread_mutex_lock(&s->n->mu);
    for (size_t i = 0; !found && i < TR_NEARBY_CHANNELS_MAX; ++i) {
        tr_nearby_channel_t *c = s->n->channels[i];
        if (c && !strcmp(tr_nearby_channel_device(c), t->id) && !strcmp(tr_nearby_channel_service(c), name)) {
            found = tr_nearby_channel_ref(c);
        }
    }
    pthread_mutex_unlock(&s->n->mu);
    return found;
}

/* What the sync channels of the sides that were `watch`ed carried in. */
static atomic_int g_haves, g_records, g_secrets;
static atomic_int g_closed, g_unpaired; /* the second: with that reason */
static void (*g_packet)(void *, tr_nearby_channel_t *, uint8_t, const uint8_t *, size_t);
static void (*g_close)(void *, tr_nearby_channel_t *, const char *);

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    if (kind == TR_NEARBY_PACKET_JSON) {
        if (memmem(data, len, "\"t\":\"have\"", 10)) atomic_fetch_add(&g_haves, 1);
        if (memmem(data, len, "\"t\":\"rec\"", 9)) atomic_fetch_add(&g_records, 1);
        if (memmem(data, len, "\"secret\"", 8)) atomic_fetch_add(&g_secrets, 1);
    }
    g_packet(user, ch, kind, data, len);
}
static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    if (strcmp(reason, "unpaired") == 0) atomic_fetch_add(&g_unpaired, 1);
    atomic_fetch_add(&g_closed, 1);
    g_close(user, ch, reason);
}
/* Before it meets anybody. */
static void watch(side_t *s) {
    tr_nearby_service_t *v = service(s, "sync");
    g_packet = v->on_packet, g_close = v->on_close;
    v->on_packet = on_packet, v->on_close = on_close;
}
static void forget(void) {
    atomic_store(&g_haves, 0), atomic_store(&g_records, 0), atomic_store(&g_secrets, 0), atomic_store(&g_closed, 0),
        atomic_store(&g_unpaired, 0);
}

/* Whether a message of the open thread has this text and, unless NULL, this state and mark. */
static bool shows(side_t *s, const char *text, const char *state, const char *mark) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(tr_jv_get(chat_state(s, &root), "open"), "messages");
    bool yes = false;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *m = tr_jv_at(list, i);
        yes = yes || (!strcmp(tr_jv_str(tr_jv_get(m, "text"), ""), text) &&
                      (!state || !strcmp(tr_jv_str(tr_jv_get(m, "state"), ""), state)) &&
                      (!mark || tr_jv_bool(tr_jv_get(m, mark), false)));
    }
    tr_json_free(root);
    return yes;
}
static void look(side_t *s, const char *contact) { assert(act(s, "open", contact, NULL) == 200); }
static void settle(void) { usleep(700 * 1000); }

/* ---- one person, and one history ---- */

static void test_merge(void) {
    fresh(&g_a, "ma"), fresh(&g_b, "mb"), fresh(&g_c, "mc");
    friends(&g_a, &g_b), friends(&g_c, &g_b);
    assert(!one_key(&g_a, &g_c));
    look(&g_a, g_b.id), look(&g_c, g_b.id);
    meet(&g_a, &g_b), meet(&g_c, &g_b);
    assert(act(&g_a, "send", g_b.id, "from ma") == 200 && act(&g_c, "send", g_b.id, "from mc") == 200);
    WAIT(arrived(&g_a) == 1 && arrived(&g_c) == 1);
    assert(threads(&g_b) == 2);

    own(&g_a, &g_c);
    meet(&g_a, &g_c);
    WAIT(one_key(&g_a, &g_c));
    WAIT(said(&g_a, "from mc") == 1 && said(&g_c, "from ma") == 1);
    assert(names(&g_a, &g_c) && names(&g_c, &g_a));
    /* The friend's stored card follows to the one key, whichever device writes. */
    assert(act(&g_a, "send", g_b.id, "ma again") == 200 && act(&g_c, "send", g_b.id, "mc again") == 200);
    WAIT(shows(&g_a, "mc again", NULL, NULL) && shows(&g_c, "ma again", NULL, NULL));
    look(&g_b, g_a.id);
    WAIT(count(&g_b, "read") + count(&g_b, "new") >= 2);
    /* Channels from before still show the old card: with new ones there is one conversation. */
    stop_side(&g_b), start_side(&g_b);
    meet(&g_a, &g_b), meet(&g_c, &g_b);
    assert(act(&g_a, "send", g_b.id, "one") == 200 && act(&g_c, "send", g_b.id, "two") == 200);
    look(&g_b, key_of(&g_a));
    WAIT(threads(&g_b) == 1 && said(&g_b, "one") == 1 && said(&g_b, "two") == 1);
    assert(said(&g_b, "from ma") == 1 && said(&g_b, "from mc") == 1 && said(&g_b, "mc again") == 1);
    WAIT(said(&g_a, "two") == 1 && said(&g_c, "one") == 1);
    stop_side(&g_b);
    settle();

    /* Again: they meet and nothing is sent. */
    stop_side(&g_a), stop_side(&g_c);
    start_side(&g_a), start_side(&g_c);
    assert(one_key(&g_a, &g_c));
    watch(&g_a), watch(&g_c);
    forget();
    meet(&g_a, &g_c);
    WAIT(atomic_load(&g_haves) >= 2);
    settle();
    assert(atomic_load(&g_records) == 0 && atomic_load(&g_secrets) == 0);

    /* Another store on one side: all of it is sent again. */
    stop_side(&g_a);
    stop_side(&g_c);
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "sed -i 's/\"epoch\":\"[0-9a-f]*\"/\"epoch\":\"00000000000000aa\"/' '%s/ghostdesk/chat/contacts.json' && "
             "rm '%s/ghostdesk/chat/'*.jsonl", g_a.config, g_c.config);
    assert(system(cmd) == 0);
    start_side(&g_a), start_side(&g_c);
    look(&g_c, g_b.who);
    assert(said(&g_c, "one") == 0);
    meet(&g_a, &g_c);
    WAIT(said(&g_c, "from ma") == 1 && said(&g_c, "from mc") == 1 && said(&g_c, "two") == 1);
    stop_side(&g_a), stop_side(&g_c);
}

/* A and D never meet: what one has comes to the other through C. */
static void test_chain(void) {
    fresh(&g_a, "ca"), fresh(&g_b, "cb"), fresh(&g_c, "cc"), fresh(&g_d, "cd");
    own(&g_a, &g_c), own(&g_c, &g_d), own(&g_a, &g_d);
    befriend(&g_a, &g_b), befriend(&g_d, &g_b);
    look(&g_a, g_b.id), look(&g_d, g_b.id);
    assert(act(&g_a, "send", g_b.id, "at one end") == 200 && act(&g_d, "send", g_b.id, "at the other") == 200);
    meet(&g_a, &g_c), meet(&g_c, &g_d);
    WAIT(one_key(&g_a, &g_c) && one_key(&g_c, &g_d));
    WAIT(said(&g_a, "at the other") == 1 && said(&g_d, "at one end") == 1);
    WAIT(shows(&g_a, "at one end", "waiting", "held")); /* cc is a computer */
    settle();
    assert(act(&g_a, "send", g_b.id, "live") == 200);
    WAIT(said(&g_d, "live") == 1);
    stop_side(&g_a), stop_side(&g_b), stop_side(&g_c), stop_side(&g_d);
}

/* ---- the computer stands in ---- */

static void put_file(const char *path, size_t size) {
    FILE *f = fopen(path, "w");
    assert(f);
    for (size_t i = 0; i < size; ++i) assert(fputc((int)((i * 31 + (i >> 9)) & 0xff), f) != EOF);
    assert(fclose(f) == 0);
}
static size_t media(const side_t *s, char last[300]) {
    char cmd[600];
    snprintf(cmd, sizeof(cmd), "ls -1 '%s/ghostdesk/chat/media' 2>/dev/null", s->config);
    FILE *p = popen(cmd, "r");
    size_t n = 0;
    while (p && fgets(last, 300, p)) last[strcspn(last, "\n")] = '\0', n += strlen(last) == 64;
    pclose(p);
    return n;
}

static void test_away(void) {
    fresh(&g_a, "aa"), fresh(&g_b, "ab"), fresh(&g_c, "ac");
    friends(&g_a, &g_b);
    own(&g_a, &g_c);
    meet(&g_a, &g_c);
    WAIT(one_key(&g_a, &g_c));
    look(&g_a, g_b.id), look(&g_b, g_a.id);
    meet(&g_a, &g_b);
    assert(act(&g_a, "send", g_b.id, "hello") == 200);
    WAIT(arrived(&g_a) == 1);
    look(&g_c, g_b.who);
    WAIT(said(&g_c, "hello") == 1);

    /* Written while ab is away, then aa leaves: ac delivers, with the file. */
    stop_side(&g_b);
    settle();
    char path[600], json[900], err[128] = "", sha[300] = "", got[300] = "";
    snprintf(path, sizeof(path), "%s", in_root("photo.png"));
    put_file(path, 700 * 1000);
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"path\":\"%s\",\"text\":\"look\",\"photo\":true}", g_b.who, path);
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    assert(act(&g_a, "send", g_b.who, "later") == 200);
    assert(gd_services_action(g_a.services, "chat", "file", body, &out, err, sizeof(err)) == 200);
    tr_json_free(body);
    tr_jb_free(&out);
    WAIT(shows(&g_c, "later", "waiting", NULL) && shows(&g_c, "look", "waiting", NULL));
    WAIT(shows(&g_a, "later", "waiting", "held") && shows(&g_a, "look", "waiting", "held"));
    WAIT(media(&g_c, got) == 1 && media(&g_a, sha) == 1);
    assert(strcmp(sha, got) == 0);
    stop_side(&g_a);
    start_side(&g_b);
    look(&g_b, g_c.who);
    meet(&g_c, &g_b);
    WAIT(said(&g_b, "later") == 1 && said(&g_b, "look") == 1);
    WAIT(media(&g_b, got) == 1);
    assert(media(&g_b, got) == 1);
    assert(strcmp(sha, got) == 0);
    assert(!shows(&g_b, "look", NULL, "lost"));
    WAIT(arrived(&g_c) == 3);

    /* An answer while aa is away is there when it is back, and so is `delivered`. */
    look(&g_c, "");
    assert(act(&g_b, "send", g_c.who, "thank you") == 200 && act(&g_b, "send", g_c.who, "so much") == 200);
    WAIT(unread(&g_c) == 2);
    settle();
    stop_side(&g_b);
    start_side(&g_a);
    look(&g_a, g_b.who);
    assert(count(&g_a, "waiting") == 2 && said(&g_a, "thank you") == 0);
    size_t shown = notices();
    look(&g_a, "");
    meet(&g_a, &g_c);
    WAIT(notices() == shown + 1); /* one for both */
    look(&g_a, g_b.who);
    settle();
    assert(notices() == shown + 1);
    WAIT(arrived(&g_a) == 3 && said(&g_a, "thank you") == 1);

    /* Clear and block hold on both. */
    look(&g_c, g_b.who);
    assert(act(&g_c, "clear", g_b.who, NULL) == 200);
    WAIT(arrived(&g_a) == 0 && said(&g_a, "thank you") == 0);
    assert(act(&g_a, "block", g_b.who, NULL) == 200);
    WAIT(act(&g_c, "send", g_b.who, "no") == 409);
    assert(act(&g_c, "unblock", g_b.who, NULL) == 200);
    WAIT(act(&g_a, "send", g_b.who, "yes") == 200);
    WAIT(said(&g_c, "yes") == 1);

    /* Records that break the rules are skipped, and the good one among them is kept. */
    tr_nearby_channel_t *ch = channel_to(&g_c, &g_a, "sync");
    assert(ch);
    char packet[1200];
    int len = snprintf(packet, sizeof(packet),
                       "{\"t\":\"rec\",\"c\":900000,\"list\":[7,{},{\"r\":\"x\"},{\"r\":\"c\",\"id\":\"../../etc\"},"
                       "{\"r\":\"m\",\"p\":\"../x\",\"id\":\"%s\",\"out\":true,\"state\":\"seen\",\"at\":1,\"text\":\"x\"},"
                       "{\"r\":\"m\",\"p\":\"%s\",\"id\":\"%s\",\"out\":true,\"state\":\"new\",\"at\":1,\"text\":\"x\"},"
                       "{\"r\":\"m\",\"p\":\"%s\",\"id\":\"%s\",\"out\":false,\"state\":\"read\",\"at\":9000000000000,"
                       "\"sort\":9000000000000,\"text\":\"the good one\"}]}", PEER, g_b.who, PEER, g_b.who, PEER);
    assert(tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, packet, (size_t)len, false));
    tr_nearby_channel_unref(ch);
    WAIT(said(&g_a, "the good one") == 1);
    assert(said(&g_a, "x") == 0);
    stop_side(&g_a), stop_side(&g_c);
}

/* ---- who may not ---- */

static void test_refused(void) {
    fresh(&g_a, "ra"), fresh(&g_b, "rb");
    friends(&g_a, &g_b);
    watch(&g_b);
    meet(&g_a, &g_b);
    forget();
    char channel[17], err[320];
    assert(tr_nearby_channel_open(g_b.n, g_a.id, "sync", "{\"v\":1}", NULL, channel, err, sizeof(err)));
    WAIT(atomic_load(&g_closed) == 1);
    assert(atomic_load(&g_unpaired) == 1 && !one_key(&g_a, &g_b));
    stop_side(&g_a), stop_side(&g_b);
}

/* The owner removes E on A. */
static void remove_on(side_t *s, side_t *gone) {
    assert(tr_nearby_unpair(s->n, gone->id) && tr_person_dropped(s->person, gone->id));
}

/* C still has the old key and is paired with E, which A removed. `first`: C meets E before A. */
static void removal(const char *const name[4], bool first) {
    fresh(&g_a, name[0]), fresh(&g_b, name[1]), fresh(&g_c, name[2]), fresh(&g_e, name[3]);
    own(&g_a, &g_c), own(&g_a, &g_e), own(&g_c, &g_e);
    befriend(&g_a, &g_b), befriend(&g_c, &g_b), befriend(&g_e, &g_b);
    look(&g_a, g_b.id), look(&g_c, g_b.id), look(&g_e, g_b.id);
    assert(act(&g_a, "send", g_b.id, "to all") == 200);
    meet(&g_a, &g_c), meet(&g_a, &g_e);
    WAIT(one_key(&g_a, &g_c) && one_key(&g_a, &g_e) && said(&g_c, "to all") == 1 && said(&g_e, "to all") == 1);
    settle();
    stop_side(&g_c), stop_side(&g_e); /* neither hears of it */
    char old[33];
    snprintf(old, sizeof(old), "%s", key_of(&g_a));
    remove_on(&g_a, &g_e);
    assert(strcmp(old, key_of(&g_a)) != 0);
    char fresh_key[33];
    snprintf(fresh_key, sizeof(fresh_key), "%s", g_a.who);
    assert(act(&g_a, "send", g_b.id, "without it") == 200);

    start_side(&g_c), start_side(&g_e);
    look(&g_c, g_b.id), look(&g_e, g_b.id);
    assert(tr_nearby_trust_find(g_c.trust, g_e.id, NULL));
    watch(&g_e);
    if (first) {
        meet(&g_c, &g_e);
        assert(act(&g_c, "send", g_b.id, "not known yet") == 200);
        WAIT(said(&g_e, "not known yet") == 1);
        settle();
    }
    forget();
    meet(&g_a, &g_c);
    WAIT(one_key(&g_a, &g_c) && said(&g_c, "without it") == 1);
    assert(strcmp(key_of(&g_a), fresh_key) == 0);
    WAIT(!tr_nearby_trust_find(g_c.trust, g_e.id, NULL));
    assert(tr_nearby_trust_removed(g_c.trust, g_e.id) && tr_person_dropped(g_c.person, g_e.id) && !names(&g_c, &g_e));
    if (!first) meet(&g_c, &g_e);
    introduce(g_e.n, g_a.n);
    assert(act(&g_e, "send", g_b.id, "let me in") == 200 && act(&g_c, "send", g_b.id, "nor this") == 200);
    WAIT(said(&g_a, "nor this") == 1);
    settle();
    assert(!one_key(&g_a, &g_e) && atomic_load(&g_secrets) == 0 && atomic_load(&g_records) == 0);
    assert(said(&g_e, "without it") == 0 && said(&g_e, "nor this") == 0 && said(&g_a, "let me in") == 0);

    /* `Pair again` on A. */
    assert(tr_nearby_trust_allow(g_a.trust, g_e.id) && tr_person_allow(g_a.person, g_e.id));
    own(&g_a, &g_e);
    meet(&g_a, &g_e);
    gd_services_changed(g_a.services), gd_services_changed(g_e.services);
    WAIT(one_key(&g_a, &g_e) && said(&g_e, "without it") == 1 && said(&g_a, "let me in") == 1);
    assert(strcmp(key_of(&g_a), fresh_key) == 0 && names(&g_a, &g_e));
    WAIT(said(&g_c, "let me in") == 1);
    assert(tr_nearby_trust_find(g_a.trust, g_e.id, NULL) && tr_nearby_trust_find(g_a.trust, g_c.id, NULL));
    stop_side(&g_a), stop_side(&g_b), stop_side(&g_c), stop_side(&g_e);
}

/* E is there when A removes it, and C is away. `first`: C meets E before A. */
static void told(const char *const name[3], bool first) {
    fresh(&g_a, name[0]), fresh(&g_c, name[1]), fresh(&g_e, name[2]);
    own(&g_a, &g_c), own(&g_a, &g_e), own(&g_c, &g_e);
    meet(&g_a, &g_c), meet(&g_a, &g_e);
    WAIT(one_key(&g_a, &g_c) && one_key(&g_a, &g_e));
    settle();
    stop_side(&g_c);
    char old[33], kept[33];
    snprintf(old, sizeof(old), "%s", key_of(&g_a));
    remove_on(&g_a, &g_e);
    snprintf(kept, sizeof(kept), "%s", key_of(&g_a));
    WAIT(!tr_nearby_trust_find(g_e.trust, g_a.id, NULL) && strcmp(key_of(&g_e), old) != 0);
    assert(strcmp(old, kept) != 0 && !one_key(&g_a, &g_e));

    start_side(&g_c);
    if (first) {
        meet(&g_c, &g_e);
        WAIT(one_key(&g_c, &g_e));
        settle();
        assert(tr_nearby_trust_find(g_c.trust, g_a.id, NULL) && !tr_person_dropped(g_c.person, g_a.id));
    }
    meet(&g_a, &g_c);
    WAIT(one_key(&g_a, &g_c) && !tr_nearby_trust_find(g_c.trust, g_e.id, NULL));
    if (first) WAIT(!tr_nearby_trust_find(g_e.trust, g_c.id, NULL)); /* C tells it too */
    else meet(&g_c, &g_e);
    settle();
    assert(strcmp(key_of(&g_a), kept) == 0 && strcmp(key_of(&g_c), kept) == 0 && strcmp(key_of(&g_e), kept) != 0);
    assert(tr_nearby_trust_find(g_a.trust, g_c.id, NULL) && tr_nearby_trust_find(g_c.trust, g_a.id, NULL));
    assert(names(&g_a, &g_c) && names(&g_c, &g_a) && !names(&g_a, &g_e) && !names(&g_c, &g_e));
    assert(tr_person_dropped(g_a.person, g_e.id) && tr_person_dropped(g_c.person, g_e.id));
    stop_side(&g_a), stop_side(&g_c), stop_side(&g_e);
}

/* A gets another account: C and E stay the person they were, with a new key that the old one vouches for. */
static void test_left(void) {
    fresh(&g_a, "la"), fresh(&g_c, "lc"), fresh(&g_e, "le");
    own(&g_a, &g_c), own(&g_a, &g_e), own(&g_c, &g_e);
    meet(&g_a, &g_c), meet(&g_a, &g_e), meet(&g_c, &g_e);
    WAIT(one_key(&g_a, &g_c) && one_key(&g_a, &g_e));
    settle();
    tr_card_t before, after;
    tr_person_card(g_c.person, &before);
    assert(tr_nearby_set_account(g_a.n, NULL));
    WAIT(tr_person_dropped(g_c.person, g_a.id) && tr_person_dropped(g_e.person, g_a.id) && one_key(&g_c, &g_e));
    tr_person_card(g_c.person, &after);
    assert(strcmp(before.id, after.id) != 0 && tr_card_replaces(&after, &before));
    assert(tr_nearby_trust_find(g_c.trust, g_e.id, NULL) && !names(&g_c, &g_a) && names(&g_c, &g_e));
    stop_side(&g_a), stop_side(&g_c), stop_side(&g_e);
}

/* Accepted on one own device: a friend on the other too (R4). */
static void test_friend_sync(void) {
    fresh(&g_a, "fa"), fresh(&g_b, "fb"), fresh(&g_c, "fc");
    own(&g_a, &g_c);
    meet(&g_a, &g_c);
    WAIT(one_key(&g_a, &g_c));
    meet(&g_b, &g_c);
    char id[17], err[320];
    assert(tr_nearby_friend_ask(g_b.n, g_c.id, id, err, sizeof(err)));
    tr_nearby_friends_t *a = tr_nearby_friends_of(g_a.n), *b = tr_nearby_friends_of(g_b.n),
                        *c = tr_nearby_friends_of(g_c.n);
    WAIT(tr_nearby_friends_request_find(a, TR_NEARBY_ASKED, g_b.id, NULL));
    WAIT(tr_nearby_friends_request_find(b, TR_NEARBY_ASKS, g_c.id, NULL));
    assert(tr_nearby_friend_accept(g_c.n, g_b.id));
    WAIT(tr_nearby_friends_find(a, g_b.id, NULL) && tr_nearby_friends_find(b, g_c.id, NULL));
    WAIT(!tr_nearby_friends_request_find(a, TR_NEARBY_ASKED, g_b.id, NULL));
    assert(tr_nearby_friends_find(b, g_a.id, NULL) && tr_nearby_friends_find(c, g_b.id, NULL));
    stop_side(&g_a), stop_side(&g_b), stop_side(&g_c);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-sync-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    /* No notification of this test may reach the desktop. */
    FILE *f = fopen(in_root("notify-send"), "w");
    assert(f);
    fprintf(f, "#!/bin/sh\necho shown >> '%s'\n", in_root("notices"));
    assert(fclose(f) == 0 && chmod(in_root("notify-send"), 0700) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_friend_sync();
    test_merge();
    test_chain();
    test_away();
    test_refused();
    told((const char *const[]){"ta", "tc", "te"}, false);
    told((const char *const[]){"ua", "uc", "ue"}, true);
    test_left();
    removal((const char *const[]){"xa", "xb", "xc", "xe"}, false);
    removal((const char *const[]){"ya", "yb", "yc", "ye"}, true);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_sync: ok");
    return 0;
}
