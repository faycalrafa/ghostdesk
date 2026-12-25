#include "gd_av_internal.h"

#include "nearby/tr_nearby_account.h"
#include "tr_proc.h"
#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The default output, through the PipeWire metadata (pw-metadata). */

#define SINK_KEY "default.configured.audio.sink"
#define OURS "\"GhostDesk: "

static bool metadata(const char *const *argv, char **out) {
    int code = -1;
    char *text = NULL;
    if (tr_proc_capture(argv, 2000, 65536, false, &text, NULL, &code) != 0 || code != 0) {
        free(text);
        return false;
    }
    if (out) *out = text;
    else free(text);
    return true;
}

/* The value as pw-metadata takes it, "" when none is set. */
static bool sink_read(char *value, size_t cap) {
    const char *argv[] = {"pw-metadata", "0", SINK_KEY, NULL};
    char *text = NULL;
    if (!metadata(argv, &text)) return false;
    value[0] = '\0';
    char *from = strstr(text, "value:'"), *to = NULL;
    for (char *p = from; p && (p = strstr(p + 1, "' type:")); ) to = p;
    if (from && to && (size_t)(to - (from + 7)) < cap) {
        memcpy(value, from + 7, (size_t)(to - (from + 7)));
        value[to - (from + 7)] = '\0';
    }
    free(text);
    return true;
}

static bool sink_write(const char *value) {
    const char *set[] = {"pw-metadata", "0", SINK_KEY, value, "Spa:String:JSON", NULL};
    const char *del[] = {"pw-metadata", "-d", "0", SINK_KEY, NULL};
    return metadata(value[0] ? set : del, NULL);
}

/* Puts the old output back, unless the owner has chosen another one since. */
void gd_av_sink_restore(gd_av_t *a) {
    tr_jv_t *root = NULL;
    if (tr_nearby_file_read(a->path, &root) != TR_NEARBY_FILE_OK) return;
    char now[512];
    const char *old = tr_jv_str(tr_jv_get(root, "old"), "");
    /* Kept for the next start when PipeWire does not answer. */
    if (sink_read(now, sizeof(now)) && (!strstr(now, OURS) || sink_write(old))) (void)unlink(a->path);
    tr_json_free(root);
}

void gd_av_sink_apply(gd_av_t *a) {
    pthread_mutex_lock(&a->sink_mu);
    char name[192] = "";
    pthread_mutex_lock(&a->mu);
    for (size_t i = 0; i < SLOTS && !a->stopping; ++i) {
        const session_t *s = &a->s[i];
        if (s->used && s->out && !s->closed && s->all && s->audio) {
            snprintf(name, sizeof(name), "GhostDesk: %s", s->name);
        }
    }
    pthread_mutex_unlock(&a->mu);
    for (char *p = name; *p; p++)
        if ((unsigned char)*p < 0x20) *p = ' ';
    if (!name[0]) {
        gd_av_sink_restore(a);
    } else {
        char old[512];
        bool saved = access(a->path, F_OK) == 0; /* the one from before the first stays */
        if (!saved && sink_read(old, sizeof(old))) {
            tr_jb_t jb;
            tr_jb_init(&jb, 256);
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "old", strstr(old, OURS) ? "" : old);
            tr_jb_obj_end(&jb);
            size_t len = 0;
            char *json = tr_jb_take(&jb, &len);
            saved = json && tr_settings_write_atomic_0600(a->path, json, len);
            free(json);
        }
        if (saved) { /* never changed without a way back */
            tr_jb_t jb;
            tr_jb_init(&jb, 256);
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "name", name);
            tr_jb_obj_end(&jb);
            char *value = tr_jb_take(&jb, NULL);
            if (value) (void)sink_write(value);
            free(value);
        }
    }
    pthread_mutex_unlock(&a->sink_mu);
}
