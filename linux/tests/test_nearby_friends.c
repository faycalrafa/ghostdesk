/* Friends: the store, the service `friend`, and what a friend may and may not do */

#define TR_NEARBY_FRIENDS_INTERNAL /* to make a day pass */
#include "test_nearby_util.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static tr_nearby_trust_t *g_ta, *g_tb;
static atomic_int g_opened, g_closed;
static char g_reason[16];

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    (void)user, (void)ask, (void)reason, (void)answer;
    return TR_NEARBY_LET_IN;
}
static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    (void)user, (void)c, (void)ask, (void)answer;
    g_opened++;
}
static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user, (void)c, (void)kind, (void)data, (void)len;
}
static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) {
    (void)user;
    if (!tr_nearby_channel_incoming(c)) snprintf(g_reason, sizeof(g_reason), "%s", reason);
    g_closed++;
}

static tr_nearby_t *start_with(const char *key, const char *dir, tr_nearby_trust_t *trust) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer,
                              .trust = trust, .friends_dir = dir};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    const tr_nearby_service_t service = {.name = "test", .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close};
    assert(tr_nearby_service_add(n, &service));
    return n;
}

static void begin_friends(void) {
    const char *dirs[] = {in_root("a"), in_root("b")};
    for (int i = 0; i < 2; ++i) assert(mkdir(dirs[i], 0700) == 0);
    g_ta = tr_nearby_trust_open(dirs[0]);
    g_tb = tr_nearby_trust_open(dirs[1]);
    A = start_with("ka", dirs[0], g_ta);
    B = start_with("kb", dirs[1], g_tb);
    introduce(A, B);
    introduce(B, A);
    g_opened = g_closed = 0;
}

static void end_friends(void) {
    end(0);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", in_root("a"), in_root("b"));
    assert(system(cmd) == 0);
}

static tr_nearby_prompt_t prompted(void) {
    tr_nearby_prompt_t p[TR_NEARBY_PROMPTS_MAX];
    WAIT(tr_nearby_prompts(B, p, TR_NEARBY_PROMPTS_MAX) == 1);
    assert(strcmp(p[0].service, "friend") == 0);
    return p[0];
}

static void ask_b(void) {
    char id[17];
    if (!tr_nearby_friend_ask(A, tr_nearby_id(B), id, g_err, sizeof(g_err))) fprintf(stderr, "%s\n", g_err);
    assert(id[0]);
}

/* What the file in `dir` holds, read anew. */
static bool on_disk(const char *dir, const char *id) {
    tr_nearby_friends_t *f = tr_nearby_friends_open(in_root(dir));
    bool found = tr_nearby_friends_find(f, id, NULL);
    tr_nearby_friends_close(f);
    return found;
}

static void befriend(void) {
    ask_b();
    assert(tr_nearby_prompt_answer(B, prompted().id, true));
    WAIT(on_disk("a", tr_nearby_id(B)) && on_disk("b", tr_nearby_id(A)));
}

static void open_test(void) {
    char id[17];
    int before = g_opened;
    assert(tr_nearby_channel_open(A, tr_nearby_id(B), "test", NULL, NULL, id, g_err, sizeof(g_err)));
    WAIT(g_opened == before + 2);
}

static void test_ask_and_end(void) {
    begin_friends();
    ask_b();
    tr_nearby_prompt_t p = prompted();
    assert(p.relation == TR_NEARBY_STRANGER && strcmp(p.args, "{\"op\":\"ask\"}") == 0);
    assert(tr_nearby_prompt_answer(B, p.id, false));
    usleep(200000);
    assert(!on_disk("a", tr_nearby_id(B)) && !on_disk("b", tr_nearby_id(A)));

    befriend();
    struct stat st;
    assert(stat(in_root("a/nearby-friends.json"), &st) == 0 && (st.st_mode & 0777) == 0600);
    tr_nearby_device_t d[2];
    assert(tr_nearby_devices(A, d, 2) == 1 && d[0].friend_ && !d[0].paired);
    ask_b(); /* a friend is let in without a question */
    usleep(200000);
    tr_nearby_prompt_t none[1];
    assert(tr_nearby_prompts(B, none, 1) == 0);

    open_test();
    assert(tr_nearby_friend_end(A, tr_nearby_id(B)));
    WAIT(g_closed == 2 && !on_disk("b", tr_nearby_id(A)));
    assert(!on_disk("a", tr_nearby_id(B)) && strcmp(g_reason, "unpaired") == 0);
    assert(!tr_nearby_friend_end(A, tr_nearby_id(B)));
    end_friends();
}

