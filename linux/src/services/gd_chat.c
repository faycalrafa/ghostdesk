#include "gd_chat_internal.h"

#include "tr_settings.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define SERVICE "chat"
#define SHOWN_MS 30000      /* the page asks for the state at least every 25 s */
#define NOTICE_GAP_MS 3000
#define QUIET_MS 15000      /* a channel nobody writes over closes */

int64_t gd_chat_clock_ms(clockid_t id) {
    struct timespec ts;
    clock_gettime(id, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static size_t index_of(const ids_t *l, const char *id) {
    size_t i = 0;
    while (i < l->count && strcmp(l->id[i], id) != 0) ++i;
    return i;
}

bool gd_chat_has(const ids_t *l, const char *id) { return index_of(l, id) < l->count; }

void gd_chat_forget(ids_t *l, const char *id) {
    size_t i = index_of(l, id);
    if (i < l->count) memmove(l->id[i], l->id[i + 1], (--l->count - i) * sizeof(l->id[0]));
}

static bool viewed(const gd_chat_t *c, const char *id) {
    return strcmp(c->open, id) == 0 && gd_chat_clock_ms(CLOCK_MONOTONIC) - c->looked_ms < SHOWN_MS;
}

thread_t *gd_chat_find(const gd_chat_t *c, const char *id) {
    for (size_t i = 0; i < c->count; ++i) {
        if (strcmp(c->threads[i]->log.device, id) == 0) return c->threads[i];
    }
    return NULL;
}

thread_t *gd_chat_thread_of(gd_chat_t *c, const char *id) {
    thread_t *t = gd_chat_find(c, id);
    if (t) return t;
    thread_t **grown = realloc(c->threads, (c->count + 1) * sizeof(*grown));
    if (grown) c->threads = grown;
    t = grown ? calloc(1, sizeof(*t)) : NULL;
    if (t && !gd_chat_log_load(c->dir, id, &c->clock, &t->log)) {
        free(t);
        t = NULL;
    }
    if (t) c->threads[c->count++] = t;
    return t;
}

/* ---- chat.json ---- */

static void add_ids(tr_jb_t *jb, const char *key, const ids_t *l) {
    tr_jb_kv_arr_begin(jb, key);
    for (size_t i = 0; i < l->count; ++i) tr_jb_str(jb, l->id[i]);
    tr_jb_arr_end(jb);
}

bool gd_chat_save(const gd_chat_t *c) {
    char path[PATH_MAX + 16];
    snprintf(path, sizeof(path), "%s/chat.json", c->dir);
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    add_ids(&jb, "accepted", &c->accepted);
    add_ids(&jb, "blocked", &c->blocked);
    tr_jb_kv_obj_begin(&jb, "names");
    for (size_t i = 0; i < c->count; ++i) {
        if (c->threads[i]->name[0]) tr_jb_kv_str(&jb, c->threads[i]->log.device, c->threads[i]->name);
    }
    tr_jb_obj_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

static void read_ids(const tr_jv_t *list, ids_t *l) {
    for (size_t i = 0; i < tr_jv_len(list) && l->count < PEERS_MAX; ++i) {
        const char *id = tr_jv_str(tr_jv_at(list, i), "");
        if (gd_chat_id_ok(id) && !gd_chat_has(l, id)) memcpy(l->id[l->count++], id, GD_CHAT_ID_LEN + 1);
    }
}

static void load(gd_chat_t *c) {
    char path[PATH_MAX + 16];
    snprintf(path, sizeof(path), "%s/chat.json", c->dir);
    tr_jv_t *root = NULL;
    tr_nearby_file_result_t res = tr_nearby_file_read(path, &root);
    if (res != TR_NEARBY_FILE_OK && res != TR_NEARBY_FILE_MISSING) {
        char aside[PATH_MAX + 32];
        snprintf(aside, sizeof(aside), "%s.damaged", path);
        (void)rename(path, aside);
        fprintf(stderr, "Chat: %s could not be read\n", path);
    }
    read_ids(tr_jv_get(root, "accepted"), &c->accepted);
    read_ids(tr_jv_get(root, "blocked"), &c->blocked);
    DIR *d = opendir(c->dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        char id[GD_CHAT_ID_LEN + 1];
        if (strlen(e->d_name) != GD_CHAT_ID_LEN + 6 || strcmp(e->d_name + GD_CHAT_ID_LEN, ".jsonl") != 0) continue;
        snprintf(id, sizeof(id), "%.32s", e->d_name);
        if (gd_chat_id_ok(id)) (void)gd_chat_thread_of(c, id);
    }
    if (d) closedir(d);
    /* A device blocked before it ever wrote has no history, and must still be listed. */
    for (size_t i = 0; i < c->blocked.count; ++i) (void)gd_chat_thread_of(c, c->blocked.id[i]);
    for (size_t i = 0; i < c->count; ++i) {
        thread_t *t = c->threads[i];
        snprintf(t->name, sizeof(t->name), "%s", tr_jv_str(tr_jv_get(tr_jv_get(root, "names"), t->log.device), ""));
    }
    tr_json_free(root);
}

/* ---- channels ---- */

static tr_nearby_channel_t *channel_to(const gd_chat_t *c, const char *id) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->channels[i] && strcmp(tr_nearby_channel_device(c->channels[i]), id) == 0) return c->channels[i];
    }
    return NULL;
}

