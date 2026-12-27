/* Cases of test_walkie.c, which includes this after its helpers: codecs, strangers and locks. */
#pragma once

static bool on(side_t *s) {
    tr_jv_t *root = state(s);
    bool yes = tr_jv_bool(tr_jv_get(WALKIE(root), "on"), false);
    tr_json_free(root);
    return yes;
}

/* "locked" of the channel `s` is in, or of the first one it found. */
static bool locked(side_t *s, bool in_channel) {
    tr_jv_t *root = state(s);
    const tr_jv_t *c = in_channel ? tr_jv_get(WALKIE(root), "channel") : tr_jv_at(tr_jv_get(WALKIE(root), "channels"), 0);
    bool yes = tr_jv_bool(tr_jv_get(c, "locked"), false);
    tr_json_free(root);
    return yes;
}

#define HAS_OPUS ",\"codecs\":[\"opus\"]"
static void forget_sound(fake_member_t *m) {
    pthread_mutex_lock(&m->mu), (m->pcm = m->opus = 0), pthread_mutex_unlock(&m->mu);
}

/* `b` and `c` are already in. */
static void test_codecs(const char *room) {
    if (!gd_voice_available()) {
        puts("test_walkie: the Opus cases are skipped, libopus.so.0 is missing");
        return;
    }
    fake_start(&g_d), fake_start(&g_e);
    fake_join(&g_d, room, HAS_OPUS);
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* Everybody has Opus: a member and the owner speak with 0x31. */
    side_t *speakers[] = {&g_b, &g_a};
    for (int i = 0; i < 2; ++i) {
        forget_heard();
        forget_sound(&g_d);
        assert(TALK(speakers[i]) == 200);
        WAIT(num(&g_c, "floor") > 0);
        speak(400);
        WAIT(streams(GD_AUDIO_PLAY, true) == 2);
        SEES(&g_d, g_d.opus > 0 && g_d.pcm == 0);
        HUSH(speakers[i]);
        WAIT(num(&g_a, "floor") == 0 && num(&g_c, "floor") == 0);
        usleep(200 * 1000); /* what was heard plays out */
    }

    /* One without Opus joins: PCM for all. It leaves: Opus again. */
    fake_join(&g_e, room, "");
    assert(strcmp(g_e.codec, "pcm") == 0);
    SEES(&g_d, strcmp(g_d.codec, "pcm") == 0);
    forget_heard();
    forget_sound(&g_d);
    assert(TALK(&g_c) == 200); /* not the one who just spoke: no pause to wait for */
    WAIT(num(&g_b, "floor") > 0);
    speak(400);
    WAIT(streams(GD_AUDIO_PLAY, true) == 2);
    SEES(&g_d, g_d.pcm > 0 && g_d.opus == 0);
    SEES(&g_e, g_e.pcm > 0 && g_e.opus == 0);
    HUSH(&g_c);
    WAIT(num(&g_a, "floor") == 0);
    fake_leave(&g_e);
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* An ability that changes. */
    fake_say(&g_d, "{\"t\":\"codecs\",\"list\":[]}");
    SEES(&g_d, strcmp(g_d.codec, "pcm") == 0);
    fake_say(&g_d, "{\"t\":\"codecs\",\"list\":[\"opus\"]}");
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* Packets of 0 and 401 bytes of Opus are ignored; a member without Opus never gets 0x31. */
    fake_join(&g_e, room, HAS_OPUS);
    fake_say(&g_d, "{\"t\":\"talk\",\"on\":true}");
    SEES(&g_d, g_d.floor > 0);
    uint8_t data[2 + 401] = {0};
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 401, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 1, false));
    SEES(&g_e, g_e.opus == 1 && g_e.first_opus == 3);
    fake_say(&g_e, "{\"t\":\"codecs\",\"list\":[]}");
    SEES(&g_e, strcmp(g_e.codec, "pcm") == 0);
    forget_sound(&g_e);
    static const uint8_t pcm[2 + 640];
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 1, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x30, pcm, sizeof(pcm), false));
    SEES(&g_e, g_e.pcm == 1);
    assert(g_e.opus == 0);
    fake_say(&g_d, "{\"t\":\"talk\",\"on\":false}");
    fake_leave(&g_e), fake_leave(&g_d);
    WAIT(num(&g_a, "members") == 3 && num(&g_a, "floor") == 0);
}

/* The question `s` shows about a join, answered. */
static void answer_join(side_t *s, bool yes) {
    char prompt[17] = "";
    for (int i = 0; !prompt[0]; ++i, usleep(10 * 1000)) {
        assert(i < 1000);
        tr_jv_t *root = state(s);
        const tr_jv_t *p = tr_jv_at(tr_jv_get(root, "prompts"), 0);
        snprintf(prompt, sizeof(prompt), "%s", tr_jv_str(tr_jv_get(p, "id"), ""));
        assert(!prompt[0] || strstr(tr_jv_str(tr_jv_get(p, "args"), ""), "\"op\":\"join\""));
        tr_json_free(root);
    }
    assert(gd_services_answer(s->services, prompt, yes));
}

