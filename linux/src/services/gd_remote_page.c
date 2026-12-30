#include "gd_remote_internal.h"

#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>

/* Controlling another device, and the service as the hub page sees it. */

static out_t *out_of(gd_remote_t *r, const char *device) {
    for (size_t i = 0; i < OUT_MAX; ++i) {
        if (strcmp(r->out[i].id, device) == 0) return &r->out[i];
    }
    return NULL;
}

static out_t *out_by_channel(gd_remote_t *r, const char *channel) {
    for (size_t i = 0; i < OUT_MAX; ++i) {
        if (r->out[i].id[0] && strcmp(r->out[i].channel, channel) == 0) return &r->out[i];
    }
    return NULL;
}

const char *gd_remote_sender_open(gd_remote_t *r, tr_nearby_channel_t *ch, const tr_jv_t *answer_args) {
    out_t *o = out_by_channel(r, tr_nearby_channel_id(ch));
    if (!o || o->closed) return "ended"; /* closed while it was being opened */
    o->ch = tr_nearby_channel_ref(ch);
#ifdef GHOSTDESK_TEST_HOOKS
    o->ch_id = ++r->next_ch_id;
#endif
    o->text = tr_jv_bool(tr_jv_get(answer_args, "text"), false);
    o->pointer = tr_jv_bool(tr_jv_get(answer_args, "pointer"), false);
    o->nav = tr_jv_bool(tr_jv_get(answer_args, "nav"), false);
    o->gamepad = tr_jv_bool(tr_jv_get(answer_args, "gamepad"), false);
    return NULL;
}

void gd_remote_sender_packet(gd_remote_t *r, const tr_nearby_channel_t *ch, const uint8_t *data, size_t len) {
    out_t *o = out_by_channel(r, tr_nearby_channel_id(ch));
    if (!o) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    if (strcmp(t, "need") == 0) {
        const char *what = tr_jv_str(tr_jv_get(root, "what"), "");
        if (!strcmp(what, "accessibility") || !strcmp(what, "bluetooth") || !strcmp(what, "uinput")) {
            snprintf(o->need, sizeof(o->need), "%s", what);
        }
    } else if (strcmp(t, "untyped") == 0) {
        int64_t count = tr_jv_i64(tr_jv_get(root, "count"), 0);
        if (count > 0 && count <= GD_REMOTE_TEXT_MAX) o->untyped += count;
    }
    tr_json_free(root);
}

void gd_remote_sender_close(gd_remote_t *r, const tr_nearby_channel_t *ch, const char *reason) {
    out_t *o = out_by_channel(r, tr_nearby_channel_id(ch));
    if (!o) return;
    tr_nearby_channel_unref(o->ch);
    o->ch = NULL;
    if (!o->closed) snprintf(o->why, sizeof(o->why), "%s", reason);
    o->closed = true;
}

/* ---- the page ---- */

