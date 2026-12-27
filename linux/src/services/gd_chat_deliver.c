/* What goes over the chat's channels: the messages that wait, their acknowledgements, and what was
 * seen. The bytes of files are in gd_chat_blob.c. */

#include "gd_chat_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOTICE_GAP_MS 3000
#define SHOWN_MS 30000 /* the page asks for the state at least every 25 s */

static const char *const KINDS[] = {"text", "file", "voice", "react", "ask"};

char *gd_chat_args(gd_chat_t *c) {
    tr_card_t mine;
    if (!gd_chat_my_card(c, &mine)) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &mine);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

static void put_file(tr_jb_t *jb, const gd_chat_file_t *f) {
    tr_jb_kv_obj_begin(jb, "file");
    tr_jb_kv_str(jb, "name", f->name);
    tr_jb_kv_str(jb, "mime", f->mime);
    tr_jb_kv_uint(jb, "size", f->size);
    if (f->sha[0]) tr_jb_kv_str(jb, "sha", f->sha);
    if (f->w) tr_jb_kv_int(jb, "w", f->w);
    if (f->h) tr_jb_kv_int(jb, "h", f->h);
    if (f->ms) tr_jb_kv_int(jb, "ms", f->ms);
    if (f->thumb) tr_jb_kv_str(jb, "thumb", f->thumb);
    if (f->holder[0]) tr_jb_kv_str(jb, "holder", f->holder);
    tr_jb_obj_end(jb);
}

bool gd_chat_viewed(gd_chat_t *c, const char *contact) {
    char id[GD_CHAT_ID_LEN + 1];
    return c->open[0] && gd_chat_clock_ms(CLOCK_MONOTONIC) - c->looked_ms < SHOWN_MS &&
           gd_chat_resolve(c, c->open, id) && strcmp(id, contact) == 0;
}

/* A version 1 peer gets only plain text. A message of another own device whose small file is not
 * here yet waits for it, or its reader would be told that the file is lost. */
bool gd_chat_may_go(const gd_chat_t *c, const gd_chat_msg_t *m, bool v2) {
    if (!m->out || m->state != GD_CHAT_WAITING || m->gone) return false;
    if (m->file && m->file->sha[0] && !gd_chat_media_here(c, m->file->sha)) return false;
    return v2 || (m->kind == GD_KIND_TEXT && !m->reply[0]);
}

bool gd_chat_waits(const gd_chat_t *c, const thread_t *t, bool v2) {
    for (size_t i = 0; i < t->log.count; ++i) {
        if (gd_chat_may_go(c, &t->log.msg[i], v2)) return true;
    }
    return false;
}

static bool untold(const gd_chat_msg_t *m) { return !m->out && m->state == GD_CHAT_READ && !m->told && !m->gone; }

static void send_ids(tr_nearby_channel_t *ch, const char *type, const char (*ids)[GD_CHAT_ID_LEN + 1], size_t count) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64 + count * (GD_CHAT_ID_LEN + 3));
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    tr_jb_kv_arr_begin(&jb, "ids");
    for (size_t i = 0; i < count; ++i) tr_jb_str(&jb, ids[i]);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

void gd_chat_msg_wire(tr_jb_t *jb, const gd_chat_msg_t *m, bool v2) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "t", "msg");
    tr_jb_kv_str(jb, "id", m->id);
    tr_jb_kv_str(jb, "text", m->text);
    tr_jb_kv_int(jb, "at", m->at);
    if (v2) {
        tr_jb_kv_str(jb, "kind", KINDS[m->kind]);
        if (m->reply[0]) tr_jb_kv_str(jb, "reply", m->reply);
        if (m->file) put_file(jb, m->file);
    }
    tr_jb_obj_end(jb);
}

/* One message at a time: its acknowledgement brings the next one. */
void gd_chat_flush(gd_chat_t *c, const thread_t *t, const link_t *l) {
    const gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
    if (!k || k->blocked) return;
    for (size_t i = 0; i < t->log.count; ++i) {
        const gd_chat_msg_t *m = &t->log.msg[i];
        if (!gd_chat_may_go(c, m, l->v2)) continue;
        tr_jb_t jb;
        tr_jb_init(&jb, 128);
        gd_chat_msg_wire(&jb, m, l->v2);
        (void)tr_nearby_channel_json(l->ch, &jb);
        return;
    }
    if (!l->v2) return;
    char ids[SEEN_MAX][GD_CHAT_ID_LEN + 1];
    size_t count = 0;
    for (size_t i = t->log.count; i-- > 0 && count < SEEN_MAX;) {
        if (untold(&t->log.msg[i])) memcpy(ids[count++], t->log.msg[i].id, sizeof(ids[0]));
    }
    if (count) send_ids(l->ch, "seen", (const char (*)[GD_CHAT_ID_LEN + 1])ids, count);
}

