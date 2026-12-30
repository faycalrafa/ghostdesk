#include "gd_can.h"

#include "gd_ways.h"
#include "input/tr_uinput_remote.h"
#include "net/gd_net.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SERVICE "can"
#define TTL_MS 60000
#define QUIET_MS 15000
#define PINGS_MAX 5
#define ASK_PINGS 3
#define PING_GAP_MS 200
#define RESUME_WAIT_MS 4000

#pragma weak gd_call_can_ring
#pragma weak gd_services_has_still
#pragma weak gd_services_live_busy
#pragma weak tr_uinput_remote_unavailable_reason

bool gd_call_can_ring(void);
bool gd_services_has_still(gd_services_t *s);
bool gd_services_live_busy(gd_services_t *s);

typedef struct {
    bool used, asking;
    char id[TR_NEARBY_ID_LEN + 1];
    char channel[17];
    tr_nearby_channel_t *ch;
    gd_can_answer_t ans;
    int sent, got;
    int64_t sent_at[ASK_PINGS];
    int rtts[ASK_PINGS];
} can_slot_t;

typedef struct {
    tr_nearby_channel_t *ch;
    int pongs;
} can_in_t;

struct gd_can {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_mutex_t mu;
    bool stopping;
    can_slot_t slots[TR_NEARBY_DEVICES_MAX];
    can_in_t in[16];
};

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static can_slot_t *find_slot(gd_can_t *c, const char *id) {
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        if (c->slots[i].used && strcmp(c->slots[i].id, id) == 0) return &c->slots[i];
    }
    return NULL;
}

static can_slot_t *slot_for_ch(gd_can_t *c, const tr_nearby_channel_t *ch) {
    const char *cid = tr_nearby_channel_id(ch);
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        if (c->slots[i].used && (c->slots[i].ch == ch || strcmp(c->slots[i].channel, cid) == 0)) return &c->slots[i];
    }
    return NULL;
}

static int median3(int *v, int n) {
    if (n <= 0) return -1;
    int a[ASK_PINGS];
    for (int i = 0; i < n; ++i) a[i] = v[i];
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (a[j] < a[i]) { int t = a[i]; a[i] = a[j]; a[j] = t; }
        }
    }
    return a[n / 2];
}

