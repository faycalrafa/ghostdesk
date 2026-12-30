/* The service `call` (R9): engines on loopback, each with its services. The last test puts two of
 * them behind the route `reach` and pushes datagrams through the bridge. */

#define TR_NEARBY_INTERNAL
#pragma GCC diagnostic ignored "-Wunused-function" /* not all of the chat's helpers are needed */
#include "test_chat_sides.h"

#include "nearby/tr_nearby_guard.h"
#include "net/gd_dir_turn.h"
#include "net/gd_net.h"
#include "services/gd_call.h"

static bool g_fake_net_on, g_fake_has_turn, g_fake_tunnel;
static const char *g_fake_turn_url = "turn:198.51.100.7:3478?transport=udp";
static int g_fake_dir_tok;
gd_net_t *gd_net_new(tr_nearby_t *n, tr_nearby_trust_t *t, void (*c)(void *), void *u) { (void)n; (void)t; (void)c; (void)u; return (gd_net_t *)&g_fake_dir_tok; }
void gd_net_free(gd_net_t *net) { (void)net; }
void gd_net_state(void *self, tr_jb_t *jb) {
    (void)self; tr_jb_kv_obj_begin(jb, "relay"); tr_jb_kv_bool(jb, "tunnel", g_fake_tunnel); tr_jb_obj_end(jb);
}
int gd_net_action(void *self, const char *a, const tr_jv_t *b, tr_jb_t *o, char *e, size_t c) { (void)self; (void)a; (void)b; (void)o; (void)e; (void)c; return 404; }
bool gd_net_on(gd_net_t *net) { (void)net; return g_fake_net_on; }
gd_dir_t *gd_net_dir(gd_net_t *net) { (void)net; return g_fake_net_on ? (gd_dir_t *)&g_fake_dir_tok : NULL; }
bool gd_net_want(gd_net_t *net, const char *id) { (void)net; (void)id; return false; }
void gd_dir_turn_want(gd_dir_t *d) { (void)d; }
size_t gd_dir_turn(gd_dir_t *d, gd_turn_t out[2]) {
    (void)d; if (!g_fake_has_turn) return 0;
    snprintf(out[0].urls, sizeof(out[0].urls), "%s", g_fake_turn_url);
    snprintf(out[0].username, sizeof(out[0].username), "9999999999:0123456789abcdef");
    snprintf(out[0].credential, sizeof(out[0].credential), "cred-ok"); return 1;
}

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

static int svc_act(side_t *s, const char *svc, const char *action, const char *json) {
    char err[320] = ""; tr_jv_t *body = tr_json_parse(json, strlen(json)); assert(body);
    tr_jb_t out; tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, svc, action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]); tr_jb_free(&out); tr_json_free(body); return status;
}
static int call_act(side_t *s, const char *a, const char *j) { return svc_act(s, "call", a, j); }
static int live_act(side_t *s, const char *a, const char *j) { return svc_act(s, "live", a, j); }
static int call_start(side_t *s, const char *contact) {
    char json[64]; snprintf(json, sizeof(json), "{\"contact\":\"%s\"}", contact);
    return call_act(s, "start", json);
}
static int live_start(side_t *s, const char *contact, const char *want) {
    char json[96];
    if (want) snprintf(json, sizeof(json), "{\"contact\":\"%s\",\"want\":\"%s\"}", contact, want);
    else snprintf(json, sizeof(json), "{\"contact\":\"%s\"}", contact);
    return live_act(s, "start", json);
}
/* `svc` ("call" or "live") of the state; the caller frees the whole tree. */
static const tr_jv_t *svc_state(side_t *s, const char *svc, tr_jv_t **root) {
    tr_jb_t jb; tr_jb_init(&jb, 1024); gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL); assert((*root = tr_json_parse(json, strlen(json)))); free(json);
    return tr_jv_get(tr_jv_get(*root, "services"), svc);
}
static const tr_jv_t *call_state(side_t *s, tr_jv_t **root) { return svc_state(s, "call", root); }
static bool svc_has(side_t *s, const char *svc, const char *key, const char *value) {
    tr_jv_t *root; bool yes = strcmp(tr_jv_str(tr_jv_get(svc_state(s, svc, &root), key), ""), value) == 0;
    tr_json_free(root); return yes;
}
static bool has(side_t *s, const char *key, const char *value) { return svc_has(s, "call", key, value); }
static bool is(side_t *s, const char *state) { return has(s, "state", state); }
static bool ended(side_t *s, const char *why) { return is(s, "idle") && has(s, "why", why); }
static bool lis(side_t *s, const char *state) { return svc_has(s, "live", "state", state); }
static bool lended(side_t *s, const char *why) { return lis(s, "idle") && svc_has(s, "live", "why", why); }
static size_t signals(side_t *s) {
    tr_jv_t *root; size_t n = tr_jv_len(tr_jv_get(call_state(s, &root), "signals")); tr_json_free(root); return n;
}
static size_t lines(side_t *s, const char *contact, const char *text) {
    assert(act(s, "open", contact, NULL) == 200); return text ? said(s, text) : having(s, "kind", "call");
}
static void friends(side_t *s, side_t *t) {
    befriend(s, t); befriend(t, s); introduce(s->n, t->n); introduce(t->n, s->n);
}

