/* The folder chat/media, and the two local lists of files: offers.json and saved.json. */

#include "gd_chat_internal.h"

#include "transfer/tr_transfer_internal.h"
#include "tr_settings.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAP_FILE_MAX (1u << 20)
#define MAP_KEEP 500
struct gd_media {
    int fd;
    EVP_MD_CTX *md;
    uint64_t size, done;
    bool failed;
    char sha[65], part[PATH_MAX], path[PATH_MAX];
};

static bool sha_ok(const char *sha) { return strlen(sha) == 64 && strspn(sha, "0123456789abcdef") == 64; }

static void media_free(gd_media_t *m, bool remove_part) {
    if (m->fd >= 0) close(m->fd);
    if (remove_part) (void)unlink(m->part);
    EVP_MD_CTX_free(m->md);
    free(m);
}

gd_media_t *gd_media_begin(const char *dir, const char *sha, uint64_t size) {
    if (!sha_ok(sha) || !size || size > GD_CHAT_SMALL || (mkdir(dir, 0700) != 0 && errno != EEXIST)) return NULL;
    gd_media_t *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->size = size;
    memcpy(m->sha, sha, sizeof(m->sha));
    snprintf(m->path, sizeof(m->path), "%s/%s", dir, sha);
    snprintf(m->part, sizeof(m->part), "%s/%s.part", dir, sha);
    const int flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
    m->fd = open(m->part, flags, 0600);
    uint32_t n = 0; /* two may bring the same content at once */
    if (m->fd < 0 && errno == EEXIST && RAND_bytes((unsigned char *)&n, sizeof(n)) == 1) {
        snprintf(m->part, sizeof(m->part), "%s/%s.%08x.part", dir, sha, n);
        m->fd = open(m->part, flags, 0600);
    }
    bool made = m->fd >= 0;
    if (made) m->md = EVP_MD_CTX_new();
    if (!m->md || EVP_DigestInit_ex(m->md, EVP_sha256(), NULL) != 1) {
        media_free(m, made);
        return NULL;
    }
    return m;
}

bool gd_media_write(gd_media_t *m, const void *data, size_t len) {
    if (m->failed || len > m->size - m->done || EVP_DigestUpdate(m->md, data, len) != 1) {
        m->failed = true;
        return false;
    }
    for (const char *p = data; len;) {
        ssize_t n = write(m->fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            m->failed = true;
            return false;
        }
        p += n;
        len -= (size_t)n;
        m->done += (size_t)n;
    }
    return true;
}

static void hex_of(const unsigned char raw[32], char out[65]) {
    for (size_t i = 0; i < 32; ++i) snprintf(out + 2 * i, 3, "%02x", raw[i]);
}

bool gd_media_finish(gd_media_t *m) {
    unsigned char raw[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    char sha[65] = "";
    bool ok = !m->failed && m->done == m->size && EVP_DigestFinal_ex(m->md, raw, &n) == 1 && n == 32;
    if (ok) hex_of(raw, sha);
    ok = ok && strcmp(sha, m->sha) == 0 && fsync(m->fd) == 0 && rename(m->part, m->path) == 0;
    media_free(m, !ok);
    return ok;
}

void gd_media_drop(gd_media_t *m) { if (m) media_free(m, true); }
/* A regular file, opened without waiting on a pipe; -1 else. */
static int open_regular(const char *path, int extra, struct stat *st) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | extra);
    if (fd < 0 || (fstat(fd, st) == 0 && S_ISREG(st->st_mode))) return fd;
    close(fd);
    return -1;
}
int gd_media_open(const char *dir, const char *sha) {
    char path[PATH_MAX];
    struct stat st;
    if (!sha_ok(sha)) return -1;
    snprintf(path, sizeof(path), "%s/%s", dir, sha);
    int fd = open_regular(path, O_NOFOLLOW, &st);
    if (fd >= 0) (void)futimens(fd, NULL);
    return fd;
}

