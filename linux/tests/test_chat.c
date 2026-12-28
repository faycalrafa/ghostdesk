/* The chat service: people talking, each on one device or more. Its store is tested by
 * test_chat_store, the person key by test_person. */

#include "test_chat_sides.h"

#include "services/gd_chat_internal.h" /* gd_chat_notice */

static int send_ask(side_t *s, const char *id, const char *what) {
    char json[96], err[128] = "";
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"what\":\"%s\"}", id, what);
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "chat", "ask", body, &out, err, sizeof(err));
    tr_jb_free(&out);
    tr_json_free(body);
    return status;
}

/* Whether the first thread's "ids" name this device, in reach or not. */
static bool names_device(side_t *s, const char *device) {
    tr_jv_t *root;
    const tr_jv_t *ids = tr_jv_get(tr_jv_at(tr_jv_get(chat_state(s, &root), "threads"), 0), "ids");
    bool yes = false;
    for (size_t i = 0; i < tr_jv_len(ids); ++i) yes = yes || !strcmp(tr_jv_str(tr_jv_at(ids, i), ""), device);
    tr_json_free(root);
    return yes;
}

static bool notice_is(gd_chat_msg_t m, const char *want) {
    char *got = gd_chat_notice("Samira", &m);
    bool same = got && strcmp(got, want) == 0;
    free(got);
    return same;
}

/* What the notification says: also of a message that has no words. */
static void test_notices(void) {
    gd_chat_file_t photo = {.name = "x.jpg", .mime = "image/jpeg"}, pdf = {.name = "plan.pdf", .mime = "application/pdf"};
    char none[] = "", hi[] = "hi", screen[] = "screen";
    assert(notice_is((gd_chat_msg_t){.text = hi}, "hi"));
    assert(notice_is((gd_chat_msg_t){.kind = GD_KIND_FILE, .text = none, .file = &photo}, "Photo"));
    assert(notice_is((gd_chat_msg_t){.kind = GD_KIND_FILE, .text = hi, .file = &photo}, "hi"));
    assert(notice_is((gd_chat_msg_t){.kind = GD_KIND_FILE, .text = none, .file = &pdf}, "plan.pdf"));
    assert(notice_is((gd_chat_msg_t){.kind = GD_KIND_VOICE, .text = none, .file = &pdf}, "Voice message"));
    assert(notice_is((gd_chat_msg_t){.kind = GD_KIND_ASK, .text = screen}, "Samira asked to see your screen"));
}