/* A friendship that goes without a word ends its channels too. */
static void test_revoked(void) {
    begin_friends();
    befriend();
    open_test();
    assert(tr_nearby_friends_remove(B->friends, tr_nearby_id(A)));
    WAIT(g_closed == 2);
    assert(strcmp(g_reason, "unpaired") == 0);
    end_friends();
}

static void test_still_asked(void) {
    begin_friends();
    befriend();
    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_PAIRED));
    assert(tr_nearby_welcomes(B, tr_nearby_id(A)) && !tr_nearby_trusts(B, tr_nearby_id(A)));
    open_test();

    const char *path = make_file("x", 10);
    assert(send_to(tr_nearby_id(B), &path, 1));
    WAIT(waiting() == 1);
    assert(tr_nearby_answer(B, g_in, false));

    char id[17];
    assert(tr_nearby_connect(A, tr_nearby_id(B), id, g_err, sizeof(g_err)));
    tr_nearby_access_t access[1];
    WAIT(tr_nearby_accesses(B, access, 1) == 1 && access[0].state == TR_NEARBY_ACCESS_WAITING);
    assert(tr_nearby_access_cancel(A, id));

    /* but it may not try passkeys */
    raw_t r;
    raw_identity(&r, "raw");
    tr_nearby_friend_t friend_ = {.name = "Raw", .type = "phone"};
    snprintf(friend_.id, sizeof(friend_.id), "%s", r.identity.id);
    assert(tr_nearby_friends_add(B->friends, &friend_));
    r.t.fd = connect_from(2);
    OK(tr_nearby_tls_handshake(&r.t, r.ctx, false, soon()));
    tr_nearby_pair_ask_t ask = {.account = true, .name = "Raw", .device = "phone", .user = "Karim"};
    memset(ask.a, 1, sizeof(ask.a));
    OK(tr_nearby_frame_write(&r.t, tr_nearby_pair_build(&ask), 5000));
    raw_expect(&r, "refuse", "hidden");
    raw_close(&r);

    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_NOBODY));
    assert(!tr_nearby_welcomes(B, tr_nearby_id(A)));
    end_friends();
}

/* Own devices are not friends, and pairing or removing one ends the friendship. */
static void test_paired(void) {
    begin_friends();
    befriend();
    tr_nearby_paired_t d = {.name = "Mine", .type = "desktop"};
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(A));
    assert(tr_nearby_trust_add(g_tb, &d));
    tr_nearby_devices_changed(B);
    assert(!on_disk("b", tr_nearby_id(A)));
    ask_b(); /* turned away: nothing is stored, and nobody is asked */
    usleep(200000);
    tr_nearby_prompt_t none[1];
    assert(tr_nearby_prompts(B, none, 1) == 0 && !on_disk("b", tr_nearby_id(A)));

    assert(tr_nearby_trust_block(g_tb, tr_nearby_id(A)));
    ask_b();
    usleep(200000);
    assert(tr_nearby_prompts(B, none, 1) == 0 && !on_disk("b", tr_nearby_id(A)));
    end_friends();
}

/* As the engine's lookup, which reads the store: it must not be locked meanwhile. */
static bool listed_in_store(void *user, const char *id) {
    (void)tr_nearby_friends_find(user, id, NULL);
    return true;
}

static void test_store(void) {
    const char *dir = in_root("s");
    assert(mkdir(dir, 0700) == 0);
    tr_nearby_friends_t *f = tr_nearby_friends_open(dir);
    tr_nearby_friend_t d = {.name = "Friend", .type = "phone", .since = 7}, got;
    for (int i = 0; i <= TR_NEARBY_FRIENDS_MAX; ++i) {
        snprintf(d.id, sizeof(d.id), "%032x", i);
        assert(tr_nearby_friends_add(f, &d) == (i < TR_NEARBY_FRIENDS_MAX)); /* the 65th */
    }
    snprintf(d.id, sizeof(d.id), "%032x", 0);
    assert(tr_nearby_friends_set_remote(f, d.id, true));
    snprintf(d.name, sizeof(d.name), "Renamed");
    d.since = 9;
    assert(tr_nearby_friends_add(f, &d)); /* known: refreshed, even when full */
    tr_nearby_friends_close(f);
    f = tr_nearby_friends_open(dir);
    assert(tr_nearby_friends_find(f, d.id, &got) && got.remote && got.since == 7 && !strcmp(got.name, "Renamed"));
    assert(tr_nearby_friends_count(f) == TR_NEARBY_FRIENDS_MAX);
    tr_nearby_tell_t due[2];
    tr_nearby_friends_tell(f, "yes", d.id, "");
    assert(tr_nearby_friends_due(f, 1, due, 2, listed_in_store, f) == 1 && !strcmp(due[0].id, d.id));
    assert(tr_nearby_friends_due(f, 2, due, 2, listed_in_store, f) == 0); /* just tried */
    tr_nearby_friends_close(f);

    FILE *file = fopen(in_root("s/nearby-friends.json"), "w");
    assert(file && fputs("{\"v\":1,\"friends\":[{\"id\":\"no\"}]}", file) >= 0 && fclose(file) == 0);
    f = tr_nearby_friends_open(dir);
    assert(tr_nearby_friends_count(f) == 0 && access(in_root("s/nearby-friends.json.damaged"), F_OK) == 0);
    tr_nearby_friends_close(f);
}

