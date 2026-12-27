/* The chat's changes as records, both ways, then the small files they name; friends and requests. */

#define TR_NEARBY_INTERNAL
#include "gd_sync_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOM 59000    /* of a list of records: with the rest of the packet under 60 000 */
#define ROOM_BT 16000 /* its queue is short */
#define CHUNK 65536u
#define ROOM_FRIENDS 14000 /* and one entry more: a queue over Bluetooth takes it */

/* {"t":type} with a number or a file's name and size */
static void say(tr_nearby_channel_t *ch, const char *type, const char *key, uint64_t c, const char *sha, uint64_t size) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    if (key) tr_jb_kv_uint(&jb, key, c);
    if (sha) tr_jb_kv_str(&jb, "sha", sha);
    if (size) tr_jb_kv_uint(&jb, "size", size);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

/* ---- the chat's changes ---- */

/* Friends and requests, whole each time one of them changed: the newer entry wins, so nothing
 * has to be confirmed. */
static void push_friends(gd_sync_t *s, tr_nearby_channel_t *ch) {
    tr_nearby_friends_t *f = tr_nearby_friends_of(s->n);
    const uint64_t stamp = tr_nearby_friends_stamp(f) + 1;
    pthread_mutex_lock(&s->mu);
    sync_link_t *l = gd_sync_link(s, ch);
    bool go = l && l->step == READY && l->heard && l->friends != stamp;
    if (go) l->friends = stamp;
    pthread_mutex_unlock(&s->mu);
    size_t from = 0;
    for (bool more = go; more;) {
        tr_jb_t jb;
        tr_jb_init(&jb, 1024);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "friends");
        tr_jb_kv_arr_begin(&jb, "list");
        const size_t first = from;
        more = tr_nearby_friends_records(f, &jb, &from, ROOM_FRIENDS);
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
        const bool any = from > first && gd_sync_allowed(s, tr_nearby_channel_device(ch));
        if (any) (void)tr_nearby_channel_json(ch, &jb);
        else tr_jb_free(&jb);
        more = more && from > first;
    }
}

void gd_sync_push(gd_sync_t *s, tr_nearby_channel_t *ch) {
    push_friends(s, ch);
    for (bool again = true; again;) {
        pthread_mutex_lock(&s->mu);
        sync_link_t *l = gd_sync_link(s, ch);
        bool go = l && l->step == READY && l->heard && !l->awaiting;
        if (l && l->awaiting) l->dirty = true;
        uint64_t since = go ? l->sent : 0, last = 0;
        if (go) l->awaiting = true, l->dirty = false;
        pthread_mutex_unlock(&s->mu);
        if (!go) return;
        size_t room = tr_nearby_channel_via_bluetooth(ch) ? ROOM_BT : ROOM;
        char *list = gd_chat_records(s->chat, since, room, &last);
        pthread_mutex_lock(&s->mu);
        if ((l = gd_sync_link(s, ch))) {
            if (list) l->last = last;
            else l->awaiting = false, l->done = last;
        }
        again = l && !list && l->dirty;
        pthread_mutex_unlock(&s->mu);
        char *json = NULL;
        int len = list ? asprintf(&json, "{\"t\":\"rec\",\"c\":%llu,\"list\":%s}", (unsigned long long)last, list) : 0;
        if (len > 0 && gd_sync_allowed(s, tr_nearby_channel_device(ch))) {
            (void)tr_nearby_channel_send(ch, TR_NEARBY_PACKET_JSON, json, (size_t)len, false);
        }
        if (len > 0) free(json);
        free(list);
    }
}

static void take_have(gd_sync_t *s, tr_nearby_channel_t *ch, const tr_jv_t *root, bool computer) {
    int64_t since = tr_jv_i64(tr_jv_get(root, "since"), 0);
    const uint64_t clock = gd_chat_clock(s->chat);
    /* Of another epoch, or a number this store never gave: all again. */
    bool ours = strcmp(tr_jv_str(tr_jv_get(root, "epoch"), ""), s->epoch) == 0 && since > 0 && (uint64_t)since <= clock;
    pthread_mutex_lock(&s->mu);
    sync_link_t *l = gd_sync_link(s, ch);
    bool first = !l->heard;
    if (first) l->heard = true, l->sent = ours ? (uint64_t)since : 0;
    pthread_mutex_unlock(&s->mu);
    if (first && ours && computer && gd_chat_held(s->chat, (uint64_t)since)) gd_services_changed(s->services);
    gd_sync_push(s, ch);
}

static void take_got(gd_sync_t *s, tr_nearby_channel_t *ch, const tr_jv_t *root, bool computer) {
    pthread_mutex_lock(&s->mu);
    sync_link_t *l = gd_sync_link(s, ch);
    const uint64_t c = l->last;
    bool right = l->awaiting && c && tr_jv_i64(tr_jv_get(root, "c"), -1) == (int64_t)c;
    if (right) l->sent = c, l->last = 0, l->awaiting = false;
    pthread_mutex_unlock(&s->mu);
    if (!right) return;
    if (computer && gd_chat_held(s->chat, c)) gd_services_changed(s->services);
    gd_sync_push(s, ch);
}

