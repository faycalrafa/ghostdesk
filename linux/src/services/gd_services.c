#include "gd_services.h"

#include "gd_av.h"
#include "gd_call.h"
#include "gd_cast.h"
#include "gd_chat.h"
#include "gd_clip.h"
#include "gd_face.h"
#include "gd_friends.h"
#include "gd_link.h"
#include "gd_node.h"
#include "gd_remote.h"
#include "gd_screen.h"
#include "gd_share.h"
#include "gd_sync.h"
#include "gd_walkie.h"
#include "nearby/tr_nearby_identity.h"
#include "nearby/tr_reach.h"
#include "net/gd_net.h"

#include <openssl/crypto.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SLICE_MS 200

/* Weak: tests that fake the nearby engine link the registry without the features. */
#pragma weak gd_call_has_control
#pragma weak gd_clip_new
#pragma weak gd_face_new
#pragma weak gd_call_new
#pragma weak gd_call_people
#pragma weak gd_call_serve
#pragma weak gd_chat_new
#pragma weak gd_chat_serve
#pragma weak gd_chat_devices_changed
#pragma weak gd_chat_block
#pragma weak gd_chat_people
#pragma weak gd_chat_media_read
#pragma weak gd_chat_mail_start
#pragma weak gd_chat_mail_net
#pragma weak gd_net_new
#pragma weak gd_net_free
#pragma weak gd_net_state
#pragma weak gd_net_action
#pragma weak gd_walkie_people
#pragma weak gd_sync_new
#pragma weak gd_sync_serve
#pragma weak gd_sync_changed
#pragma weak gd_sync_free
#pragma weak gd_remote_new
#pragma weak gd_remote_serve
#pragma weak gd_remote_revoke
#pragma weak gd_walkie_new
#pragma weak gd_walkie_serve
#pragma weak gd_share_new
#pragma weak gd_share_serve
#pragma weak gd_av_new
#pragma weak gd_av_serve
#pragma weak gd_cast_new
#pragma weak gd_cast_serve
#pragma weak gd_cast_web
#pragma weak gd_link_new
#pragma weak gd_link_serve
#pragma weak gd_link_screen_probe
#pragma weak gd_screen_new
#pragma weak gd_screen_serve
#pragma weak gd_screen_source
#pragma weak gd_screen_picture
#pragma weak gd_node_new
#pragma weak gd_node_serve
void tr_nearby_ble_wake(tr_nearby_t *n); /* internal to the engine: looks again */

#pragma weak tr_nearby_ble_state
#pragma weak tr_nearby_ble_set_powered
#pragma weak tr_nearby_ble_wake
#pragma weak tr_nearby_trust_bluetooth
#pragma weak tr_nearby_trust_set_bluetooth
#pragma weak tr_reach_is_wan

struct gd_services {
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_service_ops_t ops[GD_SERVICES_MAX]; /* never changed once others use it */
    void *self[GD_SERVICES_MAX];
    size_t count;
    _Atomic(gd_chat_t *) chat; /* atomic: a service's thread may look while they are freed */
    _Atomic(gd_sync_t *) sync;
    gd_remote_t *remote;
    _Atomic(gd_call_t *) call; /* atomic: the remote's thread may look while they are freed */
    gd_cast_t *cast;
    gd_link_t *link;
    gd_screen_t *screen;
    gd_node_t *node;
    _Atomic(gd_net_t *) net;
    _Atomic(gd_friends_t *) friends;
    _Atomic(gd_face_t *) face;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    uint64_t version;
    int waiting;
};

bool gd_call_controls(gd_services_t *s, const char *device) {
    gd_call_t *call = s->call;
    return call && gd_call_has_control && gd_call_has_control(call, device);
}

static void revoke_friend(gd_services_t *s, const char *device_id) {
    if (s->remote) gd_remote_revoke(s->remote, device_id);
}

static void net_changed(void *user) { gd_services_changed(user); }

static void net_stop(void *self) { gd_net_free(self); }

/* Over the Internet: after the chat and the node, whose mail may go through it. */
static void add_net(gd_services_t *s) {
    gd_net_t *net = gd_net_new && s->n && s->trust ? gd_net_new(s->n, s->trust, net_changed, s) : NULL;
    const gd_service_ops_t ops = {.name = "net", .state = gd_net_state, .action = gd_net_action, .stop = net_stop};
    if (!net || !gd_services_add(s, &ops, net)) return;
    s->net = net;
    if (gd_chat_mail_net && s->chat) gd_chat_mail_net(s->chat, net);
}