static void send_ping(can_slot_t *s, int n) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "ping");
    tr_jb_kv_int(&jb, "n", n);
    tr_jb_obj_end(&jb);
    s->sent_at[n] = now_ms();
    s->sent = n + 1;
    (void)tr_nearby_channel_json(s->ch, &jb);
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_can_t *c = user;
    if (ask->relation == TR_NEARBY_STRANGER) {
        *reason = "unpaired";
        return TR_NEARBY_TURN_AWAY;
    }
    if (ask->relation == TR_NEARBY_FRIEND && !tr_nearby_friends_find(tr_nearby_friends_of(c->n), ask->id, NULL)) {
        *reason = "hidden";
        return TR_NEARBY_TURN_AWAY;
    }
    bool control = !tr_uinput_remote_unavailable_reason || !tr_uinput_remote_unavailable_reason();
    bool picture = gd_services_has_still && gd_services_has_still(c->services);
    bool live = gd_call_can_ring && gd_call_can_ring();
    bool busy = gd_services_live_busy && gd_services_live_busy(c->services);
    tr_jb_t jb;
    tr_jb_init(&jb, 160);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "app", GHOSTDESK_VERSION);
    tr_jb_kv_bool(&jb, "control", control);
    tr_jb_kv_bool(&jb, "picture", picture);
    tr_jb_kv_bool(&jb, "live", live);
    tr_jb_kv_bool(&jb, "busy", busy);
    tr_jb_obj_end(&jb);
    free(*answer_args);
    *answer_args = tr_jb_take(&jb, NULL);
    return TR_NEARBY_LET_IN;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_can_t *c = user;
    (void)ask;
    if (tr_nearby_channel_incoming(ch)) {
        pthread_mutex_lock(&c->mu);
        for (size_t i = 0; i < 16; ++i) {
            if (!c->in[i].ch) { c->in[i] = (can_in_t){.ch = ch}; break; }
        }
        pthread_mutex_unlock(&c->mu);
        return;
    }
    pthread_mutex_lock(&c->mu);
    can_slot_t *s = slot_for_ch(c, ch);
    if (s) {
        s->ch = ch;
        s->ans.old = false;
        s->ans.at_ms = now_ms();
        s->ans.control = tr_jv_bool(tr_jv_get(answer_args, "control"), true);
        s->ans.picture = tr_jv_bool(tr_jv_get(answer_args, "picture"), true);
        s->ans.live = tr_jv_bool(tr_jv_get(answer_args, "live"), true);
        s->ans.busy = tr_jv_bool(tr_jv_get(answer_args, "busy"), false);
        snprintf(s->ans.app, sizeof(s->ans.app), "%s", tr_jv_str(tr_jv_get(answer_args, "app"), ""));
        s->sent = s->got = 0;
        send_ping(s, 0);
    }
    pthread_mutex_unlock(&c->mu);
    if (s) gd_services_changed(c->services);
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_can_t *c = user;
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *v = tr_json_parse((const char *)data, len);
    if (!v) return;
    const char *t = tr_jv_str(tr_jv_get(v, "t"), "");
    int64_t n = tr_jv_i64(tr_jv_get(v, "n"), -1);
    if (tr_nearby_channel_incoming(ch)) {
        if (strcmp(t, "ping") == 0) {
            bool reply = false;
            pthread_mutex_lock(&c->mu);
            for (size_t i = 0; i < 16; ++i) {
                if (c->in[i].ch == ch && c->in[i].pongs < PINGS_MAX) {
                    c->in[i].pongs++;
                    reply = true;
                    break;
                }
            }
            pthread_mutex_unlock(&c->mu);
            if (reply) {
                tr_jb_t jb;
                tr_jb_init(&jb, 64);
                tr_jb_obj_begin(&jb);
                tr_jb_kv_str(&jb, "t", "pong");
                tr_jb_kv_int(&jb, "n", n);
                tr_jb_obj_end(&jb);
                (void)tr_nearby_channel_json(ch, &jb);
            }
        }
        tr_json_free(v);
        return;
    }
    bool done = false;
    int next = -1;
    if (strcmp(t, "pong") == 0 && n >= 0 && n < ASK_PINGS) {
        pthread_mutex_lock(&c->mu);
        can_slot_t *s = slot_for_ch(c, ch);
        if (s && s->asking && n < s->sent) {
            s->rtts[s->got++] = (int)(now_ms() - s->sent_at[n]);
            s->ans.rtt_ms = median3(s->rtts, s->got);
            if (s->sent < ASK_PINGS) next = s->sent;
            else done = true;
        }
        pthread_mutex_unlock(&c->mu);
    }
    tr_json_free(v);
    if (next >= 0) {
        struct timespec ts = {.tv_sec = 0, .tv_nsec = PING_GAP_MS * 1000000L};
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&c->mu);
        can_slot_t *s = slot_for_ch(c, ch);
        if (s && s->ch == ch && s->asking) send_ping(s, next);
        pthread_mutex_unlock(&c->mu);
    } else if (done) {
        tr_nearby_channel_close(ch, "ended");
    }
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_can_t *c = user;
    bool changed = false;
    pthread_mutex_lock(&c->mu);
    if (tr_nearby_channel_incoming(ch)) {
        for (size_t i = 0; i < 16; ++i) {
            if (c->in[i].ch == ch) c->in[i].ch = NULL;
        }
    } else {
        can_slot_t *s = slot_for_ch(c, ch);
        if (s) {
            s->asking = false;
            s->ch = NULL;
            s->channel[0] = '\0';
            if (reason && strcmp(reason, "unavailable") == 0) {
                s->ans = (gd_can_answer_t){.control = true, .picture = true, .live = true, .old = true,
                                           .rtt_ms = -1, .at_ms = now_ms()};
            }
            changed = true;
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (changed) gd_services_changed(c->services);
}

bool gd_can_ask(gd_can_t *c, const char *device) {
    if (!c || !device || strlen(device) != TR_NEARBY_ID_LEN) return false;
    /* a device that is neither ours nor a friend's always refuses */
    if (!tr_nearby_trust_find(c->trust, device, NULL) && !tr_nearby_friends_find(tr_nearby_friends_of(c->n), device, NULL)) return false;
    int64_t now = now_ms();
    pthread_mutex_lock(&c->mu);
    can_slot_t *s = find_slot(c, device);
    if (s && (s->asking || (s->ans.at_ms && now - s->ans.at_ms < TTL_MS))) {
        pthread_mutex_unlock(&c->mu);
        return true;
    }
    if (!s) {
        for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
            if (!c->slots[i].used || (!c->slots[i].asking && now - c->slots[i].ans.at_ms >= TTL_MS)) {
                s = &c->slots[i];
                break;
            }
        }
    }
    if (!s) { pthread_mutex_unlock(&c->mu); return false; }
    *s = (can_slot_t){.used = true, .asking = true, .ans = {.control = true, .picture = true, .live = true, .rtt_ms = -1}};
    snprintf(s->id, sizeof(s->id), "%s", device);
    char cid[17], err[160]; /* with the lock held: the answer must find its channel */
    bool ok = tr_nearby_channel_open(c->n, device, SERVICE, "{\"v\":1}", NULL, cid, err, sizeof(err));
    if (ok) snprintf(s->channel, sizeof(s->channel), "%s", cid);
    else s->asking = false;
    pthread_mutex_unlock(&c->mu);
    return ok;
}