/* Somebody calls a person who has a phone and a computer. */
static void test_two_devices(void) {
    fresh(&g_a, "ca");
    fresh(&g_b, "cb");
    fresh(&g_c, "cc");
    same_person(&g_b, &g_c);
    friends(&g_a, &g_b);
    friends(&g_a, &g_c);
    introduce(g_b.n, g_c.n);
    introduce(g_c.n, g_b.n);
    assert(act(&g_b, "send", g_a.id, "hi") == 200);
    assert(act(&g_c, "send", g_a.id, "me too") == 200);
    WAIT(threads(&g_a) == 1);
    const char *them = g_b.who;

    assert(call_start(&g_a, "nonsense") == 400);
    assert(call_act(&g_a, "take", "{}") == 409);
    assert(call_start(&g_a, them) == 200);
    assert(is(&g_a, "ringing_out"));
    assert(call_start(&g_a, them) == 409);
    WAIT(is(&g_b, "ringing_in") && is(&g_c, "ringing_in"));
    assert(has(&g_b, "device", g_a.id) && has(&g_b, "contact", g_a.who));
    assert(call_act(&g_b, "signal", "{\"sdp\":{\"type\":\"offer\",\"sdp\":\"x\"}}") == 409);

    assert(call_act(&g_c, "take", "{}") == 200);
    WAIT(is(&g_a, "open") && is(&g_c, "open") && ended(&g_b, "taken"));
    assert(has(&g_a, "device", g_c.id));

    /* Signals come in order and the last 64 are kept. */
    assert(call_act(&g_a, "signal", "{\"sdp\":{\"type\":\"offer\",\"sdp\":\"v=0\\r\\n\"}}") == 200);
    for (int i = 0; i < 70; ++i) {
        char json[128];
        snprintf(json, sizeof(json), "{\"ice\":{\"c\":\"candidate:%d\",\"mid\":\"0\",\"line\":0}}", i);
        assert(call_act(&g_a, "signal", json) == 200);
    }
    assert(call_act(&g_a, "signal", "{\"sdp\":{\"type\":\"nothing\",\"sdp\":\"x\"}}") == 400);
    assert(call_act(&g_a, "signal", "{\"ice\":{\"c\":1}}") == 400);
    tr_jv_t *root;
    const tr_jv_t *list;
    for (;;) {
        list = tr_jv_get(call_state(&g_c, &root), "signals");
        const tr_jv_t *last = tr_jv_at(list, tr_jv_len(list) ? tr_jv_len(list) - 1 : 0);
        if (strcmp(tr_jv_str(tr_jv_get(tr_jv_get(last, "ice"), "c"), ""), "candidate:69") == 0) break;
        tr_json_free(root);
        usleep(1000);
    }
    assert(tr_jv_len(list) == 64);
    for (size_t i = 0; i < 64; ++i) {
        char want[32];
        snprintf(want, sizeof(want), "candidate:%zu", i + 6);
        const tr_jv_t *s = tr_jv_at(list, i);
        assert(strcmp(tr_jv_str(tr_jv_get(tr_jv_get(s, "ice"), "c"), ""), want) == 0);
        assert(i == 0 || tr_jv_i64(tr_jv_get(s, "n"), 0) == tr_jv_i64(tr_jv_get(tr_jv_at(list, i - 1), "n"), 0) + 1);
    }
    tr_json_free(root);

    assert(call_act(&g_c, "media", "{\"mic\":true,\"cam\":false,\"screen\":true,\"w\":1920,\"h\":1080}") == 200);
    for (;;) {
        const tr_jv_t *t = tr_jv_get(call_state(&g_a, &root), "theirs");
        bool got = tr_jv_bool(tr_jv_get(t, "screen"), false) && tr_jv_i64(tr_jv_get(t, "w"), 0) == 1920;
        tr_json_free(root);
        if (got) break;
        usleep(1000);
    }

    /* A third one is told that the line is busy. */
    fresh(&g_e, "ce");
    friends(&g_e, &g_a);
    assert(call_start(&g_e, g_a.id) == 200);
    WAIT(ended(&g_e, "busy"));
    assert(is(&g_a, "open"));

    assert(call_act(&g_a, "end", "{}") == 200);
    WAIT(ended(&g_a, "ended") && ended(&g_c, "ended"));
    assert(signals(&g_a) == 0);
    WAIT(lines(&g_a, them, NULL) == 1 && lines(&g_c, g_a.who, NULL) == 1);
    assert(lines(&g_a, them, "Call · 1 min") == 1);
    assert(lines(&g_e, g_a.id, "No answer") + having(&g_e, "kind", "call") == 2);

    /* Declined on one device: it ends everywhere. */
    assert(call_start(&g_a, them) == 200);
    WAIT(is(&g_b, "ringing_in") && is(&g_c, "ringing_in"));
    assert(call_act(&g_b, "decline", "{}") == 200);
    WAIT(ended(&g_a, "declined") && ended(&g_c, "declined") && ended(&g_b, "declined"));
    assert(lines(&g_b, g_a.who, "Declined call") >= 1);

    /* Nobody answers. */
    assert(call_start(&g_a, them) == 200);
    WAIT(is(&g_b, "ringing_in") && is(&g_c, "ringing_in"));
    gd_call_test_advance(46000);
    WAIT(ended(&g_a, "timeout") && is(&g_b, "idle") && is(&g_c, "idle"));
    /* The declined one and this one. */
    WAIT(lines(&g_a, them, "No answer") == 2 && lines(&g_b, g_a.who, "Missed call") == 1);
    /* The call that one device took reaches the other by sync; no line twice. */
    WAIT(lines(&g_b, g_a.who, NULL) == 3 && lines(&g_c, g_a.who, NULL) == 3);

    /* Without the desktop app nothing rings. */
    gd_call_test_program("/nonexistent");
    assert(call_start(&g_a, them) == 200);
    WAIT(ended(&g_a, "old"));
    gd_call_test_program("/bin/true");

    /* Blocked, and a stranger. */
    assert(act(&g_a, "block", g_e.who, NULL) == 200);
    assert(call_start(&g_e, g_a.id) == 200);
    WAIT(ended(&g_e, "hidden"));
    assert(call_start(&g_a, g_e.who) == 409);
    side_t *stranger = &g_e;
    stop_side(stranger);
    fresh(&g_e, "cs");
    introduce(g_e.n, g_a.n);
    introduce(g_a.n, g_e.n);
    assert(call_start(&g_e, g_a.id) == 200);
    WAIT(ended(&g_e, "unpaired"));
    assert(is(&g_a, "idle"));

    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    stop_side(&g_e);
}

