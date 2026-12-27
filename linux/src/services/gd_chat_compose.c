/* The new messages the hub page writes: text, reactions, files and voice messages (C3, C4). What
 * else it can do is in gd_chat_actions.c. */

#include "gd_chat_internal.h"

#include <fcntl.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GONE "This chat is no longer here."

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* The device's name, or else what the contact or the lists call it; false when nobody knows it. */
bool gd_chat_known(gd_chat_t *c, const char *id, char name[64]) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(devices[i].id, id) != 0) continue;
        snprintf(name, 64, "%s", devices[i].name);
        return true;
    }
    const gd_contact_t *k = gd_contacts_find(c->contacts, id);
    tr_nearby_paired_t paired;
    tr_nearby_friend_t f;
    name[0] = '\0';
    if (k && k->name[0]) snprintf(name, 64, "%s", k->name);
    else if (tr_nearby_trust_find(c->trust, id, &paired)) snprintf(name, 64, "%s", paired.name);
    else if (tr_nearby_friends_find(tr_nearby_friends_of(c->n), id, &f)) snprintf(name, 64, "%s", f.name);
    return name[0] != '\0';
}

/* The contact to do something with: one that is there, or one for a device that is known. A person
 * keeps the name of their card. */
gd_contact_t *gd_chat_reach(gd_chat_t *c, const char *given, const char *id) {
    char name[64];
    gd_contact_t *k = gd_contacts_find(c->contacts, id);
    if (!gd_chat_known(c, given, name)) return k;
    if (!k) k = gd_chat_contact(c, id);
    if (k && !k->card && strcmp(k->name, name) != 0) {
        tr_card_clean_name(name, k->name);
        gd_contacts_changed(c->contacts, k);
    }
    return k;
}

/* The thread to write into. `v2`: the message is one an app of version 1 does not know. */
static int writable(gd_chat_t *c, const char *given, const char *id, bool v2, thread_t **t, char *err, size_t cap) {
    gd_contact_t *k = gd_chat_reach(c, given, id);
    if (!k) return fail(404, GONE, err, cap);
    if (k->blocked) return fail(409, "You blocked this device.", err, cap);
    *t = gd_chat_thread_of(c, k->id);
    if (!*t) return fail(503, "This message could not be saved.", err, cap);
    if (v2 && (*t)->old) {
        snprintf(err, cap, "Update the app on %s's device.", k->name);
        return 409;
    }
    return 200;
}

gd_chat_msg_t *gd_chat_message_of(const thread_t *t, const char *id) {
    for (size_t i = 0; t && i < t->log.count; ++i) {
        if (strcmp(t->log.msg[i].id, id) == 0) return &t->log.msg[i];
    }
    return NULL;
}

/* ---- new messages ---- */

/* The message as a line of the store, so that the rules of a received one hold here too. */
static bool begin(tr_jb_t *jb, const char *kind, const char *text) {
    unsigned char raw[GD_CHAT_ID_LEN / 2];
    char id[GD_CHAT_ID_LEN + 1];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return false;
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(id + 2 * i, 3, "%02x", raw[i]);
    tr_jb_init(jb, 512);
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", id);
    tr_jb_kv_bool(jb, "out", true);
    tr_jb_kv_str(jb, "state", "waiting");
    tr_jb_kv_int(jb, "at", gd_chat_clock_ms(CLOCK_REALTIME));
    tr_jb_kv_str(jb, "kind", kind);
    tr_jb_kv_str(jb, "text", text);
    return true;
}

static bool parsed(tr_jb_t *jb, gd_chat_msg_t *m) {
    tr_jb_obj_end(jb);
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    tr_jv_t *line = json ? tr_json_parse(json, len) : NULL;
    bool ok = line && gd_chat_msg_parse(line, m);
    tr_json_free(line);
    free(json);
    return ok;
}

/* Stores it and sends it on its way. Takes what `m` owns. */
static int put(gd_chat_t *c, thread_t *t, gd_chat_msg_t *m, char *err, size_t cap) {
    gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
    if (k && !k->accepted) { /* who is written to may answer, on every own device */
        k->accepted = true;
        gd_contacts_changed(c->contacts, k);
    }
    (void)gd_chat_save(c);
    bool ok = gd_chat_log_add(c->dir, &t->log, m);
    gd_chat_msg_free(m);
    if (!ok) return fail(503, "This message could not be saved.", err, cap);
    gd_chat_deliver(c, t);
    return 200;
}