/* ---- friends are people (R4) ---- */

#define OLD_DEVICE "0123456789abcdef0123456789abcdef" /* a second device of B's person */

static tr_person_t *g_pa, *g_pb;

/* A person for one side, whose card also names `also` unless NULL. */
static tr_person_t *person(tr_nearby_t *n, const char *dir, const char *also) {
    tr_person_t *p = tr_person_open(in_root(dir), tr_nearby_id(n));
    assert(p);
    char ids[1][TR_NEARBY_ID_LEN + 1];
    if (also) snprintf(ids[0], sizeof(ids[0]), "%s", also);
    (void)tr_person_refresh(p, dir, (const char (*)[TR_NEARBY_ID_LEN + 1])ids, also ? 1 : 0);
    tr_nearby_set_person(n, p);
    return p;
}

static void begin_people(void) {
    begin_friends();
    g_pa = person(A, "a", NULL);
    g_pb = person(B, "b", OLD_DEVICE);
}

static void end_people(void) {
    end_friends();
    tr_person_close(g_pa);
    tr_person_close(g_pb);
}

/* Whether `n` lists a request of this device. */
static bool request(tr_nearby_t *n, tr_nearby_friend_list_t of, const char *id) {
    return tr_nearby_friends_request_find(n->friends, of, id, NULL);
}