static bool svc_flag(side_t *s, const char *svc, const char *key) {
    tr_jv_t *root; bool yes = tr_jv_bool(tr_jv_get(svc_state(s, svc, &root), key), false); tr_json_free(root); return yes;
}
static bool flag(side_t *s, const char *key) { return svc_flag(s, "call", key); }
static int64_t svc_count(side_t *s, const char *svc, const char *key) {
    tr_jv_t *root; int64_t n = tr_jv_i64(tr_jv_get(svc_state(s, svc, &root), key), -1); tr_json_free(root); return n;
}
static int64_t count_of(side_t *s, const char *key) { return svc_count(s, "call", key); }
static bool may(side_t *s, const side_t *who) { return gd_call_controls(s->services, who->id); }
#define SHARED "{\"mic\":false,\"cam\":false,\"screen\":true,\"w\":1920,\"h\":1080}"
#define WIN_SHARED "{\"mic\":false,\"cam\":false,\"screen\":true,\"what\":\"window\",\"w\":800,\"h\":600}"
#define UNSHARED "{\"mic\":false,\"cam\":false,\"screen\":false}"
static bool svc_shares(side_t *s, const char *svc) {
    tr_jv_t *root; bool yes = tr_jv_bool(tr_jv_get(tr_jv_get(svc_state(s, svc, &root), "media"), "screen"), false);
    tr_json_free(root); return yes;
}
static bool svc_their_what(side_t *s, const char *svc, const char *want) {
    tr_jv_t *root; const tr_jv_t *t = tr_jv_get(svc_state(s, svc, &root), "theirs");
    bool yes = strcmp(tr_jv_str(tr_jv_get(t, "what"), ""), want) == 0; tr_json_free(root); return yes;
}
static void allow_on(const char *svc, side_t *a, side_t *b) {
    assert(svc_act(a, svc, "ask", "{\"what\":\"control\"}") == 200);
    WAIT(svc_has(b, svc, "ask", "control")); assert(!svc_flag(b, svc, "given"));
    if (!svc_shares(b, svc)) {
        assert(svc_act(b, svc, "say", "{\"what\":\"control\",\"yes\":true}") == 409);
        assert(svc_act(b, svc, "media", SHARED) == 200);
    }
    assert(svc_act(b, svc, "say", "{\"what\":\"control\",\"yes\":true}") == 200);
    assert(may(b, a) && svc_flag(b, svc, "given")); WAIT(svc_flag(a, svc, "got"));
}
static void allow(side_t *a, side_t *b) { allow_on("call", a, b); }

