#include "gd_chat_store.h"

#include "tr_settings.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* 1200 lines of the longest text and thumbnail stay well under this. */
#define FILE_MAX (64u << 20)

#ifdef GD_CHAT_TEST_HOOKS
void (*gd_chat_test_step)(void);
void gd_chat_store_step(void) {
    if (gd_chat_test_step) gd_chat_test_step();
}
#else
void gd_chat_store_step(void) {}
#endif

static bool path_of(const char *dir, const char *device, char *out, size_t cap) {
    if (!gd_chat_id_ok(device)) return false;
    int n = snprintf(out, cap, "%s/%s.jsonl", dir, device);
    return n > 0 && (size_t)n < cap;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- the list ---- */

static void remove_at(gd_chat_log_t *log, size_t i) {
    gd_chat_msg_free(&log->msg[i]);
    memmove(log->msg + i, log->msg + i + 1, (--log->count - i) * sizeof(*log->msg));
}

static void drop_oldest(gd_chat_log_t *log, size_t n) {
    if (!n) return; /* an empty log has no array to move */
    for (size_t i = 0; i < n; ++i) gd_chat_msg_free(&log->msg[i]);
    memmove(log->msg, log->msg + n, (log->count - n) * sizeof(*log->msg));
    log->count -= n;
}

/* Where a message with this (sort, id) goes. */
static size_t place(const gd_chat_log_t *log, int64_t sort, const char *id) {
    size_t lo = 0, hi = log->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const gd_chat_msg_t *m = &log->msg[mid];
        if (m->sort < sort || (m->sort == sort && strcmp(m->id, id) <= 0)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* Takes over what `m` owns; false with `m` still the caller's. */
static bool insert(gd_chat_log_t *log, const gd_chat_msg_t *m, size_t *index) {
    if (log->count == log->cap) {
        size_t cap = log->cap ? log->cap * 2 : 16;
        gd_chat_msg_t *grown = realloc(log->msg, cap * sizeof(*grown));
        if (!grown) return false;
        log->msg = grown;
        log->cap = cap;
    }
    size_t at = place(log, m->sort, m->id);
    memmove(log->msg + at + 1, log->msg + at, (log->count - at) * sizeof(*log->msg));
    log->msg[at] = *m;
    log->count++;
    if (index) *index = at;
    return true;
}

static size_t find(const gd_chat_log_t *log, const char *id) {
    size_t i = 0;
    while (i < log->count && strcmp(log->msg[i].id, id) != 0) ++i;
    return i;
}

/* ---- the file ---- */

/* The lines of the file into an empty log. More than the trim allows are dropped on the way. */
static bool read_file(const char *dir, const char *device, gd_chat_log_t *log) {
    char path[PATH_MAX];
    if (!path_of(dir, device, path, sizeof(path))) return false;
    memcpy(log->device, device, sizeof(log->device));
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT;
    struct stat st;
    FILE *f = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= (off_t)FILE_MAX ? fdopen(fd, "r") : NULL;
    if (!f) {
        close(fd);
        return false;
    }
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    bool ok = true;
    errno = 0;
    while (ok && (len = getline(&line, &cap, f)) > 0) {
        log->lines++;
        log->ragged = line[len - 1] != '\n';
        tr_jv_t *v = tr_json_parse(line, (size_t)len - !log->ragged);
        gd_chat_msg_t m;
        if (gd_chat_msg_parse(v, &m)) {
            if (log->clock && m.c > *log->clock) *log->clock = m.c;
            ok = insert(log, &m, NULL);
            if (!ok) gd_chat_msg_free(&m);
            if (log->count > GD_CHAT_LINES_MAX) drop_oldest(log, 1);
        }
        tr_json_free(v);
    }
    /* A file that was not read to its end must never be written from what was read. */
    ok = ok && !ferror(f) && feof(f);
    free(line);
    fclose(f);
    if (!ok) gd_chat_log_free(log);
    return ok;
}

bool gd_chat_log_load(const char *dir, const char *device, uint64_t *clock, gd_chat_log_t *log) {
    memset(log, 0, sizeof(*log));
    log->clock = clock;
    if (!read_file(dir, device, log)) return false;
    for (size_t i = 0; i < log->count; ++i) {
        if (log->msg[i].c) continue;
        log->msg[i].c = ++*clock;
        log->unnumbered = true;
    }
    if (log->lines > GD_CHAT_LINES_MAX) {
        if (log->count > GD_CHAT_KEEP) drop_oldest(log, log->count - GD_CHAT_KEEP);
        (void)gd_chat_log_save(dir, log);
    }
    return true;
}

bool gd_chat_log_peek(const char *dir, const char *device, uint64_t *clock) {
    gd_chat_log_t log = {.clock = clock};
    bool ok = read_file(dir, device, &log);
    gd_chat_log_free(&log);
    return ok;
}

static char *line_of(const gd_chat_msg_t *m, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    gd_chat_msg_line(&jb, m);
    char *json = tr_jb_take(&jb, len);
    char *line = json ? realloc(json, *len + 2) : NULL;
    if (!line) {
        free(json);
        return NULL;
    }
    line[(*len)++] = '\n';
    line[*len] = '\0';
    return line;
}

bool gd_chat_log_save(const char *dir, gd_chat_log_t *log) {
    char path[PATH_MAX];
    if (!path_of(dir, log->device, path, sizeof(path))) return false;
    char *all = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&all, &size);
    if (!f) return false;
    bool ok = true;
    for (size_t i = 0; ok && i < log->count; ++i) {
        size_t len = 0;
        char *line = line_of(&log->msg[i], &len);
        ok = line && fwrite(line, 1, len, f) == len;
        free(line);
    }
    ok = fclose(f) == 0 && ok && tr_settings_write_atomic_0600(path, all, size);
    free(all);
    if (ok) {
        log->lines = log->count;
        log->ragged = false;
        log->unnumbered = false;
    }
    return ok;
}

static bool append(const char *path, const char *data, size_t len, bool ragged) {
    int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    bool ok = fchmod(fd, 0600) == 0 && (!ragged || write(fd, "\n", 1) == 1);
    while (ok && len) {
        ssize_t n = write(fd, data, len);
        if (n < 0 && errno == EINTR) continue;
        ok = n > 0;
        if (ok) data += n, len -= (size_t)n;
    }
    return close(fd) == 0 && ok;
}

/* The whole file, trimmed when due. */
static bool rewrite(const char *dir, gd_chat_log_t *log) {
    if (log->count > GD_CHAT_LINES_MAX) drop_oldest(log, log->count - GD_CHAT_KEEP);
    return gd_chat_log_save(dir, log);
}

bool gd_chat_log_add(const char *dir, gd_chat_log_t *log, const gd_chat_msg_t *m) {
    char path[PATH_MAX];
    gd_chat_msg_t own;
    if (!path_of(dir, log->device, path, sizeof(path)) || !gd_chat_msg_copy(&own, m)) return false;
    if (!own.sort) {
        int64_t now = now_ms();
        own.sort = own.out || own.at < now ? own.at : now; /* no message of another is in the future */
    }
    own.c = ++*log->clock;
    size_t at = 0;
    if (!insert(log, &own, &at)) {
        gd_chat_msg_free(&own);
        return false;
    }
    bool ok;
    if (at + 1 == log->count) {
        size_t len = 0;
        char *line = line_of(&log->msg[at], &len);
        ok = line && append(path, line, len, log->ragged);
        free(line);
        if (!ok) log->ragged = true; /* part of the line may be there */
        else {
            log->ragged = false;
            log->lines++;
        }
    } else {
        ok = gd_chat_log_save(dir, log);
    }
    if (!ok) {
        remove_at(log, at);
        return false;
    }
    if (log->lines > GD_CHAT_LINES_MAX) {
        if (log->count > GD_CHAT_KEEP) drop_oldest(log, log->count - GD_CHAT_KEEP);
        (void)gd_chat_log_save(dir, log);
    }
    return true;
}

/* What `m` knows beyond the message `have` of the same id: its state, told, gone and an earlier
 * place. */
static bool news(const gd_chat_msg_t *have, const gd_chat_msg_t *m) {
    return m->out == have->out &&
           (m->state > have->state || (m->told && !have->told) || (m->gone && !have->gone) || m->sort < have->sort);
}

/* In the list only. False for no memory, with the list as it was. */
static bool merge_one(gd_chat_log_t *log, const gd_chat_msg_t *m, bool *changed) {
    *changed = false;
    size_t i = find(log, m->id);
    gd_chat_msg_t next;
    if (i == log->count) {
        if (!gd_chat_msg_copy(&next, m)) return false;
        if (!next.sort) next.sort = next.at;
    } else {
        if (!news(&log->msg[i], m)) return true;
        const gd_chat_msg_t *have = &log->msg[i];
        if (!gd_chat_msg_copy(&next, have)) return false;
        if (m->state > next.state) next.state = m->state;
        if (m->sort < next.sort) next.sort = m->sort;
        next.told = next.told || m->told;
        next.gone = next.gone || m->gone;
        remove_at(log, i);
    }
    if (next.gone) {
        next.text[0] = '\0';
        if (next.file) {
            free(next.file->name);
            free(next.file->thumb);
            free(next.file);
            next.file = NULL;
        }
    }
    next.c = ++*log->clock;
    if (!insert(log, &next, NULL)) { /* only when the list was full, so never after a removal */
        gd_chat_msg_free(&next);
        return false;
    }
    *changed = true;
    return true;
}

bool gd_chat_log_merge(const char *dir, gd_chat_log_t *log, const gd_chat_msg_t *m, bool *changed) {
    *changed = false;
    if (!gd_chat_id_ok(m->id)) return false;
    size_t i = find(log, m->id);
    if (i == log->count && log->count >= GD_CHAT_KEEP &&
        place(log, m->sort ? m->sort : m->at, m->id) == 0) {
        return true; /* older than all of a full contact */
    }
    gd_chat_msg_t before = {0};
    if (i < log->count) {
        if (!news(&log->msg[i], m)) return true;
        if (!gd_chat_msg_copy(&before, &log->msg[i])) return false;
    }
    bool did = false, ok = merge_one(log, m, &did);
    if (ok && did && !rewrite(dir, log)) {
        ok = false;
        size_t now = find(log, m->id);
        if (now < log->count) remove_at(log, now);
        if (before.text && insert(log, &before, NULL)) memset(&before, 0, sizeof(before));
    }
    gd_chat_msg_free(&before);
    *changed = ok && did;
    return ok;
}

bool gd_chat_log_take(const char *dir, gd_chat_log_t *into, const gd_chat_log_t *from, int64_t cleared) {
    bool any = false;
    for (size_t i = 0; i < from->count; ++i) {
        bool did = false;
        if (from->msg[i].sort <= cleared) continue;
        if (!merge_one(into, &from->msg[i], &did)) return false;
        any = any || did;
    }
    return !any || rewrite(dir, into);
}

bool gd_chat_log_set(const char *dir, gd_chat_log_t *log, size_t index) {
    if (index >= log->count) return false;
    log->msg[index].c = ++*log->clock;
    return gd_chat_log_save(dir, log);
}

bool gd_chat_log_cut(const char *dir, gd_chat_log_t *log, int64_t until) {
    size_t n = 0;
    while (n < log->count && log->msg[n].sort <= until) ++n;
    if (!n) return true;
    drop_oldest(log, n);
    return gd_chat_log_save(dir, log);
}

bool gd_chat_log_delete(const char *dir, gd_chat_log_t *log) {
    char path[PATH_MAX];
    if (!path_of(dir, log->device, path, sizeof(path)) || (unlink(path) != 0 && errno != ENOENT)) return false;
    drop_oldest(log, log->count);
    log->lines = 0;
    log->ragged = false;
    return true;
}

void gd_chat_log_free(gd_chat_log_t *log) {
    drop_oldest(log, log->count);
    free(log->msg);
    memset(log, 0, sizeof(*log));
}

/* ---- every history of a folder ---- */

static int by_id(const void *a, const void *b) { return strcmp(a, b); }

bool gd_chat_log_list(const char *dir, gd_chat_names_t *out) {
    memset(out, 0, sizeof(*out));
    DIR *d = opendir(dir);
    if (!d) return errno == ENOENT;
    bool ok = true;
    struct dirent *e;
    errno = 0;
    while (ok && (e = readdir(d))) {
        char id[GD_CHAT_ID_LEN + 1], path[PATH_MAX];
        struct stat st;
        if (strlen(e->d_name) != GD_CHAT_ID_LEN + 6 || strcmp(e->d_name + GD_CHAT_ID_LEN, ".jsonl") != 0) continue;
        snprintf(id, sizeof(id), "%.32s", e->d_name);
        if (!path_of(dir, id, path, sizeof(path)) || lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        void *grown = realloc(out->id, (out->count + 1) * sizeof(*out->id));
        ok = grown != NULL;
        if (ok) {
            out->id = grown;
            memcpy(out->id[out->count++], id, sizeof(id));
        }
        errno = 0;
    }
    ok = ok && errno == 0;
    closedir(d);
    if (out->count) qsort(out->id, out->count, sizeof(*out->id), by_id);
    return ok;
}

/* Files are taken in the same order every time, so a second try after an interruption numbers
 * above the first. */
bool gd_chat_log_number(const char *dir, uint64_t *clock) {
    gd_chat_names_t names;
    bool ok = gd_chat_log_list(dir, &names);
    for (size_t i = 0; ok && i < names.count; ++i) {
        gd_chat_log_t log;
        ok = gd_chat_log_load(dir, names.id[i], clock, &log);
        if (ok && log.unnumbered) {
            ok = gd_chat_log_save(dir, &log);
            if (ok) gd_chat_store_step();
        }
        if (ok) gd_chat_log_free(&log);
    }
    free(names.id);
    return ok;
}

static bool sync_dir(const char *dir) {
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    bool ok = fd >= 0 && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    return ok;
}

bool gd_chat_log_move(const char *dir, const char *to, const char *device, uint64_t *clock) {
    char from[PATH_MAX], there[PATH_MAX];
    struct stat st;
    if (!path_of(dir, device, from, sizeof(from)) || lstat(from, &st) != 0 || !S_ISREG(st.st_mode)) return true;
    if (!path_of(to, device, there, sizeof(there)) || (mkdir(to, 0700) != 0 && errno != EEXIST)) return false;
    if (lstat(there, &st) != 0) {
        if (errno != ENOENT || rename(from, there) != 0) return false;
        gd_chat_store_step();
        return sync_dir(to) && sync_dir(dir);
    }
    /* Version 1 ran again after an interrupted move. */
    gd_chat_log_t old, now;
    if (!gd_chat_log_load(to, device, clock, &old)) return false;
    bool ok = gd_chat_log_load(dir, device, clock, &now);
    if (ok) {
        ok = gd_chat_log_take(to, &old, &now, INT64_MIN);
        if (ok) {
            gd_chat_store_step();
            ok = gd_chat_log_delete(dir, &now);
            gd_chat_store_step();
        }
        gd_chat_log_free(&now);
    }
    gd_chat_log_free(&old);
    return ok;
}
