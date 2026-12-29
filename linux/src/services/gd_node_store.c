#include "gd_node.h"

#include "tr_json.h"
#include "tr_settings.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The files of a node: jobs/<J> is one line of JSON head and the sealed bytes; done.json. */

#define JOBS_MAX 4096
#define DONE_MAX 10000
#define DONE_KEEP_S (14 * 24 * 3600)
#define HEAD_MAX 4096
#define MIB (1024u * 1024u)

struct gd_node_store {
    char dir[768];
    gd_node_job_t *jobs[JOBS_MAX]; /* oldest first */
    size_t count;
    gd_node_done_t *done;
    size_t done_count;
    uint64_t used, rev;
};

bool gd_node_job_valid(const char *job) {
    return job && strlen(job) == GD_NODE_JOB_LEN && strspn(job, "0123456789abcdef") == GD_NODE_JOB_LEN;
}

static void path_of(const gd_node_store_t *s, const char *job, const char *suffix, char out[1024]) {
    snprintf(out, 1024, "%s/jobs/%s%s", s->dir, job, suffix);
}

static bool device_id(const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1];
    return tr_nearby_code(id, code);
}

static void copy_id(char out[TR_NEARBY_ID_LEN + 1], const tr_jv_t *v) {
    const char *id = tr_jv_str(v, "");
    snprintf(out, TR_NEARBY_ID_LEN + 1, "%s", device_id(id) ? id : "");
}

/* A head line and its bytes, or NULL for a damaged file. */
static gd_node_job_t *load_job(const char *path, const char *name) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char line[HEAD_MAX];
    gd_node_job_t *j = calloc(1, sizeof(*j));
    tr_jv_t *head = j && fgets(line, sizeof(line), f) && strchr(line, '\n') ? tr_json_parse(line, strlen(line)) : NULL;
    long start = head ? ftell(f) : -1, end = start >= 0 && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    if (head) {
        const tr_jv_t *to = tr_jv_get(head, "to");
        snprintf(j->job, sizeof(j->job), "%s", name);
        for (size_t i = 0; i < tr_jv_len(to) && j->to_count < GD_NODE_TO_MAX; ++i) {
            copy_id(j->to[j->to_count], tr_jv_at(to, i));
            if (j->to[j->to_count][0]) j->to_count++;
        }
        j->till = tr_jv_i64(tr_jv_get(head, "till"), 0);
        j->at = tr_jv_i64(tr_jv_get(head, "at"), 0);
        if (j->at / 1000 <= INT64_MAX - GD_NODE_KEEP_S && j->till > j->at / 1000 + GD_NODE_KEEP_S) {
            j->till = j->at / 1000 + GD_NODE_KEEP_S;
        }
        j->size = (size_t)tr_jv_i64(tr_jv_get(head, "size"), 0);
        j->rel = (int)tr_jv_i64(tr_jv_get(head, "rel"), 0);
        copy_id(j->giver, tr_jv_get(head, "giver"));
        copy_id(j->from, tr_jv_get(head, "from"));
    }
    tr_json_free(head);
    if (j && (!j->to_count || !j->size || j->size > GD_NODE_DATA_MAX || end - start != (long)j->size)) {
        free(j);
        j = NULL;
    }
    return j;
}

static int by_age(const void *a, const void *b) {
    const gd_node_job_t *x = *(gd_node_job_t *const *)a, *y = *(gd_node_job_t *const *)b;
    return x->at < y->at ? -1 : x->at > y->at;
}

static void load_jobs(gd_node_store_t *s) {
    char dir[1024], path[1024];
    snprintf(dir, sizeof(dir), "%s/jobs", s->dir);
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%.200s", dir, e->d_name);
        gd_node_job_t *j = gd_node_job_valid(e->d_name) && s->count < JOBS_MAX ? load_job(path, e->d_name) : NULL;
        if (!j) {
            (void)unlink(path);
            continue;
        }
        j->rev = ++s->rev;
        s->used += j->size;
        s->jobs[s->count++] = j;
    }
    if (d) closedir(d);
    qsort(s->jobs, s->count, sizeof(s->jobs[0]), by_age);
}