/* The device code the list of `s` shows for member `at`, or "". */
static void code_of(side_t *s, size_t at, char code[16]) {
    tr_jv_t *root = state(s);
    const tr_jv_t *m = tr_jv_at(tr_jv_get(tr_jv_get(WALKIE(root), "channel"), "members"), at);
    snprintf(code, 16, "%s", tr_jv_str(tr_jv_get(m, "code"), ""));
    tr_json_free(root);
}

static void ask_join(side_t *s, const char *channel) {
    assert(act(s, "join", "{\"device\":\"%s\",\"channel\":\"%s\"}", &g_a, channel) == 200);
}

/* A device that is neither paired nor a friend. */
static void test_strangers(void) {
    static side_t s = {.name = "ws"};
    start_side(&s);
    introduce(g_a.n, s.n);
    introduce(s.n, g_a.n);

    /* It finds an open channel and joins without a question. */
    char id[17], code[16];
    assert(act(&g_a, "create", "{\"name\":\"Open\"}", NULL, NULL) == 200);
    assert(act(&s, "scan", "{}", NULL, NULL) == 200);
    WAIT((found(&s, id), id[0]));
    assert(!locked(&s, false));
    join(&s, id);
    WAIT(num(&g_a, "members") == 2);
    code_of(&g_a, 1, code);
    assert(code[0]);
    code_of(&s, 0, code);
    assert(!code[0]);
    assert(act(&s, "lock", "{\"on\":true}", NULL, NULL) == 409);
    assert(act(&g_a, "lock", "{\"on\":true}", NULL, NULL) == 200);
    WAIT(locked(&s, true));
    assert(act(&g_a, "lock", "{\"on\":false}", NULL, NULL) == 200);
    WAIT(!locked(&s, true));

    /* Removed: asked for each time, although the channel is open. */
    assert(act(&g_a, "kick", "{\"member\":2}", NULL, NULL) == 200);
    WAIT(num(&s, "members") == -1);
    ask_join(&s, id);
    answer_join(&g_a, false);
    WAIT(num(&s, "members") == -1 && noted(&s, "declined"));
    ask_join(&s, id);
    answer_join(&g_a, true);
    WAIT(num(&s, "members") == 2 && num(&g_a, "members") == 2);
    assert(act(&s, "leave", "{}", NULL, NULL) == 200);
    WAIT(num(&g_a, "members") == 1);
    assert(act(&g_a, "leave", "{}", NULL, NULL) == 200);

    /* Locked: the owner is asked, one yes lets in once. */
    assert(act(&g_a, "create", "{\"name\":\"Shut\",\"locked\":true}", NULL, NULL) == 200);
    assert(locked(&g_a, true));
    usleep(10500 * 1000); /* the next round of the scan */
    assert(act(&s, "scan", "{}", NULL, NULL) == 200);
    WAIT((found(&s, id), id[0] && locked(&s, false)));
    for (int round = 0; round < 2; ++round) {
        ask_join(&s, id);
        answer_join(&g_a, true);
        WAIT(num(&s, "members") == 2 && num(&g_a, "members") == 2);
        assert(locked(&s, true));
        assert(act(&s, "leave", "{}", NULL, NULL) == 200);
        WAIT(num(&g_a, "members") == 1);
    }

    /* Only paired devices may ask: a stranger learns nothing. */
    assert(tr_nearby_trust_set_who(g_a.trust, TR_NEARBY_WHO_PAIRED));
    usleep(10500 * 1000);
    assert(act(&s, "scan", "{}", NULL, NULL) == 200);
    WAIT((found(&s, id), !id[0]));
    assert(tr_nearby_trust_set_who(g_a.trust, TR_NEARBY_WHO_EVERYONE));
    assert(act(&g_a, "leave", "{}", NULL, NULL) == 200);
    stop_side(&s);
}

/* A 3.0 device says nothing about locks. */
static void test_old_status(void) {
    static struct gd_walkie w;
    static const char json[] = "{\"callsign\":\"old\",\"channels\":[{\"id\":\"0123456789abcdef\",\"name\":\"Old\",\"count\":1}]}";
    tr_jv_t *args = tr_json_parse(json, strlen(json));
    assert(args);
    w.found[0].locked = true;
    gd_walkie_found(&w, "d", args);
    assert(w.found_count == 1 && !w.found[0].locked);
    tr_json_free(args);
}