static void settle(gd_chat_t *c, const char *id) {
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (strcmp(c->pending[i], id) == 0) c->pending[i][0] = '\0';
    }
}

/* Sends the oldest message that waits; its acknowledgement brings the next one. */
static void flush(const thread_t *t, tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < t->log.count; ++i) {
        const gd_chat_msg_t *m = &t->log.msg[i];
        if (!m->out || m->state != GD_CHAT_WAITING) continue;
        tr_jb_t jb;
        tr_jb_init(&jb, 128);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "msg");
        tr_jb_kv_str(&jb, "id", m->id);
        tr_jb_kv_str(&jb, "text", m->text);
        tr_jb_kv_int(&jb, "at", m->at);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(ch, &jb);
        return;
    }
}

static bool waits(const thread_t *t) {
    for (size_t i = 0; i < t->log.count; ++i) {
        if (t->log.msg[i].out && t->log.msg[i].state == GD_CHAT_WAITING) return true;
    }
    return false;
}

/* Over the open channel, or else asks for one, once. */
void gd_chat_deliver(gd_chat_t *c, const thread_t *t) {
    const char *id = t->log.device;
    if (gd_chat_has(&c->blocked, id) || !waits(t)) return;
    tr_nearby_channel_t *ch = channel_to(c, id);
    if (ch) {
        flush(t, ch);
        return;
    }
    size_t at = TR_NEARBY_CHANNELS_MAX;
    for (size_t i = TR_NEARBY_CHANNELS_MAX; i-- > 0;) {
        if (strcmp(c->pending[i], id) == 0) return;
        if (!c->pending[i][0]) at = i;
    }
    char channel[17], err[320];
    if (at < TR_NEARBY_CHANNELS_MAX &&
        tr_nearby_channel_open(c->n, id, SERVICE, NULL, NULL, channel, err, sizeof(err))) {
        memcpy(c->pending[at], id, GD_CHAT_ID_LEN + 1);
    }
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_chat_t *c = user;
    (void)answer_args;
    pthread_mutex_lock(&c->mu);
    bool blocked = gd_chat_has(&c->blocked, ask->id), accepted = gd_chat_has(&c->accepted, ask->id);
    pthread_mutex_unlock(&c->mu);
    if (blocked) {
        *reason = "hidden";
        return TR_NEARBY_TURN_AWAY;
    }
    return ask->relation != TR_NEARBY_STRANGER || accepted ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_chat_t *c = user;
    (void)answer_args;
    pthread_mutex_lock(&c->mu);
    settle(c, ask->id);
    size_t i = 0;
    while (i < TR_NEARBY_CHANNELS_MAX && c->channels[i]) ++i;
    if (i < TR_NEARBY_CHANNELS_MAX) c->channels[i] = tr_nearby_channel_ref(ch);
    /* A stranger comes this far only after the owner said yes, now or before. */
    bool changed = false;
    if (tr_nearby_channel_incoming(ch) && ask->relation == TR_NEARBY_STRANGER && !gd_chat_has(&c->accepted, ask->id)) {
        if (c->accepted.count == PEERS_MAX) gd_chat_forget(&c->accepted, c->accepted.id[0]); /* asked again later */
        memcpy(c->accepted.id[c->accepted.count++], ask->id, GD_CHAT_ID_LEN + 1);
        changed = true;
    }
    thread_t *t = gd_chat_find(c, ask->id);
    if (t && strcmp(t->name, ask->name) != 0) {
        snprintf(t->name, sizeof(t->name), "%s", ask->name);
        changed = true;
    }
    if (changed) (void)gd_chat_save(c);
    if (t) flush(t, ch);
    pthread_mutex_unlock(&c->mu);
    gd_services_changed(c->services);
}

