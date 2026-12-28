/* The pictures on disk, their signed heads, and what a picture must be (contract R14). */

#include "gd_face.h"

#include "tr_settings.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ENTRIES (GD_FACE_OTHERS + 8) /* the others, and the own one under a new key */
#define AT_MAX ((int64_t)1 << 53)
#define AHEAD_S 600
#define TEXT_CAP 160
#define AGAIN_MS (24LL * 3600 * 1000)
#define RETRY_MS 60000

struct gd_face_store {
    char dir[PATH_MAX - 64];
    gd_face_entry_t list[ENTRIES];
    size_t count;
};

/* ---- the picture ---- */

bool gd_face_jpeg_ok(const uint8_t *d, size_t len) {
    if (!d || len < 4 || len > GD_FACE_MAX || d[0] != 0xff || d[1] != 0xd8 || d[2] != 0xff) return false;
    size_t i = 2;
    int frames = 0;
    bool scan = false; /* inside entropy-coded bytes */
    while (i + 1 < len) {
        if (d[i] != 0xff) {
            if (!scan) return false;
            ++i;
            continue;
        }
        const uint8_t m = d[i + 1];
        if (m == 0xff) {
            ++i;
            continue;
        }
        if (scan && (m == 0x00 || (m >= 0xd0 && m <= 0xd7))) {
            i += 2;
            continue;
        }
        if (m == 0xd9) return i + 2 == len && frames == 1;
        if (i + 4 > len) return false;
        const size_t n = (size_t)d[i + 2] << 8 | d[i + 3];
        if (n < 2 || n > len - i - 2) return false;
        const uint8_t *body = d + i + 4;
        if (m == 0xc0 || m == 0xc2) {
            if (n < 8 || ++frames > 1 || (body[1] << 8 | body[2]) != GD_FACE_SIDE ||
                (body[3] << 8 | body[4]) != GD_FACE_SIDE || (body[5] != 1 && body[5] != 3)) {
                return false;
            }
        } else if (m != 0xc4 && m != 0xda && m != 0xdb && m != 0xdd && m != 0xe0) {
            return false; /* other frames, metadata, comments */
        }
        scan = m == 0xda;
        i += 2 + n;
    }
    return false;
}