bool gd_can_of(gd_can_t *c, const char *device, gd_can_answer_t *out) {
    if (!c || !device || !out) return false;
    int64_t now = now_ms();
    bool ok = false;
    pthread_mutex_lock(&c->mu);
    const can_slot_t *s = find_slot(c, device);
    if (s && s->ans.at_ms && now - s->ans.at_ms < TTL_MS) {
        *out = s->ans;
        ok = true;
    }
    pthread_mutex_unlock(&c->mu);
    return ok;
}

static void state(void *self, tr_jb_t *jb) {
    gd_can_t *c = self;
    int64_t now = now_ms();
    gd_can_answer_t ans[TR_NEARBY_DEVICES_MAX];
    char ids[TR_NEARBY_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count = 0;
    pthread_mutex_lock(&c->mu);
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        if (!c->slots[i].used || !c->slots[i].ans.at_ms || now - c->slots[i].ans.at_ms >= TTL_MS) continue;
        snprintf(ids[count], sizeof(ids[count]), "%s", c->slots[i].id);
        ans[count++] = c->slots[i].ans;
    }
    pthread_mutex_unlock(&c->mu);
    tr_jb_kv_arr_begin(jb, "devices");
    gd_net_t *net = gd_services_net(c->services);
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", ids[i]);
        tr_jb_kv_str(jb, "app", ans[i].app);
        tr_jb_kv_bool(jb, "control", ans[i].control);
        tr_jb_kv_bool(jb, "picture", ans[i].picture);
        tr_jb_kv_bool(jb, "live", ans[i].live);
        tr_jb_kv_bool(jb, "busy", ans[i].busy);
        tr_jb_kv_bool(jb, "old", ans[i].old);
        tr_jb_kv_int(jb, "rtt", ans[i].rtt_ms);
        tr_jb_kv_int(jb, "at", ans[i].at_ms);
        gd_ways_json(c->n, net, ids[i], jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

static int action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_can_t *c = self;
    (void)out;
    if (strcmp(what, "look") != 0) {
        snprintf(err, cap, "Endpoint not implemented");
        return 404;
    }
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    if (strlen(id) != TR_NEARBY_ID_LEN) {
        snprintf(err, cap, "Invalid request.");
        return 400;
    }
    if (!gd_can_ask(c, id)) {
        snprintf(err, cap, "This device is not in reach.");
        return 404;
    }
    return 200;
}

static void stop(void *self) {
    gd_can_t *c = self;
    pthread_mutex_destroy(&c->mu);
    free(c);
}

gd_can_t *gd_can_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_can_t *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->services = s;
    c->n = gd_services_nearby(s);
    c->trust = trust;
    pthread_mutex_init(&c->mu, NULL);
    const gd_service_ops_t ops = {.name = SERVICE, .state = state, .action = action, .stop = stop};
    if (gd_services_add(s, &ops, c)) return c;
    stop(c);
    return NULL;
}

/* The nearby engine asks before it offers files: can this device go on with a transfer (R27)? */
static bool can_resume(void *user, const char *device) {
    gd_can_t *c = user;
    gd_can_answer_t a;
    if (!gd_can_ask(c, device)) return false;
    for (int waited = 0; waited < RESUME_WAIT_MS; waited += 50) {
        if (gd_can_of(c, device, &a)) {
            int major = 0, minor = 0;
            return !a.old && sscanf(a.app, "%d.%d", &major, &minor) == 2 && (major > 3 || (major == 3 && minor >= 6));
        }
        pthread_mutex_lock(&c->mu);
        const can_slot_t *s = find_slot(c, device);
        const bool asking = s && s->asking;
        pthread_mutex_unlock(&c->mu);
        if (!asking) return false;
        nanosleep(&(struct timespec){.tv_nsec = 50 * 1000000L}, NULL);
    }
    return false;
}

void gd_can_serve(gd_can_t *c) {
    const tr_nearby_service_t svc = {.name = SERVICE, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                     .on_close = on_close, .user = c, .quiet_ms = QUIET_MS};
    if (!tr_nearby_service_add(c->n, &svc)) fprintf(stderr, "Can: the service could not be added\n");
    tr_nearby_set_resume_hook(c->n, can_resume, c);
}