/* Control only after a yes; it ends with "stop", with the sharing and with the call. */
static void test_control(void) {
    fresh(&g_a, "ga");
    fresh(&g_b, "gb");
    fresh(&g_c, "gc");
    friends(&g_a, &g_b);
    friends(&g_c, &g_b);
    assert(call_start(&g_a, g_b.id) == 200);
    WAIT(is(&g_b, "ringing_in"));
    assert(call_act(&g_a, "ask", "{\"what\":\"control\"}") == 409);
    assert(call_act(&g_b, "take", "{}") == 200);
    WAIT(is(&g_a, "open"));
    assert(!may(&g_b, &g_a));
    assert(call_act(&g_a, "ask", "{\"what\":\"all\"}") == 400);
    assert(call_act(&g_b, "say", "{\"what\":\"control\",\"yes\":true}") == 409); /* not asked */

    assert(call_act(&g_a, "ask", "{\"what\":\"screen\"}") == 200);
    WAIT(has(&g_b, "ask", "screen"));
    assert(call_act(&g_b, "say", "{\"what\":\"screen\",\"yes\":false}") == 200);
    WAIT(count_of(&g_a, "refused") == 1 && has(&g_a, "asked", ""));

    allow(&g_a, &g_b);
    assert(!may(&g_b, &g_c) && !may(&g_a, &g_b));
    assert(call_act(&g_b, "stop", "{\"what\":\"control\"}") == 200);
    assert(!may(&g_b, &g_a));
    WAIT(!flag(&g_a, "got"));

    allow(&g_a, &g_b);
    assert(call_act(&g_a, "stop", "{\"what\":\"control\"}") == 200);
    WAIT(!may(&g_b, &g_a));

    allow(&g_a, &g_b);
    assert(call_act(&g_b, "media", UNSHARED) == 200);
    assert(!may(&g_b, &g_a));
    WAIT(!flag(&g_a, "got"));
    assert(call_act(&g_b, "media", SHARED) == 200);
    assert(!may(&g_b, &g_a)); /* sharing again gives nothing back */

    /* A question nobody answers is a no. */
    assert(call_act(&g_a, "ask", "{\"what\":\"control\"}") == 200);
    WAIT(has(&g_b, "ask", "control"));
    gd_call_test_advance(31000);
    WAIT(has(&g_b, "ask", "") && count_of(&g_a, "refused") == 2);
    assert(!may(&g_b, &g_a));

    allow(&g_a, &g_b);
    assert(call_act(&g_a, "end", "{}") == 200);
    WAIT(!may(&g_b, &g_a));
    WAIT(ended(&g_b, "ended"));
    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
}

