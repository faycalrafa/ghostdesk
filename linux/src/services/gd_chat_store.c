#include "gd_chat_store.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (64u << 20)

static const char *const STATES[] = {"waiting", "delivered", "new", "read"};

bool gd_chat_id_ok(const char *id) {
    return id && strlen(id) == GD_CHAT_ID_LEN && strspn(id, "0123456789abcdef") == GD_CHAT_ID_LEN;
}

/* One code point at `s`; its length in bytes, or 0 when it is not UTF-8. */
static size_t point(const unsigned char *s, size_t left, uint32_t *cp) {
    size_t len = s[0] < 0x80 ? 1 : (s[0] & 0xE0) == 0xC0 ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : (s[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (len == 0 || len > left) return 0;
    static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
    uint32_t c = len == 1 ? s[0] : s[0] & (0x7Fu >> len);
    for (size_t i = 1; i < len; ++i) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        c = c << 6 | (s[i] & 0x3F);
    }
    if (c < least[len] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return 0;
    *cp = c;
    return len;
}

size_t gd_chat_text_clean(const char *in, size_t len, char *out) {
    size_t o = 0, points = 0;
    for (size_t i = 0, step; i < len; i += step, ++points) {
        uint32_t c = 0;
        step = point((const unsigned char *)in + i, len - i, &c);
        if (!step || points >= GD_CHAT_TEXT_MAX) return 0;
        if ((c < 0x20 && c != '\n' && c != '\t') || (c >= 0x7F && c <= 0x9F)) {
            out[o++] = ' ';
        } else {
            memcpy(out + o, in + i, step);
            o += step;
        }
    }
    out[o] = '\0';
    return points;
}

size_t gd_chat_text_cut(const char *text, size_t points) {
    size_t i = 0;
    for (; text[i]; ++i) {
        if (((unsigned char)text[i] & 0xC0) != 0x80 && points-- == 0) break;
    }
    return i;
}

void gd_chat_msg_json(tr_jb_t *jb, const gd_chat_msg_t *m, size_t max_points) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", m->id);
    tr_jb_kv_bool(jb, "out", m->out);
    tr_jb_key(jb, "text");
    tr_jb_strn(jb, m->text, gd_chat_text_cut(m->text, max_points));
    tr_jb_kv_int(jb, "at", m->at);
    tr_jb_kv_str(jb, "state", STATES[m->state]);
    tr_jb_obj_end(jb);
}

static bool path_of(const char *dir, const char *device, char *out, size_t cap) {
    if (!gd_chat_id_ok(device)) return false;
    int n = snprintf(out, cap, "%s/%s.jsonl", dir, device);
    return n > 0 && (size_t)n < cap;
}

static void drop_oldest(gd_chat_log_t *log, size_t n) {
    if (!n) return; /* an empty log has no array to move */
    for (size_t i = 0; i < n; ++i) free(log->msg[i].text);
    memmove(log->msg, log->msg + n, (log->count - n) * sizeof(*log->msg));
    log->count -= n;
}

static bool push(gd_chat_log_t *log, const char *id, bool out, gd_chat_state_t state, int64_t at, const char *text) {
    if (log->count == log->cap) {
        size_t cap = log->cap ? log->cap * 2 : 16;
        gd_chat_msg_t *grown = realloc(log->msg, cap * sizeof(*grown));
        if (!grown) return false;
        log->msg = grown;
        log->cap = cap;
    }
    gd_chat_msg_t m = {.out = out, .state = state, .at = at, .text = strdup(text)};
    if (!m.text) return false;
    snprintf(m.id, sizeof(m.id), "%s", id);
    log->msg[log->count++] = m;
    return true;
}

static void parse_line(gd_chat_log_t *log, const char *line, size_t len) {
    tr_jv_t *v = tr_json_parse(line, len);
    const char *id = tr_jv_str(tr_jv_get(v, "id"), ""), *state = tr_jv_str(tr_jv_get(v, "state"), "");
    const tr_jv_t *out = tr_jv_get(v, "out"), *text = tr_jv_get(v, "text"), *at = tr_jv_get(v, "at");
    size_t s = 0;
    while (s < 4 && strcmp(STATES[s], state) != 0) ++s;
    char *clean = tr_jv_is_str(text) ? malloc(text->u.str.len + 1) : NULL;
    if (clean && gd_chat_id_ok(id) && s < 4 && tr_jv_is_bool(out) && tr_jv_is_int(at) &&
        tr_jv_bool(out, false) == (s <= GD_CHAT_DELIVERED) &&
        gd_chat_text_clean(text->u.str.s, text->u.str.len, clean)) {
        (void)push(log, id, tr_jv_bool(out, false), (gd_chat_state_t)s, tr_jv_i64(at, 0), clean);
    }
    free(clean);
    tr_json_free(v);
}

bool gd_chat_log_load(const char *dir, const char *device, gd_chat_log_t *log) {
    char path[PATH_MAX];
    memset(log, 0, sizeof(*log));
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
    while ((len = getline(&line, &cap, f)) > 0) {
        log->lines++;
        log->ragged = line[len - 1] != '\n';
        parse_line(log, line, (size_t)len - !log->ragged);
        if (log->count > GD_CHAT_KEEP) drop_oldest(log, 1);
    }
    free(line);
    fclose(f);
    if (log->lines > GD_CHAT_LINES_MAX) (void)gd_chat_log_save(dir, log);
    return true;
}

static char *line_of(const gd_chat_msg_t *m, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    gd_chat_msg_json(&jb, m, GD_CHAT_TEXT_MAX);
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

bool gd_chat_log_add(const char *dir, gd_chat_log_t *log, const char *id, bool out, gd_chat_state_t state,
                     int64_t at, const char *text) {
    char path[PATH_MAX];
    if (!path_of(dir, log->device, path, sizeof(path)) || !push(log, id, out, state, at, text)) return false;
    size_t len = 0;
    char *line = line_of(&log->msg[log->count - 1], &len);
    bool ok = line && append(path, line, len, log->ragged);
    free(line);
    if (!ok) {
        free(log->msg[--log->count].text);
        log->ragged = true; /* part of the line may be there */
        return false;
    }
    log->ragged = false;
    if (++log->lines > GD_CHAT_LINES_MAX) {
        if (log->count > GD_CHAT_KEEP) drop_oldest(log, log->count - GD_CHAT_KEEP);
        (void)gd_chat_log_save(dir, log);
    }
    return true;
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
