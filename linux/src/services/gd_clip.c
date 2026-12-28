#include "gd_clip_internal.h"

#include "tr_input.h"

#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int64_t gd_clip_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void gd_clip_wipe(uint8_t **data, size_t len) {
    if (*data) OPENSSL_cleanse(*data, len);
    free(*data);
    *data = NULL;
}

const char *gd_clip_mime(const char *type) {
    if (!strcmp(type, "text/plain")) return "text/plain;charset=utf-8";
    if (!strcmp(type, "image/png")) return "image/png";
    if (!strcmp(type, "image/jpeg")) return "image/jpeg";
    return NULL;
}

/* ---- the slots; with the lock held ---- */

static bool receiving(const gd_clip_t *c, const char *device) {
    size_t i = 0;
    while (i < ACTIVE_MAX && !(c->in[i].ch && strcmp(c->in[i].device, device) == 0)) ++i;
    return i < ACTIVE_MAX;
}

static in_t *in_of(gd_clip_t *c, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < ACTIVE_MAX; ++i) {
        if (c->in[i].ch == ch) return &c->in[i];
    }
    return NULL;
}

static void release_in(in_t *s) {
    gd_clip_wipe(&s->data, s->size);
    memset(s, 0, sizeof(*s));
}

/* ---- what arrives ---- */

static size_t limit_of(const char *mime) { return mime[0] == 't' ? TEXT_MAX : PICTURE_MAX; }

/* The args of a request: NULL and `mime`, `size`, or why not. */
static const char *asked(const tr_jv_t *args, bool bluetooth, const char **mime, size_t *size) {
    const tr_jv_t *v = tr_jv_get(args, "v"), *type = tr_jv_get(args, "type"), *n = tr_jv_get(args, "size");
    *mime = tr_jv_is_str(type) ? gd_clip_mime(tr_jv_str(type, "")) : NULL;
    const int64_t bytes = tr_jv_is_int(n) ? tr_jv_i64(n, 0) : 0;
    if (!tr_jv_is_int(v) || tr_jv_i64(v, 0) != 1 || !*mime || bytes < 1) return "invalid";
    *size = (size_t)bytes;
    if (*size > limit_of(*mime) || (bluetooth && (*mime)[0] != 't')) return "limit";
    return NULL;
}

