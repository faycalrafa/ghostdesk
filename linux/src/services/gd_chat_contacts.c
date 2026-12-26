#include "gd_chat_contacts.h"

#include "tr_settings.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define JSON_MAX (8u << 20) /* 256 contacts with the largest cards are under 2 MiB */
#define COPY_DEPTH 3

static const char *const TALK[] = {"ask", "on", "off"};

static bool join_path(char out[PATH_MAX], const char *dir, const char *name) {
    int n = snprintf(out, PATH_MAX, "%s/%s", dir, name);
    return n > 0 && n < PATH_MAX;
}

/* 1: read; 0: no such file; -1: it is there and cannot be read; -2: not JSON. */
static int read_json(const char *path, tr_jv_t **root) {
    *root = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (off_t)JSON_MAX) {
        close(fd);
        return -1;
    }
    char *buf = malloc((size_t)st.st_size + 1);
    size_t len = 0;
    ssize_t n = buf ? 1 : -1;
    while (n > 0 && len < (size_t)st.st_size) {
        n = read(fd, buf + len, (size_t)st.st_size - len);
        if (n > 0) len += (size_t)n;
        else if (n < 0 && errno == EINTR) n = 1;
    }
    close(fd);
    if (n >= 0) *root = tr_json_parse(buf, len);
    free(buf);
    return n < 0 ? -1 : *root ? 1 : -2;
}

/* ---- the copy of version 1 ---- */

static bool copy_file(const char *from, const char *to) {
    int in = open(from, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (in < 0) return false;
    int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    bool ok = out >= 0 && fchmod(out, 0600) == 0;
    char buf[65536];
    ssize_t n = 0;
    while (ok && (n = read(in, buf, sizeof(buf))) != 0) {
        if (n < 0) {
            ok = errno == EINTR;
            continue;
        }
        for (ssize_t done = 0, w; ok && done < n; done += w) {
            w = write(out, buf + done, (size_t)(n - done));
            if (w < 0 && errno == EINTR) w = 0;
            else ok = w > 0;
        }
    }
    ok = ok && fsync(out) == 0;
    if (out >= 0) ok = close(out) == 0 && ok;
    close(in);
    return ok;
}

static bool sync_dir(const char *dir) {
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    bool ok = fd >= 0 && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    return ok;
}

/* Every plain file and folder of `from` into the new folder `to`. */
static bool copy_tree(const char *from, const char *to, int depth) {
    DIR *d = opendir(from);
    if (!d || mkdir(to, 0700) != 0) {
        if (d) closedir(d);
        return false;
    }
    bool ok = true;
    struct dirent *e;
    errno = 0;
    while (ok && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char a[PATH_MAX], b[PATH_MAX];
        struct stat st;
        ok = join_path(a, from, e->d_name) && join_path(b, to, e->d_name) && lstat(a, &st) == 0;
        if (ok && S_ISREG(st.st_mode)) ok = copy_file(a, b);
        else if (ok && S_ISDIR(st.st_mode)) ok = depth > 0 && copy_tree(a, b, depth - 1);
        if (ok) gd_chat_store_step();
        errno = 0;
    }
    ok = ok && errno == 0;
    closedir(d);
    return ok && sync_dir(to);
}

/* Only ever a half-made copy of ours. */
static void remove_tree(const char *dir, int depth) {
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[PATH_MAX];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !join_path(path, dir, e->d_name)) continue;
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (depth > 0) remove_tree(path, depth - 1);
        } else {
            (void)unlink(path);
        }
    }
    if (d) closedir(d);
    (void)rmdir(dir);
}