static void test_delivery(void) {
    fresh(&g_a, "ka");
    fresh(&g_b, "kb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    const char *a = g_a.id, *b = g_b.id;
    assert(act(&g_a, "send", "../x", "hi") == 400 && act(&g_a, "send", PEER, "hi") == 404);
    assert(act(&g_a, "send", a, "hi") == 409 && act(&g_a, "send", b, "") == 400);
    assert(act(&g_a, "open", b, NULL) == 200);
    assert(act(&g_a, "send", b, "while you were away") == 200);
    assert(act(&g_a, "send", b, "and this") == 200);
    assert(count(&g_a, "waiting") == 2);

    introduce(g_a.n, g_b.n); /* it appears: what waits goes, oldest first */
    WAIT(count(&g_a, "delivered") == 2);
    assert(unread(&g_b) == 2);
    WAIT(notices() == 1); /* one notice in three seconds */
    /* From the device's conversation to the person's. */
    assert(stored_for(&g_a, g_b.who) && !stored_for(&g_a, b) && stored_for(&g_b, g_a.who));
    assert(act(&g_b, "open", a, NULL) == 200 && count(&g_b, "read") == 2 && unread(&g_b) == 0);
    WAIT(count(&g_a, "seen") == 2); /* seen comes back */
    assert(act(&g_a, "send", b, "live") == 200);
    assert(act(&g_a, "ask", b, NULL) == 400); /* it says for what */
    WAIT(count(&g_a, "seen") == 3 && count(&g_b, "read") == 3);
    assert(notices() == 1); /* the page shows the thread */

    /* The history is read again after a restart, and the file is private. */
    char path[600];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", g_b.config, g_a.who);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    *strrchr(path, '/') = '\0';
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0700);

    assert(act(&g_b, "block", a, NULL) == 200);
    assert(act(&g_b, "send", a, "no") == 409);
    usleep(1200 * 1000); /* the channel ends on both sides */
    assert(act(&g_a, "send", b, "are you there?") == 200);
    usleep(500 * 1000);
    assert(count(&g_a, "waiting") == 1 && count(&g_b, "read") == 3);
    assert(act(&g_b, "unblock", a, NULL) == 200);
    assert(act(&g_a, "send", b, "again") == 200); /* both go now */
    WAIT(arrived(&g_a) == 5);
    /* An ask arrives as its one word, and the state names every device that is the person. */
    assert(send_ask(&g_a, b, "screen") == 200);
    WAIT(arrived(&g_a) == 6 && having(&g_b, "kind", "ask") == 1 && said(&g_b, "screen") == 1);
    assert(names_device(&g_a, b));
    assert(act(&g_a, "clear", b, NULL) == 200 && arrived(&g_a) == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

static int answer_page(side_t *s, const char *id, bool accept) {
    char json[96], err[128] = "";
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"accept\":%s}", id, accept ? "true" : "false");
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    int status = gd_services_prompt(s->services, body, err, sizeof(err));
    tr_json_free(body);
    return status;
}

static bool listed_blocked(side_t *s, const char *id) {
    tr_jv_t *root;
    const tr_jv_t *t = tr_jv_at(tr_jv_get(chat_state(s, &root), "threads"), 0);
    bool yes = strcmp(tr_jv_str(tr_jv_get(t, "id"), ""), id) == 0 && tr_jv_bool(tr_jv_get(t, "blocked"), false) &&
               tr_jv_str(tr_jv_get(t, "name"), "")[0];
    tr_json_free(root);
    return yes;
}

/* A stranger is asked about. "Block" is remembered, also after a restart; a yes too. */
static void test_stranger(void) {
    fresh(&g_a, "xa");
    fresh(&g_b, "xb");
    const char *a = g_a.id, *b = g_b.id;
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", b, "hello") == 200 && act(&g_a, "open", b, NULL) == 200);
    tr_nearby_prompt_t p;
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(strcmp(p.service, "chat") == 0 && strcmp(p.peer_id, a) == 0);
    assert(answer_page(&g_b, p.id, false) == 200);
    assert(listed_blocked(&g_b, g_a.who)); /* the person, not just the device */
    usleep(500 * 1000);
    assert(act(&g_a, "send", b, "again") == 200);
    usleep(500 * 1000);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0 && count(&g_a, "waiting") == 2);
    stop_side(&g_b);
    start_side(&g_b);
    assert(listed_blocked(&g_b, g_a.who));
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", b, "still?") == 200);
    usleep(500 * 1000);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0);
    assert(act(&g_b, "unblock", a, NULL) == 200);
    assert(act(&g_a, "send", b, "now?") == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(answer_page(&g_b, p.id, true) == 200);
    WAIT(arrived(&g_a) == 4);
    stop_side(&g_a);
    stop_side(&g_b);
    start_side(&g_a);
    start_side(&g_b);
    /* Who was written to answers over a channel of its own, and is not asked about. */
    introduce(g_b.n, g_a.n);
    assert(act(&g_b, "open", a, NULL) == 200 && act(&g_b, "send", a, "my answer") == 200);
    WAIT(count(&g_b, "delivered") == 1);
    assert(tr_nearby_prompts(g_a.n, &p, 1) == 0);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200 && act(&g_a, "send", b, "me again") == 200);
    WAIT(arrived(&g_a) == 5);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

/* Shortens the 15 s of the chat service on one side. */
static void hurry(side_t *s) {
    for (size_t i = 0; i < s->n->service_count; ++i) {
        if (strcmp(s->n->services[i].name, "chat") != 0) continue;
        assert(s->n->services[i].quiet_ms == 15000);
        s->n->services[i].quiet_ms = 200;
    }
}

static tr_nearby_channel_t *open_channel(side_t *s) {
    tr_nearby_channel_t *c = NULL;
    pthread_mutex_lock(&s->n->mu);
    for (size_t i = 0; !c && i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (s->n->channels[i]) c = tr_nearby_channel_ref(s->n->channels[i]);
    }
    pthread_mutex_unlock(&s->n->mu);
    return c;
}

static bool connected(side_t *s) {
    tr_nearby_channel_t *c = open_channel(s);
    tr_nearby_channel_unref(c);
    return c != NULL;
}

