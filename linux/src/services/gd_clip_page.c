#include "gd_clip_internal.h"

#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RUNTIME_LEAF "ghostdesk-clip"

/* ---- the sends; with the lock held ---- */

size_t gd_clip_active(const gd_clip_t *c) {
    size_t count = 0;
    for (size_t i = 0; i < ACTIVE_MAX; ++i) count += c->in[i].ch != NULL;
    for (size_t i = 0; i < c->outs; ++i) count += c->out[i].phase == SENDING;
    return count;
}

out_t *gd_clip_out(gd_clip_t *c, const char *channel) {
    for (size_t i = 0; i < c->outs; ++i) {
        if (strcmp(c->out[i].channel, channel) == 0) return &c->out[i];
    }
    return NULL;
}

void gd_clip_finish(out_t *o, const char *why) {
    if (o->phase != SENDING) return;
    o->phase = why ? FAILED : DONE;
    snprintf(o->why, sizeof(o->why), "%s", why ? why : "");
    o->done_ms = gd_clip_now_ms();
    gd_clip_wipe(&o->data, o->len);
}

void gd_clip_release_out(out_t *o) {
    gd_clip_wipe(&o->data, o->len);
    tr_nearby_channel_unref(o->ch);
    memset(o, 0, sizeof(*o));
}

/* ---- sending, on a thread of its own: a channel's thread also writes ---- */

/* Queues what there is room for; true while something is still to be queued. */
static bool push(out_t *o) {
    const bool bt = tr_nearby_channel_via_bluetooth(o->ch);
    const size_t ahead = tr_nearby_channel_queue_limit(o->ch) / 4;
    const size_t max = bt ? BT_PART_MAX : PART_MAX;
    while (!o->ended) {
        if (tr_nearby_channel_backlog(o->ch) > ahead) return true;
        if (o->at < o->len) {
            const size_t part = o->len - o->at < max ? o->len - o->at : max;
            if (!tr_nearby_channel_send(o->ch, DATA, o->data + o->at, part, false)) return false; /* it is ending */
            o->at += part;
        } else {
            static const char end[] = "{\"t\":\"end\"}";
            (void)tr_nearby_channel_send(o->ch, TR_NEARBY_PACKET_JSON, end, sizeof(end) - 1, false);
            o->ended = true;
        }
    }
    return false;
}

