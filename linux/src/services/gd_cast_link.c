#include "gd_cast_internal.h"

#include "nearby/tr_nearby_text.h"
#include "tr_proc.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What a cast says and hears: the channels between the devices and the pages of the receivers. */

/* What both the channels and the pages are told. */
static void add_clock(const gd_cast_t *c, tr_jb_t *jb) {
    tr_jb_kv_str(jb, "t", "clock");
    tr_jb_kv_bool(jb, "playing", c->clock.playing);
    tr_jb_kv_int(jb, "pos", gd_cast_clock_pos(&c->clock, gd_cast_now()));
    tr_jb_kv_int(jb, "dur", c->clock.dur);
}

static void send_clock(const gd_cast_t *c, tr_nearby_channel_t *ch) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    add_clock(c, &jb);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

void gd_cast_tell(gd_cast_t *c) {
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i)
        if (c->recv[i].ch) send_clock(c, c->recv[i].ch);
    c->told = gd_cast_now();
}

/* ---- the server's callbacks ---- */

bool gd_cast_on_asset(void *user, const char *name, const void **data, size_t *len) {
    static const char *const names[ASSETS] = {"", "cast.css", "cast.js", "ghost.js", "ghost.css",
                                              "hls.light.min.js"};
    const gd_cast_t *c = user; /* the files do not change while the server lives */
    for (size_t i = 0; i < ASSETS; ++i) {
        if (strcmp(name, names[i]) != 0 || !c->asset[i].data) continue;
        *data = c->asset[i].data;
        *len = c->asset[i].len;
        return true;
    }
    return false;
}

static recv_t *at_place(gd_cast_t *c, unsigned place) {
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i)
        if (c->recv[i].used && c->recv[i].http == (int)place) return &c->recv[i];
    return NULL;
}

static void put_off(recv_t *r) {
    r->until = gd_cast_now() + (r->hidden ? PAGE_HIDDEN_MS : PAGE_GONE_MS);
}

/* Its page spoke. */
static void seen(recv_t *r) {
    put_off(r);
    if (strcmp(r->state, "waiting") == 0) snprintf(r->state, sizeof(r->state), "loading");
}

size_t gd_cast_on_clock(void *user, unsigned place, char *json, size_t cap) {
    gd_cast_t *c = user;
    pthread_mutex_lock(&c->mu);
    recv_t *r = at_place(c, place);
    if (r && !r->closed) seen(r);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    add_clock(c, &jb);
    tr_jb_kv_str(&jb, "title", c->title);
    tr_jb_kv_str(&jb, "kind", c->kind);
    tr_jb_kv_str(&jb, "mime", c->mime);
    tr_jb_kv_bool(&jb, "live", c->live);
    tr_jb_kv_bool(&jb, "stop", !r || r->closed || c->phase != CASTING);
    tr_jb_obj_end(&jb);
    pthread_mutex_unlock(&c->mu);
    size_t len = 0;
    char *text = tr_jb_take(&jb, &len);
    if (!text || len > cap) len = 0;
    if (len) memcpy(json, text, len);
    free(text);
    return len;
}

/* A state or a command of a receiver, from its page or its channel. With the lock held; true
 * when what the hub shows changed. */
static bool heard(gd_cast_t *c, recv_t *r, const tr_jv_t *root) {
    static const char *const known[] = {"loading", "playing", "paused", "ended", "format", "lost"};
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    const int64_t pos = tr_jv_i64(tr_jv_get(root, "pos"), -1), now = gd_cast_now();
    if (c->phase != CASTING || r->closed) return false;
    if (strcmp(t, "bye") == 0) { /* its page is being closed */
        gd_cast_leave(c, r, "left", 0);
        return true;
    }
    if (strcmp(t, "cmd") == 0) {
        const char *what = tr_jv_str(tr_jv_get(root, "do"), "");
        if (strcmp(what, "stop") == 0) gd_cast_end(c, "", "");
        else if (gd_cast_clock_do(&c->clock, what, pos, now)) gd_cast_tell(c);
        else return false;
        return true;
    }
    if (strcmp(t, "state") != 0) return false;
    r->hidden = tr_jv_bool(tr_jv_get(root, "hidden"), false);
    put_off(r);
    const char *at = tr_jv_str(tr_jv_get(root, "at"), "");
    size_t i = 0;
    while (i < sizeof(known) / sizeof(known[0]) && strcmp(at, known[i]) != 0) ++i;
    if (i == sizeof(known) / sizeof(known[0])) return false;
    bool changed = strcmp(r->state, known[i]) != 0, told = false;
    snprintf(r->state, sizeof(r->state), "%s", known[i]);
    const int64_t dur = tr_jv_i64(tr_jv_get(root, "dur"), 0);
    if (dur > 0 && dur < (1ll << 50) && !c->live && !c->clock.dur) c->clock.dur = dur, changed = told = true;
    if (!c->clock.started && strcmp(at, "playing") == 0) {
        c->clock.started = true;
        c->clock.at = now;
        told = true;
    }
    if (changed && strcmp(at, "ended") == 0 && c->clock.playing) {
        (void)gd_cast_clock_do(&c->clock, "pause", 0, now);
        told = true;
    }
    if (told) gd_cast_tell(c);
    return changed;
}

