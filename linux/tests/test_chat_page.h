#pragma once

/* test_chat: the page's state and actions (K8), and a live talk from a chat (K7). */

#include "services/gd_voice.h"

#include <stdarg.h>

/* ---- the page's state and actions (K8) ---- */

/* Any action with its body; `err` gets the sentence. */
static int post(side_t *s, const char *service, const char *action, char err[128], const char *fmt, ...) {
    char json[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(json, sizeof(json), fmt, ap);
    va_end(ap);
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    char why[128] = "";
    int status = gd_services_action(s->services, service, action, body, &out, why, sizeof(why));
    assert((status == 200) == !why[0]);
    if (err) memcpy(err, why, sizeof(why));
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}

/* The message at `i` of the open thread; the caller frees `root`. */
static const tr_jv_t *open_at(side_t *s, size_t i, tr_jv_t **root) {
    return tr_jv_at(tr_jv_get(tr_jv_get(chat_state(s, root), "open"), "messages"), i);
}

/* The id of the message of this kind in the open thread, and whether its file is here. */
static bool message_of_kind(side_t *s, const char *kind, char id[33]) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(tr_jv_get(chat_state(s, &root), "open"), "messages");
    bool here = false;
    id[0] = '\0';
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *m = tr_jv_at(list, i);
        if (strcmp(tr_jv_str(tr_jv_get(m, "kind"), "text"), kind) != 0) continue;
        snprintf(id, 33, "%s", tr_jv_str(tr_jv_get(m, "id"), ""));
        here = tr_jv_bool(tr_jv_get(tr_jv_get(m, "file"), "here"), false);
    }
    tr_json_free(root);
    return here;
}

static bool playing(side_t *s) {
    tr_jv_t *root;
    bool yes = tr_jv_is_obj(tr_jv_get(chat_state(s, &root), "playing"));
    tr_json_free(root);
    return yes;
}