static void load_done(gd_node_store_t *s, int64_t now_s) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/done.json", s->dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char *text = malloc(8 * MIB);
    size_t len = text ? fread(text, 1, 8 * MIB, f) : 0;
    fclose(f);
    tr_jv_t *root = len ? tr_json_parse(text, len) : NULL;
    free(text);
    for (size_t i = 0; i < tr_jv_len(root); ++i) {
        const tr_jv_t *v = tr_jv_at(root, i);
        gd_node_done_t d = {.at = tr_jv_i64(tr_jv_get(v, "at"), 0), .seen = tr_jv_i64(tr_jv_get(v, "seen"), 0)};
        snprintf(d.job, sizeof(d.job), "%s", tr_jv_str(tr_jv_get(v, "job"), ""));
        snprintf(d.key, sizeof(d.key), "%s", tr_jv_str(tr_jv_get(v, "key"), ""));
        snprintf(d.sig, sizeof(d.sig), "%s", tr_jv_str(tr_jv_get(v, "sig"), ""));
        copy_id(d.by, tr_jv_get(v, "by"));
        copy_id(d.gdev, tr_jv_get(v, "gdev"));
        if (gd_node_job_valid(d.job) && d.by[0] && now_s - d.seen < DONE_KEEP_S) (void)gd_node_store_done_add(s, &d);
    }
    tr_json_free(root);
}

gd_node_store_t *gd_node_store_open(const char *dir, int64_t now_s, gd_node_gone_fn gone, void *user) {
    gd_node_store_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    char path[1024];
    snprintf(s->dir, sizeof(s->dir), "%s", dir);
    (void)mkdir(s->dir, 0700);
    (void)chmod(s->dir, 0700);
    snprintf(path, sizeof(path), "%s/jobs", s->dir);
    (void)mkdir(path, 0700);
    load_jobs(s);
    load_done(s, now_s);
    gd_node_store_expire(s, now_s, gone, user);
    return s;
}

void gd_node_store_close(gd_node_store_t *s) {
    if (!s) return;
    for (size_t i = 0; i < s->count; ++i) free(s->jobs[i]);
    free(s->done);
    free(s);
}

gd_node_job_t *gd_node_store_find(gd_node_store_t *s, const char *job) {
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->jobs[i]->job, job) == 0) return s->jobs[i];
    }
    return NULL;
}

bool gd_node_store_drop(gd_node_store_t *s, const char *job) {
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->jobs[i]->job, job) != 0) continue;
        char path[1024];
        path_of(s, s->jobs[i]->job, "", path);
        (void)unlink(path);
        s->used -= s->jobs[i]->size;
        free(s->jobs[i]);
        memmove(&s->jobs[i], &s->jobs[i + 1], (--s->count - i) * sizeof(s->jobs[0]));
        return true;
    }
    return false;
}

void gd_node_store_expire(gd_node_store_t *s, int64_t now_s, gd_node_gone_fn gone, void *user) {
    for (size_t i = s->count; i-- > 0;) {
        if (s->jobs[i]->till > now_s) continue;
        if (gone) gone(user, s->jobs[i], "expired");
        (void)gd_node_store_drop(s, s->jobs[i]->job);
    }
    size_t kept = 0;
    for (size_t i = 0; i < s->done_count; ++i) {
        if (now_s - s->done[i].seen < DONE_KEEP_S) s->done[kept++] = s->done[i];
    }
    s->done_count = kept;
}

static bool write_job(gd_node_store_t *s, const gd_node_job_t *j, const uint8_t *data) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_arr_begin(&jb, "to");
    for (size_t i = 0; i < j->to_count; ++i) tr_jb_str(&jb, j->to[i]);
    tr_jb_arr_end(&jb);
    tr_jb_kv_int(&jb, "till", j->till);
    tr_jb_kv_int(&jb, "at", j->at);
    tr_jb_kv_int(&jb, "size", (int64_t)j->size);
    tr_jb_kv_int(&jb, "rel", j->rel);
    tr_jb_kv_str(&jb, "giver", j->giver);
    tr_jb_kv_str(&jb, "from", j->from);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *head = tr_jb_take(&jb, &len);
    char tmp[1024], path[1024];
    path_of(s, j->job, ".new", tmp);
    path_of(s, j->job, "", path);
    int fd = head && len + 2 < HEAD_MAX ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    bool ok = fd >= 0 && write(fd, head, len) == (ssize_t)len && write(fd, "\n", 1) == 1 &&
              write(fd, data, j->size) == (ssize_t)j->size && fsync(fd) == 0;
    if (fd >= 0) ok = close(fd) == 0 && ok;
    ok = ok && rename(tmp, path) == 0;
    if (!ok) (void)unlink(tmp);
    free(head);
    return ok;
}

