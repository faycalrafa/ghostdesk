#include "gd_share_fs.h"
#include "gd_share_store.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <openssl/rand.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define NAMES_MAX 200000 /* in one folder, to be listed at all */
#define DEPTH_MAX 64
#define TRIES_MAX 99
#define STOP_EVERY 64 /* entries, while deleting */
#define CHECK_EVERY (UINT64_C(8) << 20) /* the free space, while writing */
#define BENEATH (RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS)

static bool g_no_openat2;
#ifdef GD_SHARE_TEST_HOOKS
void gd_share_test_no_openat2(bool on) { g_no_openat2 = on; }
static _Atomic(void (*)(const char *)) g_hook;
void gd_share_test_hook(void (*hook)(const char *rel)) { atomic_store(&g_hook, hook); }
static void hooked(const char *rel) {
    void (*hook)(const char *) = atomic_load(&g_hook);
    if (hook) hook(rel);
}
#else
static void hooked(const char *rel) { (void)rel; }
#endif

int gd_share_text(const char *s, size_t len) {
    static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
    int points = 0;
    for (size_t i = 0; i < len; ++points) {
        const unsigned char first = (unsigned char)s[i];
        size_t n = first < 0x80 ? 1 : (first & 0xE0) == 0xC0 ? 2 : (first & 0xF0) == 0xE0 ? 3
                   : (first & 0xF8) == 0xF0 ? 4 : 0;
        if (n == 0 || n > len - i) return -1;
        uint32_t c = n == 1 ? first : first & (0x7Fu >> n);
        for (size_t k = 1; k < n; ++k) {
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return -1;
            c = c << 6 | ((unsigned char)s[i + k] & 0x3F);
        }
        if (c < least[n] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF) || c < 0x20 || (c >= 0x7F && c <= 0x9F)) {
            return -1;
        }
        i += n;
    }
    return points;
}

bool gd_share_hidden(const char *name) {
    return strlen(name) == 32 && strncmp(name, ".ghostdesk-", 11) == 0 &&
           strspn(name + 11, "0123456789abcdef") == 16 && strcmp(name + 27, ".part") == 0;
}

bool gd_share_path_ok(const char *rel, size_t len) {
    if (!rel || len > GD_SHARE_PATH_MAX || strlen(rel) != len || gd_share_text(rel, len) < 0) return false;
    if (len == 0) return true;
    int parts = 0;
    for (const char *p = rel;; ++parts) {
        const char *end = strchr(p, '/');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        char part[GD_SHARE_NAME_BYTES];
        if (n == 0 || n >= sizeof(part) || parts >= GD_SHARE_PARTS_MAX) return false;
        memcpy(part, p, n);
        part[n] = '\0';
        if (!strcmp(part, ".") || !strcmp(part, "..") || gd_share_hidden(part)) return false;
        if (!end) return true;
        p = end + 1;
    }
}

/* ---- opening ---- */