static void test_reactions_and_limit(void) {
    fresh(&g_a, "ra");
    fresh(&g_b, "rb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    char err[128];
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", g_b.id, NULL) == 200 && act(&g_a, "send", g_b.id, "lunch?") == 200);
    WAIT(count(&g_a, "delivered") == 1);
    assert(act(&g_b, "open", g_a.who, NULL) == 200);
    char id[33], reply[33];
    assert(!message_of_kind(&g_b, "text", id) && id[0]);
    assert(post(&g_b, "chat", "react", err, "{\"id\":\"%s\",\"message\":\"%s\",\"emoji\":\"+1\"}", g_a.who, id) == 200);
    tr_jv_t *root;
    for (int i = 0;; ++i, usleep(10 * 1000)) {
        assert(i < 1000);
        const tr_jv_t *m = open_at(&g_a, 0, &root);
        bool yes = strcmp(tr_jv_str(tr_jv_get(m, "theirs"), ""), "+1") == 0;
        assert(!yes || strcmp(tr_jv_str(tr_jv_get(m, "mine"), "x"), "") == 0);
        tr_json_free(root);
        if (yes) break;
    }
    assert(having(&g_a, "kind", "react") == 0 && unread(&g_a) == 0); /* folded, not listed */
    assert(post(&g_b, "chat", "react", err, "{\"id\":\"%s\",\"message\":\"%s\",\"emoji\":\"\"}", g_a.who, id) == 200);
    for (int i = 0;; ++i, usleep(10 * 1000)) {
        assert(i < 1000);
        bool gone = strcmp(tr_jv_str(tr_jv_get(open_at(&g_a, 0, &root), "theirs"), "x"), "") == 0;
        tr_json_free(root);
        if (gone) break;
    }
    assert(post(&g_b, "chat", "send", err, "{\"id\":\"%s\",\"text\":\"yes\",\"reply\":\"%s\"}", g_a.who, id) == 200);
    WAIT(said(&g_a, "yes") == 1);
    assert(having(&g_a, "reply", id) == 1);
    memcpy(reply, id, sizeof(reply));
    assert(post(&g_a, "chat", "remove", err, "{\"id\":\"%s\",\"message\":\"%s\"}", g_b.who, reply) == 200);
    assert(said(&g_a, "lunch?") == 0 && said(&g_b, "lunch?") == 1); /* here only */
    assert(post(&g_a, "chat", "react", err, "{\"id\":\"%s\",\"message\":\"%s\",\"emoji\":\"a\"}", g_b.who, reply) == 404);

    /* A chat that is not there. */
    assert(post(&g_a, "chat", "clear", err, "{\"id\":\"" PEER "\"}") == 404);
    assert(strcmp(err, "This chat is no longer here.") == 0);
    assert(post(&g_a, "chat", "talk", err, "{\"id\":\"%s\",\"talk\":\"loud\"}", g_b.who) == 400);
    assert(post(&g_a, "chat", "file", err, "{\"id\":\"%s\",\"path\":\"/nowhere\"}", g_b.who) == 400);
    assert(strcmp(err, "This file cannot be read.") == 0);
    stop_side(&g_b);

    /* 1000 messages: the page asks for as many as it shows. */
    assert(post(&g_a, "chat", "clear", err, "{\"id\":\"%s\"}", g_b.who) == 200);
    for (int i = 0; i < 1000; ++i) assert(act(&g_a, "send", g_b.who, "again and again") == 200);
    assert(count(&g_a, "waiting") == 100);
    assert(post(&g_a, "chat", "open", err, "{\"id\":\"%s\",\"limit\":99}", g_b.who) == 400);
    assert(post(&g_a, "chat", "open", err, "{\"id\":\"%s\",\"limit\":1000}", g_b.who) == 200);
    assert(count(&g_a, "waiting") == 1000);
    assert(!tr_jv_bool(tr_jv_get(tr_jv_get(chat_state(&g_a, &root), "open"), "more"), true));
    tr_json_free(root);
    assert(act(&g_a, "open", g_b.who, NULL) == 200);
    assert(tr_jv_bool(tr_jv_get(tr_jv_get(chat_state(&g_a, &root), "open"), "more"), false));
    tr_json_free(root);
    stop_side(&g_a);
}

typedef struct {
    char mime[101];
    size_t len;
} got_t;

static bool take_media(void *user, const char *mime, const uint8_t *data, size_t len) {
    got_t *g = user;
    (void)data;
    snprintf(g->mime, sizeof(g->mime), "%s", mime);
    g->len = len;
    return true;
}

static void test_voice_messages(void) {
    fresh(&g_a, "ma");
    fresh(&g_b, "mb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    char err[128], id[33];
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", g_b.id, NULL) == 200);
#define RECORD(on, send) post(&g_a, "chat", "record", err, "{\"id\":\"%s\",\"on\":%s,\"send\":%s}", g_b.id, on, send)
    gd_voice_test_off(true);
    assert(RECORD("true", "false") == 409 && strcmp(err, "Voice messages need libopus on this computer.") == 0);
    gd_voice_test_off(false);
    if (!gd_voice_available()) {
        puts("test_chat: the voice cases are skipped, libopus.so.0 is missing");
    } else {
        assert(RECORD("true", "false") == 200 && mics() == 1);
        speak(100);
        assert(RECORD("false", "true") == 200 && mics() == 0); /* under half a second */
        assert(having(&g_a, "kind", "voice") == 0);
        assert(RECORD("true", "false") == 200);
        speak(800);
        assert(RECORD("false", "true") == 200 && mics() == 0);
        assert(message_of_kind(&g_a, "voice", id));
        assert(act(&g_b, "open", g_a.who, NULL) == 200);
        WAIT(message_of_kind(&g_b, "voice", id));
        atomic_store(&g_heard, 0);
        assert(post(&g_b, "chat", "play", err, "{\"id\":\"%s\",\"message\":\"%s\",\"on\":true}", g_a.who, id) == 200);
        assert(playing(&g_b));
        WAIT(!playing(&g_b));
        assert(atomic_load(&g_heard) > 10);
        got_t got;
        assert(gd_services_chat_media(g_b.services, g_a.who, id, take_media, &got));
        assert(strcmp(got.mime, "audio/x-lightsout-voice") == 0 && got.len > 100);
        assert(!gd_services_chat_media(g_b.services, g_a.who, PEER, take_media, &got));
    }
    stop_side(&g_a);
    stop_side(&g_b);

    /* An app of version 1 takes text and nothing else. */
    fresh(&g_a, "mc");
    g_b = (side_t){.name = "md", .old = true};
    start_side(&g_b);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "open", g_b.id, NULL) == 200 && act(&g_a, "send", g_b.id, "hello") == 200);
    WAIT(count(&g_a, "delivered") == 1);
    assert(RECORD("true", "false") == 409 && strncmp(err, "Update the app on ", 18) == 0);
#undef RECORD
    stop_side(&g_a);
    stop_side(&g_b);
}

/* ---- a live talk from a chat (K7) ---- */

/* The walkie-talkie's channel: members, or 0 outside of one. `direct` gets its contact. */
static size_t talking(side_t *s, char direct[33]) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    const tr_jv_t *c = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "walkie"), "channel");
    size_t n = tr_jv_len(tr_jv_get(c, "members"));
    if (direct) snprintf(direct, 33, "%s", tr_jv_str(tr_jv_get(c, "direct"), ""));
    tr_json_free(root);
    free(json);
    return n;
}

