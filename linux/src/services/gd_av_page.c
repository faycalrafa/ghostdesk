#include "gd_av_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The service as the hub page sees it. */

void gd_av_state(void *self, tr_jb_t *jb) {
    gd_av_t *a = self;
    pthread_mutex_lock(&a->mu);
    for (int out = 0; out < 2; ++out) {
        tr_jb_kv_arr_begin(jb, out ? "sessions" : "playing");
        for (size_t i = 0; i < SLOTS; ++i) {
            session_t *s = &a->s[i];
            if (!s->used || s->out != (out == 1) || (!out && s->closed)) continue;
            tr_jb_obj_begin(jb);
            tr_jb_kv_str(jb, "channel", s->channel);
            tr_jb_kv_str(jb, "id", s->device);
            tr_jb_kv_str(jb, "name", s->name);
            tr_jb_kv_str(jb, "mode", k_modes[s->mode]);
            tr_jb_kv_str(jb, "state", s->closed ? "closed" : s->ch ? "open" : "opening");
            tr_jb_kv_str(jb, "why", s->why);
            tr_jb_kv_bool(jb, "muted", atomic_load(&s->muted));
            tr_jb_kv_int(jb, "volume", s->volume);
            tr_jb_kv_bool(jb, "all", s->all);
            tr_jb_kv_int(jb, "width", s->width);
            tr_jb_kv_int(jb, "height", s->height);
            tr_jb_kv_str(jb, "facing", s->front ? "front" : "back");
            tr_jb_kv_bool(jb, "torch", s->torch);
            tr_jb_obj_end(jb);
        }
        tr_jb_arr_end(jb);
    }
    pthread_mutex_unlock(&a->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static int start(gd_av_t *a, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *id = tr_jv_str(v, "");
    const int mode = gd_av_mode_of(tr_jv_get(body, "mode"));
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!tr_jv_is_str(v) || v->u.str.len != TR_NEARBY_ID_LEN || !tr_nearby_code(id, code) || mode == MODES) {
        return fail(400, "Invalid request.", err, cap);
    }
    for (size_t i = 0; i < SLOTS; ++i) {
        const session_t *o = &a->s[i];
        if (!o->used || !o->out || o->closed || (int)o->mode != mode) continue;
        if (strcmp(o->device, id) == 0) return 200;
        /* One microphone and one camera at a time; several devices can be outputs. */
        if (mode != SPEAKER) return fail(409, "busy: another device is in use for this.", err, cap);
    }
    int out = 0;
    for (size_t i = 0; i < SLOTS; ++i) out += a->s[i].used && a->s[i].out && !a->s[i].closed;
    session_t *s = out < SLOTS - IN_MAX ? gd_av_place(a) : NULL;
    if (!s) return fail(409, "Too many devices are in use.", err, cap);
    s->out = true;
    s->mode = (mode_av_t)mode;
    s->all = mode == SPEAKER && tr_jv_bool(tr_jv_get(body, "all"), false);
    s->width = (int)tr_jv_i64(tr_jv_get(body, "width"), 1280);
    s->height = (int)tr_jv_i64(tr_jv_get(body, "height"), 720);
    s->fps = (int)tr_jv_i64(tr_jv_get(body, "fps"), 30);
    if (!gd_vcam_size_ok(s->width, s->height)) s->width = 1280, s->height = 720;
    if (s->fps < 1 || s->fps > 30) s->fps = 30;
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "mode", k_modes[mode]);
    if (mode == CAMERA) {
        tr_jb_kv_int(&jb, "width", s->width);
        tr_jb_kv_int(&jb, "height", s->height);
        tr_jb_kv_int(&jb, "fps", s->fps);
    }
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    const bool ok = args && tr_nearby_channel_open(a->n, id, SERVICE, args, NULL, s->channel, err, cap);
    free(args);
    if (!ok) {
        s->used = false;
        return 409;
    }
    snprintf(s->device, sizeof(s->device), "%s", id);
    return 200;
}

static void send_on(session_t *s, const char *t, const char *key, int value, bool is_bool) {
    if (!s->ch) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", t);
    if (is_bool) tr_jb_kv_bool(&jb, key, value != 0);
    else tr_jb_kv_int(&jb, key, value);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(s->ch, &jb);
}

static int change(gd_av_t *a, const char *what, const tr_jv_t *body, char *err, size_t cap) {
    session_t *s = gd_av_by_channel(a, tr_jv_str(tr_jv_get(body, "channel"), "-"));
    if (!s || s->closed) return fail(404, "That has ended.", err, cap);
    const tr_jv_t *on = tr_jv_get(body, "on");
    if (strcmp(what, "stop") == 0) {
        gd_av_drop_devices(s);
        s->closed = true;
        if (s->ch) tr_nearby_channel_close(s->ch, "ended");
    } else if (strcmp(what, "mute") == 0 && tr_jv_is_bool(on)) {
        atomic_store(&s->muted, tr_jv_bool(on, false));
        if (s->out) send_on(s, "mute", "on", tr_jv_bool(on, false), true);
    } else if (strcmp(what, "volume") == 0) {
        const int64_t level = tr_jv_i64(tr_jv_get(body, "level"), -1);
        if (level < 0 || level > 100) return fail(400, "Invalid request.", err, cap);
        s->volume = (int)level;
        if (s->out) send_on(s, "volume", "level", s->volume, false);
    } else if (strcmp(what, "camera") == 0 && s->out && s->mode == CAMERA && s->ch) {
        const char *facing = tr_jv_str(tr_jv_get(body, "facing"), "");
        const tr_jv_t *torch = tr_jv_get(body, "torch");
        if ((strcmp(facing, "front") && strcmp(facing, "back")) || !tr_jv_is_bool(torch)) {
            return fail(400, "Invalid request.", err, cap);
        }
        s->front = strcmp(facing, "front") == 0;
        s->torch = tr_jv_bool(torch, false);
        tr_jb_t jb;
        tr_jb_init(&jb, 96);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "camera");
        tr_jb_kv_str(&jb, "facing", s->front ? "front" : "back");
        tr_jb_kv_bool(&jb, "torch", s->torch);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(s->ch, &jb);
    } else if (strcmp(what, "all") == 0 && s->out && s->mode == SPEAKER && tr_jv_is_bool(on)) {
        s->all = tr_jv_bool(on, false);
    } else {
        return fail(400, "Invalid request.", err, cap);
    }
    return 200;
}

int gd_av_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_av_t *a = self;
    (void)out;
    static const char *const known[] = {"stop", "mute", "volume", "camera", "all"};
    bool is_known = false;
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); ++i) is_known |= strcmp(what, known[i]) == 0;
    if (!is_known && strcmp(what, "start") != 0) return fail(404, "Endpoint not implemented", err, cap);
    pthread_mutex_lock(&a->mu);
    const int status = is_known ? change(a, what, body, err, cap) : start(a, body, err, cap);
    pthread_mutex_unlock(&a->mu);
    if (status == 200) {
        gd_av_sink_apply(a);
        gd_services_changed(a->services);
    }
    return status;
}