/* `rel` under `dir`, without following any link. Returns a descriptor, or -1 with errno. */
static int open_at(int dir, const char *rel, int flags, uint64_t resolve) {
    flags |= O_CLOEXEC | O_NOFOLLOW;
    if (!g_no_openat2) {
        struct open_how how = {.flags = (uint64_t)flags, .resolve = resolve};
        long fd;
        int tries = 0;
        do {
            fd = syscall(SYS_openat2, dir, rel, &how, sizeof(how));
        } while (fd < 0 && errno == EAGAIN && ++tries < 64); /* something was renamed meanwhile */
        if (fd >= 0 || errno != ENOSYS) return (int)fd;
    }
    /* Part by part. The parts hold no "..", so that no link means no way out. */
    char copy[PATH_MAX];
    if ((size_t)snprintf(copy, sizeof(copy), "%s", rel) >= sizeof(copy)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    char *p = copy;
    int at = copy[0] == '/' ? open("/", O_PATH | O_DIRECTORY | O_CLOEXEC) : dup(dir);
    while (at >= 0 && *p == '/') ++p;
    for (;;) {
        if (at < 0) return -1;
        char *slash = strchr(p, '/');
        if (slash) *slash = '\0';
        struct stat from, to;
        int next = openat(at, *p ? p : ".", slash ? O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC : flags);
        if (next >= 0 && (resolve & RESOLVE_NO_XDEV) &&
            (fstat(at, &from) != 0 || fstat(next, &to) != 0 || from.st_dev != to.st_dev)) {
            close(next);
            next = -1;
            errno = EXDEV;
        }
        int why = errno;
        close(at);
        errno = why;
        if (!slash) return next;
        at = next;
        p = slash + 1;
    }
}

int gd_share_open_root(const char *path) {
    if (gd_share_forbidden(path)) return -1;
    return open_at(AT_FDCWD, path, O_PATH | O_DIRECTORY, RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS);
}

static const char *why_of(int err) {
    switch (err) {
    case ENOENT:
    case ENOTDIR:
    case ELOOP: /* a link is no part of the folder */
        return "missing";
    case EACCES:
    case EPERM:
    case EROFS:
    case EXDEV:
        return "permission";
    case EEXIST:
    case ENOTEMPTY:
        return "exists";
    case ENOSPC:
    case EDQUOT:
        return "space";
    case EINVAL:
    case ENAMETOOLONG:
    case EILSEQ:
        return "name";
    case EBUSY:
        return "busy";
    default:
        return "storage";
    }
}

/* The folder that holds `rel`, and its name there. */
static const char *parent(int root, const char *rel, int *dir, char name[GD_SHARE_NAME_BYTES]) {
    if (!rel[0]) return "permission"; /* the shared folder itself */
    if (!gd_share_path_ok(rel, strlen(rel))) return "name";
    char copy[GD_SHARE_PATH_MAX + 1];
    snprintf(copy, sizeof(copy), "%s", rel);
    char *slash = strrchr(copy, '/');
    snprintf(name, GD_SHARE_NAME_BYTES, "%s", slash ? slash + 1 : copy);
    if (slash) *slash = '\0';
    *dir = open_at(root, slash ? copy : ".", O_PATH | O_DIRECTORY, BENEATH);
    return *dir >= 0 ? NULL : why_of(errno);
}

/* ---- reading ---- */

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

const char *gd_share_list(int root, const char *rel, const char *after, gd_share_entry_t out[GD_SHARE_PAGE],
                          size_t *count, bool *more) {
    *count = 0;
    *more = false;
    if (!gd_share_path_ok(rel, strlen(rel))) return "name";
    int fd = open_at(root, rel[0] ? rel : ".", O_RDONLY | O_DIRECTORY, BENEATH);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    if (!d) {
        const char *why = why_of(errno);
        if (fd >= 0) close(fd);
        return why;
    }
    char **names = NULL;
    size_t n = 0, cap = 0;
    const char *why = NULL;
    struct dirent *e;
    hooked(rel);
    while (!why && (e = readdir(d))) {
        const char *name = e->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || gd_share_hidden(name) ||
            gd_share_text(name, strlen(name)) < 0 || strcmp(name, after) <= 0 ||
            (e->d_type != DT_REG && e->d_type != DT_DIR && e->d_type != DT_UNKNOWN)) {
            continue;
        }
        if (n == cap) {
            size_t wider = cap ? cap * 2 : 256;
            char **grown = wider <= NAMES_MAX * 2 ? realloc(names, wider * sizeof(*grown)) : NULL;
            if (!grown) why = "many";
            else names = grown, cap = wider;
        }
        if (!why && (n >= NAMES_MAX || !(names[n] = strdup(name)))) why = "many";
        else if (!why) ++n;
    }
    if (!why && n) qsort(names, n, sizeof(*names), by_name);
    for (size_t i = 0; !why && i < n; ++i) {
        struct stat st;
        if (fstatat(dirfd(d), names[i], &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) {
            continue;
        }
        if (*count == GD_SHARE_PAGE) {
            *more = true;
            break;
        }
        gd_share_entry_t *to = &out[(*count)++];
        snprintf(to->name, sizeof(to->name), "%s", names[i]);
        to->dir = S_ISDIR(st.st_mode);
        to->size = to->dir ? 0 : (uint64_t)st.st_size;
        to->mtime = st.st_mtim.tv_sec;
    }
    for (size_t i = 0; i < n; ++i) free(names[i]);
    free(names);
    closedir(d);
    return why;
}

const char *gd_share_get(int root, const char *rel, int *fd, uint64_t *size) {
    *fd = -1;
    if (!gd_share_path_ok(rel, strlen(rel))) return "name";
    if (!rel[0]) return "missing";
    /* Not blocking: a pipe must not hold this thread. */
    int f = open_at(root, rel, O_RDONLY | O_NONBLOCK | O_NOCTTY, BENEATH);
    struct stat st;
    if (f < 0) return errno == ENXIO ? "missing" : why_of(errno);
    if (fstat(f, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > GD_SHARE_SIZE_MAX) {
        close(f);
        return "missing";
    }
    *fd = f;
    *size = (uint64_t)st.st_size;
    return NULL;
}

/* ---- writing ---- */

static bool room_for(int fd, uint64_t more) {
    struct statvfs fs;
    uint64_t available;
    if (fstatvfs(fd, &fs) != 0) return false;
    if (__builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &available)) available = UINT64_MAX;
    return available > GD_SHARE_SPARE && available - GD_SHARE_SPARE > more;
}

void gd_share_put_abort(gd_share_put_t *put) {
    if (put->fd >= 0) close(put->fd);
    if (put->dir >= 0) {
        if (put->temp[0]) (void)unlinkat(put->dir, put->temp, 0);
        close(put->dir);
    }
    put->dir = put->fd = -1;
    put->temp[0] = '\0';
}

/* Whether something that is not an ordinary file has this name. */
static bool other_than_file(int dir, const char *name) {
    struct stat st;
    return fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) == 0 && !S_ISREG(st.st_mode);
}