gd_services_t *gd_services_new(tr_nearby_t *n, tr_nearby_trust_t *trust) {
    gd_services_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->n = n;
    s->trust = trust;
    s->version = 1;
    pthread_mutex_init(&s->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (gd_chat_new && n && trust) s->chat = gd_chat_new(s, trust);
    if (gd_sync_new && s->chat) s->sync = gd_sync_new(s, trust, s->chat); /* before the chat's first change */
    if (s->chat) gd_chat_serve(s->chat);
    if (s->sync) gd_sync_serve(s->sync);
    if (gd_remote_new && n && trust && (s->remote = gd_remote_new(s, trust))) gd_remote_serve(s->remote);
    gd_walkie_t *walkie = gd_walkie_new && n && trust ? gd_walkie_new(s, trust) : NULL;
    if (walkie && s->chat && gd_chat_people) gd_walkie_people(walkie, gd_chat_people(s->chat));
    if (walkie) gd_walkie_serve(walkie);
    gd_folder_t *folders = gd_share_new && n && trust ? gd_share_new(s, trust) : NULL;
    if (folders) gd_share_serve(folders);
    gd_av_t *av = gd_av_new && n && trust ? gd_av_new(s, trust) : NULL;
    if (av) gd_av_serve(av);
    if (gd_cast_new && n && trust && (s->cast = gd_cast_new(s, trust))) gd_cast_serve(s->cast);
    if (gd_link_new && n && trust && (s->link = gd_link_new(s, trust))) gd_link_serve(s->link);
    if (gd_screen_new && n && trust && (s->screen = gd_screen_new(s, trust))) gd_screen_serve(s->screen);
    gd_call_t *call = gd_call_new && n && trust ? gd_call_new(s, trust) : NULL;
    if (call && s->chat && gd_chat_people) gd_call_people(call, gd_chat_people(s->chat));
    if (call) gd_call_serve(call);
    s->call = call;
    if (gd_node_new && n && trust && (s->node = gd_node_new(s, trust))) gd_node_serve(s->node);
    if (gd_chat_mail_start && s->chat && s->node) gd_chat_mail_start(s->chat, s->node);
    add_net(s);
    if (gd_clip_new && n && trust) gd_clip_new(s, trust);
    const gd_people_t people = s->chat && gd_chat_people ? gd_chat_people(s->chat) : (gd_people_t){0};
    if (gd_face_new && n && trust) s->face = gd_face_new(s, trust, people);
    if (n) s->friends = gd_friends_new(s, revoke_friend); /* last: it may tell of a change at once */
    return s;
}

void gd_services_free(gd_services_t *s) {
    if (!s) return;
    gd_sync_t *sync = s->sync;
    s->sync = NULL;
    s->chat = NULL;
    s->remote = NULL;
    s->call = NULL;
    s->cast = NULL;
    s->link = NULL;
    s->screen = NULL;
    s->node = NULL;
    s->net = NULL;
    s->face = NULL;
    gd_friends_t *friends = s->friends;
    s->friends = NULL;
    for (size_t i = s->count; i-- > 0;) {
        if (s->ops[i].stop) s->ops[i].stop(s->self[i]);
    }
    if (sync) gd_sync_free(sync); /* after the chat, whose last change may still tell it */
    gd_friends_free(friends);
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

static size_t find(const gd_services_t *s, const char *name) {
    size_t i = 0;
    while (i < s->count && strcmp(s->ops[i].name, name) != 0) ++i;
    return i;
}

bool gd_services_add(gd_services_t *s, const gd_service_ops_t *ops, void *self) {
    static const char *const taken[] = {"ticket", "state", "prompt", "friend"};
    size_t len = ops && ops->name ? strlen(ops->name) : 0;
    if (!s || len == 0 || len > 15 || strspn(ops->name, "abcdefghijklmnopqrstuvwxyz") != len ||
        s->count >= GD_SERVICES_MAX || find(s, ops->name) < s->count) {
        return false;
    }
    for (size_t i = 0; i < sizeof(taken) / sizeof(taken[0]); ++i) {
        if (strcmp(ops->name, taken[i]) == 0) return false;
    }
    s->ops[s->count] = *ops;
    s->self[s->count++] = self;
    return true;
}

tr_nearby_t *gd_services_nearby(const gd_services_t *s) { return s->n; }

gd_cast_t *gd_services_cast(gd_services_t *s) { return s->cast; }

gd_node_t *gd_services_node(gd_services_t *s) { return s->node; }

gd_net_t *gd_services_net(gd_services_t *s) { return s->net; }

gd_face_t *gd_services_face_of(gd_services_t *s) { return s->face; }

void gd_services_screen_probe(gd_services_t *s, bool (*fn)(void *user), void *user) {
    if (s && s->link) gd_link_screen_probe(s->link, fn, user);
}

void gd_services_still(gd_services_t *s, gd_still_fn fn, void *user) {
    if (s && s->screen) gd_screen_source(s->screen, fn, user);
}

bool gd_services_picture(gd_services_t *s, const char *channel, gd_picture_fn fn, void *user) {
    return s && s->screen && gd_screen_picture(s->screen, channel, fn, user);
}

bool gd_services_chat_media(gd_services_t *s, const char *contact, const char *message, gd_chat_media_fn fn,
                            void *user) {
    return s && s->chat && gd_chat_media_read && gd_chat_media_read(s->chat, contact, message, fn, user);
}

void gd_services_web_dir(gd_services_t *s, const char *dir) {
    if (s && s->cast) gd_cast_web(s->cast, dir);
}

void gd_services_changed(gd_services_t *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    s->version++;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->mu);
    gd_chat_t *chat = s->chat;
    gd_sync_t *sync = s->sync;
    if (chat) gd_chat_devices_changed(chat); /* also how it learns of a device that appeared */
    if (sync) gd_sync_changed(sync);
    gd_friends_changed(s->friends);
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool gd_services_wait(gd_services_t *s, uint64_t since, int timeout_ms, bool (*stopping)(void *), void *user) {
    int64_t end = now_ms() + timeout_ms;
    pthread_mutex_lock(&s->mu);
    bool room = s->version != since || s->waiting < GD_SERVICES_WAITING_MAX;
    if (room) s->waiting++;
    while (room && s->version == since && now_ms() < end) {
        pthread_mutex_unlock(&s->mu);
        bool stop = stopping && stopping(user);
        pthread_mutex_lock(&s->mu);
        if (stop) break;
        if (s->version != since) break;
        int64_t until = now_ms() + SLICE_MS < end ? now_ms() + SLICE_MS : end;
        struct timespec ts = {.tv_sec = until / 1000, .tv_nsec = until % 1000 * 1000000};
        pthread_cond_timedwait(&s->cond, &s->mu, &ts);
    }
    if (room) s->waiting--;
    pthread_mutex_unlock(&s->mu);
    return room;
}

/* ---- state ---- */

static void add_code(tr_jb_t *jb, const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1] = "";
    (void)tr_nearby_code(id, code);
    tr_jb_kv_str(jb, "code", code);
}

static void add_device(gd_friends_t *who, tr_jb_t *jb, const char *id, const char *name, const char *type, const char *form,
                       const char *relation, bool online, bool remote, const char *route, const char *through) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", id);
    add_code(jb, id);
    tr_jb_kv_str(jb, "name", name);
    tr_jb_kv_str(jb, "type", type);
    tr_jb_kv_str(jb, "form", form); /* "tv" when announced, else empty */
    tr_jb_kv_str(jb, "relation", relation);
    tr_jb_kv_bool(jb, "online", online);
    tr_jb_kv_bool(jb, "remote", remote);
    tr_jb_kv_str(jb, "route", route); /* R10; "" when not in reach */
    tr_jb_kv_str(jb, "through", through); /* who passes on, or "" */
    gd_friends_device(who, jb, id);
    tr_jb_obj_end(jb);
}