/* A look at an own device via 3.3 call/start mode=screen hands off to live; no ringing, no chat line. */
static void test_screen_mode(void) {
    fresh(&g_a, "oa"); fresh(&g_b, "ob");
    same_person(&g_a, &g_b); introduce(g_a.n, g_b.n); introduce(g_b.n, g_a.n);
    char json[96]; snprintf(json, sizeof(json), "{\"contact\":\"%s\",\"mode\":\"screen\"}", g_b.id);
    assert(call_act(&g_a, "start", json) == 200);
    WAIT(lis(&g_b, "ringing_in") && svc_has(&g_b, "live", "mode", "screen"));
    assert(is(&g_a, "idle") && is(&g_b, "idle"));
    assert(live_act(&g_b, "take", "{}") == 200);
    WAIT(lis(&g_a, "open") && svc_has(&g_a, "live", "mode", "screen"));
    allow_on("live", &g_a, &g_b);
    assert(live_act(&g_a, "end", "{}") == 200);
    WAIT(lended(&g_b, "ended"));
    /* Nothing takes it: no app is running there. */
    assert(call_act(&g_a, "start", json) == 200);
    WAIT(lis(&g_b, "ringing_in"));
    gd_call_test_advance(9000);
    WAIT(lended(&g_a, "unavailable") && lis(&g_b, "idle"));
    stop_side(&g_a); stop_side(&g_b);
}
static void listed_as(side_t *s, const side_t *other, const char *type) {
    pthread_mutex_lock(&s->n->mu);
    for (size_t i = 0; i < s->n->device_count; ++i) {
        tr_mdns_found_t *f = &s->n->devices[i].found;
        if (strcmp(f->id, other->id) == 0) snprintf(f->type, sizeof(f->type), "%s", type);
    }
    pthread_mutex_unlock(&s->n->mu);
}
static void test_friend_phone(void) {
    fresh(&g_a, "fa"); fresh(&g_b, "fb"); friends(&g_a, &g_b);
    listed_as(&g_a, &g_b, "phone");
    assert(live_start(&g_a, g_b.id, "view") == 200);
    WAIT(lis(&g_b, "ringing_in") && svc_has(&g_b, "live", "want", "view"));
    assert(live_act(&g_b, "decline", "{}") == 200);
    WAIT(lended(&g_a, "declined") && lis(&g_b, "idle"));
    stop_side(&g_a); stop_side(&g_b);
}
/* Call and live screen with the same device at once; control in one survives ending the other. */
static void test_both(void) {
    fresh(&g_a, "ba"); fresh(&g_b, "bb"); friends(&g_a, &g_b);
    assert(call_start(&g_a, g_b.id) == 200); WAIT(is(&g_b, "ringing_in"));
    assert(call_act(&g_b, "take", "{}") == 200); WAIT(is(&g_a, "open") && is(&g_b, "open"));
    assert(live_start(&g_a, g_b.id, "view") == 200); WAIT(lis(&g_b, "ringing_in"));
    assert(live_act(&g_b, "take", "{}") == 200); WAIT(lis(&g_a, "open") && is(&g_a, "open"));
    allow_on("call", &g_a, &g_b);
    assert(live_act(&g_a, "end", "{}") == 200); WAIT(lended(&g_a, "ended") && lended(&g_b, "ended"));
    assert(is(&g_a, "open") && is(&g_b, "open") && may(&g_b, &g_a));
    assert(live_start(&g_a, g_b.id, "control") == 200); WAIT(lis(&g_b, "ringing_in"));
    assert(live_act(&g_b, "take", "{}") == 200); WAIT(lis(&g_a, "open"));
    allow_on("live", &g_a, &g_b);
    assert(call_act(&g_a, "end", "{}") == 200); WAIT(ended(&g_a, "ended") && ended(&g_b, "ended"));
    assert(lis(&g_a, "open") && lis(&g_b, "open") && may(&g_b, &g_a));
    assert(live_act(&g_a, "end", "{}") == 200); WAIT(lended(&g_b, "ended") && !may(&g_b, &g_a));
    stop_side(&g_a); stop_side(&g_b);
}
/* Friend's computer: asked without want (=control), busy, window refuses control, no, timeout, view->ask. */
static void test_friend_computer(void) {
    fresh(&g_a, "ka"); fresh(&g_b, "kb"); fresh(&g_c, "kc");
    friends(&g_a, &g_b); friends(&g_c, &g_b);
    assert(live_start(&g_a, g_b.id, "bogus") == 400);
    assert(live_start(&g_a, g_b.id, NULL) == 200); /* absent want => control */
    WAIT(lis(&g_b, "ringing_in") && svc_has(&g_b, "live", "want", "control"));
    assert(live_act(&g_b, "take", "{}") == 200); WAIT(lis(&g_a, "open") && svc_has(&g_a, "live", "want", "control"));
    assert(live_start(&g_c, g_b.id, "view") == 200); WAIT(lended(&g_c, "busy"));
    assert(live_act(&g_b, "media", WIN_SHARED) == 200); WAIT(svc_their_what(&g_a, "live", "window"));
    assert(live_act(&g_a, "ask", "{\"what\":\"control\"}") == 200);
    WAIT(svc_count(&g_a, "live", "refused") == 1 && svc_has(&g_b, "live", "ask", "") && !may(&g_b, &g_a));
    assert(live_act(&g_a, "end", "{}") == 200); WAIT(lended(&g_b, "ended"));
    assert(live_start(&g_a, g_b.id, "view") == 200); WAIT(lis(&g_b, "ringing_in"));
    assert(live_act(&g_b, "decline", "{}") == 200); WAIT(lended(&g_a, "declined") && lis(&g_b, "idle"));
    assert(live_start(&g_a, g_b.id, "view") == 200); WAIT(lis(&g_b, "ringing_in"));
    gd_call_test_advance(46000); WAIT(lended(&g_a, "timeout") && lis(&g_b, "idle"));
    assert(live_start(&g_a, g_b.id, "view") == 200); WAIT(lis(&g_b, "ringing_in"));
    assert(live_act(&g_b, "take", "{}") == 200); WAIT(lis(&g_a, "open"));
    /* Asked before the window came: a yes gives nothing. */
    assert(live_act(&g_a, "ask", "{\"what\":\"control\"}") == 200); WAIT(svc_has(&g_b, "live", "ask", "control"));
    assert(live_act(&g_b, "media", WIN_SHARED) == 200);
    assert(live_act(&g_b, "say", "{\"what\":\"control\",\"yes\":true}") == 409 && !may(&g_b, &g_a));
    assert(live_act(&g_b, "say", "{\"what\":\"control\",\"yes\":false}") == 200); WAIT(svc_count(&g_a, "live", "refused") == 1);
    assert(live_act(&g_b, "media", SHARED) == 200);
    allow_on("live", &g_a, &g_b);
    assert(live_act(&g_a, "end", "{}") == 200); WAIT(lended(&g_b, "ended"));
    stop_side(&g_a); stop_side(&g_b); stop_side(&g_c);
}