const char *gd_share_put_begin(int root, const char *rel, uint64_t size, bool replace, gd_share_put_t *out) {
    *out = (gd_share_put_t){.dir = -1, .fd = -1, .replace = replace, .size = size};
    if (size > GD_SHARE_SIZE_MAX) return "space";
    const char *why = parent(root, rel, &out->dir, out->name);
    if (why) return why;
    unsigned char raw[8];
    if (replace && other_than_file(out->dir, out->name)) why = "exists";
    else if (!room_for(out->dir, size)) why = "space";
    else if (RAND_bytes(raw, sizeof(raw)) != 1) why = "storage";
    if (!why) {
        char hex[17];
        for (size_t i = 0; i < sizeof(raw); ++i) snprintf(hex + 2 * i, 3, "%02x", raw[i]);
        snprintf(out->temp, sizeof(out->temp), ".ghostdesk-%s.part", hex);
        out->fd = openat(out->dir, out->temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (out->fd < 0) {
            why = why_of(errno);
            out->temp[0] = '\0';
        }
    }
    if (why) gd_share_put_abort(out);
    return why;
}

const char *gd_share_put_write(gd_share_put_t *put, const void *data, size_t len) {
    if (put->fd < 0 || len > put->size - put->done) return "storage"; /* more than was said */
    for (const char *p = data; len > 0;) {
        ssize_t n = write(put->fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n < 0 ? why_of(errno) : "storage";
        p += n;
        len -= (size_t)n;
        put->done += (uint64_t)n;
    }
    if (put->done - put->checked >= CHECK_EVERY) {
        put->checked = put->done;
        if (!room_for(put->fd, 0)) return "space";
    }
    return NULL;
}

/* "name (i).ext"; `i` 1 is the name itself. False when it gets too long. */
static bool numbered(const char *name, int i, char out[GD_SHARE_NAME_BYTES]) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    int n = i == 1 ? snprintf(out, GD_SHARE_NAME_BYTES, "%s", name)
                   : snprintf(out, GD_SHARE_NAME_BYTES, "%.*s (%d)%s", (int)(dot - name), name, i, dot);
    return n > 0 && n < GD_SHARE_NAME_BYTES;
}

/* Gives `from` a name that nothing has: 0, or an errno. */
static int move_new(int from_dir, const char *from, int to_dir, const char *to) {
    if (renameat2(from_dir, from, to_dir, to, RENAME_NOREPLACE) == 0) return 0;
    if (errno != ENOSYS && errno != EOPNOTSUPP && errno != EINVAL) return errno;
    struct stat st; /* a file system without it */
    if (fstatat(from_dir, from, &st, AT_SYMLINK_NOFOLLOW) != 0) return errno;
    if (S_ISREG(st.st_mode)) {
        if (linkat(from_dir, from, to_dir, to, 0) != 0) return errno;
        return unlinkat(from_dir, from, 0) == 0 ? 0 : errno;
    }
    if (fstatat(to_dir, to, &st, AT_SYMLINK_NOFOLLOW) == 0) return EEXIST;
    return renameat(from_dir, from, to_dir, to) == 0 ? 0 : errno;
}

const char *gd_share_put_finish(gd_share_put_t *put, char name[GD_SHARE_NAME_BYTES]) {
    const char *why = put->fd >= 0 && put->done == put->size ? NULL : "storage";
    if (put->fd >= 0 && close(put->fd) != 0 && !why) why = why_of(errno);
    put->fd = -1;
    if (!why && put->replace) {
        snprintf(name, GD_SHARE_NAME_BYTES, "%s", put->name);
        if (other_than_file(put->dir, name)) why = "exists";
        else if (renameat(put->dir, put->temp, put->dir, name) != 0) why = why_of(errno);
    } else if (!why) {
        int err = EEXIST;
        for (int i = 1; i <= TRIES_MAX && err == EEXIST; ++i) {
            err = numbered(put->name, i, name) ? move_new(put->dir, put->temp, put->dir, name) : ENAMETOOLONG;
        }
        if (err) why = why_of(err);
    }
    if (!why) put->temp[0] = '\0';
    gd_share_put_abort(put);
    return why;
}

const char *gd_share_mkdir(int root, const char *rel, char name[GD_SHARE_NAME_BYTES]) {
    int dir;
    char asked[GD_SHARE_NAME_BYTES];
    const char *why = parent(root, rel, &dir, asked);
    if (why) return why;
    int err = EEXIST;
    for (int i = 1; i <= TRIES_MAX && err == EEXIST; ++i) {
        if (!numbered(asked, i, name)) err = ENAMETOOLONG;
        else err = mkdirat(dir, name, 0755) == 0 ? 0 : errno;
    }
    close(dir);
    return err ? why_of(err) : NULL;
}

const char *gd_share_rename(int root, const char *rel, const char *to) {
    int from_dir, to_dir;
    char from_name[GD_SHARE_NAME_BYTES], to_name[GD_SHARE_NAME_BYTES];
    const char *why = parent(root, rel, &from_dir, from_name);
    if (why) return why;
    why = parent(root, to, &to_dir, to_name);
    if (!why) {
        struct stat st;
        if (fstatat(from_dir, from_name, &st, AT_SYMLINK_NOFOLLOW) != 0) why = why_of(errno);
        else if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) why = "missing";
        else if (!strncmp(to, rel, strlen(rel)) && to[strlen(rel)] == '/') why = "name"; /* into itself */
        else {
            int err = move_new(from_dir, from_name, to_dir, to_name);
            if (err) why = why_of(err);
        }
        close(to_dir);
    }
    close(from_dir);
    return why;
}