int gd_chat_send_text(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *text = tr_jv_get(body, "text"), *reply = tr_jv_get(body, "reply");
    char *clean = tr_jv_is_str(text) ? malloc(text->u.str.len + 1) : NULL;
    if (!clean || !gd_chat_text_clean(text->u.str.s, text->u.str.len, clean)) {
        free(clean);
        return fail(400, "A message is 1 to 4000 characters.", err, cap);
    }
    thread_t *t = NULL;
    gd_chat_msg_t m;
    tr_jb_t jb;
    int status = reply && !gd_chat_id_ok(tr_jv_str(reply, "")) ? fail(400, "Invalid request.", err, cap)
                 : writable(c, given, id, reply != NULL, &t, err, cap);
    if (status == 200) {
        bool ok = begin(&jb, "text", clean);
        if (ok && reply) tr_jb_kv_str(&jb, "reply", tr_jv_str(reply, ""));
        status = ok && parsed(&jb, &m) ? put(c, t, &m, err, cap)
                                       : fail(503, "This message could not be saved.", err, cap);
    }
    free(clean);
    return status;
}

/* "I am about to ask for this": the request itself goes its own way, with its own questions. */
int gd_chat_send_ask(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const char *what = tr_jv_str(tr_jv_get(body, "what"), "");
    if (strcmp(what, "control") != 0 && strcmp(what, "screen") != 0 && strcmp(what, "folders") != 0) {
        return fail(400, "Invalid request.", err, cap);
    }
    thread_t *t = NULL;
    int status = writable(c, given, id, true, &t, err, cap);
    if (status != 200) return status;
    tr_jb_t jb;
    gd_chat_msg_t m;
    return begin(&jb, "ask", what) && parsed(&jb, &m) ? put(c, t, &m, err, cap)
                                                      : fail(503, "This message could not be saved.", err, cap);
}

int gd_chat_react(gd_chat_t *c, const char *given, const char *id, const char *message, const tr_jv_t *body, char *err,
                 size_t cap) {
    const tr_jv_t *emoji = tr_jv_get(body, "emoji");
    if (!tr_jv_is_str(emoji)) return fail(400, "Invalid request.", err, cap);
    thread_t *t = NULL;
    int status = writable(c, given, id, true, &t, err, cap);
    if (status != 200) return status;
    const gd_chat_msg_t *target = gd_chat_message_of(t, message);
    if (!target || target->gone || target->kind == GD_KIND_REACT) {
        return fail(404, "This message is no longer here.", err, cap);
    }
    tr_jb_t jb;
    gd_chat_msg_t m;
    bool ok = begin(&jb, "react", tr_jv_str(emoji, ""));
    if (ok) tr_jb_kv_str(&jb, "reply", message);
    return ok && parsed(&jb, &m) ? put(c, t, &m, err, cap) : fail(400, "That is not one emoji.", err, cap);
}

static const char *mime_of(const char *name, bool photo) {
    static const char *const types[][2] = {{"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"png", "image/png"},
                                           {"webp", "image/webp"}, {"gif", "image/gif"}, {"pdf", "application/pdf"},
                                           {"txt", "text/plain"},  {"mp4", "video/mp4"}};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof(types) / sizeof(*types); ++i) {
        if (strcasecmp(dot + 1, types[i][0]) == 0) return types[i][1];
    }
    return photo ? "image/jpeg" : "application/octet-stream";
}

/* The caller's, when it has the form of a type. */
static const char *mime_from(const tr_jv_t *body, const char *name) {
    const tr_jv_t *v = tr_jv_get(body, "mime");
    if (!v) return mime_of(name, tr_jv_bool(tr_jv_get(body, "photo"), false));
    const char *s = tr_jv_str(v, "");
    size_t len = strlen(s);
    bool ok = len >= 3 && len <= 100 && tr_jv_is_str(v) && len == v->u.str.len &&
              strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789.+/-") == len;
    return ok ? s : "application/octet-stream";
}