void gd_remote_state(void *self, tr_jb_t *jb) {
    gd_remote_t *r = self;
    const char *unavailable = tr_uinput_remote_unavailable_reason();
    if (unavailable) tr_jb_kv_str(jb, "unavailable", unavailable);
    pthread_mutex_lock(&r->mu);
    tr_jb_kv_arr_begin(jb, "controllers");
    for (size_t i = 0; i < IN_MAX; ++i) {
        const in_t *s = &r->in[i];
        if (!s->ch || s->over) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", tr_nearby_channel_device(s->ch));
        tr_jb_kv_str(jb, "name", s->name);
#ifdef GHOSTDESK_TEST_HOOKS
        tr_jb_kv_uint(jb, "chId", s->ch_id);
        tr_jb_kv_uint(jb, "rxPackets", s->rx_packets);
#endif
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "sessions");
    for (size_t i = 0; i < OUT_MAX; ++i) {
        const out_t *o = &r->out[i];
        if (!o->id[0]) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", o->id);
        tr_jb_kv_str(jb, "state", o->closed ? "closed" : o->ch ? "open" : "opening");
        tr_jb_kv_str(jb, "why", o->why);
        tr_jb_kv_bool(jb, "text", o->text);
        tr_jb_kv_bool(jb, "pointer", o->pointer);
        tr_jb_kv_bool(jb, "nav", o->nav);
        tr_jb_kv_bool(jb, "gamepad", o->gamepad);
        tr_jb_kv_str(jb, "need", o->need);
        tr_jb_kv_uint(jb, "untyped", (uint64_t)o->untyped);
#ifdef GHOSTDESK_TEST_HOOKS
        tr_jb_kv_uint(jb, "chId", o->ch_id);
#endif
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&r->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static int open_to(gd_remote_t *r, const char *id, const tr_jv_t *use, char *err, size_t cap) {
    out_t *o = out_of(r, id);
    if (o && !o->closed) return 200;
    for (size_t i = 0; !o && i < OUT_MAX; ++i) {
        if (!r->out[i].id[0]) o = &r->out[i];
    }
    for (size_t i = 0; !o && i < OUT_MAX; ++i) {
        if (r->out[i].closed) o = &r->out[i];
    }
    if (!o) return fail(409, "Too many devices are being controlled.", err, cap);
    const char *args = strcmp(tr_jv_str(use, ""), "gamepad") == 0 ? "{\"use\":\"gamepad\"}" : "{\"use\":\"remote\"}";
    tr_nearby_channel_unref(o->ch); /* one that is still ending: its on_close finds no place */
    memset(o, 0, sizeof(*o));
    if (!tr_nearby_channel_open(r->n, id, SERVICE, args, NULL, o->channel, err, cap)) return 409;
    snprintf(o->id, sizeof(o->id), "%s", id);
    return 200;
}

/* Every packet is checked before the first is sent. A packet is its kind, then the payload. */
static int events(gd_remote_t *r, const char *id, const tr_jv_t *list, char *err, size_t cap) {
    out_t *o = out_of(r, id);
    if (!o || !o->ch) return fail(409, "Not connected.", err, cap);
    size_t count = tr_jv_len(list);
    if (!count || count > BATCH_MAX) return fail(400, "Invalid request.", err, cap);
    for (int send = 0; send < 2; ++send) {
        for (size_t i = 0; i < count; ++i) {
            const tr_jv_t *v = tr_jv_at(list, i);
            unsigned char raw[(1 + GD_REMOTE_PAYLOAD_MAX + 2) / 3 * 3];
            size_t len = tr_jv_is_str(v) ? v->u.str.len : 0;
            if (len < 4 || len % 4 || len / 4 * 3 > sizeof(raw)) return fail(400, "Invalid request.", err, cap);
            int n = EVP_DecodeBlock(raw, (const unsigned char *)v->u.str.s, (int)len);
            n -= v->u.str.s[len - 1] == '=';
            n -= v->u.str.s[len - 2] == '=';
            gd_remote_event_t e;
            if (n < 1 || gd_remote_decode(raw[0], raw + 1, (size_t)n - 1, &e) != GD_REMOTE_OK) {
                return fail(400, "Invalid request.", err, cap);
            }
            if (send) (void)tr_nearby_channel_send(o->ch, raw[0], raw + 1, (size_t)n - 1, gd_remote_droppable(raw[0], raw + 1, (size_t)n - 1));
        }
    }
    return 200;
}

int gd_remote_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_remote_t *r = self;
    (void)out;
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *id = tr_jv_str(v, "");
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!tr_jv_is_str(v) || v->u.str.len != ID_LEN || !tr_nearby_code(id, code)) {
        return fail(400, "Invalid request.", err, cap);
    }
    int status = 200;
    pthread_mutex_lock(&r->mu);
    if (strcmp(what, "open") == 0) {
        status = open_to(r, id, tr_jv_get(body, "use"), err, cap);
    } else if (strcmp(what, "events") == 0) {
        status = events(r, id, tr_jv_get(body, "packets"), err, cap);
    } else if (strcmp(what, "close") == 0) {
        out_t *o = out_of(r, id);
        if (o) {
            o->closed = true;
            o->why[0] = '\0';
            if (o->ch) tr_nearby_channel_close(o->ch, "ended");
        }
    } else if (strcmp(what, "stop") == 0) { /* what "Stop" of the notice does */
        for (size_t i = 0; i < IN_MAX; ++i) {
            in_t *s = &r->in[i];
            if (!s->ch || strcmp(tr_nearby_channel_device(s->ch), id) != 0) continue;
            gd_remote_end(r, s);
            tr_nearby_channel_close(s->ch, "ended");
        }
    } else {
        status = fail(404, "Endpoint not implemented", err, cap);
    }
    pthread_mutex_unlock(&r->mu);
    if (status == 200 && strcmp(what, "events") != 0) gd_services_changed(r->services);
    return status;
}