/* A UDP socket as WebRTC would have one, and the address the host gave for the other side. */
typedef struct {
    int fd;
    struct sockaddr_in to;
} page_t;

static bool candidate(side_t *s, page_t *p) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(call_state(s, &root), "signals");
    bool found = false;
    for (size_t i = 0; !found && i < tr_jv_len(list); ++i) {
        const char *c = tr_jv_str(tr_jv_get(tr_jv_get(tr_jv_at(list, i), "ice"), "c"), "");
        char ip[64];
        unsigned port;
        if (sscanf(c, "candidate:lo 1 udp 1 %63s %u typ host", ip, &port) != 2) continue;
        p->to = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
        found = inet_pton(AF_INET, ip, &p->to.sin_addr) == 1;
    }
    tr_json_free(root);
    if (found) {
        assert((p->fd = socket(AF_INET, SOCK_DGRAM, 0)) >= 0);
        const struct timeval wait = {.tv_usec = 200000};
        assert(setsockopt(p->fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait)) == 0);
    }
    return found;
}

static void put(const page_t *p, uint32_t value) {
    uint8_t data[1200] = {0};
    memcpy(data, &value, sizeof(value));
    assert(sendto(p->fd, data, sizeof(data), 0, (const struct sockaddr *)&p->to, sizeof(p->to)) == sizeof(data));
}

/* One datagram across; sent again when it was dropped. */
static void across(const page_t *from, const page_t *to, uint32_t value) {
    for (int tries = 0; tries < 50; ++tries) {
        put(from, value);
        uint8_t data[2048];
        uint32_t got;
        ssize_t n;
        while ((n = recv(to->fd, data, sizeof(data), 0)) == 1200) {
            memcpy(&got, data, sizeof(got));
            if (got == value) return;
        }
    }
    assert(!"a datagram never arrived");
}

