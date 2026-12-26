#pragma once

/* What the page does and sees, for test_screen.c, which includes this after its two sides are defined. */

static int act(side_t *s, const char *action, const char *key, const char *value, char channel[17]) {
    char err[128] = "", text[128];
    snprintf(text, sizeof(text), "{\"%s\":\"%s\"}", key, value);
    tr_jv_t *body = tr_json_parse(text, strlen(text));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "screen", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    size_t len = 0;
    char *json = tr_jb_take(&out, &len);
    if (channel && status == 200) {
        tr_jv_t *root = tr_json_parse(json, len);
        snprintf(channel, 17, "%s", tr_jv_str(tr_jv_get(root, "channel"), ""));
        assert(strlen(channel) == 16);
        tr_json_free(root);
    }
    free(json);
    return status;
}

static char g_ch[17];
/* 409: the channels that just ended still hold the places of this device, which takes longer on a busy computer. */
static void shoot(side_t *s, const side_t *to) {
    int status = 409;
    for (int i = 0; status == 409 && i < 500; ++i) {
        if (i) usleep(10 * 1000);
        status = act(s, "shoot", "id", tr_nearby_id(to->n), g_ch);
    }
    assert(status == 200);
}

/* Is the shot of g_ch in this state, for this reason? */
static bool is(side_t *s, const char *state, const char *why) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    const tr_jv_t *a = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "screen"), "shots");
    assert(tr_jv_is_arr(a) && tr_jv_len(a) <= 4);
    bool yes = false;
    for (size_t i = 0; i < tr_jv_len(a); ++i) {
        const tr_jv_t *e = tr_jv_at(a, i);
        if (strcmp(tr_jv_str(tr_jv_get(e, "channel"), ""), g_ch) != 0) continue;
        yes = !strcmp(tr_jv_str(tr_jv_get(e, "state"), ""), state) && !strcmp(tr_jv_str(tr_jv_get(e, "why"), ""), why);
        if (yes && !strcmp(state, "ready")) {
            assert(tr_jv_i64(tr_jv_get(e, "done"), 0) == tr_jv_i64(tr_jv_get(e, "bytes"), -1));
            assert(tr_jv_i64(tr_jv_get(e, "width"), 0) == 1920 && tr_jv_i64(tr_jv_get(e, "height"), 0) == 1080);
        }
    }
    tr_json_free(root);
    return yes;
}

static void compare(void *user, const uint8_t *png, size_t len) {
    *(bool *)user = len == atomic_load(&g_len) && memcmp(png, g_png, len) == 0;
}
static bool there(side_t *s) {
    bool same = false;
    assert(gd_services_picture(s->services, g_ch, compare, &same) == same);
    return same;
}

static bool prompt(char id[17]) {
    tr_nearby_prompt_t p;
    if (tr_nearby_prompts(g_a.n, &p, 1) != 1) return false;
    assert(strcmp(p.service, "screen") == 0);
    snprintf(id, 17, "%s", p.id);
    return true;
}
