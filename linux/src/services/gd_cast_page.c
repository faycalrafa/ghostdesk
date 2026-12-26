#include "gd_cast_internal.h"

#include "tr_proc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PICK_MS 300000
#define PICKED_MAX 32768

/* The service as the hub page and the command see it. */

/* Why a device left, as a sentence; "" when there is nothing to say. */
static void sentence(const char *why, const char *name, char *out, size_t cap) {
    static const struct {
        const char *why, *text;
    } known[] = {{"refused", "%s refused."},
                 {"off", "%s has this switched off."},
                 {"unpaired", "%s does not allow this device."},
                 {"full", "%s cannot take another cast."},
                 {"permission", "%s does not allow this."},
                 {"unavailable", "%s cannot show a cast."},
                 {"invalid", "Update GhostDesk on %s."},
                 {"connection", "The connection to %s was lost."},
                 {"format", "%s cannot play this kind of file."},
                 {"left", "%s closed the player."}};
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); ++i)
        if (strcmp(why, known[i].why) == 0) snprintf(out, cap, known[i].text, name);
}

void gd_cast_state(void *self, tr_jb_t *jb) {
    static const char *const phases[] = {"idle", "opening", "casting", "ended", "failed"};
    gd_cast_t *c = self;
    pthread_mutex_lock(&c->mu);
    tr_jb_kv_str(jb, "phase", phases[c->phase]);
    tr_jb_kv_str(jb, "why", c->why);
    tr_jb_kv_str(jb, "error", c->error);
    tr_jb_kv_str(jb, "title", c->title);
    tr_jb_kv_str(jb, "kind", c->kind);
    tr_jb_kv_bool(jb, "live", c->live);
    tr_jb_kv_bool(jb, "playing", c->phase == CASTING && c->clock.playing);
    tr_jb_kv_int(jb, "pos", gd_cast_clock_pos(&c->clock, gd_cast_now()));
    tr_jb_kv_int(jb, "dur", c->clock.dur);
    tr_jb_kv_arr_begin(jb, "receivers");
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) {
        const recv_t *r = &c->recv[i];
        if (!r->used) continue;
        char text[128];
        sentence(strcmp(r->state, "format") == 0 ? r->state : r->why, r->name, text, sizeof(text));
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", r->id);
        tr_jb_kv_str(jb, "name", r->name);
        tr_jb_kv_str(jb, "state", r->state);
        tr_jb_kv_str(jb, "why", r->why);
        tr_jb_kv_str(jb, "error", text);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_arr_begin(jb, "playing_here");
    for (size_t i = 0; i < SHOWN_MAX; ++i) {
        const shown_t *s = &c->shown[i];
        if (!s->used) continue;
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "channel", s->channel);
        tr_jb_kv_str(jb, "name", s->name);
        tr_jb_kv_str(jb, "title", s->title);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    static const char *const picks[] = {"idle", "open", "done", "unavailable"};
    tr_jb_kv_obj_begin(jb, "pick");
    tr_jb_kv_str(jb, "state", picks[c->pick]);
    tr_jb_kv_uint(jb, "n", c->pick_n);
    tr_jb_kv_str(jb, "path", c->picked);
    tr_jb_obj_end(jb);
    pthread_mutex_unlock(&c->mu);
}

/* ---- choosing a file ---- */

static void *pick_main(void *arg) {
    gd_cast_t *c = arg;
    const bool kde = tr_proc_find_in_path("kdialog");
    const char *const kfile[] = {"kdialog", "--getopenfilename", NULL};
    const char *const zfile[] = {"zenity", "--file-selection", NULL};
    char *out = NULL;
    size_t len = 0;
    int code = 1;
    const bool ran = tr_proc_capture_cancellable(kde ? kfile : zfile, PICK_MS, PICKED_MAX, false, &c->quitting, &out,
                                                 &len, &code) == 0;
    while (ran && out && len && out[len - 1] == '\n') out[--len] = '\0';
    pthread_mutex_lock(&c->mu);
    const bool chosen = ran && code == 0 && out && len && len < sizeof(c->picked) && strlen(out) == len &&
                        out[0] == '/' && !strchr(out, '\n');
    snprintf(c->picked, sizeof(c->picked), "%s", chosen ? out : "");
    c->pick = chosen ? PICK_DONE : PICK_IDLE;
    pthread_mutex_unlock(&c->mu);
    free(out);
    gd_services_changed(c->services);
    return NULL;
}

