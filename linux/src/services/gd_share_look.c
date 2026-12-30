/* Who shares folders with this computer (requirement 17): each own device and friend in reach is asked
 * over a short channel of its own while the page looks, and what it said last is kept. */

#include "gd_share_internal.h"

#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_MS 90000 /* the page asks again before that while it is shown */
#define AGAIN_MS 60000
#define STEP_MS 1000
#define AT_ONCE 4
#define FILE_MAX (1L << 20)

static seen_t *seen_of(const gd_folder_t *f, const char *id) {
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        if (strcmp(f->seen[i].id, id) == 0) return &f->seen[i];
    }
    return NULL;
}

static void save(const gd_folder_t *f) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_arr_begin(&jb);
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        const seen_t *s = &f->seen[i];
        if (!s->id[0] || !s->count) continue;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", s->id);
        tr_jb_kv_arr_begin(&jb, "folders");
        for (size_t k = 0; k < s->count; ++k) tr_jb_str(&jb, s->name[k]);
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(f->seen_path, json, len);
    free(json);
}

void gd_share_look_load(gd_folder_t *f, const char *path) {
    snprintf(f->seen_path, sizeof(f->seen_path), "%s", path);
    FILE *file = fopen(path, "rb");
    if (!file) return;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    char *text = size > 0 && size <= FILE_MAX && fseek(file, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, file) : 0;
    fclose(file);
    tr_jv_t *root = got ? tr_json_parse(text, got) : NULL;
    free(text);
    size_t n = 0;
    for (size_t i = 0; tr_jv_is_arr(root) && i < tr_jv_len(root) && n < TR_NEARBY_DEVICES_MAX; ++i) {
        const tr_jv_t *names = tr_jv_get(tr_jv_at(root, i), "folders");
        if (!gd_share_device_ok(tr_jv_get(tr_jv_at(root, i), "id"))) continue;
        seen_t *s = &f->seen[n];
        snprintf(s->id, sizeof(s->id), "%s", tr_jv_str(tr_jv_get(tr_jv_at(root, i), "id"), ""));
        for (size_t k = 0; tr_jv_is_arr(names) && k < tr_jv_len(names) && s->count < GD_SHARES_MAX; ++k) {
            if (gd_share_label_ok(tr_jv_at(names, k))) {
                snprintf(s->name[s->count++], sizeof(s->name[0]), "%s", tr_jv_at(names, k)->u.str.s);
            }
        }
        if (s->count) n++;
        else *s = (seen_t){0};
    }
    tr_json_free(root);
}

static bool known(const gd_folder_t *f, const char *id) {
    return tr_nearby_trust_find(f->trust, id, NULL) || tr_nearby_friends_find(tr_nearby_friends_of(f->n), id, NULL);
}

void gd_share_look_tick(gd_folder_t *f) {
    const uint64_t now = gd_share_now_ms();
    if (!f->looked_ms || now - f->looked_ms > PAGE_MS || now - f->look_ms < STEP_MS) return;
    f->look_ms = now;
    size_t asking = 0;
    bool changed = false;
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        seen_t *s = &f->seen[i];
        asking += s->channel[0] != '\0';
        if (!s->id[0] || s->channel[0] || known(f, s->id)) continue;
        changed = changed || s->count; /* no friend any more, or unpaired */
        *s = (seen_t){0};
    }
    if (changed) save(f);
    tr_nearby_device_t *list = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*list));
    const size_t count = list ? tr_nearby_devices(f->n, list, TR_NEARBY_DEVICES_MAX) : 0;
    for (size_t i = 0; i < count && asking < AT_ONCE; ++i) {
        if ((!list[i].paired && !list[i].friend_) || list[i].via_bluetooth) continue; /* never over Bluetooth alone */
        seen_t *s = seen_of(f, list[i].id);
        if (!s) s = seen_of(f, "");
        if (!s || s->channel[0] || (s->id[0] && s->asked_ms && now - s->asked_ms < AGAIN_MS)) continue;
        char err[160];
        snprintf(s->id, sizeof(s->id), "%s", list[i].id);
        s->asked_ms = now;
        if (tr_nearby_channel_open(f->n, s->id, SERVICE, "{}", f->seen, s->channel, err, sizeof(err))) asking++;
        else s->channel[0] = '\0';
    }
    free(list);
}

static seen_t *asked_on(const gd_folder_t *f, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        if (f->seen[i].channel[0] && strcmp(f->seen[i].channel, tr_nearby_channel_id(ch)) == 0) return &f->seen[i];
    }
    return NULL;
}

void gd_share_look_open(gd_folder_t *f, tr_nearby_channel_t *ch, const tr_jv_t *args) {
    seen_t *s = asked_on(f, ch);
    const tr_jv_t *list = tr_jv_get(args, "shares");
    if (s) {
        s->count = 0;
        for (size_t i = 0; tr_jv_is_arr(list) && i < tr_jv_len(list) && s->count < GD_SHARES_MAX; ++i) {
            const tr_jv_t *name = tr_jv_get(tr_jv_at(list, i), "name");
            if (gd_share_label_ok(name)) snprintf(s->name[s->count++], sizeof(s->name[0]), "%s", name->u.str.s);
        }
        save(f);
    }
    tr_nearby_channel_close(ch, "ended");
}

void gd_share_look_closed(gd_folder_t *f, const tr_nearby_channel_t *ch, const char *reason) {
    seen_t *s = asked_on(f, ch);
    if (!s) return;
    s->channel[0] = '\0';
    if (strcmp(reason, "unpaired") != 0 && strcmp(reason, "hidden") != 0) return;
    s->count = 0;
    save(f);
}

void gd_share_look_json(const gd_folder_t *f, tr_jb_t *jb) {
    tr_nearby_device_t *list = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*list));
    const size_t count = list ? tr_nearby_devices(f->n, list, TR_NEARBY_DEVICES_MAX) : 0;
    tr_jb_kv_arr_begin(jb, "from");
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        const seen_t *s = &f->seen[i];
        if (!s->id[0] || !s->count) continue;
        bool online = false;
        for (size_t k = 0; k < count; ++k) online = online || strcmp(list[k].id, s->id) == 0;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", s->id);
        tr_jb_kv_arr_begin(jb, "folders");
        for (size_t k = 0; k < s->count; ++k) tr_jb_str(jb, s->name[k]);
        tr_jb_arr_end(jb);
        tr_jb_kv_bool(jb, "online", online);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    free(list);
}