/* ---- small files; on the channel's own thread ---- */

static void want_next(gd_sync_t *s, sync_link_t *l) {
    if (l->asking || tr_nearby_channel_via_bluetooth(l->ch)) return;
    char sha[65];
    if (!gd_chat_media_missing(s->chat, (const char (*)[65])l->asked, l->asked_count, sha, &l->size)) return;
    void *grown = realloc(l->asked, (l->asked_count + 1) * sizeof(*l->asked));
    if (!grown) return;
    l->asked = grown;
    memcpy(l->asked[l->asked_count++], sha, sizeof(sha));
    l->asking = true;
    say(l->ch, "want", NULL, 0, sha, 0);
}

static void take_file(gd_sync_t *s, sync_link_t *l, const char *type, const tr_jv_t *root) {
    const char *sha = tr_jv_str(tr_jv_get(root, "sha"), "");
    if (!l->asking || strcmp(sha, l->asked[l->asked_count - 1]) != 0) return;
    if (strcmp(type, "blob") == 0) {
        gd_media_drop(l->media);
        bool right = (uint64_t)tr_jv_i64(tr_jv_get(root, "size"), 0) == l->size;
        l->media = right ? gd_media_begin(s->chat->files.media, sha, l->size) : NULL;
        return;
    }
    bool here = strcmp(type, "end") == 0 && l->media && gd_media_finish(l->media);
    if (strcmp(type, "end") != 0) gd_media_drop(l->media);
    l->media = NULL;
    l->asking = false;
    if (here) {
        gd_chat_media_got(s->chat, sha);
        gd_services_changed(s->services);
    }
    want_next(s, l);
}

/* A whole small file fits into the queue. */
static void give_file(gd_sync_t *s, tr_nearby_channel_t *ch, const char *sha) {
    int fd = tr_nearby_channel_via_bluetooth(ch) ? -1 : gd_media_open(s->chat->files.media, sha);
    struct stat st;
    size_t size = fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size <= (off_t)GD_CHAT_SMALL
                      ? (size_t)st.st_size : 0;
    uint8_t *buf = size ? malloc(size) : NULL;
    bool ok = buf && pread(fd, buf, size, 0) == (ssize_t)size;
    if (fd >= 0) close(fd);
    if (ok) {
        say(ch, "blob", NULL, 0, sha, size);
        for (size_t at = 0; ok && at < size; at += CHUNK) {
            ok = tr_nearby_channel_send(ch, 0x70, buf + at, size - at < CHUNK ? size - at : CHUNK, false);
        }
        say(ch, "end", NULL, 0, sha, 0);
    } else {
        say(ch, "none", NULL, 0, strlen(sha) == 64 ? sha : "", 0);
    }
    free(buf);
}

/* ---- what comes in ---- */

static void take_records(gd_sync_t *s, sync_link_t *l, const tr_jv_t *root) {
    int64_t c = tr_jv_i64(tr_jv_get(root, "c"), 0);
    const tr_jv_t *list = tr_jv_get(root, "list");
    if (c <= 0 || !tr_jv_is_arr(list)) {
        tr_nearby_channel_close(l->ch, "invalid");
        return;
    }
    bool changed = false;
    size_t skipped = 0;
    bool ok = gd_chat_merge(s->chat, list, &changed, &skipped);
    if (skipped) fprintf(stderr, "Sync: %zu records of %.8s were skipped\n", skipped, l->device);
    pthread_mutex_lock(&s->mu);
    ok = ok && gd_sync_store_note(&s->store, l->device, l->epoch, (uint64_t)c);
    pthread_mutex_unlock(&s->mu);
    if (ok) say(l->ch, "got", "c", (uint64_t)c, NULL, 0);
    else tr_nearby_channel_close(l->ch, "storage");
    if (changed) gd_services_changed(s->services);
    if (ok) want_next(s, l);
}

void gd_sync_packet(gd_sync_t *s, sync_link_t *l, const char *type, const tr_jv_t *root) {
    if (strcmp(type, "have") == 0) {
        take_have(s, l->ch, root, l->computer);
        want_next(s, l);
    } else if (strcmp(type, "friends") == 0) {
        /* A new pairing may make a friend an own device. */
        if (tr_nearby_friends_merge(tr_nearby_friends_of(s->n), tr_jv_get(root, "list"))) {
            tr_nearby_devices_changed(s->n);
        }
    } else if (strcmp(type, "rec") == 0) {
        take_records(s, l, root);
    } else if (strcmp(type, "got") == 0) {
        take_got(s, l->ch, root, l->computer);
    } else if (strcmp(type, "want") == 0) {
        give_file(s, l->ch, tr_jv_str(tr_jv_get(root, "sha"), ""));
    } else if (strcmp(type, "blob") == 0 || strcmp(type, "end") == 0 || strcmp(type, "none") == 0) {
        take_file(s, l, type, root);
    }
}
