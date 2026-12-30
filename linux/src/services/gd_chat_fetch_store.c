#include "gd_chat_internal.h"

#include "gd_transfer_log.h"
#include "tr_settings.h"
#include "transfer/tr_transfer_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>


#pragma weak gd_transfer_log_handler
#pragma weak gd_services_transfers

static int64_t wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool store_path(const gd_chat_t *c, char out[PATH_MAX]) {
    int n = snprintf(out, PATH_MAX, "%s/fetches.json", c->dir);
    return n > 0 && (size_t)n < PATH_MAX;
}

void gd_chat_fetch_save(gd_chat_t *c) {
    char path[PATH_MAX];
    if (!store_path(c, path)) return;
    int64_t now = wall_ms();
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_arr_begin(&jb, "list");
    for (size_t i = 0; i < GD_CHAT_FETCHES; ++i) {
        gd_chat_fetch_t *f = &c->files.fetch[i];
        if (!f->name || f->failed) continue;
        if (!f->saved_at) f->saved_at = now;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "message", f->message);
        tr_jb_kv_str(&jb, "contact", f->contact);
        tr_jb_kv_str(&jb, "holder", f->holder);
        tr_jb_kv_str(&jb, "name", f->name);
        tr_jb_kv_uint(&jb, "size", f->size);
        tr_jb_kv_uint(&jb, "done", f->done);
        tr_jb_kv_str(&jb, "location", f->writing ? f->upload.temp_path : "");
        tr_jb_kv_str(&jb, "by", f->by);
        tr_jb_kv_int(&jb, "at", f->saved_at);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(path, json, len);
    free(json);
}

void gd_chat_fetch_load(gd_chat_t *c) {
    char path[PATH_MAX];
    if (gd_transfer_log_handler && gd_services_transfers) {
        gd_transfer_log_handler(gd_services_transfers(c->services), "chat", gd_chat_transfer, c);
    }
    if (!store_path(c, path)) return;
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 256 * 1024) { fclose(fp); return; }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[got] = '\0';
    tr_jv_t *root = tr_json_parse(buf, got);
    free(buf);
    if (!root) return;
    const tr_jv_t *arr = tr_jv_get(root, "list");
    if (!arr || arr->type != TR_JV_ARRAY) { tr_json_free(root); return; }
    int64_t now = wall_ms();
    size_t n = arr->u.arr.count, slot = 0;
    for (size_t i = 0; i < n && slot < GD_CHAT_FETCHES; ++i) {
        const tr_jv_t *o = arr->u.arr.items[i];
        int64_t at = tr_jv_i64(tr_jv_get(o, "at"), 0);
        uint64_t size = (uint64_t)tr_jv_i64(tr_jv_get(o, "size"), 0);
        uint64_t done = (uint64_t)tr_jv_i64(tr_jv_get(o, "done"), 0);
        const char *msg = tr_jv_str(tr_jv_get(o, "message"), "");
        const char *contact = tr_jv_str(tr_jv_get(o, "contact"), "");
        const char *holder = tr_jv_str(tr_jv_get(o, "holder"), "");
        const char *name = tr_jv_str(tr_jv_get(o, "name"), "");
        const char *loc = tr_jv_str(tr_jv_get(o, "location"), "");
        const char *by = tr_jv_str(tr_jv_get(o, "by"), "");
        if (!at || now - at > GD_CHAT_FETCH_KEEP_MS) {
            const char *slash = strrchr(loc, '/');
            if (slash && strncmp(slash + 1, ".ghostdesk.part.", 16) == 0) (void)unlink(loc);
            continue;
        }
        if (!msg[0] || !contact[0] || !holder[0] || !name[0] || !size) continue;
        while (slot < GD_CHAT_FETCHES && c->files.fetch[slot].name) ++slot;
        if (slot >= GD_CHAT_FETCHES) break;
        gd_chat_fetch_t *f = &c->files.fetch[slot++];
        *f = (gd_chat_fetch_t){.name = strdup(name), .size = size, .saved_at = at};
        if (!f->name) { *f = (gd_chat_fetch_t){0}; continue; }
        snprintf(f->message, sizeof(f->message), "%s", msg);
        snprintf(f->contact, sizeof(f->contact), "%s", contact);
        snprintf(f->holder, sizeof(f->holder), "%s", holder);
        snprintf(f->by, sizeof(f->by), "%s", by);
        /* On from the bytes that are really there. The last one is asked for again when it is all there:
         * a fetch from the end is no fetch. */
        struct stat st;
        if (loc[0] && lstat(loc, &st) == 0 && st.st_size > 0) {
            done = (uint64_t)st.st_size < size ? (uint64_t)st.st_size : size - 1;
            if (tr_transfer_reopen_upload(c->files.transfer, loc, name, done, &f->upload)) {
                f->writing = f->paced = true;
                f->done = done;
            }
        }
        f->again = done > 0 && !f->writing;
        gd_chat_fetch_log(c, f, NULL, NULL);
    }
    tr_json_free(root);
}
