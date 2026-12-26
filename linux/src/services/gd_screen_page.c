#include "gd_screen_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TELL_MS 200 /* how often progress is told */
#define HEAD_MIN 33 /* the signature and the whole IHDR */

/* Pictures of other devices, as they arrive and as the hub page sees them. */

/* ---- the memory ---- */

static void let_go(png_t *p) {
    if (!p || atomic_fetch_sub(&p->refs, 1) != 1) return;
    explicit_bzero(p->data, p->len);
    free(p);
}

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool is_png(const shot_t *s) {
    const uint8_t *p = s->png->data;
    return s->png->len >= HEAD_MIN && memcmp(p, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) == 0 &&
           be32(p + 16) == (uint32_t)s->width && be32(p + 20) == (uint32_t)s->height;
}

/* ---- one shot; with the lock held ---- */

static bool whole(const shot_t *s) { return s->png && s->done == s->png->len; }

static void release(shot_t *s) {
    let_go(s->png);
    tr_nearby_channel_unref(s->ch);
    memset(s, 0, sizeof(*s));
}

static void failed(shot_t *s, const char *why) {
    let_go(s->png);
    s->png = NULL;
    s->phase = FAILED;
    snprintf(s->why, sizeof(s->why), "%s", why);
    s->until_ms = gd_screen_now_ms() + gd_screen_keep_ms();
    if (s->ch) tr_nearby_channel_close(s->ch, why);
}

static shot_t *by_channel(gd_screen_t *g, const char *channel) {
    for (size_t i = 0; i < SHOTS; ++i) {
        if (g->shots[i].used && strcmp(g->shots[i].channel, channel) == 0) return &g->shots[i];
    }
    return NULL;
}

static bool active(const shot_t *s) { return s->used && (s->phase == ASKING || s->phase == LOADING); }

/* The place for a picture of this device: its last one, a free one, or that of the oldest one. */
static shot_t *place(gd_screen_t *g, const char *device) {
    shot_t *best = NULL;
    for (size_t i = 0; i < SHOTS; ++i) {
        shot_t *s = &g->shots[i];
        if (s->used && strcmp(s->device, device) == 0) return s;
        if (active(s)) continue;
        if (!best || (best->used && (!s->used || s->until_ms < best->until_ms))) best = s;
    }
    return best;
}

/* ---- the channel ---- */

bool gd_screen_shot_opened(gd_screen_t *g, tr_nearby_channel_t *ch) {
    shot_t *s = by_channel(g, tr_nearby_channel_id(ch));
    if (!s || s->phase != ASKING) { /* dropped meanwhile */
        tr_nearby_channel_close(ch, "ended");
        return false;
    }
    s->ch = tr_nearby_channel_ref(ch);
    s->phase = LOADING;
    s->until_ms = gd_screen_now_ms() + gd_screen_total_ms();
    return true;
}

static int64_t whole_number(const tr_jv_t *root, const char *key, int64_t max) {
    const tr_jv_t *v = tr_jv_get(root, key);
    const int64_t n = tr_jv_is_int(v) ? tr_jv_i64(v, 0) : 0;
    return n >= 1 && n <= max ? n : 0;
}

/* The "image" message, once. False when it breaks the contract. */
static bool header(shot_t *s, const tr_jv_t *root) {
    const int64_t width = whole_number(root, "width", SIDE_MAX), height = whole_number(root, "height", SIDE_MAX);
    const int64_t bytes = whole_number(root, "bytes", BYTES_MAX);
    if (s->png || !width || !height || !bytes || strcmp(tr_jv_str(tr_jv_get(root, "type"), ""), "image/png") != 0) {
        return false;
    }
    png_t *p = malloc(sizeof(*p) + (size_t)bytes);
    if (!p) return false;
    atomic_init(&p->refs, 1);
    p->len = (size_t)bytes;
    s->png = p;
    s->done = 0;
    s->width = (int)width;
    s->height = (int)height;
    return true;
}

bool gd_screen_shot_packet(gd_screen_t *g, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    shot_t *s = by_channel(g, tr_nearby_channel_id(ch));
    if (!s || s->phase != LOADING) return false; /* it is ending */
    bool ok = true, tell = false;
    if (kind == TR_NEARBY_PACKET_JSON) {
        tr_jv_t *root = tr_json_parse((const char *)data, len);
        if (strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "image") == 0) ok = tell = header(s, root);
        tr_json_free(root);
    } else if (kind == PICTURE) {
        ok = s->png && len > 0 && len <= s->png->len - s->done;
        if (ok) {
            memcpy(s->png->data + s->done, data, len);
            s->done += len;
            if (whole(s)) ok = is_png(s);
            const int64_t now = gd_screen_now_ms();
            tell = now - s->told_ms >= TELL_MS;
            if (tell) s->told_ms = now;
        }
    }
    if (!ok) failed(s, "invalid");
    return tell || !ok;
}