void gd_cast_on_state(void *user, unsigned place, const char *body, size_t len) {
    gd_cast_t *c = user;
    tr_jv_t *root = tr_json_parse(body, len);
    bool changed = false;
    pthread_mutex_lock(&c->mu);
    recv_t *r = at_place(c, place);
    if (r && !r->closed) {
        seen(r);
        changed = heard(c, r, root);
    }
    pthread_mutex_unlock(&c->mu);
    tr_json_free(root);
    if (changed) gd_services_changed(c->services);
}

/* ---- the channels ---- */

static bool hex_token(const char *s) {
    return strlen(s) == GD_CAST_TOKEN_LEN && strspn(s, "0123456789abcdef") == GD_CAST_TOKEN_LEN;
}

static bool args_ok(const tr_jv_t *args) {
    const int64_t port = tr_jv_i64(tr_jv_get(args, "port"), 0);
    const char *title = tr_jv_str(tr_jv_get(args, "title"), ""), *kind = tr_jv_str(tr_jv_get(args, "kind"), "");
    return port >= 1 && port <= 65535 && hex_token(tr_jv_str(tr_jv_get(args, "token"), "")) && title[0] &&
           strlen(title) <= 200 &&
           (strcmp(kind, "video") == 0 || strcmp(kind, "audio") == 0 || strcmp(kind, "image") == 0);
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask_, const char **reason,
                                 char **answer_args) {
    gd_cast_t *c = user;
    (void)answer_args;
    size_t used = 0;
    pthread_mutex_lock(&c->mu);
    for (size_t i = 0; i < SHOWN_MAX; ++i) used += c->shown[i].used;
    pthread_mutex_unlock(&c->mu);
    if (ask_->relation == TR_NEARBY_STRANGER) *reason = "unpaired";
    else if (!args_ok(ask_->args)) *reason = "invalid";
    else if (used >= SHOWN_MAX) *reason = "full";
    if (*reason) return TR_NEARBY_TURN_AWAY;
    return ask_->relation == TR_NEARBY_OWN ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}

/* A device that casts to here. Returns why not, or NULL. The address is the one of this
 * connection, never one from the message. */
static const char *admit(gd_cast_t *c, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *a) {
    if (!args_ok(a->args)) return "invalid";
    /* Checked again: the owner may have changed their mind since judge(). */
    if (a->relation == TR_NEARBY_OWN ? !tr_nearby_trust_find(c->trust, a->id, NULL)
                                     : !tr_nearby_friends_find(tr_nearby_friends_of(c->n), a->id, NULL)) {
        return "permission";
    }
    shown_t *s = NULL;
    for (size_t i = 0; !s && i < SHOWN_MAX; ++i)
        if (!c->shown[i].used) s = &c->shown[i];
    if (!s) return "full";
    char ip[INET_ADDRSTRLEN], host[64];
    if (!a->addr || !inet_ntop(AF_INET, &a->addr, ip, sizeof(ip))) return "unavailable";
    *s = (shown_t){.used = true};
    snprintf(s->url, sizeof(s->url), "http://%s:%u/c/%s/", ip, (unsigned)tr_jv_i64(tr_jv_get(a->args, "port"), 0),
             tr_jv_str(tr_jv_get(a->args, "token"), ""));
    if (!gd_cast_url_ok(s->url, host, sizeof(host))) {
        s->used = false;
        return "unavailable";
    }
    snprintf(s->channel, sizeof(s->channel), "%s", tr_nearby_channel_id(ch));
    snprintf(s->name, sizeof(s->name), "%s", a->name);
    snprintf(s->title, sizeof(s->title), "%s", tr_jv_str(tr_jv_get(a->args, "title"), ""));
    s->ch = tr_nearby_channel_ref(ch);
    return NULL;
}