void gd_face_digest(const uint8_t *d, size_t len, char sha[65]) {
    uint8_t md[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    sha[0] = '\0';
    if (EVP_Digest(d, len, md, &n, EVP_sha256(), NULL) == 1 && n == 32) tr_card_to_hex(md, n, sha);
}

uint8_t *gd_face_decode(const tr_jv_t *v, size_t *len) {
    const size_t n = tr_jv_is_str(v) ? v->u.str.len : 0;
    uint8_t *raw = n >= 4 && n % 4 == 0 && n <= (GD_FACE_MAX + 2) / 3 * 4 ? malloc(n / 4 * 3) : NULL;
    int got = raw ? EVP_DecodeBlock(raw, (const unsigned char *)v->u.str.s, (int)n) : -1;
    if (got > 0) got -= (v->u.str.s[n - 1] == '=') + (v->u.str.s[n - 2] == '=');
    if (got <= 0) {
        free(raw);
        return NULL;
    }
    *len = (size_t)got;
    return raw;
}

/* ---- the head ---- */

static int head_text(const char *person, int64_t at, const char *sha, char out[TEXT_CAP]) {
    return snprintf(out, TEXT_CAP, "lightsout-face-v1\n%s\n%lld\n%s", person, (long long)at, sha);
}

/* A whole string of `min` to `max` lower-case hex digits. */
static bool hex(const tr_jv_t *v, char *out, size_t min, size_t max) {
    const char *s = tr_jv_str(v, NULL);
    if (!tr_jv_is_str(v) || !s || v->u.str.len != strlen(s) || !tr_card_is_hex(s, min, max)) return false;
    memcpy(out, s, v->u.str.len + 1);
    return true;
}

bool gd_face_head_parse(const tr_jv_t *v, int64_t now, gd_face_head_t *out) {
    memset(out, 0, sizeof(*out));
    const tr_jv_t *at = tr_jv_get(v, "at");
    if (!hex(tr_jv_get(v, "person"), out->person, 32, 32) || !hex(tr_jv_get(v, "sha"), out->sha, 0, 64) ||
        (out->sha[0] && strlen(out->sha) != 64) || !hex(tr_jv_get(v, "key"), out->key, 130, 130) ||
        !hex(tr_jv_get(v, "sig"), out->sig, 16, 144) || !tr_jv_is_int(at)) {
        return false;
    }
    out->at = tr_jv_i64(at, 0);
    char id[33], text[TEXT_CAP];
    if (out->at <= 0 || out->at > AT_MAX || out->at - AHEAD_S > now || !tr_card_id(out->key, id) ||
        strcmp(id, out->person) != 0) {
        return false;
    }
    const int n = head_text(out->person, out->at, out->sha, text);
    return n > 0 && n < TEXT_CAP && tr_card_verify(out->key, out->sig, text, (size_t)n);
}

static void members(tr_jb_t *jb, const gd_face_head_t *h) {
    tr_jb_kv_str(jb, "person", h->person);
    tr_jb_kv_str(jb, "sha", h->sha);
    tr_jb_kv_int(jb, "at", h->at);
    tr_jb_kv_str(jb, "key", h->key);
    tr_jb_kv_str(jb, "sig", h->sig);
}

void gd_face_head_json(tr_jb_t *jb, const gd_face_head_t *h) {
    tr_jb_obj_begin(jb);
    members(jb, h);
    tr_jb_obj_end(jb);
}

bool gd_face_head_sign(tr_person_t *p, const tr_card_t *card, const char *sha, int64_t at, gd_face_head_t *out) {
    memset(out, 0, sizeof(*out));
    snprintf(out->person, sizeof(out->person), "%s", card->id);
    snprintf(out->sha, sizeof(out->sha), "%s", sha);
    snprintf(out->key, sizeof(out->key), "%s", card->key);
    out->at = at;
    char text[TEXT_CAP];
    const int n = head_text(out->person, at, out->sha, text);
    /* Checked: the key may have changed since the card was read. */
    return n > 0 && n < TEXT_CAP && tr_person_sign(p, text, (size_t)n, out->sig) &&
           tr_card_verify(out->key, out->sig, text, (size_t)n);
}

/* ---- the folder ---- */

static bool path_of(const gd_face_store_t *s, const char *person, const char *ending, char out[PATH_MAX]) {
    const int n = snprintf(out, PATH_MAX, "%s/%s.%s", s->dir, person, ending);
    return tr_card_is_id(person) && n > 0 && n < PATH_MAX;
}

/* A whole regular file of at most `cap` bytes; NULL otherwise. Ends in a NUL. */
static uint8_t *slurp(const char *path, size_t cap, size_t *len) {
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    uint8_t *data = NULL;
    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && (size_t)st.st_size <= cap &&
        (data = calloc(1, (size_t)st.st_size + 1)) && read(fd, data, (size_t)st.st_size) != st.st_size) {
        free(data);
        data = NULL;
    }
    if (data) *len = (size_t)st.st_size;
    if (fd >= 0) close(fd);
    return data;
}

static size_t index_of(const gd_face_store_t *s, const char *person) {
    size_t i = 0;
    while (i < s->count && strcmp(s->list[i].head.person, person) != 0) ++i;
    return i;
}

size_t gd_face_store_count(const gd_face_store_t *s) { return s->count; }

const gd_face_entry_t *gd_face_store_at(const gd_face_store_t *s, size_t i) {
    return i < s->count ? &s->list[i] : NULL;
}

const gd_face_entry_t *gd_face_store_find(const gd_face_store_t *s, const char *person) {
    return gd_face_store_at(s, index_of(s, person));
}