/* One dialog at a time; an open one stays what it is. With the lock held. */
static void pick(gd_cast_t *c) {
    if (c->pick == PICK_OPEN) return;
    if (c->picking) pthread_join(c->picker, NULL); /* it has said its result already */
    c->picking = false;
    c->picked[0] = '\0';
    c->pick_n++;
    if (!tr_proc_find_in_path("kdialog") && !tr_proc_find_in_path("zenity")) {
        c->pick = PICK_UNAVAILABLE;
        return;
    }
    c->pick = PICK_OPEN;
    c->picking = pthread_create(&c->picker, NULL, pick_main, c) == 0;
    if (!c->picking) c->pick = PICK_UNAVAILABLE;
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static const char *device_of(const tr_jv_t *v) {
    const char *id = tr_jv_str(v, "");
    char code[TR_NEARBY_CODE_LEN + 1];
    return tr_jv_is_str(v) && v->u.str.len == TR_NEARBY_ID_LEN && tr_nearby_code(id, code) ? id : NULL;
}

static recv_t *find(gd_cast_t *c, const char *id) {
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i)
        if (c->recv[i].used && !c->recv[i].closed && strcmp(c->recv[i].id, id) == 0) return &c->recv[i];
    return NULL;
}

/* A free place, else one whose device is gone from the server. */
static bool take(gd_cast_t *c, const char *id) {
    recv_t *r = NULL;
    for (size_t i = 0; !r && i < GD_CAST_RECEIVERS; ++i)
        if (!c->recv[i].used) r = &c->recv[i];
    for (size_t i = 0; !r && i < GD_CAST_RECEIVERS; ++i)
        if (c->recv[i].closed && c->recv[i].http < 0) r = &c->recv[i];
    if (!r) return false;
    *r = (recv_t){.used = true, .http = -1, .state = "opening"};
    snprintf(r->id, sizeof(r->id), "%s", id);
    snprintf(r->name, sizeof(r->name), "That device");
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(c->n, devices, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i)
        if (strcmp(devices[i].id, id) == 0) snprintf(r->name, sizeof(r->name), "%s", devices[i].name);
    return true;
}

/* A new cast of `what` with no receivers yet. With the lock held, and nothing running. */
static void begin(gd_cast_t *c, const char *what) {
    snprintf(c->what, sizeof(c->what), "%s", what);
    c->title[0] = c->kind[0] = c->mime[0] = c->why[0] = c->error[0] = '\0';
    c->live = c->shared = false;
    c->clock = (gd_cast_clock_t){.playing = true};
    c->phase = OPENING;
    c->gen++;
    pthread_cond_signal(&c->cond);
}

