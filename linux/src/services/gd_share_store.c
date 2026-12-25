#include "gd_share_store.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (512u << 10) /* more than 32 shares with every device need */

static const char *const LEVELS[] = {"read", "add", "full"};

const char *gd_share_level_name(gd_share_level_t level) { return LEVELS[(unsigned)level % 3]; }

bool gd_share_level_parse(const char *word, gd_share_level_t *out) {
    for (int i = 0; word && i < 3; ++i) {
        if (strcmp(word, LEVELS[i]) == 0) {
            *out = (gd_share_level_t)i;
            return true;
        }
    }
    return false;
}

bool gd_share_allowed(gd_share_level_t level, const char *t, bool replace) {
    if (!strcmp(t, "list") || !strcmp(t, "get")) return true;
    if (!strcmp(t, "mkdir") || (!strcmp(t, "put") && !replace)) return level >= GD_SHARE_ADD;
    if (!strcmp(t, "put") || !strcmp(t, "rename") || !strcmp(t, "delete")) return level == GD_SHARE_FULL;
    return false;
}

/* ---- what must not be shared ---- */

/* `path` is `tree` or lies inside it. */
static bool within(const char *path, const char *tree) {
    size_t n = strlen(tree);
    while (n > 0 && tree[n - 1] == '/') --n;
    return strncmp(path, tree, n) == 0 && (path[n] == '/' || path[n] == '\0');
}

/* `path` with the links of what exists of it followed. */
static void real_of(const char *path, char out[PATH_MAX]) {
    char head[PATH_MAX], real[PATH_MAX];
    snprintf(head, sizeof(head), "%s", path);
    snprintf(out, PATH_MAX, "%s", path);
    for (;;) {
        if (realpath(head, real)) {
            snprintf(out, PATH_MAX, "%s%s", real, path + strlen(head));
            return;
        }
        char *slash = strrchr(head, '/');
        if (!slash || slash == head) return;
        *slash = '\0';
    }
}

bool gd_share_forbidden(const char *path) {
    const char *home = getenv("HOME");
    char config[PATH_MAX], real[PATH_MAX];
    if (!path || path[0] != '/' || !home || home[0] != '/' || !tr_settings_config_dir(config, sizeof(config))) {
        return true;
    }
    static const char *const system[] = {"/proc", "/sys", "/dev"};
    for (size_t i = 0; i < 3; ++i) {
        if (within(path, system[i])) return true;
    }
    real_of(home, real);
    if (within(home, path) || within(real, path)) return true; /* the home folder or above it, "/" too */
    char trees[4][PATH_MAX];
    snprintf(trees[0], PATH_MAX, "%s", config);
    snprintf(trees[1], PATH_MAX, "%s/.config/ghostdesk", home);
    snprintf(trees[2], PATH_MAX, "%s/.ssh", home);
    snprintf(trees[3], PATH_MAX, "%s/.gnupg", home);
    for (size_t i = 0; i < 4; ++i) {
        real_of(trees[i], real);
        if (within(path, trees[i]) || within(trees[i], path) || within(path, real) || within(real, path)) return true;
    }
    return false;
}

bool gd_share_resolve(const char *path, char out[PATH_MAX]) {
    struct stat st;
    return path && path[0] == '/' && realpath(path, out) && gd_share_text(out, strlen(out)) >= 0 &&
           stat(out, &st) == 0 && S_ISDIR(st.st_mode) && !gd_share_forbidden(out);
}

/* ---- shares.json ---- */

static bool hex(const tr_jv_t *v, size_t len) {
    const char *s = tr_jv_str(v, "");
    return tr_jv_is_str(v) && v->u.str.len == len && strspn(s, "0123456789abcdef") == len;
}

bool gd_share_device_ok(const tr_jv_t *v) { return hex(v, TR_NEARBY_ID_LEN); }

bool gd_share_label_ok(const tr_jv_t *v) {
    if (!tr_jv_is_str(v)) return false;
    int points = gd_share_text(v->u.str.s, v->u.str.len);
    return points >= 1 && points <= GD_SHARE_LABEL_MAX;
}