/* Well-formed UTF-8 without NUL. */
static bool is_text(const uint8_t *p, size_t len) {
    size_t i = 0;
    while (i < len) {
        const uint8_t b = p[i];
        size_t more;
        uint32_t cp, min;
        if (b == 0) return false;
        if (b < 0x80) { ++i; continue; }
        if ((b & 0xe0) == 0xc0) more = 1, cp = b & 0x1f, min = 0x80;
        else if ((b & 0xf0) == 0xe0) more = 2, cp = b & 0x0f, min = 0x800;
        else if ((b & 0xf8) == 0xf0) more = 3, cp = b & 0x07, min = 0x10000;
        else return false;
        if (len - i <= more) return false;
        for (size_t k = 1; k <= more; ++k) {
            if ((p[i + k] & 0xc0) != 0x80) return false;
            cp = cp << 6 | (p[i + k] & 0x3f);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
        i += more + 1;
    }
    return true;
}

static bool right(const in_t *s) {
    if (s->got != s->size) return false;
    if (s->mime[0] == 't') return is_text(s->data, s->got);
    if (!strcmp(s->mime, "image/png")) return s->got >= 8 && !memcmp(s->data, "\x89PNG\r\n\x1a\n", 8);
    return s->got >= 3 && !memcmp(s->data, "\xff\xd8\xff", 3);
}

static void answer(tr_nearby_channel_t *ch, const char *why) {
    tr_jb_t jb;
    tr_jb_init(&jb, 48);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", why ? "no" : "set");
    if (why) tr_jb_kv_str(&jb, "why", why);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

/* A packet of a channel that was let in. */
static void take(gd_clip_t *c, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    bool end = false;
    if (kind == TR_NEARBY_PACKET_JSON) {
        tr_jv_t *root = tr_json_parse((const char *)data, len);
        end = strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "end") == 0;
        tr_json_free(root);
        if (!end) return;
    } else if (kind != DATA) {
        return;
    }
    pthread_mutex_lock(&c->mu);
    in_t *s = in_of(c, ch);
    if (!s) { /* answered already */
        pthread_mutex_unlock(&c->mu);
        return;
    }
    const size_t max = tr_nearby_channel_via_bluetooth(ch) ? BT_PART_MAX : PART_MAX;
    if (!end && len > 0 && len <= max && len <= s->size - s->got) {
        memcpy(s->data + s->got, data, len);
        s->got += len;
        pthread_mutex_unlock(&c->mu);
        return;
    }
    in_t done = *s;
    memset(s, 0, sizeof(*s)); /* free before the asker hears of the end and may ask again */
    pthread_mutex_unlock(&c->mu);
    const char *why = !end || !right(&done) ? "invalid"
                      : tr_clipboard_write(done.mime, done.data, done.got) != 0 ? "unavailable"
                                                                                : NULL;
    gd_clip_wipe(&done.data, done.size);
    answer(ch, why);
}

/* The answer to what this computer sends. */
static void told(gd_clip_t *c, tr_nearby_channel_t *ch, const uint8_t *data, size_t len) {
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    const bool set = strcmp(t, "set") == 0, no = strcmp(t, "no") == 0;
    bool changed = false;
    pthread_mutex_lock(&c->mu);
    out_t *o = gd_clip_out(c, tr_nearby_channel_id(ch));
    if (o && o->phase == SENDING && (set || no)) {
        const char *why = tr_jv_str(tr_jv_get(root, "why"), "");
        gd_clip_finish(o, set && o->ended ? NULL : strcmp(why, "unavailable") == 0 ? "unavailable" : "invalid");
        changed = true;
    }
    pthread_mutex_unlock(&c->mu);
    tr_json_free(root);
    if (!changed) return;
    tr_nearby_channel_close(ch, "ended");
    gd_services_changed(c->services);
}

/* ---- the service ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_clip_t *c = user;
    const char *mime = NULL;
    size_t size = 0;
    if (ask->relation != TR_NEARBY_OWN) *reason = "unpaired";
    else *reason = asked(ask->args, ask->via_bluetooth, &mime, &size);
    if (!*reason) {
        pthread_mutex_lock(&c->mu);
        if (c->stopping) *reason = "unavailable";
        else if (receiving(c, ask->id) || gd_clip_active(c) >= ACTIVE_MAX) *reason = "busy";
        pthread_mutex_unlock(&c->mu);
    }
    if (*reason) return TR_NEARBY_TURN_AWAY;
    *answer_args = strdup("{\"v\":1}");
    return TR_NEARBY_LET_IN;
}

/* A device that was let in. Returns why not, or NULL. With the lock held. */
static const char *admit(gd_clip_t *c, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask) {
    const char *mime = NULL;
    size_t size = 0;
    if (!tr_nearby_trust_find(c->trust, ask->id, NULL)) return "unpaired";
    const char *why = asked(ask->args, tr_nearby_channel_via_bluetooth(ch), &mime, &size);
    if (why) return why;
    if (receiving(c, ask->id) || gd_clip_active(c) >= ACTIVE_MAX) return "busy";
    in_t *s = in_of(c, NULL);
    if (!s || !(s->data = malloc(size))) return "unavailable";
    s->ch = ch;
    s->mime = mime;
    s->size = size;
    s->got = 0;
    snprintf(s->device, sizeof(s->device), "%s", ask->id);
    return NULL;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_clip_t *c = user;
    (void)answer_args;
    const char *why = NULL;
    pthread_mutex_lock(&c->mu);
    if (tr_nearby_channel_incoming(ch)) {
        why = admit(c, ch, ask);
    } else {
        out_t *o = gd_clip_out(c, tr_nearby_channel_id(ch));
        if (o && o->phase == SENDING) {
            o->ch = tr_nearby_channel_ref(ch);
            o->opened = true;
            pthread_cond_broadcast(&c->cond);
        } else {
            why = "ended";
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (why) tr_nearby_channel_close(ch, why);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_clip_t *c = user;
    if (tr_nearby_channel_incoming(ch)) take(c, ch, kind, data, len);
    else if (kind == TR_NEARBY_PACKET_JSON) told(c, ch, data, len);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_clip_t *c = user;
    bool changed = false;
    pthread_mutex_lock(&c->mu);
    if (tr_nearby_channel_incoming(ch)) {
        in_t *s = in_of(c, ch);
        if (s) release_in(s);
    } else {
        out_t *o = gd_clip_out(c, tr_nearby_channel_id(ch));
        if (o) {
            changed = o->phase == SENDING;
            /* Refused as unknown: a version before the service. */
            const char *why = !o->opened && !strcmp(reason, "unavailable") ? "unsupported"
                              : !strcmp(reason, "ended")                    ? "connection"
                                                                            : reason;
            gd_clip_finish(o, why);
            tr_nearby_channel_unref(o->ch);
            o->ch = NULL;
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (changed) gd_services_changed(c->services);
}

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_clip_t *c = self;
    pthread_mutex_lock(&c->mu);
    c->stopping = true;
    pthread_cond_broadcast(&c->cond);
    pthread_mutex_unlock(&c->mu);
    pthread_join(c->sender, NULL);
    for (size_t i = 0; i < ACTIVE_MAX; ++i) release_in(&c->in[i]);
    for (size_t i = 0; i < c->outs; ++i) gd_clip_release_out(&c->out[i]);
    pthread_cond_destroy(&c->cond);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

void gd_clip_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_clip_t *c = calloc(1, sizeof(*c));
    if (!c) return;
    c->services = s;
    c->n = gd_services_nearby(s);
    c->trust = trust;
    pthread_mutex_init(&c->mu, NULL);
    pthread_cond_init(&c->cond, NULL);
    if (pthread_create(&c->sender, NULL, gd_clip_sender, c) != 0) {
        pthread_cond_destroy(&c->cond);
        pthread_mutex_destroy(&c->mu);
        free(c);
        return;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_clip_state, .action = gd_clip_action, .stop = stop};
    if (!gd_services_add(s, &ops, c)) {
        stop(c);
        return;
    }
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                         .on_close = on_close, .user = c, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(c->n, &service)) fprintf(stderr, "Clipboard: the service could not be added\n");
}