bool gd_media_add(const char *dir, const char *path, char out_sha[65], uint64_t *out_size) {
    struct stat st;
    int fd = open_regular(path, 0, &st);
    if (fd < 0) return false;
    char *buf = st.st_size > 0 && st.st_size <= (off_t)GD_CHAT_SMALL ? malloc((size_t)st.st_size) : NULL;
    size_t size = buf ? (size_t)st.st_size : 0, got = 0;
    while (got < size) {
        ssize_t n = read(fd, buf + got, size - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    unsigned char raw[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    bool ok = size && got == size && EVP_Digest(buf, size, raw, &len, EVP_sha256(), NULL) == 1;
    if (ok) {
        hex_of(raw, out_sha);
        *out_size = size;
        int here = gd_media_open(dir, out_sha);
        if (here >= 0) {
            close(here);
        } else {
            gd_media_t *m = gd_media_begin(dir, out_sha, size);
            ok = m != NULL;
            if (ok) {
                (void)gd_media_write(m, buf, size); /* finish() tells */
                ok = gd_media_finish(m);
            }
        }
    }
    free(buf);
    return ok;
}

typedef struct {
    char name[65];
    uint64_t size;
    struct timespec used;
} stored_t;

static int oldest_first(const void *a, const void *b) {
    const struct timespec *x = &((const stored_t *)a)->used, *y = &((const stored_t *)b)->used;
    int by_second = (x->tv_sec > y->tv_sec) - (x->tv_sec < y->tv_sec);
    return by_second ? by_second : (x->tv_nsec > y->tv_nsec) - (x->tv_nsec < y->tv_nsec);
}

void gd_media_trim(const char *dir, uint64_t limit, bool (*keep)(const char *sha, void *user), void *user) {
    DIR *d = opendir(dir);
    if (!d) return;
    stored_t *list = NULL;
    size_t count = 0;
    uint64_t total = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        struct stat st;
        if (!sha_ok(e->d_name) || fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode)) {
            continue;
        }
        stored_t *grown = realloc(list, (count + 1) * sizeof(*grown));
        if (!grown) break;
        list = grown;
        memcpy(list[count].name, e->d_name, 65);
        list[count].size = (uint64_t)st.st_size;
        list[count++].used = st.st_mtim;
        total += (uint64_t)st.st_size;
    }
    if (count) qsort(list, count, sizeof(*list), oldest_first);
    for (size_t i = 0; i < count && total > limit; ++i) {
        if (keep && keep(list[i].name, user)) continue;
        if (unlinkat(dirfd(d), list[i].name, 0) == 0) total -= list[i].size;
    }
    free(list);
    closedir(d);
}

void gd_media_sweep(const char *dir) {
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t len = strlen(e->d_name);
        if (len > 5 && strcmp(e->d_name + len - 5, ".part") == 0) (void)unlinkat(dirfd(d), e->d_name, 0);
    }
    if (d) closedir(d);
}
/* ---- offers.json and saved.json ---- */

static tr_jv_t *map_read(const gd_chat_t *c, const char *name) {
    char path[PATH_MAX];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", c->dir, name);
    int fd = open_regular(path, O_NOFOLLOW, &st);
    if (fd < 0) return NULL;
    char *text = st.st_size > 0 && st.st_size <= (off_t)MAP_FILE_MAX ? malloc((size_t)st.st_size) : NULL;
    ssize_t n = text ? read(fd, text, (size_t)st.st_size) : -1;
    close(fd);
    tr_jv_t *v = n > 0 ? tr_json_parse(text, (size_t)n) : NULL;
    free(text);
    return v;
}

static bool map_write(const gd_chat_t *c, const char *name, tr_jb_t *jb) {
    char path[PATH_MAX];
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    snprintf(path, sizeof(path), "%s/%s", c->dir, name);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json); /* NULL without memory */
    return ok;
}

static void offer_json(tr_jb_t *jb, const char *id, const char *path, int64_t size, int64_t sec, int64_t ns,
                       bool paused) {
    tr_jb_kv_obj_begin(jb, id);
    tr_jb_kv_str(jb, "path", path);
    tr_jb_kv_int(jb, "size", size);
    tr_jb_kv_int(jb, "mtime", sec);
    tr_jb_kv_int(jb, "ns", ns);
    if (paused) tr_jb_kv_bool(jb, "paused", true);
    tr_jb_obj_end(jb);
}