static bool parse_share(const tr_jv_t *v, gd_share_t *s) {
    const tr_jv_t *id = tr_jv_get(v, "id"), *name = tr_jv_get(v, "name"), *path = tr_jv_get(v, "path"),
                  *devices = tr_jv_get(v, "devices");
    const char *at = tr_jv_str(path, "");
    if (!hex(id, GD_SHARE_ID_LEN) || !gd_share_label_ok(name) || !tr_jv_is_str(path) || at[0] != '/' ||
        path->u.str.len >= sizeof(s->path) || gd_share_text(at, path->u.str.len) < 0 ||
        !gd_share_level_parse(tr_jv_str(tr_jv_get(v, "level"), ""), &s->level) || !tr_jv_is_arr(devices) ||
        tr_jv_len(devices) > GD_SHARE_DEVICES_MAX) {
        return false;
    }
    snprintf(s->id, sizeof(s->id), "%s", id->u.str.s);
    snprintf(s->name, sizeof(s->name), "%s", name->u.str.s);
    snprintf(s->path, sizeof(s->path), "%s", at);
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (!gd_share_device_ok(d)) return false;
        snprintf(s->device[s->devices++], sizeof(s->device[0]), "%s", d->u.str.s);
    }
    return true;
}

static bool parse(const tr_jv_t *root, gd_share_store_t *s) {
    const tr_jv_t *list = tr_jv_get(root, "shares");
    if (tr_jv_i64(tr_jv_get(root, "v"), 0) != 1 || !tr_jv_is_arr(list) || tr_jv_len(list) > GD_SHARES_MAX) {
        return false;
    }
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        gd_share_t *to = &s->list[s->count];
        if (!parse_share(tr_jv_at(list, i), to) || gd_share_store_find(s, to->id)) return false;
        s->count++;
    }
    return true;
}

void gd_share_store_load(gd_share_store_t *s, const char *file) {
    memset(s, 0, sizeof(*s));
    snprintf(s->file, sizeof(s->file), "%s", file);
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0 && errno == ENOENT) return;
    struct stat st;
    char *buf = malloc(FILE_MAX);
    bool read_ok = buf && fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                   ((st.st_mode & 077) == 0 || fchmod(fd, 0600) == 0);
    size_t len = 0;
    ssize_t n = 0;
    while (read_ok && len < FILE_MAX && (n = read(fd, buf + len, FILE_MAX - len)) != 0) {
        if (n > 0) len += (size_t)n;
        else if (errno != EINTR) read_ok = false;
    }
    if (fd >= 0) close(fd);
    tr_jv_t *root = read_ok && len < FILE_MAX ? tr_json_parse(buf, len) : NULL;
    free(buf);
    if (!root || !parse(root, s)) {
        char aside[PATH_MAX + 16];
        snprintf(aside, sizeof(aside), "%s.damaged", file);
        s->count = 0;
        memset(s->list, 0, sizeof(s->list));
        s->unread = rename(file, aside) != 0;
        fprintf(stderr, "Shared folders: %s could not be read, so nothing is shared\n", file);
    }
    tr_json_free(root);
}

static void add_head(tr_jb_t *jb, const gd_share_t *s) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", s->id);
    tr_jb_kv_str(jb, "name", s->name);
    tr_jb_kv_str(jb, "level", gd_share_level_name(s->level));
}

bool gd_share_store_save(const gd_share_store_t *s) {
    if (s->unread) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_arr_begin(&jb, "shares");
    for (size_t i = 0; i < s->count; ++i) {
        add_head(&jb, &s->list[i]);
        tr_jb_kv_str(&jb, "path", s->list[i].path);
        tr_jb_kv_arr_begin(&jb, "devices");
        for (size_t k = 0; k < s->list[i].devices; ++k) tr_jb_str(&jb, s->list[i].device[k]);
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && len < FILE_MAX && tr_settings_write_atomic_0600(s->file, json, len);
    free(json);
    return ok;
}

gd_share_t *gd_share_store_find(gd_share_store_t *s, const char *id) {
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->list[i].id, id) == 0) return &s->list[i];
    }
    return NULL;
}

bool gd_share_store_names(const gd_share_t *share, const char *device) {
    for (size_t i = 0; i < share->devices; ++i) {
        if (strcmp(share->device[i], device) == 0) return true;
    }
    return false;
}

void gd_share_store_offer(const gd_share_store_t *s, const char *device, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "shares");
    for (size_t i = 0; i < s->count; ++i) {
        if (!gd_share_store_names(&s->list[i], device)) continue;
        add_head(jb, &s->list[i]);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}