typedef struct {
    size_t n; /* entries of this pass */
    bool wipe;
    bool (*stop)(void *);
    void *user;
} walk_t;

/* Every entry below `fd`, which it closes: counted up to GD_SHARE_DELETE_MAX, and removed when
 * `wipe`. Never into another file system, never through a link. */
static const char *walk(int fd, int depth, walk_t *w) {
    DIR *d = fdopendir(fd);
    if (!d) {
        close(fd);
        return "storage";
    }
    const char *why = NULL;
    struct dirent *e;
    while (!why && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        struct stat st;
        if (++w->n % STOP_EVERY == 0 && w->stop) {
            hooked(NULL);
            if (w->stop(w->user)) why = "permission";
        }
        if (why) break;
        if (w->n > GD_SHARE_DELETE_MAX) why = "many";
        else if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) why = why_of(errno);
        else if (S_ISDIR(st.st_mode)) {
            int sub = depth < DEPTH_MAX
                          ? open_at(dirfd(d), e->d_name, O_RDONLY | O_DIRECTORY, BENEATH | RESOLVE_NO_XDEV)
                          : -1;
            why = sub >= 0 ? walk(sub, depth + 1, w) : depth < DEPTH_MAX ? why_of(errno) : "many";
            if (!why && w->wipe && unlinkat(dirfd(d), e->d_name, AT_REMOVEDIR) != 0) why = why_of(errno);
        } else if (w->wipe && unlinkat(dirfd(d), e->d_name, 0) != 0) {
            why = why_of(errno);
        }
    }
    closedir(d);
    return why;
}