/* A friend's phone that is no friend itself may ask for a live talk; a stranger may not. */
static void test_direct_of_person(void) {
    fresh(&g_a, "pa");
    fresh(&g_b, "pb");
    fresh(&g_c, "pc"); /* pa's computer, the only friend of pb */
    same_person(&g_a, &g_c);
    befriend(&g_c, &g_b);
    befriend(&g_b, &g_c);
    introduce(g_c.n, g_b.n);
    assert(act(&g_c, "send", g_b.id, "from the computer") == 200);
    WAIT(stored_for(&g_b, g_a.who));
    assert(act(&g_b, "open", g_a.who, NULL) == 200);
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", g_b.id, "from the phone") == 200);
    WAIT(said(&g_b, "from the phone") == 1);
    char err[128];
    tr_nearby_prompt_t p;
    assert(post(&g_a, "walkie", "direct", err, "{\"id\":\"%s\"}", g_b.who) == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1);
    assert(strcmp(p.service, "walkie") == 0 && strcmp(p.peer_id, g_a.id) == 0 && answer_page(&g_b, p.id, true) == 200);
    WAIT(talking(&g_a, NULL) == 2 && talking(&g_b, NULL) == 2);
    assert(post(&g_a, "walkie", "leave", err, "{}") == 200);
    WAIT(talking(&g_b, NULL) == 0);
    stop_side(&g_a);
    stop_side(&g_c);

    fresh(&g_a, "pd");
    introduce(g_a.n, g_b.n);
    assert(act(&g_a, "send", g_b.id, "hello") == 200);
    WAIT(tr_nearby_prompts(g_b.n, &p, 1) == 1 && strcmp(p.service, "chat") == 0);
    assert(post(&g_a, "walkie", "direct", err, "{\"id\":\"%s\"}", g_b.id) == 200);
    WAIT(talking(&g_a, NULL) == 0);
    assert(tr_nearby_prompts(g_b.n, &p, 1) == 1 && strcmp(p.service, "chat") == 0);
    stop_side(&g_a);
    stop_side(&g_b);
}

static void test_direct(void) {
    fresh(&g_a, "da");
    fresh(&g_b, "db");
    fresh(&g_c, "dc"); /* da's computer */
    same_person(&g_a, &g_c);
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    befriend(&g_c, &g_b);
    befriend(&g_b, &g_c);
    introduce(g_a.n, g_b.n);
    introduce(g_b.n, g_a.n);
    assert(act(&g_a, "send", g_b.id, "from the phone") == 200);
    WAIT(stored_for(&g_b, g_a.who));
    assert(act(&g_b, "open", g_a.who, NULL) == 200);
    char err[128], direct[33];
#define CALL() post(&g_b, "walkie", "direct", err, "{\"id\":\"%s\"}", g_a.who)
#define TALK(side, how) assert(post(side, "chat", "talk", err, "{\"id\":\"%s\",\"talk\":\"" how "\"}", g_b.who) == 200)
    assert(post(&g_b, "walkie", "direct", err, "{\"id\":\"" PEER "\"}") == 404);

    /* ask: the present question, though the walkie-talkie is off on both sides */
    assert(CALL() == 200 && talking(&g_b, direct) == 1 && strcmp(direct, g_a.who) == 0);
    tr_nearby_prompt_t p;
    WAIT(tr_nearby_prompts(g_a.n, &p, 1) == 1);
    assert(strcmp(p.service, "walkie") == 0 && answer_page(&g_a, p.id, true) == 200);
    WAIT(talking(&g_b, NULL) == 2 && talking(&g_a, direct) == 2);
    assert(strcmp(direct, g_b.who) == 0 && mics() == 0);
    assert(CALL() == 200); /* the same talk */
    assert(post(&g_a, "walkie", "leave", err, "{}") == 200);
    WAIT(talking(&g_b, NULL) == 0); /* it closes when the other leaves */

    /* off */
    TALK(&g_a, "off");
    assert(CALL() == 200);
    WAIT(talking(&g_b, NULL) == 0);
    assert(talking(&g_a, NULL) == 0 && tr_nearby_prompts(g_a.n, &p, 1) == 0);

    /* on: let in without a question */
    TALK(&g_a, "on");
    assert(CALL() == 200);
    WAIT(talking(&g_b, NULL) == 2 && talking(&g_a, NULL) == 2);
    assert(post(&g_b, "walkie", "talk", err, "{\"on\":true}") == 200 && mics() == 1);
    assert(post(&g_b, "walkie", "leave", err, "{}") == 200 && mics() == 0);
    WAIT(talking(&g_a, NULL) == 0);

    /* Two devices: the first that joins stays, the other invitation ends. */
    TALK(&g_a, "ask");
    introduce(g_c.n, g_b.n);
    introduce(g_b.n, g_c.n);
    assert(act(&g_c, "send", g_b.id, "from the computer") == 200);
    WAIT(said(&g_b, "from the computer") == 1);
    TALK(&g_c, "on");
    assert(CALL() == 200);
    WAIT(talking(&g_c, NULL) == 2 && tr_nearby_prompts(g_a.n, &p, 1) == 1);
    assert(answer_page(&g_a, p.id, true) == 200);
    usleep(500 * 1000);
    assert(talking(&g_a, NULL) == 0 && talking(&g_b, NULL) == 2 && talking(&g_c, NULL) == 2);
    assert(post(&g_c, "walkie", "leave", err, "{}") == 200);
    WAIT(talking(&g_b, NULL) == 0);
#undef CALL
#undef TALK
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
}