gd_node_put_t gd_node_store_put(gd_node_store_t *s, const gd_node_job_t *head, const uint8_t *data,
                                uint64_t limit, gd_node_gone_fn gone, void *user) {
    if (!gd_node_job_valid(head->job) || !head->to_count || head->to_count > GD_NODE_TO_MAX || !head->size ||
        head->size > GD_NODE_DATA_MAX) {
        return GD_NODE_BAD;
    }
    if (gd_node_store_find(s, head->job)) return GD_NODE_KEPT;
    /* From one writer 5 MiB; also 20 jobs from a stranger, 200 from a friend or own device. */
    size_t n = 0, strangers = 0;
    uint64_t of_giver = 0, stranger_bytes = 0;
    for (size_t i = 0; i < s->count; ++i) {
        const gd_node_job_t *j = s->jobs[i];
        if (j->rel == TR_NEARBY_STRANGER) stranger_bytes += j->size, strangers++;
        if (strcmp(j->giver, head->giver) == 0) of_giver += j->size, n++;
    }
    size_t max_jobs = head->rel == TR_NEARBY_STRANGER ? 20 : 200;
    if (n >= max_jobs || of_giver + head->size > GD_NODE_GIVER_MAX) return GD_NODE_LIMIT;
    if (s->used - stranger_bytes + head->size > limit || s->count - strangers >= JOBS_MAX) return GD_NODE_FULL;
    for (size_t i = 0; i < s->count && (s->used + head->size > limit || s->count >= JOBS_MAX);) {
        if (s->jobs[i]->rel != TR_NEARBY_STRANGER) {
            i++;
            continue;
        }
        if (gone) gone(user, s->jobs[i], "full");
        (void)gd_node_store_drop(s, s->jobs[i]->job);
    }
    gd_node_job_t *j = malloc(sizeof(*j));
    if (!j) return GD_NODE_FULL;
    *j = *head;
    j->claimed_ms = j->tried_ms = 0;
    if (!write_job(s, j, data)) {
        free(j);
        return GD_NODE_FULL;
    }
    j->rev = ++s->rev;
    s->used += j->size;
    s->jobs[s->count++] = j;
    return GD_NODE_KEPT;
}

uint8_t *gd_node_store_get(gd_node_store_t *s, const char *job, size_t *len) {
    const gd_node_job_t *j = gd_node_store_find(s, job);
    if (!j) return NULL;
    char path[1024], line[HEAD_MAX];
    path_of(s, j->job, "", path);
    FILE *f = fopen(path, "rb");
    uint8_t *data = f ? malloc(j->size) : NULL;
    bool ok = data && fgets(line, sizeof(line), f) && fread(data, 1, j->size, f) == j->size;
    if (f) fclose(f);
    if (!ok) {
        free(data);
        return NULL;
    }
    *len = j->size;
    return data;
}

size_t gd_node_store_list(gd_node_store_t *s, gd_node_job_t ***out) {
    *out = s->jobs;
    return s->count;
}

uint64_t gd_node_store_used(const gd_node_store_t *s) { return s->used; }
uint64_t gd_node_store_rev(const gd_node_store_t *s) { return s->rev; }

bool gd_node_store_done_add(gd_node_store_t *s, const gd_node_done_t *d) {
    for (size_t i = 0; i < s->done_count; ++i) {
        if (strcmp(s->done[i].job, d->job) == 0 && strcmp(s->done[i].by, d->by) == 0) return false;
    }
    if (!s->done && !(s->done = calloc(DONE_MAX, sizeof(*s->done)))) return false;
    if (s->done_count == DONE_MAX) memmove(s->done, s->done + 1, --s->done_count * sizeof(*s->done));
    s->done[s->done_count] = *d;
    s->done[s->done_count++].rev = ++s->rev;
    return true;
}

const gd_node_done_t *gd_node_store_done_has(gd_node_store_t *s, const char *job,
                                             const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count) {
    for (size_t i = 0; i < s->done_count; ++i) {
        if (strcmp(s->done[i].job, job) != 0) continue;
        for (size_t k = 0; k < count; ++k) {
            if (strcmp(s->done[i].by, to[k]) == 0) return &s->done[i];
        }
    }
    return NULL;
}

size_t gd_node_store_done_list(gd_node_store_t *s, gd_node_done_t **out) {
    *out = s->done;
    return s->done_count;
}

void gd_node_store_done_save(gd_node_store_t *s) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_arr_begin(&jb);
    for (size_t i = 0; i < s->done_count; ++i) {
        const gd_node_done_t *d = &s->done[i];
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "job", d->job);
        tr_jb_kv_str(&jb, "by", d->by);
        tr_jb_kv_str(&jb, "key", d->key);
        tr_jb_kv_int(&jb, "at", d->at);
        tr_jb_kv_str(&jb, "sig", d->sig);
        tr_jb_kv_int(&jb, "seen", d->seen);
        tr_jb_kv_str(&jb, "gdev", d->gdev);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len), path[1024];
    snprintf(path, sizeof(path), "%s/done.json", s->dir);
    if (json) (void)tr_settings_write_atomic_0600(path, json, len);
    free(json);
}
