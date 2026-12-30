#include "gd_friends.h"

#include "gd_face.h"
#include "nearby/tr_nearby_notify.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Weak: tests that fake the nearby engine show no notifications. */
#pragma weak tr_nearby_notify_start
#pragma weak tr_nearby_notify_stop
#pragma weak tr_nearby_notify_prompts
#pragma weak tr_nearby_friends_control_check
/* Weak: tests of the registry link it without the pictures. */
#pragma weak gd_face_sha
#pragma weak gd_face_read

#define SHOWN_ID 16 /* a notification's id holds the first half of the key */

struct gd_friends {
    gd_services_t *s;
    tr_nearby_t *n;
    void (*revoke)(gd_services_t *s, const char *device_id);
    pthread_mutex_t mu; /* guards what follows */
    tr_nearby_notify_t *notify; /* started with the first request */
    size_t shown;
};

bool gd_services_face(gd_services_t *s, const char *person, gd_chat_media_fn fn, void *user) {
    gd_face_t *face = s ? gd_services_face_of(s) : NULL;
    return face && gd_face_read && gd_face_read(face, person, fn, user);
}

void gd_services_face_kv(gd_services_t *s, tr_jb_t *jb, const char *person) {
    gd_face_t *face = gd_services_face_of(s);
    char sha[65] = "";
    if (face && gd_face_sha) gd_face_sha(face, person, sha);
    tr_jb_kv_str(jb, "face", sha);
}

static tr_nearby_friends_t *store(const gd_friends_t *f) { return tr_nearby_friends_of(f->n); }

static const char *key_of(const tr_nearby_friend_t *e) { return e->person[0] ? e->person : e->id; }

/* The entry of this person or device; its key into `out`. */
static bool key_in(const gd_friends_t *f, tr_nearby_friend_list_t of, const char *id, tr_nearby_friend_t *e) {
    return tr_nearby_friends_request_find(store(f), of, id, e);
}

static void changed(void *user) {
    gd_friends_t *f = user;
    if (tr_nearby_friends_control_check) tr_nearby_friends_control_check(f->n);
    gd_services_changed(f->s);
}

/* A button of a notification; on a thread of the notifications. */
static void answer(void *user, const char *shown, bool accept) {
    gd_friends_t *f = user;
    tr_nearby_friend_t list[TR_NEARBY_REQUESTS_MAX];
    size_t count = tr_nearby_friends_requests(store(f), TR_NEARBY_ASKED, list);
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(key_of(&list[i]), shown, SHOWN_ID) != 0) continue;
        if (accept) (void)tr_nearby_friend_accept(f->n, key_of(&list[i]));
        else (void)tr_nearby_friend_refuse(f->n, key_of(&list[i]));
        break;
    }
    tr_nearby_friends_list_free(list, count);
    gd_services_changed(f->s);
}

gd_friends_t *gd_friends_new(gd_services_t *s, void (*revoke)(gd_services_t *s, const char *device_id)) {
    gd_friends_t *f = calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->s = s;
    f->n = gd_services_nearby(s);
    f->revoke = revoke;
    pthread_mutex_init(&f->mu, NULL);
    tr_nearby_friends_on_change(store(f), changed, f);
    return f;
}

void gd_friends_free(gd_friends_t *f) {
    if (!f) return;
    if (f->notify) tr_nearby_notify_stop(f->notify);
    pthread_mutex_destroy(&f->mu);
    free(f);
}

/* One notice for each person who asked, gone once any own device answered. */
static void show_requests(gd_friends_t *f) {
    if (!tr_nearby_notify_start) return;
    tr_nearby_friend_t list[TR_NEARBY_REQUESTS_MAX];
    pthread_mutex_lock(&f->mu);
    size_t count = tr_nearby_friends_requests(store(f), TR_NEARBY_ASKED, list);
    tr_nearby_prompt_t *prompts = count ? calloc(count, sizeof(*prompts)) : NULL;
    if (!prompts) count = 0;
    for (size_t i = 0; i < count; ++i) {
        tr_nearby_prompt_t *p = &prompts[i];
        snprintf(p->id, sizeof(p->id), "%.*s", SHOWN_ID, key_of(&list[i]));
        snprintf(p->service, sizeof(p->service), "request");
        snprintf(p->args, sizeof(p->args), "{}");
        memcpy(p->peer_id, list[i].id, sizeof(p->peer_id));
        memcpy(p->name, list[i].name, sizeof(p->name));
        memcpy(p->user, list[i].user, sizeof(p->user));
        memcpy(p->type, list[i].type, sizeof(p->type));
    }
    if (count && !f->notify) {
        const tr_nearby_notify_actions_t actions = {.prompt_answer = answer, .user = f};
        f->notify = tr_nearby_notify_start("", &actions);
    }
    if (f->notify && (count || f->shown)) tr_nearby_notify_prompts(f->notify, prompts, count);
    f->shown = count;
    pthread_mutex_unlock(&f->mu);
    free(prompts);
    tr_nearby_friends_list_free(list, count);
}

void gd_friends_changed(gd_friends_t *f) {
    if (!f) return;
    tr_nearby_friends_flush(f->n);
    show_requests(f);
}

/* ---- state ---- */

static const tr_nearby_device_t *seen(const tr_nearby_device_t *list, size_t count, const char *id) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, id) == 0) return &list[i];
    }
    return NULL;
}

static void add_head(const gd_friends_t *f, tr_jb_t *jb, const tr_nearby_friend_t *e) {
    char code[TR_NEARBY_CODE_LEN + 1] = "";
    (void)tr_nearby_code(e->id, code);
    tr_jb_kv_str(jb, "key", key_of(e));
    tr_jb_kv_str(jb, "user", e->user);
    tr_jb_kv_str(jb, "name", e->name);
    tr_jb_kv_str(jb, "code", code);
    gd_services_face_kv(f->s, jb, e->person);
}