/* Writes the list again: `id` paused or not, or with `st` as a new one at the end. */
static bool offers_write(const gd_chat_t *c, const char *id, const char *path, const struct stat *st, bool pause) {
    tr_jv_t *old = map_read(c, "offers.json");
    const tr_jv_t *files = tr_jv_get(old, "files");
    size_t count = tr_jv_is_obj(files) ? files->u.obj.count : 0;
    bool found = st != NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_obj_begin(&jb, "files");
    for (size_t i = count > MAP_KEEP ? count - MAP_KEEP : 0; i < count; ++i) {
        const tr_jv_t *f = files->u.obj.pairs[i].val;
        const bool this = !st && strcmp(files->u.obj.pairs[i].key, id) == 0;
        found = found || this;
        offer_json(&jb, files->u.obj.pairs[i].key, tr_jv_str(tr_jv_get(f, "path"), ""),
                   tr_jv_i64(tr_jv_get(f, "size"), 0), tr_jv_i64(tr_jv_get(f, "mtime"), 0),
                   tr_jv_i64(tr_jv_get(f, "ns"), 0), this ? pause : tr_jv_bool(tr_jv_get(f, "paused"), false));
    }
    if (st) offer_json(&jb, id, path, st->st_size, st->st_mtim.tv_sec, st->st_mtim.tv_nsec, false);
    tr_jb_obj_end(&jb);
    tr_jb_obj_end(&jb);
    tr_json_free(old);
    if (found) return map_write(c, "offers.json", &jb);
    tr_jb_free(&jb);
    return false;
}

bool gd_chat_offer_put(const gd_chat_t *c, const char *id, const char *path, const struct stat *st) {
    return offers_write(c, id, path, st, false);
}

bool gd_chat_offer_pause(const gd_chat_t *c, const char *id, bool pause) { return offers_write(c, id, NULL, NULL, pause); }

bool gd_chat_offer_paused(const gd_chat_t *c, const char *id) {
    tr_jv_t *all = map_read(c, "offers.json");
    const bool paused = tr_jv_bool(tr_jv_get(tr_jv_get(tr_jv_get(all, "files"), id), "paused"), false);
    tr_json_free(all);
    return paused;
}

int gd_chat_offer_open(const gd_chat_t *c, const char *id, uint64_t size) {
    tr_jv_t *all = map_read(c, "offers.json");
    const tr_jv_t *f = tr_jv_get(tr_jv_get(all, "files"), id);
    struct stat st;
    int fd = f ? open_regular(tr_jv_str(tr_jv_get(f, "path"), ""), 0, &st) : -1;
    if (fd >= 0 && ((uint64_t)st.st_size != size || tr_jv_i64(tr_jv_get(f, "size"), -1) != st.st_size ||
                    tr_jv_i64(tr_jv_get(f, "mtime"), -1) != st.st_mtim.tv_sec ||
                    tr_jv_i64(tr_jv_get(f, "ns"), -1) != st.st_mtim.tv_nsec)) {
        close(fd);
        fd = -1;
    }
    tr_json_free(all);
    return fd;
}

tr_jv_t *gd_chat_saved_read(const gd_chat_t *c) { return map_read(c, "saved.json"); }

void gd_chat_saved_put(const gd_chat_t *c, const char *id, const char *path) {
    tr_jv_t *old = map_read(c, "saved.json");
    size_t count = tr_jv_is_obj(old) ? old->u.obj.count : 0;
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    for (size_t i = count > MAP_KEEP ? count - MAP_KEEP : 0; i < count; ++i) {
        if (strcmp(old->u.obj.pairs[i].key, id) == 0) continue;
        tr_jb_kv_str(&jb, old->u.obj.pairs[i].key, tr_jv_str(old->u.obj.pairs[i].val, ""));
    }
    tr_jb_kv_str(&jb, id, path);
    tr_jb_obj_end(&jb);
    tr_json_free(old);
    (void)map_write(c, "saved.json", &jb);
}

/* A name as sent, made ready for tr_transfer, which decodes percent signs. */
int gd_chat_download_begin(gd_chat_t *c, const char *sent, tr_upload_handle_t *h) {
    char name[256 * 3], err[128];
    size_t o = 0;
    for (size_t i = 0; sent[i] && i < 255; ++i) {
        name[o++] = sent[i];
        if (sent[i] == '%') memcpy(name + o, "25", 2), o += 2;
    }
    name[o] = '\0';
    int status = 0;
    return tr_transfer_begin_upload(c->files.transfer, name, "downloads", NULL, NULL, NULL, false, h, &status, err,
                                    sizeof(err));
}