const char *gd_share_delete(int root, const char *rel, bool recursive, bool (*stop)(void *), void *user) {
    int dir;
    char name[GD_SHARE_NAME_BYTES];
    const char *why = parent(root, rel, &dir, name);
    if (why) return why;
    struct stat st;
    if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        why = why_of(errno);
    } else if (S_ISREG(st.st_mode)) {
        if (unlinkat(dir, name, 0) != 0) why = why_of(errno);
    } else if (!S_ISDIR(st.st_mode)) {
        why = "missing";
    } else {
        for (int wipe = 0; recursive && !why && wipe < 2; ++wipe) { /* all counted before one goes */
            walk_t w = {.wipe = wipe != 0, .stop = stop, .user = user};
            int fd = open_at(dir, name, O_RDONLY | O_DIRECTORY, BENEATH | RESOLVE_NO_XDEV);
            why = fd >= 0 ? walk(fd, 0, &w) : why_of(errno);
        }
        if (!why && unlinkat(dir, name, AT_REMOVEDIR) != 0) why = why_of(errno);
    }
    close(dir);
    return why;
}

static void clean(int fd, int depth, size_t *seen, bool (*stopping)(void *), void *user) {
    DIR *d = fdopendir(fd);
    if (!d) {
        close(fd);
        return;
    }
    struct dirent *e;
    while (*seen < NAMES_MAX && !(stopping && stopping(user)) && (e = readdir(d))) {
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
            fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        ++*seen;
        if (S_ISDIR(st.st_mode) && depth < GD_SHARE_PARTS_MAX) {
            int sub = open_at(dirfd(d), e->d_name, O_RDONLY | O_DIRECTORY, BENEATH | RESOLVE_NO_XDEV);
            if (sub >= 0) clean(sub, depth + 1, seen, stopping, user);
        } else if (S_ISREG(st.st_mode) && gd_share_hidden(e->d_name) && time(NULL) - st.st_mtim.tv_sec > 86400) {
            (void)unlinkat(dirfd(d), e->d_name, 0);
        }
    }
    closedir(d);
}

void gd_share_clean(int root, bool (*stopping)(void *), void *user) {
    size_t seen = 0;
    int fd = open_at(root, ".", O_RDONLY | O_DIRECTORY, BENEATH);
    if (fd >= 0) clean(fd, 0, &seen, stopping, user);
}