/* The thread's name, or else what the lists call the device; "" when nobody knows it. */
bool gd_chat_known(gd_chat_t *c, const char *id, char name[64], bool *listed) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    name[0] = '\0';
    *listed = false;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(devices[i].id, id) != 0) continue;
        snprintf(name, 64, "%s", devices[i].name);
        *listed = true;
        return true;
    }
    tr_nearby_paired_t paired;
    tr_nearby_friend_t f;
    if (tr_nearby_trust_find(c->trust, id, &paired)) snprintf(name, 64, "%s", paired.name);
    else if (tr_nearby_friends_find(tr_nearby_friends_of(c->n), id, &f)) snprintf(name, 64, "%s", f.name);
    return name[0] != '\0';
}

/* A text received; `notice` gets what to show of it, if anything. */
static void receive(gd_chat_t *c, tr_nearby_channel_t *ch, const tr_jv_t *root, char name[64], char **notice) {
    const char *device = tr_nearby_channel_device(ch), *id = tr_jv_str(tr_jv_get(root, "id"), "");
    const tr_jv_t *text = tr_jv_get(root, "text"), *at = tr_jv_get(root, "at");
    if (!gd_chat_id_ok(id) || !tr_jv_is_str(text) || !tr_jv_is_int(at) || gd_chat_has(&c->blocked, device)) return;
    char *clean = malloc(text->u.str.len + 1);
    thread_t *t = clean && gd_chat_text_clean(text->u.str.s, text->u.str.len, clean) ? gd_chat_thread_of(c, device) : NULL;
    bool stored = false;
    for (size_t i = 0; t && i < t->log.count; ++i) stored = stored || (!t->log.msg[i].out && !strcmp(t->log.msg[i].id, id));
    if (t && !stored) {
        if (!t->name[0]) {
            bool listed;
            (void)gd_chat_known(c, device, t->name, &listed);
            t->listed = listed;
            (void)gd_chat_save(c);
        }
        bool seen = viewed(c, device);
        gd_chat_msg_t m = {.state = seen ? GD_CHAT_READ : GD_CHAT_NEW, .at = tr_jv_i64(at, 0), .text = clean};
        memcpy(m.id, id, sizeof(m.id));
        stored = gd_chat_log_add(c->dir, &t->log, &m);
        int64_t now = gd_chat_clock_ms(CLOCK_MONOTONIC);
        if (stored && !seen && (!t->noticed_ms || now - t->noticed_ms >= NOTICE_GAP_MS)) {
            t->noticed_ms = now;
            memcpy(name, t->name, sizeof(t->name));
            *notice = strndup(clean, gd_chat_text_cut(clean, NOTICE_POINTS));
        }
    }
    if (stored) {
        tr_jb_t jb;
        tr_jb_init(&jb, 64);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "ack");
        tr_jb_kv_str(&jb, "id", id);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(ch, &jb);
    }
    free(clean);
}