uint8_t *gd_face_store_read(const gd_face_store_t *s, const char *person, size_t *len) {
    const gd_face_entry_t *e = gd_face_store_find(s, person);
    char path[PATH_MAX];
    return e && e->head.sha[0] && path_of(s, person, "jpg", path) ? slurp(path, GD_FACE_MAX, len) : NULL;
}

void gd_face_store_remove(gd_face_store_t *s, const char *person) {
    const size_t i = index_of(s, person);
    if (i >= s->count) return;
    char path[PATH_MAX];
    /* The picture first: cut off in between, no picture stays behind, and a head without one is ignored. */
    if (path_of(s, s->list[i].head.person, "jpg", path)) (void)unlink(path);
    if (path_of(s, s->list[i].head.person, "json", path)) (void)unlink(path);
    s->list[i] = s->list[--s->count];
}

/* Room for one more that is not the own one: the oldest that is no friend's goes first. */
static bool make_room(gd_face_store_t *s) {
    size_t others = 0, oldest = ENTRIES;
    for (size_t i = 0; i < s->count; ++i) {
        if (s->list[i].own) continue;
        ++others;
        if (!s->list[i].friend_ && (oldest == ENTRIES || s->list[i].head.at < s->list[oldest].head.at)) oldest = i;
    }
    if (others < GD_FACE_OTHERS) return true;
    if (oldest == ENTRIES) return false;
    char person[33];
    memcpy(person, s->list[oldest].head.person, sizeof(person));
    gd_face_store_remove(s, person);
    return true;
}