/* Only now is a whole picture ready: until the end, more data would have made it a wrong one. */
bool gd_screen_shot_closed(gd_screen_t *g, tr_nearby_channel_t *ch, const char *reason) {
    shot_t *s = by_channel(g, tr_nearby_channel_id(ch));
    if (!s) return false;
    if (s->phase == LOADING && whole(s)) {
        s->phase = READY;
        s->until_ms = gd_screen_now_ms() + gd_screen_keep_ms();
    } else if (s->phase == ASKING || s->phase == LOADING) {
        /* An end that is no failure there, without the bytes that were promised */
        failed(s, s->phase == LOADING && strcmp(reason, "ended") == 0 ? "invalid" : reason);
    }
    tr_nearby_channel_unref(s->ch);
    s->ch = NULL;
    return true;
}

bool gd_screen_shots_tick(gd_screen_t *g, int64_t now, int64_t *next_ms) {
    bool changed = false;
    for (size_t i = 0; i < SHOTS; ++i) {
        shot_t *s = &g->shots[i];
        if (!s->used || s->phase == ASKING) continue; /* the engine ends an unanswered request */
        if (now >= s->until_ms) {
            if (s->phase == LOADING && whole(s)) { /* all here, but the other side does not say so */
                tr_nearby_channel_close(s->ch, "ended");
                s->until_ms = now + gd_screen_keep_ms();
                continue;
            }
            if (s->phase == LOADING) failed(s, "timeout");
            else release(s);
            changed = true;
        }
        if (s->used && s->until_ms < *next_ms) *next_ms = s->until_ms;
    }
    return changed;
}

void gd_screen_shots_clear(gd_screen_t *g) {
    for (size_t i = 0; i < SHOTS; ++i) release(&g->shots[i]);
}

/* ---- the page ---- */

void gd_screen_state(void *self, tr_jb_t *jb) {
    static const char *const phases[] = {"asking", "loading", "ready", "failed"};
    gd_screen_t *g = self;
    pthread_mutex_lock(&g->mu);
    tr_jb_kv_arr_begin(jb, "shots");
    for (size_t i = 0; i < SHOTS; ++i) {
        const shot_t *s = &g->shots[i];
        if (!s->used) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", s->device);
        tr_jb_kv_str(jb, "channel", s->channel);
        tr_jb_kv_str(jb, "state", phases[s->phase]);
        tr_jb_kv_str(jb, "why", s->why);
        tr_jb_kv_int(jb, "width", s->width);
        tr_jb_kv_int(jb, "height", s->height);
        tr_jb_kv_uint(jb, "done", s->done);
        tr_jb_kv_uint(jb, "bytes", s->png ? s->png->len : 0);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&g->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* A device whose picture is on its way is not asked twice. With the lock held. */
static int shoot(gd_screen_t *g, const tr_jv_t *body, char channel[17], char *err, size_t cap) {
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *id = tr_jv_str(v, "");
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!tr_jv_is_str(v) || v->u.str.len != TR_NEARBY_ID_LEN || !tr_nearby_code(id, code)) {
        return fail(400, "Invalid request.", err, cap);
    }
    shot_t *s = place(g, id);
    if (!s) return fail(409, "Too many devices are being asked.", err, cap);
    if (!active(s)) {
        if (!tr_nearby_channel_open(g->n, id, SERVICE, NULL, NULL, channel, err, cap)) return 409;
        release(s); /* the callbacks of the new channel wait for the lock */
        s->used = true;
        s->phase = ASKING;
        snprintf(s->device, sizeof(s->device), "%s", id);
        memcpy(s->channel, channel, sizeof(s->channel));
    }
    memcpy(channel, s->channel, sizeof(s->channel));
    return 200;
}

static int drop(gd_screen_t *g, const tr_jv_t *body, char *err, size_t cap) {
    shot_t *s = by_channel(g, tr_jv_str(tr_jv_get(body, "channel"), "-"));
    if (!s) return fail(404, "That has ended.", err, cap);
    if (s->ch) tr_nearby_channel_close(s->ch, "ended");
    release(s);
    return 200;
}

int gd_screen_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_screen_t *g = self;
    const bool is_shoot = strcmp(what, "shoot") == 0;
    char channel[17] = "";
    if (!is_shoot && strcmp(what, "drop") != 0) return fail(404, "Endpoint not implemented", err, cap);
    pthread_mutex_lock(&g->mu);
    const int status = is_shoot ? shoot(g, body, channel, err, cap) : drop(g, body, err, cap);
    pthread_mutex_unlock(&g->mu);
    if (status != 200) return status;
    if (is_shoot) {
        tr_jb_obj_begin(out);
        tr_jb_kv_str(out, "channel", channel);
        tr_jb_obj_end(out);
    }
    gd_services_changed(g->services);
    return 200;
}

bool gd_screen_picture(gd_screen_t *g, const char *channel, gd_picture_fn fn, void *user) {
    if (strlen(channel) != 16 || strspn(channel, "0123456789abcdef") != 16) return false;
    png_t *p = NULL;
    pthread_mutex_lock(&g->mu);
    const shot_t *s = by_channel(g, channel);
    if (s && s->phase == READY) {
        p = s->png;
        atomic_fetch_add(&p->refs, 1); /* sending it takes a while: without the lock */
    }
    pthread_mutex_unlock(&g->mu);
    if (!p) return false;
    fn(user, p->data, p->len);
    let_go(p);
    return true;
}