void *gd_clip_sender(void *arg) {
    gd_clip_t *c = arg;
    pthread_mutex_lock(&c->mu);
    while (!c->stopping) {
        bool more = false;
        for (size_t i = 0; i < c->outs; ++i) {
            out_t *o = &c->out[i];
            if (o->phase == SENDING && o->ch) more = push(o) || more;
        }
        if (more) {
            pthread_mutex_unlock(&c->mu);
            usleep(5000);
            pthread_mutex_lock(&c->mu);
        } else {
            pthread_cond_wait(&c->cond, &c->mu);
        }
    }
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

/* ---- the page ---- */

void gd_clip_state(void *self, tr_jb_t *jb) {
    static const char *const phases[] = {"sending", "done", "failed"};
    gd_clip_t *c = self;
    const int64_t now = gd_clip_now_ms();
    pthread_mutex_lock(&c->mu);
    tr_jb_kv_arr_begin(jb, "sends");
    for (size_t i = 0; i < c->outs; ++i) {
        const out_t *o = &c->out[i];
        if (o->phase != SENDING && now - o->done_ms >= SHOWN_MS) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", o->channel);
        tr_jb_kv_str(jb, "device", o->device);
        tr_jb_kv_str(jb, "state", phases[o->phase]);
        tr_jb_kv_str(jb, "why", o->why);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&c->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* The bytes of a text. */
static int from_base64(const tr_jv_t *v, uint8_t **data, size_t *len, char *err, size_t cap) {
    const size_t n = tr_jv_is_str(v) ? v->u.str.len : 0;
    if (n < 4 || n % 4) return fail(400, "Invalid request.", err, cap);
    if (n > (TEXT_MAX + 2) / 3 * 4) return fail(409, "This is too large for the clipboard.", err, cap);
    uint8_t *raw = malloc(n / 4 * 3);
    if (!raw) return fail(503, "This could not be sent.", err, cap);
    int got = EVP_DecodeBlock(raw, (const unsigned char *)v->u.str.s, (int)n);
    got -= v->u.str.s[n - 1] == '=';
    got -= v->u.str.s[n - 2] == '=';
    if (got < 1 || (size_t)got > TEXT_MAX) {
        OPENSSL_cleanse(raw, n / 4 * 3);
        free(raw);
        return got > 0 ? fail(409, "This is too large for the clipboard.", err, cap)
                       : fail(400, "Invalid request.", err, cap);
    }
    *data = raw;
    *len = (size_t)got;
    return 200;
}

/* A file of this user, directly in the runtime folder of the pictures. */
static int from_file(const char *path, uint8_t **data, size_t *len, char *err, size_t cap) {
    const char *run = getenv("XDG_RUNTIME_DIR");
    char dir[512];
    const int n = run && run[0] == '/' ? snprintf(dir, sizeof(dir), "%s/" RUNTIME_LEAF "/", run) : -1;
    if (n < 0 || (size_t)n >= sizeof(dir) || strncmp(path, dir, (size_t)n) != 0) {
        return fail(400, "Invalid request.", err, cap);
    }
    const char *leaf = path + n;
    if (!leaf[0] || strchr(leaf, '/') || !strcmp(leaf, ".") || !strcmp(leaf, "..")) {
        return fail(400, "Invalid request.", err, cap);
    }
    dir[n - 1] = '\0';
    const int folder = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    const int fd = folder < 0 ? -1 : openat(folder, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (folder >= 0) close(folder);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid() || st.st_size < 1) {
        if (fd >= 0) close(fd);
        return fail(400, "Invalid request.", err, cap);
    }
    if (st.st_size > (off_t)PICTURE_MAX) {
        close(fd);
        return fail(409, "This is too large for the clipboard.", err, cap);
    }
    const size_t size = (size_t)st.st_size;
    uint8_t *raw = malloc(size);
    size_t got = 0;
    while (raw && got < size) {
        const ssize_t r = read(fd, raw + got, size - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (!raw || got != size) {
        gd_clip_wipe(&raw, size);
        return fail(503, "This could not be sent.", err, cap);
    }
    *data = raw;
    *len = size;
    return 200;
}

/* The name of an own device in reach, or a sentence. */
static int in_reach(gd_clip_t *c, const char *id, char *err, size_t cap) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    tr_nearby_paired_t paired;
    const bool own = tr_nearby_trust_find(c->trust, id, &paired);
    const size_t count = tr_nearby_devices(c->n, list, TR_NEARBY_DEVICES_MAX);
    size_t i = 0;
    while (i < count && strcmp(list[i].id, id) != 0) ++i;
    if (own && i < count) return 200;
    snprintf(err, cap, "%s is not in reach.", own ? paired.name : i < count ? list[i].name : "That device");
    return 409;
}

/* A place for one more send, the oldest finished one making room. With the lock held. */
static out_t *place(gd_clip_t *c, const char *device) {
    for (size_t i = 0; i < c->outs; ++i) {
        if (c->out[i].phase == SENDING && strcmp(c->out[i].device, device) == 0) return NULL;
    }
    if (gd_clip_active(c) >= ACTIVE_MAX) return NULL;
    if (c->outs == SENDS) {
        size_t i = 0;
        while (i < SENDS && (c->out[i].phase == SENDING || c->out[i].ch)) ++i;
        if (i == SENDS) return NULL;
        gd_clip_release_out(&c->out[i]);
        memmove(&c->out[i], &c->out[i + 1], (SENDS - i - 1) * sizeof(c->out[0]));
        c->outs--;
    }
    out_t *o = &c->out[c->outs];
    memset(o, 0, sizeof(*o));
    return o;
}

/* Takes `data` over, or wipes it. */
static int start(gd_clip_t *c, const char *id, const char *type, uint8_t *data, size_t len, tr_jb_t *out,
                 char *err, size_t cap) {
    char args[96], channel[17] = "";
    snprintf(args, sizeof(args), "{\"v\":1,\"type\":\"%s\",\"size\":%zu}", type, len);
    int status = 200;
    pthread_mutex_lock(&c->mu); /* the callbacks of the new channel wait for it */
    out_t *o = place(c, id);
    if (!o) status = fail(409, "A paste is still on its way.", err, cap);
    else if (!tr_nearby_channel_open(c->n, id, SERVICE, args, NULL, channel, err, cap)) status = 409;
    if (status == 200) {
        snprintf(o->channel, sizeof(o->channel), "%s", channel);
        snprintf(o->device, sizeof(o->device), "%s", id);
        o->phase = SENDING;
        o->data = data;
        o->len = len;
        c->outs++;
    }
    pthread_mutex_unlock(&c->mu);
    if (status != 200) {
        gd_clip_wipe(&data, len);
        return status;
    }
    tr_jb_obj_begin(out);
    tr_jb_kv_str(out, "send", channel);
    tr_jb_obj_end(out);
    gd_services_changed(c->services);
    return 200;
}

int gd_clip_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_clip_t *c = self;
    if (strcmp(what, "send") != 0) return fail(404, "Endpoint not implemented", err, cap);
    const tr_jv_t *v = tr_jv_get(body, "id");
    const char *id = tr_jv_str(v, ""), *type = tr_jv_str(tr_jv_get(body, "type"), "");
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!tr_jv_is_str(v) || v->u.str.len != TR_NEARBY_ID_LEN || !tr_nearby_code(id, code) || !gd_clip_mime(type)) {
        return fail(400, "Invalid request.", err, cap);
    }
    int status = in_reach(c, id, err, cap);
    if (status != 200) return status;
    const bool text = type[0] == 't';
    const tr_jv_t *source = tr_jv_get(body, text ? "data" : "path");
    uint8_t *data = NULL;
    size_t len = 0;
    if (text) {
        status = from_base64(source, &data, &len, err, cap);
    } else {
        const char *path = tr_jv_str(source, "");
        status = tr_jv_is_str(source) && strlen(path) == source->u.str.len
                     ? from_file(path, &data, &len, err, cap)
                     : fail(400, "Invalid request.", err, cap);
    }
    return status == 200 ? start(c, id, type, data, len, out, err, cap) : status;
}