/* A quiet channel closes; a message written then, or while it closes, goes over a new one. */
static void test_quiet(void) {
    fresh(&g_a, "qa");
    fresh(&g_b, "qb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    hurry(&g_a);
    hurry(&g_b);
    const char *b = g_b.id;
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200 && act(&g_a, "send", b, "one") == 200);
    WAIT(arrived(&g_a) == 1);
    WAIT(!connected(&g_a) && !connected(&g_b));
    assert(act(&g_a, "send", b, "two") == 200);
    WAIT(arrived(&g_a) == 2);

    tr_nearby_channel_t *c = open_channel(&g_a);
    assert(c);
    tr_nearby_channel_close(c, "quiet");
    assert(act(&g_a, "send", b, "as it closes") == 200);
    tr_nearby_channel_unref(c);
    WAIT(arrived(&g_a) == 3);
    stop_side(&g_a);
    stop_side(&g_b);
}

/* A peer of version 1 sends no card: its conversation stays under its device. */
static void test_version_1(void) {
    fresh(&g_a, "va");
    g_b = (side_t){.name = "vb", .old = true};
    start_side(&g_b);
    /* A friendship with version 1 holds no card, on either side. */
    side_t was_a = g_a, was_b = g_b;
    was_a.person = was_b.person = NULL;
    befriend(&g_a, &was_b);
    befriend(&g_b, &was_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", g_b.id, NULL) == 200 && act(&g_b, "open", g_a.id, NULL) == 200);
    assert(act(&g_a, "send", g_b.id, "to the old one") == 200);
    WAIT(count(&g_a, "delivered") == 1 && said(&g_b, "to the old one") == 1);
    assert(act(&g_b, "send", g_a.id, "from the old one") == 200);
    WAIT(count(&g_b, "delivered") == 1 && said(&g_a, "from the old one") == 1);
    assert(stored_for(&g_a, g_b.id) && stored_for(&g_b, g_a.id) && !stored_for(&g_b, g_a.who));
    stop_side(&g_a);
    stop_side(&g_b);
}

static atomic_int g_other_asked;

static tr_nearby_verdict_t other_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                        char **args) {
    (void)user, (void)ask, (void)reason, (void)args;
    atomic_fetch_add(&g_other_asked, 1);
    return TR_NEARBY_LET_IN;
}
/* Another service beside chat, that asks `other_judge` and would let everybody in. */
static void add_other(side_t *s) {
    size_t i = 0;
    while (strcmp(s->n->services[i].name, "chat") != 0) assert(++i < s->n->service_count);
    tr_nearby_service_t w = s->n->services[i];
    w.name = "other";
    w.judge = other_judge;
    assert(tr_nearby_service_add(s->n, &w));
}

static void open_raw(side_t *s, const side_t *to, const char *service, const char *args) {
    char channel[17], err[320];
    assert(tr_nearby_channel_open(s->n, to->id, service, args, NULL, channel, err, sizeof(err)));
}

/* A phone and a computer of one person (ka, kc) and somebody else (kb). */
static void test_two_devices(void) {
    fresh(&g_a, "ka2");
    fresh(&g_b, "kb2");
    fresh(&g_c, "kc2");
    same_person(&g_a, &g_c);
    assert(strcmp(g_a.who, g_c.who) == 0);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    befriend(&g_c, &g_b); /* only so that it knows the name; kb knows nothing of it */
    const char *b = g_b.id;

    /* Own devices do not chat: not from the page, and a channel is not answered. */
    introduce(g_a.n, g_c.n);
    introduce(g_c.n, g_a.n);
    assert(act(&g_a, "send", g_c.id, "me") == 409);
    open_raw(&g_c, &g_a, "chat", NULL);
    usleep(500 * 1000);
    assert(!connected(&g_a) && !connected(&g_c) && threads(&g_a) == 0);

    /* The same message from both: stored once, acknowledged twice. */
    assert(act(&g_a, "send", b, "from both") == 200 && act(&g_c, "send", b, "from both") == 200);
    char path[600], line[1024];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", g_a.config, g_b.who);
    FILE *f = fopen(path, "r");
    assert(f && fgets(line, sizeof(line), f) && fclose(f) == 0);
    stop_side(&g_c);
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/%s.jsonl", g_c.config, g_b.who);
    assert((f = fopen(path, "w")) && fputs(line, f) >= 0 && fclose(f) == 0);
    start_side(&g_c);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", b, NULL) == 200);
    WAIT(arrived(&g_a) == 1);
    assert(act(&g_b, "open", g_a.id, NULL) == 200);

    /* Only paired devices may ask: the friend's other device is a friend's too, and may ask. */
    assert(tr_nearby_set_who(g_b.n, TR_NEARBY_WHO_PAIRED));
    add_other(&g_b);
    add_other(&g_c);
    introduce(g_c.n, g_b.n);
    assert(act(&g_c, "open", b, NULL) == 200);
    WAIT(arrived(&g_c) == 1);
    assert(act(&g_c, "send", b, "from the computer") == 200);
    WAIT(arrived(&g_c) == 2 && said(&g_b, "from the computer") == 1);
    tr_nearby_prompt_t p;
    assert(said(&g_b, "from both") == 1 && threads(&g_b) == 1 && tr_nearby_prompts(g_b.n, &p, 1) == 0);
    /* The friendship holds the person's card: every device of that person is a friend's (R4). */
    WAIT(tr_nearby_friends_find(tr_nearby_friends_of(g_b.n), g_c.id, NULL));
    open_raw(&g_c, &g_b, "other", NULL);
    WAIT(atomic_load(&g_other_asked) >= 1);
    WAIT(count(&g_c, "seen") >= 1); /* "from both" may have been told to ka alone: sync brings it */

    /* Block holds for the second device. */
    assert(act(&g_b, "block", g_a.who, NULL) == 200);
    usleep(1200 * 1000);
    assert(act(&g_c, "send", b, "let me in") == 200 && act(&g_a, "send", b, "me too") == 200);
    usleep(500 * 1000);
    assert(count(&g_c, "waiting") == 1 && count(&g_a, "waiting") == 1 && said(&g_b, "let me in") == 0);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
}