static bool by_reach(const side_t *s, const side_t *other) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(s->n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, other->id) == 0) return list[i].via_reach;
    }
    return false;
}

static void test_bridge(void) {
    tr_nearby_test_outer(inet_addr("127.0.9.0"), inet_addr("255.255.255.0"));
    fresh(&g_a, "ra");
    fresh(&g_b, "rb");
    befriend(&g_a, &g_b);
    befriend(&g_b, &g_a);
    tr_nearby_test_add_device(g_b.n, g_a.id, "ra", "127.0.9.1", tr_nearby_port(g_a.n));
    /* B dials A behind the router; A has B by `reach` alone, so A calls. */
    WAIT(by_reach(&g_a, &g_b));
    assert(call_start(&g_a, g_b.id) == 200);
    WAIT(is(&g_b, "ringing_in"));
    assert(call_act(&g_b, "take", "{}") == 200);
    WAIT(is(&g_a, "open"));
    page_t a, b;
    WAIT(candidate(&g_a, &a));
    WAIT(candidate(&g_b, &b));
    put(&b, 0); /* so that B's host knows where its page listens */
    across(&a, &b, 1);
    across(&b, &a, 2);
    for (uint32_t i = 0; i < 500; ++i) {
        across(&a, &b, 1000 + i);
        across(&b, &a, 2000 + i);
    }
    assert(call_act(&g_a, "end", "{}") == 200);
    WAIT(ended(&g_a, "ended") && ended(&g_b, "ended"));
    close(a.fd);
    close(b.fd);
    stop_side(&g_a);
    stop_side(&g_b);
}

static void test_ice_list(void) {
    fresh(&g_a, "ia"); tr_jv_t *root = NULL;
    g_fake_net_on = g_fake_has_turn = g_fake_tunnel = false;
    assert(tr_jv_len(tr_jv_get(call_state(&g_a, &root), "ice")) == 0); tr_json_free(root);
    g_fake_net_on = true;
    assert(tr_jv_len(tr_jv_get(call_state(&g_a, &root), "ice")) == 2); tr_json_free(root);
    g_fake_has_turn = true; g_fake_turn_url = "turn:198.51.100.7:3478?transport=udp";
    const tr_jv_t *ice = tr_jv_get(call_state(&g_a, &root), "ice");
    assert(tr_jv_len(ice) == 3 && strcmp(tr_jv_str(tr_jv_get(tr_jv_at(ice, 2), "credential"), ""), "cred-ok") == 0);
    assert(strcmp(tr_jv_str(tr_jv_get(tr_jv_at(ice, 2), "urls"), ""), g_fake_turn_url) == 0); tr_json_free(root);
    g_fake_tunnel = true;
    assert(tr_jv_len(tr_jv_get(call_state(&g_a, &root), "ice")) == 2); tr_json_free(root);
    g_fake_tunnel = false; g_fake_turn_url = "turn:198.51.100.7:3478?transport=tcp";
    assert(tr_jv_len(tr_jv_get(call_state(&g_a, &root), "ice")) == 2); tr_json_free(root);
    g_fake_turn_url = "turns:198.51.100.7:5349?transport=tcp";
    assert(tr_jv_len(tr_jv_get(call_state(&g_a, &root), "ice")) == 2); tr_json_free(root);
    g_fake_net_on = g_fake_has_turn = g_fake_tunnel = false; stop_side(&g_a);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN); snprintf(g_root, sizeof(g_root), "/tmp/tr-call-XXXXXX"); assert(mkdtemp(g_root));
    /* No notification of this test may reach the desktop. */
    FILE *f = fopen(in_root("notify-send"), "w"); assert(f);
    fprintf(f, "#!/bin/sh\necho shown >> '%s'\n", in_root("notices"));
    assert(fclose(f) == 0 && chmod(in_root("notify-send"), 0700) == 0);
    char path[4096]; snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH")); assert(setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create())); gd_call_test_program("/bin/true");
    test_two_devices(); test_control(); test_screen_mode(); test_friend_phone();
    test_both(); test_friend_computer(); test_bridge(); test_ice_list();
    tr_transfer_destroy(g_transfer);
    char cmd[128]; snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root); assert(system(cmd) == 0);
    puts("test_call: ok"); return 0;
}