static void test_wait_and_accept(void) {
    begin_people();
    ask_b();
    WAIT(request(B, TR_NEARBY_ASKED, tr_nearby_id(A)) && request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    tr_nearby_prompt_t none[1];
    assert(tr_nearby_prompts(B, none, 1) == 0 && !on_disk("a", tr_nearby_id(B)) && !on_disk("b", tr_nearby_id(A)));

    /* The request outlives a restart. */
    tr_nearby_friends_t *again = tr_nearby_friends_open(in_root("b"));
    tr_nearby_friend_t q;
    assert(tr_nearby_friends_request_find(again, TR_NEARBY_ASKED, tr_nearby_id(A), &q) && q.person[0]);
    tr_nearby_friends_close(again);

    assert(tr_nearby_friend_accept(B, tr_nearby_id(A)));
    WAIT(on_disk("a", tr_nearby_id(B)) && on_disk("b", tr_nearby_id(A)));
    WAIT(!request(A, TR_NEARBY_ASKS, tr_nearby_id(B)) && !request(B, TR_NEARBY_ASKED, tr_nearby_id(A)));
    assert(on_disk("a", OLD_DEVICE)); /* every device on the card */

    /* A removed device of the card only leaves the match. */
    assert(tr_nearby_trust_block(g_ta, OLD_DEVICE));
    tr_nearby_devices_changed(A);
    assert(!tr_nearby_is_friend(A, OLD_DEVICE) && tr_nearby_is_friend(A, tr_nearby_id(B)));

    /* Also without a card: the friendship stays for the own devices that share the list. */
    const tr_nearby_friend_t plain = {.id = "0123456789abcdef0123456789abcdef", .name = "phone", .type = "phone", .since = 1};
    assert(tr_nearby_trust_block(g_ta, plain.id) && tr_nearby_friends_add(A->friends, &plain));
    tr_nearby_devices_changed(A);
    assert(on_disk("a", plain.id) && !tr_nearby_is_friend(A, plain.id));

    assert(tr_nearby_friend_end(A, tr_nearby_id(B)));
    WAIT(!on_disk("b", tr_nearby_id(A)) && !on_disk("a", tr_nearby_id(B)));
    end_people();
}

static void test_refuse_cancel_unasked(void) {
    begin_people();
    ask_b();
    WAIT(request(B, TR_NEARBY_ASKED, tr_nearby_id(A)) && request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    assert(tr_nearby_friend_refuse(B, tr_nearby_id(A)));
    WAIT(!request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    ask_b();
    WAIT(request(B, TR_NEARBY_ASKED, tr_nearby_id(A)) && request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    assert(tr_nearby_friend_cancel(A, tr_nearby_id(B)));
    WAIT(!request(B, TR_NEARBY_ASKED, tr_nearby_id(A)));

    /* A "yes" that nobody asked for. */
    tr_card_t card;
    tr_person_card(g_pa, &card);
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "op", "yes");
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &card);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL), id[17];
    assert(tr_nearby_channel_open(A, tr_nearby_id(B), "friend", args, NULL, id, g_err, sizeof(g_err)));
    free(args);
    usleep(300000);
    assert(!on_disk("b", tr_nearby_id(A)) && !on_disk("a", tr_nearby_id(B)));
    end_people();
}

/* An older version on the asked side: its owner is asked, and the answer makes friends. */
static void test_older_peer(void) {
    begin_friends();
    g_pa = person(A, "a", NULL);
    ask_b();
    assert(tr_nearby_prompt_answer(B, prompted().id, true));
    WAIT(on_disk("a", tr_nearby_id(B)) && on_disk("b", tr_nearby_id(A)));
    end_friends();
    tr_person_close(g_pa);
}

/* Version 1 with two devices of one person: one entry once a card arrives. */
static void test_upgrade(void) {
    const char *dir = in_root("u");
    assert(mkdir(dir, 0700) == 0 && mkdir(in_root("up"), 0700) == 0);
    FILE *file = fopen(in_root("u/nearby-friends.json"), "w");
    assert(file && fprintf(file,
                           "{\"v\":1,\"friends\":[{\"id\":\"%032x\",\"name\":\"PC\",\"user\":\"\",\"type\":"
                           "\"desktop\",\"since\":9,\"remote\":false},{\"id\":\"%s\",\"name\":\"Phone\","
                           "\"user\":\"\",\"type\":\"phone\",\"since\":7,\"remote\":true}]}",
                           1, OLD_DEVICE) > 0 && fclose(file) == 0);
    char pc[TR_NEARBY_ID_LEN + 1], ids[1][TR_NEARBY_ID_LEN + 1];
    snprintf(pc, sizeof(pc), "%032x", 1);
    snprintf(ids[0], sizeof(ids[0]), "%s", OLD_DEVICE);
    tr_person_t *p = tr_person_open(in_root("up"), pc);
    assert(p);
    (void)tr_person_refresh(p, "Lea", (const char (*)[TR_NEARBY_ID_LEN + 1])ids, 1);
    tr_card_t card;
    tr_person_card(p, &card);
    tr_person_close(p);

    tr_nearby_friends_t *f = tr_nearby_friends_open(dir);
    tr_nearby_friend_t d = {.name = "PC", .type = "desktop", .since = 20, .card = &card};
    snprintf(d.id, sizeof(d.id), "%s", pc);
    assert(tr_nearby_friends_add(f, &d));
    tr_nearby_friends_close(f);
    f = tr_nearby_friends_open(dir);
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    size_t count = tr_nearby_friends_list(f, list);
    assert(count == 1 && list[0].remote && list[0].since == 7 && list[0].card && !strcmp(list[0].person, card.id));
    tr_nearby_friends_list_free(list, count);
    assert(access(in_root("u/nearby-friends.json.v1"), F_OK) == 0);
    tr_nearby_friends_close(f);
}

#define NEW_DEVICE "fedcba9876543210fedcba9876543210" /* paired after B became a friend */

/* Once a day every friend in reach is shown the card, so a new device of theirs counts. */
static void test_daily_card(void) {
    begin_people();
    ask_b();
    WAIT(request(B, TR_NEARBY_ASKED, tr_nearby_id(A)) && request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    assert(tr_nearby_friend_accept(B, tr_nearby_id(A)));
    WAIT(on_disk("a", tr_nearby_id(B)) && !request(A, TR_NEARBY_ASKS, tr_nearby_id(B)));
    assert(!tr_nearby_friends_card_due(A->friends, tr_nearby_id(B))); /* exchanged today */
    const char ids[2][TR_NEARBY_ID_LEN + 1] = {OLD_DEVICE, NEW_DEVICE};
    (void)tr_person_refresh(g_pb, "b", ids, 2);
    assert(!tr_nearby_friends_find(A->friends, NEW_DEVICE, NULL));
    pthread_mutex_lock(&A->friends->mu);
    A->friends->data->list[TR_NEARBY_FRIENDS][0].carded = 0;
    pthread_mutex_unlock(&A->friends->mu);
    tr_nearby_friends_flush(A);
    WAIT(tr_nearby_friends_find(A->friends, NEW_DEVICE, NULL));
    assert(!tr_nearby_friends_card_due(A->friends, tr_nearby_id(B)));
    end_people();
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_store();
    test_ask_and_end();
    test_revoked();
    test_still_asked();
    test_paired();
    test_upgrade();
    test_wait_and_accept();
    test_refuse_cancel_unasked();
    test_older_peer();
    test_daily_card();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_friends: ok");
    return 0;
}