void gd_chat_acknowledged(gd_chat_t *c, thread_t *t, const link_t *l, const char *id) {
    for (size_t i = 0; t && i < t->log.count; ++i) {
        gd_chat_msg_t *m = &t->log.msg[i];
        if (!m->out || strcmp(m->id, id) != 0) continue;
        if (m->state == GD_CHAT_WAITING) {
            m->state = GD_CHAT_DELIVERED;
            (void)gd_chat_log_set(c->dir, &t->log, i);
        }
        /* Also when another device of theirs was first: this one gets the next one too. */
        gd_chat_flush(c, t, l);
        return;
    }
}

void gd_chat_seen(gd_chat_t *c, thread_t *t, const link_t *l, const tr_jv_t *root, bool answer) {
    const tr_jv_t *list = tr_jv_get(root, "ids");
    if (!t || !l->v2 || tr_jv_len(list) == 0 || tr_jv_len(list) > SEEN_MAX) return;
    char ids[SEEN_MAX][GD_CHAT_ID_LEN + 1];
    size_t count = 0;
    bool changed = false;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const char *id = tr_jv_str(tr_jv_at(list, i), "");
        if (!gd_chat_id_ok(id)) continue;
        memcpy(ids[count++], id, sizeof(ids[0]));
        for (size_t k = 0; k < t->log.count; ++k) {
            gd_chat_msg_t *m = &t->log.msg[k];
            if (strcmp(m->id, id) != 0) continue;
            /* `seen` is about what we wrote, `seenok` about what they did. */
            if (answer && m->out && m->state < GD_CHAT_SEEN) m->state = GD_CHAT_SEEN;
            else if (!answer && !m->out && !m->told) m->told = true;
            else continue;
            m->c = ++*t->log.clock;
            changed = true;
        }
    }
    if (changed) (void)gd_chat_log_save(c->dir, &t->log);
    if (answer) send_ids(l->ch, "seenok", (const char (*)[GD_CHAT_ID_LEN + 1])ids, count);
    else if (changed) gd_chat_flush(c, t, l); /* the next ones */
}

static bool belongs(gd_chat_t *c, const gd_contact_t *k, const char *device) {
    char id[GD_CHAT_ID_LEN + 1];
    if (strcmp(k->id, device) == 0 || (k->card && tr_card_names(k->card, device))) return true;
    return gd_chat_contact_of(c, device, id) && strcmp(id, k->id) == 0;
}

void gd_chat_deliver(gd_chat_t *c, const thread_t *t) {
    const gd_contact_t *k = gd_contacts_find(c->contacts, t->log.device);
    if (!k || k->blocked || k->to[0]) return;
    bool work = gd_chat_waits(c, t, true);
    /* A contact without a card may be of version 1, which never takes `seen`. */
    for (size_t i = 0; !work && k->card && i < t->log.count; ++i) work = untold(&t->log.msg[i]);
    if (!work) return;
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        const link_t *l = &c->links[i];
        if (l->ch && strcmp(l->contact, k->id) == 0) gd_chat_flush(c, t, l);
    }
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    char *args = NULL;
    for (size_t d = 0; d < count; ++d) {
        const char *id = devices[d].id;
        if (gd_chat_own(c, id) || !belongs(c, k, id)) continue;
        bool busy = false;
        size_t at = TR_NEARBY_CHANNELS_MAX;
        for (size_t i = TR_NEARBY_CHANNELS_MAX; i-- > 0;) {
            busy = busy || strcmp(c->pending[i], id) == 0 ||
                   (c->links[i].ch && strcmp(tr_nearby_channel_device(c->links[i].ch), id) == 0);
            if (!c->pending[i][0]) at = i;
        }
        if (busy || at == TR_NEARBY_CHANNELS_MAX) continue;
        if (!args) args = gd_chat_args(c);
        char channel[17], err[320];
        if (tr_nearby_channel_open(c->n, id, "chat", args, NULL, channel, err, sizeof(err))) {
            memcpy(c->pending[at], id, GD_CHAT_ID_LEN + 1);
        }
    }
    free(args);
}

/* An `ask` holds one word; what is shown says who asked for what. */
static char *ask_notice(const char *name, const char *what) {
    char line[160];
    const char *asked = !strcmp(what, "control") ? "control your computer"
                        : !strcmp(what, "screen") ? "see your screen" : "open your shared folders";
    snprintf(line, sizeof(line), "%s asked to %s", name, asked);
    return strdup(line);
}

/* As chatPreview() on Android: media without words are named by what they are. */
char *gd_chat_notice(const char *name, const gd_chat_msg_t *m) {
    if (m->kind == GD_KIND_ASK) return ask_notice(name, m->text);
    const char *line = m->text;
    if (!line[0] && m->kind == GD_KIND_VOICE) line = "Voice message";
    else if (!line[0] && m->file) line = strncmp(m->file->mime, "image/", 6) == 0 ? "Photo" : m->file->name;
    return line[0] ? strndup(line, gd_chat_text_cut(line, NOTICE_POINTS)) : NULL;
}