int gd_chat_send_file(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const char *path = tr_jv_str(tr_jv_get(body, "path"), ""), *thumb = tr_jv_str(tr_jv_get(body, "thumb"), "");
    struct stat st;
    int fd = path[0] == '/' ? open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK) : -1;
    bool readable = fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
    if (fd >= 0) close(fd);
    if (!readable) return fail(400, "This file cannot be read.", err, cap);
    /* "/9j/": a JPEG starts with these bytes. The size is checked with the message. */
    if (thumb[0] && strncmp(thumb, "/9j/", 4) != 0) return fail(400, "Invalid request.", err, cap);
    thread_t *t = NULL;
    int status = writable(c, given, id, true, &t, err, cap);
    if (status != 200) return status;
    const char *base = strrchr(path, '/') + 1;
    char sha[65] = "";
    uint64_t size = (uint64_t)st.st_size;
    bool small = size <= GD_CHAT_SMALL;
    if (small && !gd_media_add(c->files.media, path, sha, &size)) return fail(400, "This file cannot be read.", err, cap);
    tr_jb_t jb;
    if (!begin(&jb, "file", tr_jv_str(tr_jv_get(body, "text"), ""))) return fail(503, "This message could not be saved.", err, cap);
    tr_jb_kv_obj_begin(&jb, "file");
    tr_jb_kv_str(&jb, "name", base);
    tr_jb_kv_str(&jb, "mime", mime_from(body, base));
    tr_jb_kv_uint(&jb, "size", size);
    if (small) tr_jb_kv_str(&jb, "sha", sha);
    else tr_jb_kv_str(&jb, "holder", tr_nearby_id(c->n));
    static const char *const sides[] = {"w", "h"};
    for (size_t i = 0; i < 2; ++i) {
        const tr_jv_t *v = tr_jv_get(body, sides[i]);
        if (v) tr_jb_kv_int(&jb, sides[i], tr_jv_i64(v, -1));
    }
    if (thumb[0]) tr_jb_kv_str(&jb, "thumb", thumb);
    tr_jb_obj_end(&jb);
    gd_chat_msg_t m;
    if (!parsed(&jb, &m)) return fail(400, "Invalid request.", err, cap);
    if (!small && !gd_chat_offer_put(c, m.id, path, &st)) {
        gd_chat_msg_free(&m);
        return fail(503, "This message could not be saved.", err, cap);
    }
    status = put(c, t, &m, err, cap);
    gd_chat_media_limit(c);
    return status;
}

/* The recording, as a small medium of its own. */
static int send_voice(gd_chat_t *c, thread_t *t, const uint8_t *data, size_t len, int64_t ms, char *err, size_t cap) {
    char path[PATH_MAX], sha[65] = "";
    uint64_t size = 0;
    (void)mkdir(c->files.media, 0700);
    snprintf(path, sizeof(path), "%s/recording.part", c->files.media);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    bool ok = fd >= 0 && write(fd, data, len) == (ssize_t)len;
    if (fd >= 0) close(fd);
    ok = ok && gd_media_add(c->files.media, path, sha, &size);
    (void)unlink(path);
    tr_jb_t jb;
    gd_chat_msg_t m;
    if (ok && begin(&jb, "voice", "")) {
        tr_jb_kv_obj_begin(&jb, "file");
        tr_jb_kv_str(&jb, "name", "Voice message");
        tr_jb_kv_str(&jb, "mime", GD_CHAT_VOICE_MIME);
        tr_jb_kv_uint(&jb, "size", size);
        tr_jb_kv_str(&jb, "sha", sha);
        tr_jb_kv_int(&jb, "ms", ms);
        tr_jb_obj_end(&jb);
        if (parsed(&jb, &m)) {
            int status = put(c, t, &m, err, cap);
            gd_chat_media_limit(c);
            return status;
        }
    }
    return fail(503, "This message could not be saved.", err, cap);
}

int gd_chat_record(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *on = tr_jv_get(body, "on");
    if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, cap);
    thread_t *t = NULL;
    if (tr_jv_bool(on, false)) {
        int status = writable(c, given, id, true, &t, err, cap);
        return status == 200 ? gd_chat_voice_record(c->voice, t->log.device, err, cap) : status;
    }
    size_t len = 0;
    int64_t ms = 0;
    uint8_t *data = gd_chat_voice_take(c->voice, id, tr_jv_bool(tr_jv_get(body, "send"), false), &len, &ms);
    if (!data) return 200; /* thrown away, or too short */
    int status = writable(c, given, id, true, &t, err, cap);
    if (status == 200) status = send_voice(c, t, data, len, ms, err, cap);
    free(data);
    return status;
}