int gd_cast_play_fd(gd_cast_t *c, const char *device, int fd, const char *name) {
    char code[TR_NEARBY_CODE_LEN + 1];
    int result = -1;
    pthread_mutex_lock(&c->mu);
    if (c->phase == OPENING || c->phase == CASTING) {
        result = 1;
    } else if (fd >= 0 && name && name[0] && strlen(name) < sizeof(c->what) && device &&
               strlen(device) == TR_NEARBY_ID_LEN && tr_nearby_code(device, code)) {
        memset(c->recv, 0, sizeof(c->recv));
        if (take(c, device)) {
            begin(c, name); /* the worker waits for the lock */
            c->what_fd = fd;
            c->shared = true;
            fd = -1;
            result = 0;
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (fd >= 0) close(fd);
    if (result == 0) gd_services_changed(c->services);
    return result;
}

void gd_cast_end_shared(gd_cast_t *c) {
    pthread_mutex_lock(&c->mu);
    const bool ends = c->shared && (c->phase == OPENING || c->phase == CASTING);
    if (ends) gd_cast_end(c, "", "");
    pthread_mutex_unlock(&c->mu);
    if (ends) gd_services_changed(c->services);
}

static int start(gd_cast_t *c, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *list = tr_jv_get(body, "devices"), *what = tr_jv_get(body, "what");
    const char *w = tr_jv_str(what, "");
    size_t count = tr_jv_len(list);
    if (!tr_jv_is_str(what) || !w[0] || strlen(w) != what->u.str.len || what->u.str.len >= sizeof(c->what) ||
        (!strstr(w, "://") && w[0] != '/') || count < 1) {
        return fail(400, "Invalid request.", err, cap);
    }
    if (count > GD_CAST_RECEIVERS) return fail(409, "Five devices at most.", err, cap);
    for (size_t i = 0; i < count; ++i)
        if (!device_of(tr_jv_at(list, i))) return fail(400, "Invalid request.", err, cap);
    if (c->phase == OPENING || c->phase == CASTING)
        return fail(409, "Something is being cast already. Stop it first.", err, cap);
    memset(c->recv, 0, sizeof(c->recv)); /* their channels were closed when the last cast ended */
    for (size_t i = 0; i < count; ++i) {
        const char *id = device_of(tr_jv_at(list, i));
        if (!find(c, id)) (void)take(c, id);
    }
    begin(c, w);
    return 200;
}

static int command(gd_cast_t *c, const tr_jv_t *body, char *err, size_t cap) {
    const char *what = tr_jv_str(tr_jv_get(body, "do"), "");
    if (c->phase != CASTING) return fail(404, "Nothing is being cast.", err, cap);
    if (strcmp(what, "stop") == 0) {
        gd_cast_end(c, "", "");
    } else if (gd_cast_clock_do(&c->clock, what, tr_jv_i64(tr_jv_get(body, "pos"), -1), gd_cast_now())) {
        gd_cast_tell(c);
    } else {
        return fail(400, "Invalid request.", err, cap);
    }
    return 200;
}

int gd_cast_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_cast_t *c = self;
    int status = 200;
    const char *id = device_of(tr_jv_get(body, "device"));
    pthread_mutex_lock(&c->mu);
    if (strcmp(action, "pick") == 0) {
        pick(c);
        if (c->pick == PICK_UNAVAILABLE) {
            status = fail(503, "unavailable", err, cap);
        } else {
            tr_jb_obj_begin(out);
            tr_jb_kv_uint(out, "n", c->pick_n);
            tr_jb_obj_end(out);
        }
    } else if (strcmp(action, "start") == 0) {
        status = start(c, body, err, cap);
    } else if (strcmp(action, "cmd") == 0) {
        status = command(c, body, err, cap);
    } else if (strcmp(action, "stop") == 0) {
        const char *channel = tr_jv_str(tr_jv_get(body, "channel"), NULL);
        if (channel) {
            status = fail(404, "That has ended.", err, cap);
            for (size_t i = 0; i < SHOWN_MAX; ++i) {
                if (!c->shown[i].used || strcmp(c->shown[i].channel, channel) != 0) continue;
                tr_nearby_channel_close(c->shown[i].ch, "ended");
                status = 200;
                err[0] = '\0';
            }
        } else {
            gd_cast_end(c, "", "");
        }
    } else if (strcmp(action, "add") == 0 || strcmp(action, "drop") == 0) {
        const bool add = action[0] == 'a';
        recv_t *r = id ? find(c, id) : NULL;
        if (!id) status = fail(400, "Invalid request.", err, cap);
        else if (c->phase != CASTING) status = fail(404, "Nothing is being cast.", err, cap);
        else if (add && !r && !take(c, id)) status = fail(409, "Five devices at most.", err, cap);
        else if (!add && !r) status = fail(404, "That device is not cast to.", err, cap);
        else if (!add) gd_cast_leave(c, r, "", GRACE_MS);
        pthread_cond_signal(&c->cond);
    } else {
        status = fail(404, "Endpoint not implemented", err, cap);
    }
    pthread_mutex_unlock(&c->mu);
    if (status == 200) gd_services_changed(c->services);
    return status;
}