bool gd_chat_keep(gd_chat_t *c, const char *contact, gd_chat_msg_t *m, char name[64], char **notice) {
    gd_contact_t *k = gd_contacts_find(c->contacts, contact);
    thread_t *t = k && !k->blocked ? gd_chat_thread_of(c, contact) : NULL;
    if (!t) return false;
    for (size_t i = 0; i < t->log.count; ++i) {
        if (!strcmp(t->log.msg[i].id, m->id)) return true; /* another device brought it meanwhile */
    }
    int64_t now = gd_chat_clock_ms(CLOCK_REALTIME);
    m->sort = m->at < now ? m->at : now;
    if (m->sort <= k->cleared) return true; /* cleared here: taken and gone */
    bool seen = gd_chat_viewed(c, contact);
    m->state = seen ? GD_CHAT_READ : GD_CHAT_NEW;
    if (!gd_chat_log_add(c->dir, &t->log, m)) return false;
    int64_t tick = gd_chat_clock_ms(CLOCK_MONOTONIC);
    if (!seen && m->kind != GD_KIND_REACT &&
        (!t->noticed_ms || tick - t->noticed_ms >= NOTICE_GAP_MS)) {
        t->noticed_ms = tick;
        snprintf(name, 64, "%s", k->name);
        *notice = gd_chat_notice(name, m);
    }
    return true;
}

int gd_chat_msg_take(const tr_jv_t *root, bool v2, gd_chat_msg_t *m) {
    /* The message as a line of the store holds it, from the fields the other side may set. A
     * version 1 channel carries text and nothing else. */
    static const char *const fields[] = {"id", "at", "text", "kind", "reply", "file"};
    tr_jv_t out = {.type = TR_JV_BOOL}, state = {.type = TR_JV_STRING, .u.str = {.s = "new", .len = 3}};
    tr_jv_pair_t pairs[8];
    size_t count = 0;
    for (size_t i = 0; i < (v2 ? 6u : 3u); ++i) {
        const tr_jv_t *v = tr_jv_get(root, fields[i]);
        if (v) pairs[count++] = (tr_jv_pair_t){.key = (char *)fields[i], .val = (tr_jv_t *)v};
    }
    pairs[count++] = (tr_jv_pair_t){.key = "out", .val = &out};
    pairs[count++] = (tr_jv_pair_t){.key = "state", .val = &state};
    const tr_jv_t line = {.type = TR_JV_OBJECT, .u.obj = {.pairs = pairs, .count = count}};
    if (gd_chat_msg_parse(&line, m)) {
        if (m->kind == GD_KIND_CALL) m->kind = GD_KIND_TEXT; /* only this person's devices tell of calls */
        return 1;
    }
    /* A kind of a later version, without text: nothing to keep, and nothing to send again. */
    const char *kind = tr_jv_str(tr_jv_get(root, "kind"), "text");
    bool later = v2 && !tr_jv_get(root, "text");
    for (size_t i = 0; i < 5; ++i) later = later && strcmp(kind, KINDS[i]) != 0;
    return later ? 0 : -1;
}

/* A message received; `notice` gets what to show of it, if anything. */
void gd_chat_receive(gd_chat_t *c, const link_t *l, const tr_jv_t *root, char name[64], char **notice) {
    const char *id = tr_jv_str(tr_jv_get(root, "id"), "");
    const tr_jv_t *at = tr_jv_get(root, "at");
    gd_contact_t *k = gd_contacts_find(c->contacts, l->contact);
    thread_t *t = k && !k->blocked ? gd_chat_thread_of(c, l->contact) : NULL;
    if (!t || !gd_chat_id_ok(id) || !tr_jv_is_int(at)) return;
    bool stored = false;
    for (size_t i = 0; i < t->log.count; ++i) stored = stored || !strcmp(t->log.msg[i].id, id);
    gd_chat_msg_t m;
    int read = stored ? -1 : gd_chat_msg_take(root, l->v2, &m);
    if (read > 0) {
        /* A small file is stored and acknowledged only with its bytes. */
        if (m.file && m.file->size <= GD_CHAT_SMALL) {
            gd_chat_want(c, l, &m, name, notice);
            return;
        }
        stored = gd_chat_keep(c, l->contact, &m, name, notice);
        gd_chat_msg_free(&m);
    } else if (!stored) {
        stored = read == 0;
    }
    if (stored) {
        tr_jb_t jb;
        tr_jb_init(&jb, 64);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "ack");
        tr_jb_kv_str(&jb, "id", id);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(l->ch, &jb);
    }
    /* Read as it arrived: say so now, unless an acknowledgement is still due to us. */
    if (stored && gd_chat_viewed(c, l->contact) && !gd_chat_waits(c, t, l->v2)) gd_chat_flush(c, t, l);
}

void gd_chat_devices_changed(gd_chat_t *c) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    pthread_mutex_lock(&c->mu);
    gd_chat_fetch_devices(c);
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t d = 0; d < count; ++d) {
        size_t at = 0;
        while (at < c->listed_count && strcmp(c->listed[at], devices[d].id) != 0) ++at;
        if (at < c->listed_count) continue;
        /* It appeared: deliver() finds out whether it is one of a thread's. */
        for (size_t i = 0; i < c->count; ++i) gd_chat_deliver(c, c->threads[i]);
    }
    c->listed_count = count;
    for (size_t d = 0; d < count; ++d) snprintf(c->listed[d], sizeof(c->listed[d]), "%s", devices[d].id);
    pthread_mutex_unlock(&c->mu);
}