static void acknowledged(gd_chat_t *c, tr_nearby_channel_t *ch, const char *id) {
    thread_t *t = gd_chat_find(c, tr_nearby_channel_device(ch));
    for (size_t i = 0; t && i < t->log.count; ++i) {
        gd_chat_msg_t *m = &t->log.msg[i];
        if (!m->out || m->state != GD_CHAT_WAITING || strcmp(m->id, id) != 0) continue;
        m->state = GD_CHAT_DELIVERED;
        (void)gd_chat_log_save(c->dir, &t->log);
        flush(t, ch);
        return;
    }
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_chat_t *c = user;
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *type = tr_jv_str(tr_jv_get(root, "t"), "");
    char name[64] = "", *notice = NULL;
    pthread_mutex_lock(&c->mu);
    if (strcmp(type, "msg") == 0) receive(c, ch, root, name, &notice);
    else if (strcmp(type, "ack") == 0) acknowledged(c, ch, tr_jv_str(tr_jv_get(root, "id"), ""));
    pthread_mutex_unlock(&c->mu);
    tr_json_free(root);
    gd_services_changed(c->services);
    if (notice) tr_nearby_notify_text(c->notify, name[0] ? name : "Lightout", notice);
    free(notice);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_chat_t *c = user;
    pthread_mutex_lock(&c->mu);
    if (!tr_nearby_channel_incoming(ch)) settle(c, tr_nearby_channel_device(ch));
    bool was_open = false;
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (c->channels[i] != ch) continue;
        was_open = true;
        tr_nearby_channel_unref(ch);
        c->channels[i] = NULL;
    }
    /* A message written while it closed for being quiet goes at once. After any other end it waits
     * until the device appears or a channel opens, or two devices could reconnect without end. */
    thread_t *t = was_open && strcmp(reason, "quiet") == 0 ? gd_chat_find(c, tr_nearby_channel_device(ch)) : NULL;
    if (t) gd_chat_deliver(c, t);
    pthread_mutex_unlock(&c->mu);
    gd_services_changed(c->services);
}

void gd_chat_devices_changed(gd_chat_t *c) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    pthread_mutex_lock(&c->mu);
    size_t count = c->count ? tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX) : 0;
    for (size_t i = 0; i < c->count; ++i) {
        thread_t *t = c->threads[i];
        size_t at = 0;
        while (at < count && strcmp(devices[at].id, t->log.device) != 0) ++at;
        bool appeared = at < count && !t->listed;
        t->listed = at < count;
        if (appeared) gd_chat_deliver(c, t);
    }
    pthread_mutex_unlock(&c->mu);
}

/* ---- life ---- */

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_chat_t *c = self;
    tr_nearby_notify_stop(c->notify);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) tr_nearby_channel_unref(c->channels[i]);
    for (size_t i = 0; i < c->count; ++i) {
        gd_chat_log_free(&c->threads[i]->log);
        free(c->threads[i]);
    }
    free(c->threads);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

gd_chat_t *gd_chat_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_chat_t *c = calloc(1, sizeof(*c));
    char config[PATH_MAX - 64];
    if (!c || !tr_settings_config_dir(config, sizeof(config))) {
        free(c);
        return NULL;
    }
    snprintf(c->dir, sizeof(c->dir), "%s/chat", config);
    (void)mkdir(config, 0700);
    (void)mkdir(c->dir, 0700);
    (void)chmod(c->dir, 0700);
    c->services = s;
    c->n = gd_services_nearby(s);
    c->trust = trust;
    pthread_mutex_init(&c->mu, NULL);
    load(c);
    static const tr_nearby_notify_actions_t none = {0};
    c->notify = tr_nearby_notify_start("", &none);
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_chat_state, .action = gd_chat_action, .stop = stop};
    if (!gd_services_add(s, &ops, c)) {
        stop(c);
        return NULL;
    }
    return c;
}

void gd_chat_serve(gd_chat_t *c) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = c, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(c->n, &service)) fprintf(stderr, "Chat: the service could not be added\n");
}