bool gd_face_store_put(gd_face_store_t *s, const gd_face_entry_t *e, const uint8_t *jpeg, size_t len) {
    gd_face_entry_t next = *e; /* may point into the list */
    size_t i = index_of(s, next.head.person);
    const bool kept = i < s->count && strcmp(s->list[i].head.sha, next.head.sha) == 0;
    if (next.head.sha[0] && !jpeg && !kept) return false;
    if (i >= s->count && ((!next.own && !make_room(s)) || s->count >= ENTRIES)) return false;
    char path[PATH_MAX];
    if (next.head.sha[0] && jpeg &&
        (!path_of(s, next.head.person, "jpg", path) || !tr_settings_write_atomic_0600(path, (const char *)jpeg, len))) {
        return false;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    members(&jb, &next.head);
    tr_jb_kv_bool(&jb, "own", next.own);
    tr_jb_kv_bool(&jb, "friend", next.friend_);
    tr_jb_obj_end(&jb);
    size_t n = 0;
    char *json = tr_jb_take(&jb, &n);
    const bool ok = json && path_of(s, next.head.person, "json", path) && tr_settings_write_atomic_0600(path, json, n);
    free(json);
    if (!ok) return false;
    if (!next.head.sha[0] && path_of(s, next.head.person, "jpg", path)) (void)unlink(path);
    i = index_of(s, next.head.person);
    s->list[i] = next;
    if (i == s->count) s->count++;
    return true;
}

/* A head and its picture, as they were stored; anything else is left alone. */
static void load(gd_face_store_t *s, const char *person) {
    char path[PATH_MAX], sha[65];
    size_t len = 0;
    if (s->count >= ENTRIES || !path_of(s, person, "json", path)) return;
    char *json = (char *)slurp(path, 1024, &len);
    tr_jv_t *root = json ? tr_json_parse(json, len) : NULL;
    gd_face_entry_t e = {.own = tr_jv_bool(tr_jv_get(root, "own"), false),
                         .friend_ = tr_jv_bool(tr_jv_get(root, "friend"), false)};
    bool ok = root && gd_face_head_parse(root, AT_MAX, &e.head) && strcmp(e.head.person, person) == 0;
    tr_json_free(root);
    free(json);
    if (ok && e.head.sha[0]) {
        uint8_t *jpeg = path_of(s, person, "jpg", path) ? slurp(path, GD_FACE_MAX, &len) : NULL;
        ok = jpeg && gd_face_jpeg_ok(jpeg, len);
        if (ok) gd_face_digest(jpeg, len, sha);
        ok = ok && strcmp(sha, e.head.sha) == 0;
        free(jpeg);
    }
    if (ok) s->list[s->count++] = e;
}

gd_face_store_t *gd_face_store_open(const char *dir) {
    gd_face_store_t *s = calloc(1, sizeof(*s));
    if (!s || snprintf(s->dir, sizeof(s->dir), "%s", dir) >= (int)sizeof(s->dir) ||
        (mkdir(s->dir, 0700) != 0 && chmod(s->dir, 0700) != 0)) {
        free(s);
        return NULL;
    }
    DIR *d = opendir(s->dir);
    for (const struct dirent *f; d && (f = readdir(d));) {
        if (strlen(f->d_name) != 37 || strcmp(f->d_name + 32, ".json") != 0) continue;
        char person[33];
        snprintf(person, sizeof(person), "%.32s", f->d_name);
        load(s, person);
    }
    if (d) closedir(d);
    return s;
}

void gd_face_store_close(gd_face_store_t *s) { free(s); }

bool gd_face_store_tidy(gd_face_store_t *s, tr_person_t *person, const tr_card_t *card,
                        const tr_nearby_friend_t *friends, size_t count, bool *own) {
    bool told = false;
    for (size_t i = 0; i < s->count;) {
        gd_face_entry_t e = s->list[i];
        size_t k = 0;
        while (k < count && strcmp(friends[k].person, e.head.person) != 0) ++k;
        if (card && strcmp(e.head.person, card->id) == 0) {
            e.own = true, e.friend_ = false;
        } else if (e.own && card) { /* under the key of before */
            size_t len = 0;
            uint8_t *jpeg = gd_face_store_find(s, card->id) ? NULL : gd_face_store_read(s, e.head.person, &len);
            gd_face_entry_t next = {.own = true};
            if (jpeg && gd_face_head_sign(person, card, e.head.sha, (int64_t)time(NULL), &next.head) &&
                gd_face_store_put(s, &next, jpeg, len)) {
                told = *own = true;
            }
            free(jpeg);
            gd_face_store_remove(s, e.head.person);
            i = 0; /* the list moved */
            continue;
        } else if (k < count) {
            e.friend_ = true;
        } else if (e.friend_) {
            gd_face_store_remove(s, e.head.person);
            told = true;
            continue;
        }
        if (s->list[i].own != e.own || s->list[i].friend_ != e.friend_) (void)gd_face_store_put(s, &e, NULL, 0);
        ++i;
    }
    return told;
}

/* ---- who was asked ---- */

bool gd_face_due(gd_face_peers_t *p, const char *id, const char *person, uint64_t gen, int64_t now_ms) {
    size_t i = 0;
    while (i < p->count && strcmp(p->list[i].id, id) != 0) ++i;
    bool yes = i == p->count;
    if (yes && i == TR_NEARBY_DEVICES_MAX) { /* the one asked longest ago makes room */
        i = 0;
        for (size_t k = 1; k < p->count; ++k) i = p->list[k].at_ms < p->list[i].at_ms ? k : i;
    } else if (yes) {
        p->count++;
    } else {
        const gd_face_peer_t *e = &p->list[i];
        yes = e->gen != gen || strcmp(e->person, person) != 0 || now_ms - e->at_ms >= AGAIN_MS;
    }
    if (yes) {
        snprintf(p->list[i].id, sizeof(p->list[i].id), "%s", id);
        snprintf(p->list[i].person, sizeof(p->list[i].person), "%s", person);
        p->list[i].at_ms = now_ms;
        p->list[i].gen = gen;
    }
    return yes;
}

void gd_face_retry(gd_face_peers_t *p, const char *id, int64_t now_ms) {
    for (size_t i = 0; i < p->count; ++i) {
        if (strcmp(p->list[i].id, id) == 0) p->list[i].at_ms = now_ms - AGAIN_MS + RETRY_MS;
    }
}
