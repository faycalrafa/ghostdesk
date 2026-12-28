#include "test_nearby_pairing.h"

#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

tr_nearby_trust_t *g_ta, *g_tb;
atomic_int g_told, g_pauses;
char g_pid[17];
tr_nearby_account_t g_acct, g_other;
raw_t g_raw;

static const char *dir_of(const char *leaf) {
    const char *dir = in_root(leaf);
    (void)mkdir(dir, 0700);
    return dir;
}

static void on_pairing(void *user, const tr_nearby_pairing_t *p) {
    assert(strlen(p->id) == 16 && strlen(p->peer_id) == 32);
    /* Nobody is told of a request before the device that asks has proved something. */
    if (user && p->incoming) {
        assert(p->state != TR_NEARBY_PAIR_CONNECTING);
        g_told++;
    }
}

static void on_passkey_pause(void *user) {
    if (user) g_pauses++;
}

bool (*g_tailnet)(void *, tr_nearby_tailnet_t *, const atomic_bool *);

static tr_nearby_t *start_with(const char *key, tr_nearby_trust_t *trust, int answer_ms, void *user) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer,
                              .answer_timeout_ms = answer_ms, .trust = trust, .on_pairing = on_pairing,
                              .on_passkey_pause = on_passkey_pause,
                              .tailnet = g_tailnet, .user = user};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    return n;
}

void begin_trust(int a_ms, int b_ms) {
    g_ta = tr_nearby_trust_open(dir_of("ta"));
    g_tb = tr_nearby_trust_open(dir_of("tb"));
    assert(g_ta && g_tb);
    account(g_ta, &g_acct);
    account(g_tb, &g_acct);
    g_told = g_pauses = 0;
    A = start_with("ka", g_ta, a_ms, NULL);
    B = start_with("kb", g_tb, b_ms, &g_told);
    assert(strcmp(tr_nearby_id(A), tr_nearby_id(B)) < 0);
    introduce(A, B);
    introduce(B, A);
}

void end_trust(int saved) {
    end(saved);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    static const char *const leaves[] = {"nearby-devices.json", "nearby.json", "nearby-passkey.json",
                                         "nearby-account.json"};
    for (int i = 0; i < 8; ++i) {
        char path[128];
        snprintf(path, sizeof(path), "%s/%s", in_root(i < 4 ? "ta" : "tb"), leaves[i % 4]);
        (void)unlink(path);
    }
}

bool trusts(tr_nearby_trust_t *t, const char *id) { return tr_nearby_trust_find(t, id, NULL); }
bool none_paired(void) {
    tr_nearby_paired_t list[TR_NEARBY_PAIRED_MAX];
    return tr_nearby_trust_list(g_ta, list) + tr_nearby_trust_list(g_tb, list) == 0;
}

tr_nearby_pairing_t now(tr_nearby_t *n) {
    tr_nearby_pairing_t p;
    if (!tr_nearby_pairing(n, &p)) p.state = TR_NEARBY_PAIR_CONNECTING;
    return p;
}

/* Whether `n` still has a connection over which something was said. It gives the place back
 * after the other side has seen it close; only three from one address are let in. */
static bool serving(tr_nearby_t *n) {
    bool found = false;
    pthread_mutex_lock(&n->mu);
    for (int i = 0; i < TR_NEARBY_CONN_SLOTS; ++i) found = found || (n->conns[i].used && n->conns[i].settled);
    pthread_mutex_unlock(&n->mu);
    return found;
}

void pair_with(tr_nearby_t *n, const char *id) {
    WAIT(!serving(n == A ? B : A));
    /* The last one may still be closing, or one that began by itself may run: two devices
     * of one account do that as soon as they are not paired. */
    WAIT(tr_nearby_pair_account(n, id, g_pid, g_err, sizeof(g_err)) || !strstr(g_err, "Another pairing"));
    if (g_err[0]) fprintf(stderr, "%s\n", g_err);
    assert(g_pid[0] && !g_err[0]);
}

void account(tr_nearby_trust_t *t, const tr_nearby_account_t *a) { assert(tr_nearby_trust_set_account(t, a)); }

void pair_ends(tr_nearby_t *n, tr_nearby_pair_state_t state, const char *reason) {
    WAIT(now(n).state >= TR_NEARBY_PAIR_PAIRED);
    tr_nearby_pairing_t p = now(n);
    if (p.state != state || strcmp(p.reason, reason) != 0) {
        fprintf(stderr, "%s: got %d/%s, want %d/%s\n", n == A ? "A" : "B", p.state, p.reason, state, reason);
        abort();
    }
}

void forgive(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    n->guard = (tr_nearby_guard_t){0};
    pthread_mutex_unlock(&n->mu);
}

/* ---- a raw device ---- */

void raw_open(int host) {
    raw_identity(&g_raw, "raw");
    g_raw.t.fd = connect_from(host);
    OK(tr_nearby_tls_handshake(&g_raw.t, g_raw.ctx, false, soon()));
}

void say(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind, const uint8_t *hash) {
    tr_nearby_step_t s = {.kind = kind};
    if (hash) memcpy(s.hash, hash, sizeof(s.hash));
    OK(tr_nearby_frame_write(t, tr_nearby_step_build(&s), 5000));
}

tr_nearby_step_t hear(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_step_t s;
    OK(tr_nearby_frame_read(t, &json, &len, soon()));
    if (!tr_nearby_step_parse(json, len, &s) || s.kind != kind) {
        fprintf(stderr, "want step %d, got %s\n", kind, json);
        abort();
    }
    free(json);
    return s;
}

void raw_pair_ask(tr_nearby_tls_t *t, tr_nearby_srp_t *side) {
    assert(tr_nearby_srp_begin_a(side, NULL));
    tr_nearby_pair_ask_t ask = {.name = "raw", .device = "phone", .account = true};
    memcpy(ask.a, side->pub, sizeof(ask.a));
    OK(tr_nearby_frame_write(t, tr_nearby_pair_build(&ask), 5000));
}

static void raw_expect_hello(void) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_hello_t h;
    OK(tr_nearby_frame_read(&g_raw.t, &json, &len, soon()));
    assert(tr_nearby_hello_parse(json, len, true, &h) && strcmp(h.name, "kb") == 0);
    free(json);
}

void raw_first(int host, const char *json, const char *reason) {
    raw_open(host);
    OK(tr_nearby_frame_write(&g_raw.t, strdup(json), 5000));
    if (reason) raw_expect(&g_raw, "refuse", reason);
    else raw_expect_hello();
    raw_close(&g_raw);
}

int raw_listen(uint16_t *port) {
    int fd = tr_nearby_open_listener(0, port);
    assert(fd >= 0);
    raw_identity(&g_raw, "raw");
    tr_nearby_test_add_device(A, g_raw.identity.id, "raw", "127.0.0.1", *port);
    return fd;
}

void raw_take(int fd) {
    WAIT((g_raw.t.fd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0);
    OK(tr_nearby_tls_handshake(&g_raw.t, g_raw.ctx, true, soon()));
}

tr_nearby_pair_ask_t raw_asked(void) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_pair_ask_t ask;
    OK(tr_nearby_frame_read(&g_raw.t, &json, &len, soon()));
    assert(tr_nearby_message_type(json, len) == TR_NEARBY_MESSAGE_PAIR && tr_nearby_pair_parse(json, len, &ask));
    free(json);
    return ask;
}

void add(tr_nearby_trust_t *t, const char *id) {
    tr_nearby_paired_t d = {.name = "x", .type = "phone"};
    snprintf(d.id, sizeof(d.id), "%s", id);
    assert(tr_nearby_trust_add(t, &d));
}