static bool listed(const tr_nearby_device_t *list, size_t count, const char *id) {
    size_t i = 0;
    while (i < count && strcmp(list[i].id, id) != 0) ++i;
    return i < count;
}

/* A friend of which a device is there is listed with those. */
static bool there(const tr_nearby_device_t *list, size_t count, const tr_nearby_friend_t *f) {
    bool yes = listed(list, count, f->id);
    for (size_t i = 0; !yes && f->card && i < f->card->count; ++i) yes = listed(list, count, f->card->devices[i]);
    return yes;
}

/* R10: the way to a device that is there. */
static const char *route_of(gd_services_t *s, const tr_nearby_device_t *d) {
    if (d->via_bluetooth) return "bluetooth";
    if (d->via_direct) return "direct";
    if (d->via_tailnet) return "tailnet";
    if (!d->via_reach) return "lan";
    if (d->through[0]) return "node";
    return tr_reach_is_wan && tr_reach_is_wan(s->n, d->id) ? "internet" : "router";
}

/* The devices that are there, then the own ones and friends that are not. */
static void add_devices(gd_services_t *s, tr_jb_t *jb) {
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    tr_nearby_friend_t friends[TR_NEARBY_FRIENDS_MAX];
    gd_friends_t *who = s->friends;
    size_t count = tr_nearby_devices(s->n, devices, TR_NEARBY_DEVICES_MAX);
    size_t paired_count = tr_nearby_trust_list(s->trust, paired);
    size_t friend_count = tr_nearby_friends_list(tr_nearby_friends_of(s->n), friends);
    tr_jb_kv_arr_begin(jb, "devices");
    for (size_t i = 0; i < count; ++i) {
        tr_nearby_friend_t f = {0};
        bool is_friend = !devices[i].paired && devices[i].friend_ &&
                         tr_nearby_friends_find(tr_nearby_friends_of(s->n), devices[i].id, &f);
        add_device(who, jb, devices[i].id, devices[i].name, devices[i].type,
                   devices[i].tv ? "tv" : "", devices[i].paired ? "own" : devices[i].friend_ ? "friend" : "stranger", true,
                   is_friend && f.remote,
                   route_of(s, &devices[i]), devices[i].through);
    }
    for (size_t i = 0; i < paired_count; ++i) {
        if (listed(devices, count, paired[i].id)) continue;
        add_device(who, jb, paired[i].id, paired[i].name, paired[i].type, "", "own", false, false, "", "");
    }
    for (size_t i = 0; i < friend_count; ++i) {
        if (there(devices, count, &friends[i]) || tr_nearby_trust_find(s->trust, friends[i].id, NULL)) continue;
        add_device(who, jb, friends[i].id, friends[i].name, friends[i].type, "", "friend", false, friends[i].remote, "",
                   "");
    }
    tr_jb_arr_end(jb);
    gd_friends_state(who, jb, devices, count);
    tr_nearby_friends_list_free(friends, friend_count);
    OPENSSL_cleanse(paired, sizeof(paired));
}