static void add_requests(gd_friends_t *f, tr_jb_t *jb, const char *name, tr_nearby_friend_list_t of) {
    tr_nearby_friend_t list[TR_NEARBY_REQUESTS_MAX];
    size_t count = tr_nearby_friends_requests(store(f), of, list);
    tr_jb_kv_arr_begin(jb, name);
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(jb);
        add_head(f, jb, &list[i]);
        tr_jb_kv_int(jb, "at", list[i].since);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_nearby_friends_list_free(list, count);
}

void gd_friends_state(gd_friends_t *f, tr_jb_t *jb, const tr_nearby_device_t *devices, size_t count) {
    if (!f) return;
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    size_t friends = tr_nearby_friends_list(store(f), list);
    tr_jb_kv_arr_begin(jb, "friends");
    for (size_t i = 0; i < friends; ++i) {
        const tr_nearby_friend_t *e = &list[i];
        const tr_card_t *card = e->card;
        bool online = seen(devices, count, e->id) != NULL;
        for (size_t k = 0; !online && card && k < card->count; ++k) online = seen(devices, count, card->devices[k]);
        tr_jb_obj_begin(jb);
        add_head(f, jb, e);
        tr_jb_kv_bool(jb, "online", online);
        tr_jb_kv_bool(jb, "remote", e->remote);
        tr_jb_kv_arr_begin(jb, "devices");
        if (!card || !tr_card_names(card, e->id)) tr_jb_str(jb, e->id);
        for (size_t k = 0; card && k < card->count; ++k) tr_jb_str(jb, card->devices[k]);
        tr_jb_arr_end(jb);
        tr_jb_kv_bool(jb, "old", !card);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_nearby_friends_list_free(list, friends);
    add_requests(f, jb, "asked", TR_NEARBY_ASKED);
    add_requests(f, jb, "asks", TR_NEARBY_ASKS);
}

void gd_friends_device(gd_friends_t *f, tr_jb_t *jb, const char *device_id) {
    tr_nearby_friend_t e;
    const char *ask = "none", *key = "";
    if (f && key_in(f, TR_NEARBY_FRIENDS, device_id, &e)) key = key_of(&e);
    else if (f && key_in(f, TR_NEARBY_ASKED, device_id, &e)) key = key_of(&e), ask = "got";
    else if (f && key_in(f, TR_NEARBY_ASKS, device_id, &e)) key = key_of(&e), ask = "sent";
    tr_jb_kv_str(jb, "person", key);
    tr_jb_kv_str(jb, "ask", ask);
}

/* ---- actions ---- */

/* A whole string, or "": cut short by a NUL, it would be something else. */
static const char *whole(const tr_jv_t *v) {
    const char *s = tr_jv_str(v, "");
    return tr_jv_is_str(v) && strlen(s) == v->u.str.len ? s : "";
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static int set_remote(gd_friends_t *f, const char *key, bool on, char *err, size_t cap) {
    if (!tr_nearby_friends_find(store(f), key, NULL)) return fail(404, "That device is not a friend.", err, cap);
    if (!tr_nearby_friends_set_remote(store(f), key, on)) {
        return fail(503, "This setting could not be saved.", err, cap);
    }
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    size_t count = on ? 0 : tr_nearby_friends_list(store(f), list);
    for (size_t i = 0; i < count; ++i) {
        const tr_card_t *card = list[i].card;
        if (strcmp(list[i].id, key) && strcmp(list[i].person, key) && !(card && tr_card_names(card, key))) continue;
        f->revoke(f->s, list[i].id);
        for (size_t k = 0; card && k < card->count; ++k) f->revoke(f->s, card->devices[k]);
    }
    tr_nearby_friends_list_free(list, count);
    return 200;
}

int gd_friends_action(gd_friends_t *f, const tr_jv_t *body, char *err, size_t err_cap) {
    const char *key = whole(tr_jv_get(body, "key")), *op = whole(tr_jv_get(body, "op"));
    const tr_jv_t *on = tr_jv_get(body, "on");
    char code[TR_NEARBY_CODE_LEN + 1], channel[17];
    if (!key[0]) key = whole(tr_jv_get(body, "id")); /* as before 3.1 */
    if (!tr_nearby_code(key, code)) return fail(400, "Invalid request.", err, err_cap);
    if (strcmp(op, "ask") == 0) {
        if (!tr_nearby_friend_ask(f->n, key, channel, err, err_cap)) return 409;
    } else if (strcmp(op, "accept") == 0) {
        if (!tr_nearby_friend_accept(f->n, key)) return fail(404, "That request has ended.", err, err_cap);
    } else if (strcmp(op, "refuse") == 0) {
        if (!tr_nearby_friend_refuse(f->n, key)) return fail(404, "That request has ended.", err, err_cap);
    } else if (strcmp(op, "cancel") == 0) {
        if (!tr_nearby_friend_cancel(f->n, key)) return fail(404, "That request has ended.", err, err_cap);
    } else if (strcmp(op, "end") == 0) {
        if (!tr_nearby_friend_end(f->n, key)) return fail(404, "That device is not a friend.", err, err_cap);
    } else if (strcmp(op, "remote") == 0 && tr_jv_is_bool(on)) {
        const int status = set_remote(f, key, tr_jv_bool(on, false), err, err_cap);
        if (status != 200) return status;
    } else {
        return fail(400, "Invalid request.", err, err_cap);
    }
    gd_services_changed(f->s);
    return 200;
}