/* A device asked from here has accepted. */
static const char *accepted(gd_cast_t *c, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *a) {
    for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) {
        recv_t *r = &c->recv[i];
        if (!r->used || r->closed || c->phase != CASTING || r->http < 0 ||
            strcmp(r->channel, tr_nearby_channel_id(ch)) != 0) {
            continue;
        }
        if (!gd_cast_http_bind(c->http, (unsigned)r->http, a->addr)) return "unavailable";
        r->ch = tr_nearby_channel_ref(ch);
        snprintf(r->name, sizeof(r->name), "%s", a->name);
        snprintf(r->state, sizeof(r->state), "waiting");
        r->until = gd_cast_now() + PAGE_WAIT_MS;
        send_clock(c, ch); /* only now does the other side open its player */
        return NULL;
    }
    return "ended";
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *a,
                    const tr_jv_t *answer_args) {
    gd_cast_t *c = user;
    (void)answer_args;
    pthread_mutex_lock(&c->mu);
    const char *why = tr_nearby_channel_incoming(ch) ? admit(c, ch, a) : accepted(c, ch, a);
    pthread_mutex_unlock(&c->mu);
    if (why) tr_nearby_channel_close(ch, why);
    gd_services_changed(c->services);
}

static void launch(const char *url, const char *name, tr_nearby_channel_t *ch) {
#ifdef GHOSTDESK_HEADLESS_ONLY
    (void)ch;
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, shown, sizeof(shown));
    printf("[cast] %s casts to this computer. Open: %s\n", shown, url);
    fflush(stdout);
#else
    (void)name;
    const char *argv[] = {"xdg-open", url, NULL};
    if (tr_proc_spawn_detached(argv, NULL) != 0) tr_nearby_channel_close(ch, "unavailable");
#endif
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_cast_t *c = user;
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *id = tr_nearby_channel_id(ch);
    char url[128] = "", name[64] = "";
    bool changed = false;
    pthread_mutex_lock(&c->mu);
    if (tr_nearby_channel_incoming(ch)) {
        for (size_t i = 0; i < SHOWN_MAX; ++i) {
            shown_t *s = &c->shown[i];
            if (!s->used || s->launched || strcmp(s->channel, id) != 0 ||
                strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "clock") != 0) {
                continue;
            }
            s->launched = true;
            snprintf(url, sizeof(url), "%s", s->url);
            snprintf(name, sizeof(name), "%s", s->name);
        }
    } else {
        for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i)
            if (c->recv[i].used && strcmp(c->recv[i].channel, id) == 0) changed = heard(c, &c->recv[i], root);
    }
    pthread_mutex_unlock(&c->mu);
    tr_json_free(root);
    if (url[0]) launch(url, name, ch);
    explicit_bzero(url, sizeof(url));
    if (changed) gd_services_changed(c->services);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_cast_t *c = user;
    const char *id = tr_nearby_channel_id(ch);
    pthread_mutex_lock(&c->mu);
    if (tr_nearby_channel_incoming(ch)) {
        for (size_t i = 0; i < SHOWN_MAX; ++i) {
            shown_t *s = &c->shown[i];
            if (!s->used || strcmp(s->channel, id) != 0) continue;
            tr_nearby_channel_unref(s->ch);
            explicit_bzero(s, sizeof(*s));
        }
    } else {
        for (size_t i = 0; i < GD_CAST_RECEIVERS; ++i) {
            recv_t *r = &c->recv[i];
            if (!r->used || r->closed || strcmp(r->channel, id) != 0) continue;
            gd_cast_leave(c, r, strcmp(reason, "ended") == 0 ? "left" : reason, 0);
        }
        pthread_cond_signal(&c->cond);
    }
    pthread_mutex_unlock(&c->mu);
    gd_services_changed(c->services);
}

void gd_cast_serve(gd_cast_t *c) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = c, .fast_only = true};
    if (!tr_nearby_service_add(c->n, &service)) fprintf(stderr, "Cast: the service could not be added\n");
}