/* Bluetooth without a network: the adapter and what the owner chose. */
static void add_ble(gd_services_t *s, tr_jb_t *jb) {
    tr_ble_state_t st = tr_nearby_ble_state ? tr_nearby_ble_state(s->n) : TR_BLE_UNAVAILABLE;
    tr_jb_kv_obj_begin(jb, "ble");
    tr_jb_kv_str(jb, "state", st == TR_BLE_READY ? "ready" : st == TR_BLE_OFF ? "off" : "unavailable");
    tr_jb_kv_bool(jb, "on", !tr_nearby_trust_bluetooth || !s->trust || tr_nearby_trust_bluetooth(s->trust));
    tr_jb_obj_end(jb);
}

static void add_prompts(gd_services_t *s, tr_jb_t *jb) {
    static const char *const relations[] = {"stranger", "friend", "own"};
    tr_nearby_prompt_t list[TR_NEARBY_PROMPTS_MAX];
    size_t count = tr_nearby_prompts(s->n, list, TR_NEARBY_PROMPTS_MAX);
    tr_jb_kv_arr_begin(jb, "prompts");
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_prompt_t *p = &list[i];
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", p->id);
        tr_jb_kv_str(jb, "service", p->service);
        tr_jb_kv_str(jb, "device", p->peer_id);
        add_code(jb, p->peer_id);
        tr_jb_kv_str(jb, "name", p->name);
        tr_jb_kv_str(jb, "user", p->user);
        tr_jb_kv_str(jb, "type", p->type);
        tr_jb_kv_str(jb, "form", p->form);
        tr_jb_kv_str(jb, "relation", relations[(unsigned)p->relation % 3]);
        tr_jb_kv_str(jb, "args", p->args); /* JSON text, as the other device sent it */
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

void gd_services_state(gd_services_t *s, tr_jb_t *jb) {
    pthread_mutex_lock(&s->mu);
    uint64_t version = s->version; /* read first: a change while building is told again */
    pthread_mutex_unlock(&s->mu);
    tr_jb_obj_begin(jb);
    tr_jb_kv_uint(jb, "version", version);
    tr_jb_kv_obj_begin(jb, "self");
    tr_jb_kv_str(jb, "name", tr_nearby_name(s->n));
    add_code(jb, tr_nearby_id(s->n));
    gd_services_face_kv(s, jb, NULL);
    tr_jb_obj_end(jb);
    add_ble(s, jb);
    add_devices(s, jb);
    add_prompts(s, jb);
    tr_jb_kv_obj_begin(jb, "services");
    for (size_t i = 0; i < s->count; ++i) {
        tr_jb_kv_obj_begin(jb, s->ops[i].name);
        if (s->ops[i].state) s->ops[i].state(s->self[i], jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_obj_end(jb);
    tr_jb_obj_end(jb);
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

bool gd_services_answer(gd_services_t *s, const char *prompt_id, bool accept) {
    tr_nearby_prompt_t list[TR_NEARBY_PROMPTS_MAX];
    size_t count = tr_nearby_prompts(s->n, list, TR_NEARBY_PROMPTS_MAX), i = 0;
    while (i < count && strcmp(list[i].id, prompt_id) != 0) ++i;
    if (!tr_nearby_prompt_answer(s->n, prompt_id, accept)) return false;
    /* "Block" is the no of a chat request: it holds for the next ones too. */
    if (!accept && i < count && s->chat && strcmp(list[i].service, "chat") == 0 &&
        list[i].relation == TR_NEARBY_STRANGER) {
        gd_chat_block(s->chat, list[i].peer_id, list[i].name);
        gd_services_changed(s);
    }
    return true;
}

int gd_services_prompt(gd_services_t *s, const tr_jv_t *body, char *err, size_t err_cap) {
    const char *id = whole(tr_jv_get(body, "id"));
    const tr_jv_t *accept = tr_jv_get(body, "accept");
    if (!id[0] || !tr_jv_is_bool(accept)) return fail(400, "Invalid request.", err, err_cap);
    if (!gd_services_answer(s, id, tr_jv_bool(accept, false))) {
        return fail(404, "That request has ended.", err, err_cap);
    }
    gd_services_changed(s);
    return 200;
}

int gd_services_friend(gd_services_t *s, const tr_jv_t *body, char *err, size_t err_cap) {
    gd_friends_t *friends = s->friends;
    if (!friends) return fail(503, "Friends are not available.", err, err_cap);
    return gd_friends_action(friends, body, err, err_cap);
}

/* "link/bluetooth-on" powers the adapter, "link/bluetooth" stores the owner's switch. */
static int bluetooth_action(gd_services_t *s, const char *action, const tr_jv_t *body, char *err, size_t err_cap) {
    if (!strcmp(action, "bluetooth-on")) {
        if (!tr_nearby_ble_set_powered || !tr_nearby_ble_set_powered(s->n, true)) {
            return fail(409, "Bluetooth could not be turned on.", err, err_cap);
        }
    } else {
        const tr_jv_t *on = tr_jv_get(body, "on");
        if (!tr_jv_is_bool(on)) return fail(400, "Invalid request.", err, err_cap);
        if (!tr_nearby_trust_set_bluetooth || !s->trust ||
            !tr_nearby_trust_set_bluetooth(s->trust, tr_jv_bool(on, false))) {
            return fail(503, "This setting could not be saved.", err, err_cap);
        }
        if (tr_nearby_ble_wake) tr_nearby_ble_wake(s->n);
    }
    gd_services_changed(s);
    return 200;
}

int gd_services_action(gd_services_t *s, const char *service, const char *action, const tr_jv_t *body,
                       tr_jb_t *out, char *err, size_t err_cap) {
    if (tr_jv_is_obj(body) && !strcmp(service, "link") &&
        (!strcmp(action, "bluetooth") || !strcmp(action, "bluetooth-on"))) {
        return bluetooth_action(s, action, body, err, err_cap);
    }
    size_t i = find(s, service), len = strlen(action);
    if (i >= s->count || !s->ops[i].action || len == 0 || len > 31 ||
        strspn(action, "abcdefghijklmnopqrstuvwxyz0123456789-_") != len) {
        return fail(404, "Endpoint not implemented", err, err_cap);
    }
    if (!tr_jv_is_obj(body)) return fail(400, "Invalid request.", err, err_cap);
    return s->ops[i].action(s->self[i], action, body, out, err, err_cap);
}
