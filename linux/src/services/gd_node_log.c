#include "gd_node_internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* node.log: one JSON object for each event, never a name, a text or an address. At 512 KiB it
 * becomes node.log.1. */

#define LOG_MAX (512 * 1024)

static void remember(gd_node_log_t *l, const char *line) {
    if (l->count == NODE_LOG_LINES) {
        free(l->lines[0]);
        memmove(l->lines, l->lines + 1, --l->count * sizeof(l->lines[0]));
    }
    char *copy = strdup(line);
    if (copy) l->lines[l->count++] = copy;
}

/* The lines of one file that are objects older than `before`, the newest 100 kept in `out`. */
static void read_file(const char *dir, const char *name, int64_t before, gd_node_log_t *out) {
    char path[1024], line[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = '\0';
        tr_jv_t *v = tr_json_parse(line, strlen(line));
        if (tr_jv_is_obj(v) && tr_jv_i64(tr_jv_get(v, "at"), 0) < before) remember(out, line);
        tr_json_free(v);
    }
    if (f) fclose(f);
}

void gd_node_log_open(gd_node_log_t *l, const char *dir) {
    snprintf(l->dir, sizeof(l->dir), "%s", dir);
    read_file(dir, "node.log.1", INT64_MAX, l);
    read_file(dir, "node.log", INT64_MAX, l);
}

void gd_node_log_close(gd_node_log_t *l) {
    for (size_t i = 0; i < l->count; ++i) free(l->lines[i]);
    l->count = 0;
}

/* Every line, `"log":[…]`: the newest 100, or those before `before`. */
void gd_node_log_json(const gd_node_log_t *l, int64_t before, tr_jb_t *jb) {
    gd_node_log_t older = {0};
    const gd_node_log_t *of = l;
    if (before > 0) {
        read_file(l->dir, "node.log.1", before, &older);
        read_file(l->dir, "node.log", before, &older);
        of = &older;
    }
    tr_jb_kv_arr_begin(jb, "log");
    for (size_t i = 0; i < of->count; ++i) {
        tr_jv_t *v = tr_json_parse(of->lines[i], strlen(of->lines[i]));
        if (!v) continue;
        static const char *const texts[] = {"ev", "job", "device", "why"};
        tr_jb_obj_begin(jb);
        tr_jb_kv_int(jb, "at", tr_jv_i64(tr_jv_get(v, "at"), 0));
        for (size_t k = 0; k < sizeof(texts) / sizeof(texts[0]); ++k) {
            const char *s = tr_jv_str(tr_jv_get(v, texts[k]), "");
            if (s[0]) tr_jb_kv_str(jb, texts[k], s);
        }
        if (tr_jv_get(v, "size")) tr_jb_kv_int(jb, "size", tr_jv_i64(tr_jv_get(v, "size"), 0));
        tr_jb_obj_end(jb);
        tr_json_free(v);
    }
    tr_jb_arr_end(jb);
    gd_node_log_close(&older);
}

void gd_node_log(gd_node_log_t *l, const char *ev, const char *job, const char *device, const char *why,
                 int64_t size) {
    tr_jb_t jb;
    tr_jb_init(&jb, 160);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "at", gd_node_wall_ms());
    tr_jb_kv_str(&jb, "ev", ev);
    if (job) {
        char first[9];
        snprintf(first, sizeof(first), "%.8s", job);
        tr_jb_kv_str(&jb, "job", first);
    }
    char code[TR_NEARBY_CODE_LEN + 1];
    if (device && tr_nearby_code(device, code)) tr_jb_kv_str(&jb, "device", code);
    if (why) tr_jb_kv_str(&jb, "why", why);
    if (size >= 0) tr_jb_kv_int(&jb, "size", size);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (!json) return;
    remember(l, json);
    char path[1024], old[1024];
    snprintf(path, sizeof(path), "%s/node.log", l->dir);
    snprintf(old, sizeof(old), "%s/node.log.1", l->dir);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size + (off_t)len >= LOG_MAX) (void)rename(path, old);
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) {
        ssize_t n = write(fd, json, len);
        if (n == (ssize_t)len) n = write(fd, "\n", 1);
        (void)n;
        close(fd);
    }
    free(json);
}