/* <dir>.before-3 is there only when it is complete, and is never written again. */
static bool back_up(const char *dir) {
    char copy[PATH_MAX], half[PATH_MAX];
    int n = snprintf(copy, sizeof(copy), "%s.before-3", dir);
    int m = snprintf(half, sizeof(half), "%s.before-3.partial", dir);
    if (n <= 0 || m <= 0 || m >= PATH_MAX) return false;
    struct stat st;
    if (lstat(copy, &st) == 0) return S_ISDIR(st.st_mode);
    if (errno != ENOENT) return false;
    remove_tree(half, COPY_DEPTH);
    DIR *d = opendir(dir);
    if (!d) return false;
    bool empty = true;
    for (struct dirent *e; empty && (e = readdir(d));) empty = !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..");
    closedir(d);
    if (empty) return true; /* a new installation */
    if (!copy_tree(dir, half, COPY_DEPTH) || rename(half, copy) != 0) return false;
    gd_chat_store_step();
    char parent[PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", dir);
    char *slash = strrchr(parent, '/');
    if (slash && slash != parent) *slash = '\0';
    return sync_dir(parent);
}

/* ---- contacts.json ---- */

static void contact_free(gd_contact_t *k) {
    if (k) free(k->card);
    free(k);
}

static bool hex_id(const tr_jv_t *v, char out[GD_CHAT_ID_LEN + 1]) {
    if (!tr_jv_is_str(v) || v->u.str.len != GD_CHAT_ID_LEN || !gd_chat_id_ok(v->u.str.s)) return false;
    memcpy(out, v->u.str.s, GD_CHAT_ID_LEN + 1);
    return true;
}

/* An entry or a record. `card` is set only for a card that verifies; the caller owns it. */
static bool parse_contact(const tr_jv_t *v, gd_contact_t *k) {
    memset(k, 0, sizeof(*k));
    const tr_jv_t *name = tr_jv_get(v, "name"), *ver = tr_jv_get(v, "ver"), *to = tr_jv_get(v, "to");
    const char *talk = tr_jv_str(tr_jv_get(v, "talk"), "ask");
    if (!hex_id(tr_jv_get(v, "id"), k->id) || !hex_id(tr_jv_get(v, "dev"), k->dev) || !tr_jv_is_int(ver) ||
        tr_jv_i64(ver, 0) < 1 || !tr_jv_is_str(name) || (to && !hex_id(to, k->to))) {
        return false;
    }
    if (name->u.str.len) tr_card_clean_name(name->u.str.s, k->name);
    k->ver = (uint64_t)tr_jv_i64(ver, 1);
    k->accepted = tr_jv_bool(tr_jv_get(v, "accepted"), false);
    k->blocked = tr_jv_bool(tr_jv_get(v, "blocked"), false);
    k->cleared = tr_jv_i64(tr_jv_get(v, "cleared"), 0);
    k->talk = !strcmp(talk, "on") ? GD_TALK_ON : !strcmp(talk, "off") ? GD_TALK_OFF : GD_TALK_ASK;
    k->c = (uint64_t)tr_jv_i64(tr_jv_get(v, "c"), 0);
    const tr_jv_t *card = tr_jv_get(v, "card");
    if (card && (k->card = malloc(sizeof(*k->card))) && !tr_card_parse(card, k->card)) {
        free(k->card);
        k->card = NULL;
    }
    return true;
}

void gd_contact_json(tr_jb_t *jb, const gd_contact_t *k, bool record) {
    tr_jb_obj_begin(jb);
    if (record) tr_jb_kv_str(jb, "r", "c");
    tr_jb_kv_str(jb, "id", k->id);
    tr_jb_kv_str(jb, "name", k->name);
    tr_jb_kv_bool(jb, "accepted", k->accepted);
    tr_jb_kv_bool(jb, "blocked", k->blocked);
    tr_jb_kv_int(jb, "cleared", k->cleared);
    tr_jb_kv_str(jb, "talk", TALK[k->talk]);
    if (k->card) {
        tr_jb_key(jb, "card");
        tr_card_json(jb, k->card);
    }
    if (k->to[0]) tr_jb_kv_str(jb, "to", k->to);
    tr_jb_kv_uint(jb, "ver", k->ver);
    tr_jb_kv_str(jb, "dev", k->dev);
    if (!record) tr_jb_kv_uint(jb, "c", k->c);
    tr_jb_obj_end(jb);
}

bool gd_contacts_save(const gd_contacts_t *cs) {
    char path[PATH_MAX];
    if (!join_path(path, cs->dir, "contacts.json")) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_kv_str(&jb, "epoch", cs->epoch);
    tr_jb_kv_uint(&jb, "c", cs->clock);
    tr_jb_kv_arr_begin(&jb, "contacts");
    for (size_t i = 0; i < cs->count; ++i) gd_contact_json(&jb, cs->list[i], false);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && len <= JSON_MAX && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

gd_contact_t *gd_contacts_find(const gd_contacts_t *cs, const char *id) {
    for (size_t i = 0; id && i < cs->count; ++i) {
        if (strcmp(cs->list[i]->id, id) == 0) return cs->list[i];
    }
    return NULL;
}

static bool has_messages(const gd_contacts_t *cs, const char *id) {
    char path[PATH_MAX], name[GD_CHAT_ID_LEN + 8];
    snprintf(name, sizeof(name), "%.32s.jsonl", id);
    struct stat st;
    return join_path(path, cs->dir, name) && stat(path, &st) == 0 && st.st_size > 0;
}

/* The one unchanged longest of those that may go, but never `keep`. */
static bool make_room(gd_contacts_t *cs, const gd_contact_t *keep) {
    size_t oldest = cs->count;
    for (size_t i = 0; i < cs->count; ++i) {
        const gd_contact_t *k = cs->list[i];
        if (k == keep || k->blocked || k->accepted || (oldest < cs->count && k->c >= cs->list[oldest]->c) ||
            has_messages(cs, k->id)) {
            continue;
        }
        oldest = i;
    }
    if (oldest == cs->count) return false;
    contact_free(cs->list[oldest]);
    memmove(cs->list + oldest, cs->list + oldest + 1, (--cs->count - oldest) * sizeof(*cs->list));
    return true;
}

static gd_contact_t *get(gd_contacts_t *cs, const char *id, const gd_contact_t *keep) {
    gd_contact_t *k = gd_contacts_find(cs, id);
    if (k || !gd_chat_id_ok(id) || (cs->count >= GD_CONTACTS_MAX && !make_room(cs, keep))) return k;
    k = calloc(1, sizeof(*k));
    if (!k) return NULL;
    memcpy(k->id, id, sizeof(k->id));
    memcpy(k->dev, cs->own, sizeof(k->dev));
    k->c = ++cs->clock;
    cs->list[cs->count++] = k;
    return k;
}

gd_contact_t *gd_contacts_get(gd_contacts_t *cs, const char *id) { return get(cs, id, NULL); }

void gd_contacts_changed(gd_contacts_t *cs, gd_contact_t *k) {
    k->ver++;
    memcpy(k->dev, cs->own, sizeof(k->dev));
    k->c = ++cs->clock;
}

bool gd_contacts_merge(gd_contacts_t *cs, const tr_jv_t *record, bool *changed) {
    *changed = false;
    gd_contact_t in;
    if (strcmp(tr_jv_str(tr_jv_get(record, "r"), ""), "c") != 0 || !parse_contact(record, &in)) return false;
    gd_contact_t *k = get(cs, in.id, NULL);
    if (!k) {
        free(in.card);
        return false;
    }
    int order = strcmp(in.dev, k->dev);
    bool wins = in.ver > k->ver || (in.ver == k->ver && order > 0);
    tr_card_t *card = k->card;
    if (in.card && (!card || tr_card_replaces(in.card, card))) {
        card = in.card;
        in.card = k->card;
        *changed = true;
    }
    if (wins) {
        in.c = k->c;
        free(in.card);
        *k = in;
        *changed = true;
    } else {
        free(in.card);
    }
    k->card = card;
    if (*changed) k->c = ++cs->clock;
    return true;
}

bool gd_contacts_join(gd_contacts_t *cs, const char *from, const char *to) {
    gd_contact_t *a = gd_contacts_find(cs, from);
    if (!a || !to || strcmp(from, to) == 0) return false;
    gd_contact_t *b = get(cs, to, a);
    if (!b) return false;
    gd_chat_log_t old, now;
    if (!gd_chat_log_load(cs->dir, a->id, &cs->clock, &old)) return false;
    if (!gd_chat_log_load(cs->dir, b->id, &cs->clock, &now)) {
        gd_chat_log_free(&old);
        return false;
    }
    bool ok = gd_chat_log_take(cs->dir, &now, &old, b->cleared);
    if (ok) {
        bool accepted = a->accepted || b->accepted, blocked = a->blocked || b->blocked;
        if (strcmp(a->to, b->id) != 0 || a->accepted != accepted || a->blocked != blocked) {
            memcpy(a->to, b->id, sizeof(a->to));
            a->accepted = accepted;
            a->blocked = blocked;
            gd_contacts_changed(cs, a);
        }
        bool named = !b->name[0] && a->name[0];
        if (named || b->accepted != accepted || b->blocked != blocked || !b->ver) {
            if (named) memcpy(b->name, a->name, sizeof(b->name));
            b->accepted = accepted;
            b->blocked = blocked;
            gd_contacts_changed(cs, b);
        }
        /* The old history goes last: until then, joining again changes nothing. */
        ok = gd_contacts_save(cs) && gd_chat_log_delete(cs->dir, &old);
    }
    gd_chat_log_free(&old);
    gd_chat_log_free(&now);
    return ok;
}

const char *gd_contacts_epoch(const gd_contacts_t *cs) { return cs->epoch; }

uint64_t *gd_contacts_clock(gd_contacts_t *cs) { return &cs->clock; }

void gd_contacts_close(gd_contacts_t *cs) {
    if (!cs) return;
    for (size_t i = 0; i < cs->count; ++i) contact_free(cs->list[i]);
    free(cs->list);
    free(cs);
}

/* ---- opening, and the move from version 1 ---- */

static void read_contacts(gd_contacts_t *cs, const tr_jv_t *root) {
    const char *epoch = tr_jv_str(tr_jv_get(root, "epoch"), "");
    if (strlen(epoch) == 16 && strspn(epoch, "0123456789abcdef") == 16) memcpy(cs->epoch, epoch, 17);
    cs->clock = (uint64_t)tr_jv_i64(tr_jv_get(root, "c"), 0);
    const tr_jv_t *list = tr_jv_get(root, "contacts");
    for (size_t i = 0; i < tr_jv_len(list) && cs->count < GD_CONTACTS_MAX; ++i) {
        gd_contact_t in, *k;
        if (!parse_contact(tr_jv_at(list, i), &in)) continue;
        if (gd_contacts_find(cs, in.id) || !(k = malloc(sizeof(*k)))) {
            free(in.card);
            continue;
        }
        *k = in;
        if (k->c > cs->clock) cs->clock = k->c;
        cs->list[cs->count++] = k;
    }
}

/* A contact of version 1; past the limit its history stays where it is, without an entry. */
static void add_v1(gd_contacts_t *cs, const char *id, const tr_jv_t *chat, const char (*paired)[GD_CHAT_ID_LEN + 1],
                   size_t paired_count, bool accepted, bool blocked) {
    for (size_t i = 0; i < paired_count; ++i) {
        if (strcmp(paired[i], id) == 0) return;
    }
    gd_contact_t *k = gd_chat_id_ok(id) ? gd_contacts_get(cs, id) : NULL;
    if (!k) return;
    k->accepted = k->accepted || accepted;
    k->blocked = k->blocked || blocked;
    const char *name = tr_jv_str(tr_jv_get(tr_jv_get(chat, "names"), id), "");
    if (name[0]) tr_card_clean_name(name, k->name);
    k->ver = 1;
}

static bool move_v1(gd_contacts_t *cs, const char (*paired)[GD_CHAT_ID_LEN + 1], size_t paired_count) {
    char path[PATH_MAX], own[PATH_MAX];
    if (!back_up(cs->dir) || !join_path(path, cs->dir, "chat.json") || !join_path(own, cs->dir, "own")) return false;
    tr_jv_t *chat = NULL;
    int res = read_json(path, &chat);
    if (res == -1) return false; /* who is blocked must not be forgotten */
    if (res == -2) fprintf(stderr, "Chat: %s could not be read; it is left as it is\n", path);
    bool ok = true;
    for (size_t i = 0; ok && i < paired_count; ++i) ok = gd_chat_log_move(cs->dir, own, paired[i], &cs->clock);
    ok = ok && gd_chat_log_number(cs->dir, &cs->clock) && gd_chat_log_number(own, &cs->clock);
    gd_chat_names_t names = {0};
    ok = ok && gd_chat_log_list(cs->dir, &names);
    if (ok) {
        /* Blocked first: they are the ones that must be kept when there are too many. */
        const tr_jv_t *blocked = tr_jv_get(chat, "blocked"), *accepted = tr_jv_get(chat, "accepted");
        for (size_t i = 0; i < tr_jv_len(blocked); ++i) {
            add_v1(cs, tr_jv_str(tr_jv_at(blocked, i), ""), chat, paired, paired_count, false, true);
        }
        for (size_t i = 0; i < tr_jv_len(accepted); ++i) {
            add_v1(cs, tr_jv_str(tr_jv_at(accepted, i), ""), chat, paired, paired_count, true, false);
        }
        for (size_t i = 0; i < names.count; ++i) add_v1(cs, names.id[i], chat, paired, paired_count, false, false);
        ok = gd_contacts_save(cs); /* last: until it is there, all of this runs again */
        if (ok) gd_chat_store_step();
    }
    free(names.id);
    tr_json_free(chat);
    return ok;
}

gd_contacts_t *gd_contacts_open(const char *dir, const char *own_id, const char (*paired)[GD_CHAT_ID_LEN + 1],
                                size_t paired_count) {
    gd_contacts_t *cs = calloc(1, sizeof(*cs));
    unsigned char raw[8];
    char path[PATH_MAX], own[PATH_MAX];
    int n = cs ? snprintf(cs->dir, sizeof(cs->dir), "%s", dir) : 0;
    if (!cs || n <= 0 || (size_t)n >= sizeof(cs->dir) || !gd_chat_id_ok(own_id) ||
        !(cs->list = calloc(GD_CONTACTS_MAX, sizeof(*cs->list))) || (mkdir(dir, 0700) != 0 && errno != EEXIST) ||
        !join_path(path, dir, "contacts.json") || !join_path(own, dir, "own") || RAND_bytes(raw, sizeof(raw)) != 1) {
        gd_contacts_close(cs);
        return NULL;
    }
    memcpy(cs->own, own_id, sizeof(cs->own));
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(cs->epoch + 2 * i, 3, "%02x", raw[i]);

    tr_jv_t *root = NULL;
    int res = read_json(path, &root);
    bool ok = res != -1;
    if (res == -2 || (res == 1 && (tr_jv_i64(tr_jv_get(root, "v"), 0) != 2 || !tr_jv_is_arr(tr_jv_get(root, "contacts"))))) {
        /* Kept for a look; the histories are all there, so the list is made again. */
        char aside[PATH_MAX];
        ok = join_path(aside, dir, "contacts.json.damaged") && rename(path, aside) == 0;
        fprintf(stderr, "Chat: %s could not be read\n", path);
        res = 0;
    }
    if (ok && res == 1) {
        read_contacts(cs, root);
        ok = gd_chat_log_number(cs->dir, &cs->clock) && gd_chat_log_number(own, &cs->clock);
    } else if (ok) {
        ok = move_v1(cs, paired, paired_count);
    }
    tr_json_free(root);
    if (!ok) {
        fprintf(stderr, "Chat: the history in %s could not be opened\n", dir);
        gd_contacts_close(cs);
        return NULL;
    }
    return cs;
}