/* The chat of `s` has saved this contact, which it does as it takes over a channel. */
static bool knows(const side_t *s, const char *contact) {
    char path[600], text[8192];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/contacts.json", s->config);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    text[fread(text, 1, sizeof(text) - 1, f)] = '\0';
    fclose(f);
    return strstr(text, contact) != NULL;
}

/* Neither a card of somebody else nor a card that claims another one's device opens their
 * conversation. */
static void test_false_cards(void) {
    fresh(&g_a, "fa");
    fresh(&g_b, "fb");
    fresh(&g_c, "fc"); /* fa's computer */
    fresh(&g_e, "fe");
    same_person(&g_a, &g_c);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_b, "open", g_a.id, NULL) == 200 && act(&g_a, "send", g_b.id, "it is me") == 200);
    WAIT(said(&g_b, "it is me") == 1);

    tr_card_t card;
    tr_person_card(g_a.person, &card);
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &card);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    introduce(g_e.n, g_b.n);
    open_raw(&g_e, &g_b, "chat", args);
    free(args);
    tr_nearby_prompt_t p;
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1); /* a stranger, whatever it shows */
    assert(answer_page(&g_b, p.id, true) == 200);
    /* Its chat has to hold this channel: before that it would open another one, with its own card. */
    WAIT(knows(&g_e, g_b.who));
    assert(act(&g_e, "send", g_b.id, "it is fa, honest") == 200);
    WAIT(stored_for(&g_b, g_e.id));
    assert(said(&g_b, "it is fa, honest") == 0 && !stored_for(&g_b, g_e.who));

    /* Now its own card, which also names fa's computer. */
    stop_side(&g_e);
    start_side(&g_e);
    char claim[1][33];
    memcpy(claim[0], g_c.id, 33);
    assert(tr_person_refresh(g_e.person, "fe", (const char (*)[33])claim, 1));
    introduce(g_e.n, g_b.n);
    assert(act(&g_e, "send", g_b.id, "with my card") == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1 || stored_for(&g_b, g_e.who));
    if (tr_nearby_prompts(g_b.n, &p, 1) == 1) assert(answer_page(&g_b, p.id, true) == 200);
    WAIT(stored_for(&g_b, g_e.who));
    stop_side(&g_e);
    assert(act(&g_b, "send", g_e.who, "only for fe") == 200);
    befriend(&g_b, &g_c);
    introduce(g_b.n, g_c.n);
    introduce(g_c.n, g_b.n);
    assert(act(&g_c, "open", g_b.id, NULL) == 200 && act(&g_c, "send", g_b.id, "the computer") == 200);
    WAIT(said(&g_b, "the computer") == 1); /* in fa's conversation */
    usleep(500 * 1000);
    assert(said(&g_c, "only for fe") == 0 && said(&g_b, "it is me") == 1);
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
}

#include "test_chat_page.h"

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-chat-XXXXXX");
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
    test_notices();
    test_delivery();
    test_stranger();
    test_quiet();
    test_version_1();
    test_two_devices();
    test_false_cards();
    test_reactions_and_limit();
    test_voice_messages();
    test_direct();
    test_direct_of_person();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_chat: ok");
    return 0;
}
