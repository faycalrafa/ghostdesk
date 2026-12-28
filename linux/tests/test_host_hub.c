/* cap-exception: one host fixture shared by every route test */
#include "capture/tr_portal_session.h"
#include "host/tr_host_hub.h"
#include "host/tr_host_internal.h"
#include "host/tr_host_nearby_internal.h"
#include "host/tr_tailscale_proxy_peer.h"
#include "services/gd_chat.h"
#include "services/gd_screen.h"
#include "tr_settings.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* Who may reach the local hub page, over real sockets and the host's own routes. */

#define PEER "00000000000000000000000000000001"  /* paired, away */
#define OTHER "00000000000000000000000000000002" /* a friend, nearby */
#define PROMPT "00000000000000ee"
#define KEY "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

static atomic_uint_fast64_t g_now = 1000;
static atomic_bool g_remote;
static atomic_int g_way; /* R10: how the listed device is reached */
static atomic_int g_answers;
static char g_nearby;

/* ---- the host around the routes ---- */

uint64_t tr_host_now_ms(void) { return g_now; }
bool tr_host_generate_random_hex(char *out, size_t nbytes) {
    static atomic_uint next = 1;
    unsigned n = next++;
    for (size_t i = 0; i < nbytes; ++i) sprintf(out + 2 * i, "%02x", (unsigned)((n * 37 + i * 11) & 0xff));
    return true;
}
bool tr_tailscale_is_trusted_loopback_proxy(const char *ip, uint16_t peer_port, uint16_t port) {
    return (void)ip, (void)peer_port, (void)port, false;
}
int tr_host_generate_direct_token(char *out, size_t cap) { return snprintf(out, cap, "A3K9M7") < 0; }
bool tr_host_direct_token_matches(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
void tr_host_refresh_idle_inhibit_locked(tr_host_t *h) { (void)h; }
void tr_host_sync_sleep_inhibit(tr_host_t *h) { (void)h; }
void tr_host_sync_direct_mdns(tr_host_t *h) { (void)h; }
bool tr_host_detach_session_locked(tr_host_t *h, tr_session_t *s) { return (void)h, (void)s, false; }
void tr_host_wake_reaper(tr_host_t *h) { (void)h; }
bool tr_host_update_idle_state_locked(tr_host_t *h) { return (void)h, false; }
void tr_host_teardown_session_resources(tr_session_t *s) { (void)s; }
#define ROUTE(name, ...) void name(__VA_ARGS__)
#define NONE tailhttp_send_error(c, 404, "stub", NULL, false)
ROUTE(tr_host_handle_status, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d) { (void)h, (void)r, (void)d; NONE; }
ROUTE(tr_host_handle_update_check, tr_host_t *h, tailhttp_conn_t *c) { (void)h; NONE; }
ROUTE(tr_host_handle_update_install, tr_host_t *h, tailhttp_conn_t *c) { (void)h; NONE; }
ROUTE(tr_host_handle_update_settings, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool l, bool d) { (void)h, (void)r, (void)l, (void)d; NONE; }
ROUTE(tr_host_handle_index_html, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d, bool i, const char *e) { (void)h, (void)r, (void)d, (void)i, (void)e; NONE; }
ROUTE(tr_host_handle_device, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d) { (void)h, (void)r, (void)d; NONE; }
ROUTE(tr_host_handle_wake, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d, bool l) { (void)h, (void)r, (void)d, (void)l; NONE; }
ROUTE(tr_host_handle_offer, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d, uint64_t g, const char *id) { (void)h, (void)r, (void)d, (void)g, (void)id; NONE; }
ROUTE(tr_host_handle_control_state, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d) { (void)h, (void)r, (void)d; NONE; }
ROUTE(tr_host_handle_session_routes, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool d) { (void)h, (void)r, (void)d; NONE; }
ROUTE(tr_host_handle_displays, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_drop_target, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_clipboard, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_clipboard_image, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_download, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_upload, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r) { (void)h, (void)r; NONE; }
ROUTE(tr_host_handle_nearby, tr_host_t *h, tailhttp_conn_t *c, const tailhttp_req_t *r, bool ok) { (void)h, (void)r, (void)ok; NONE; }
void tr_host_nearby_send_built(tailhttp_conn_t *conn, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    assert(json);
    tailhttp_send_json(conn, 200, json, len, NULL);
    free(json);
}

/* ---- the desktop permission: no window is ever opened ---- */

static atomic_int g_portal_asked;
static atomic_bool g_portal_allow, g_portal_hold;
static char g_session;

tr_portal_session_t *tr_portal_phys_acquire(bool cursor) {
    (void)cursor;
    g_portal_asked++;
    while (g_portal_hold) usleep(1000);
    return g_portal_allow ? (tr_portal_session_t *)(void *)&g_session : NULL;
}
tr_portal_session_t *tr_portal_session_open_virtual(bool cursor) {
    return (void)cursor, (tr_portal_session_t *)(void *)&g_session;
}
bool tr_portal_session_has_virtual_stream(const tr_portal_session_t *ps) { return (void)ps, false; }
void tr_portal_session_unref(tr_portal_session_t *ps) { (void)ps; }
bool tr_portal_token_load(char *out, size_t cap) { return snprintf(out, cap, "t") == 1; }

/* ---- the nearby engine ---- */

void tr_nearby_looking(tr_nearby_t *n) { (void)n; }
const char *tr_nearby_id(const tr_nearby_t *n) { return (void)n, "0123456789abcdef0123456789abcdef"; }
const char *tr_nearby_name(const tr_nearby_t *n) { return (void)n, "here"; }
bool tr_nearby_code(const char *id, char out[TR_NEARBY_CODE_LEN + 1]) {
    if (strlen(id) != TR_NEARBY_ID_LEN || strspn(id, "0123456789abcdef") != TR_NEARBY_ID_LEN) return false;
    snprintf(out, TR_NEARBY_CODE_LEN + 1, "%.*s", TR_NEARBY_CODE_LEN, id);
    return true;
}
size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap) {
    (void)n, (void)cap;
    out[0] = (tr_nearby_device_t){.id = OTHER, .name = "Bob", .type = "desktop", .friend_ = true};
    out[0].via_bluetooth = g_way == 1, out[0].via_direct = g_way == 2, out[0].via_tailnet = g_way == 3;
    out[0].via_reach = g_way >= 4;
    if (g_way == 4) snprintf(out[0].through, sizeof(out[0].through), "Attic");
    return 1;
}
bool tr_reach_is_wan(tr_nearby_t *n, const char *device_id) { return (void)n, g_way == 5 && strcmp(device_id, OTHER) == 0; }
size_t tr_nearby_trust_list(tr_nearby_trust_t *t, tr_nearby_paired_t out[TR_NEARBY_PAIRED_MAX]) {
    (void)t;
    out[0] = (tr_nearby_paired_t){.id = PEER, .name = "Mum \"<b>", .type = "phone"};
    return 1;
}
bool tr_nearby_trust_find(tr_nearby_trust_t *t, const char *id, tr_nearby_paired_t *out) { return (void)t, (void)out, strcmp(id, PEER) == 0; }
tr_nearby_friends_t *tr_nearby_friends_of(tr_nearby_t *n) { return (void)n, (tr_nearby_friends_t *)(void *)&g_nearby; }
bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *id, tr_nearby_friend_t *out) {
    (void)f;
    if (strcmp(id, OTHER) != 0) return false;
    if (out) *out = (tr_nearby_friend_t){.id = OTHER, .name = "Bob", .type = "desktop", .remote = g_remote};
    return true;
}
size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]) {
    return tr_nearby_friends_find(f, OTHER, &out[0]);
}
bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *id, bool remote) {
    (void)f, (void)id;
    g_remote = remote;
    return true;
}
bool tr_nearby_friend_ask(tr_nearby_t *n, const char *id, char out[17], char *err, size_t cap) {
    (void)n;
    snprintf(out, 17, PROMPT);
    if (strcmp(id, OTHER) == 0) return true;
    snprintf(err, cap, "That device is no longer nearby.");
    return false;
}
bool tr_nearby_friend_end(tr_nearby_t *n, const char *id) { return (void)n, strcmp(id, OTHER) == 0; }
void tr_nearby_friends_list_free(tr_nearby_friend_t *list, size_t count) { (void)list, (void)count; }
size_t tr_nearby_friends_requests(tr_nearby_friends_t *f, tr_nearby_friend_list_t of,
                                  tr_nearby_friend_t out[TR_NEARBY_REQUESTS_MAX]) {
    return (void)f, (void)of, (void)out, 0;
}
bool tr_nearby_friends_request_find(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key,
                                    tr_nearby_friend_t *out) {
    return of == TR_NEARBY_FRIENDS && tr_nearby_friends_find(f, key, out);
}
void tr_nearby_friends_on_change(tr_nearby_friends_t *f, void (*fn)(void *user), void *user) { (void)f, (void)fn, (void)user; }
void tr_nearby_friends_flush(tr_nearby_t *n) { (void)n; }
bool tr_nearby_friend_accept(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
bool tr_nearby_friend_refuse(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
bool tr_nearby_friend_cancel(tr_nearby_t *n, const char *key) { return (void)n, (void)key, false; }
size_t tr_nearby_prompts(tr_nearby_t *n, tr_nearby_prompt_t *out, size_t cap) {
    (void)n, (void)cap;
    out[0] = (tr_nearby_prompt_t){.id = PROMPT, .service = "echo", .peer_id = OTHER, .name = "Bob", .args = "{}"};
    return 1;
}
bool tr_nearby_prompt_answer(tr_nearby_t *n, const char *id, bool accept) {
    (void)n, (void)accept;
    if (strcmp(id, PROMPT) != 0) return false;
    g_answers++;
    return true;
}

/* ---- a service ---- */

static atomic_bool g_stopped;
static void echo_state(void *self, tr_jb_t *jb) { (void)self, tr_jb_kv_bool(jb, "on", true); }
static int echo_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    (void)self, (void)body;
    if (strcmp(action, "say") == 0) tr_jb_obj_begin(out), tr_jb_kv_str(out, "said", "hi"), tr_jb_obj_end(out);
    else if (strcmp(action, "quiet") != 0) return snprintf(err, cap, "Busy."), 409;
    return 200;
}
static void echo_stop(void *self) { (void)self, g_stopped = true; }

/* ---- the picture of another device ---- */

#define SHOT "00000000000000aa"

gd_screen_t *gd_screen_new(gd_services_t *s, tr_nearby_trust_t *t) { return (void)s, (void)t, (gd_screen_t *)(void *)&g_nearby; }
void gd_screen_serve(gd_screen_t *g) { (void)g; }
void gd_screen_source(gd_screen_t *g, gd_still_fn fn, void *user) { (void)g, (void)fn, (void)user; }
bool gd_screen_picture(gd_screen_t *g, const char *channel, gd_picture_fn fn, void *user) {
    if (!g || strcmp(channel, SHOT) != 0) return false;
    fn(user, (const uint8_t *)"\x89PNG", 4);
    return true;
}

/* ---- a picture of a chat message: the registry's chat is faked ---- */

#define MEDIA "0123456789abcdef0123456789abcdef/0000000000000000000000000000000"

static const char PNG[] = "\x89PNG\r\n\x1a\nrest", HTML[] = "<html><script>alert(1)</script>";

gd_chat_t *gd_chat_new(gd_services_t *s, tr_nearby_trust_t *t) { return (void)s, (void)t, (gd_chat_t *)(void *)&g_nearby; }
void gd_chat_serve(gd_chat_t *c) { (void)c; }
void gd_chat_devices_changed(gd_chat_t *c) { (void)c; }
void gd_chat_block(gd_chat_t *c, const char *device_id, const char *name) { (void)c, (void)device_id, (void)name; }
/* Message ...1: a picture; ...2: an HTML file named x.png; ...3: says it is HTML. */
bool gd_chat_media_read(gd_chat_t *c, const char *contact, const char *message, gd_chat_media_fn fn, void *user) {
    (void)c, (void)contact;
    switch (message[31]) {
    case '1': return fn(user, "image/png", (const uint8_t *)PNG, sizeof(PNG) - 1);
    case '2': return fn(user, "image/png", (const uint8_t *)HTML, sizeof(HTML) - 1);
    case '3': return fn(user, "text/html", (const uint8_t *)HTML, sizeof(HTML) - 1);
    default: return false;
    }
}

/* ---- asking ---- */

typedef struct {
    int status;
    char text[8192]; /* headers and body */
} reply_t;

static reply_t talk(uint16_t port, const char *from, const char *raw) {
    reply_t r = {0};
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET};
    assert(fd >= 0 && inet_pton(AF_INET, from, &addr.sin_addr) == 1);
    assert(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    addr.sin_port = htons(port);
    assert(inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) == 1);
    assert(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    assert(write(fd, raw, strlen(raw)) == (ssize_t)strlen(raw));
    size_t total = 0;
    ssize_t n;
    while (total + 1 < sizeof(r.text) && (n = read(fd, r.text + total, sizeof(r.text) - 1 - total)) > 0) total += (size_t)n;
    close(fd);
    const char *space = strchr(r.text, ' '); /* "HTTP/1.1 200 …" */
    r.status = space ? atoi(space + 1) : 0;
    return r;
}

static uint16_t g_port, g_direct;
static const char *const KEYED = "X-GhostDesk-Local: " KEY "\r\n";

/* `host` and `origin` may be NULL for none; %u in them is the port asked. */
static reply_t ask_at(uint16_t port, const char *from, const char *method, const char *path, const char *host,
                      const char *origin, const char *extra, const char *body) {
    char req[2048], name[96] = "", o[128] = "", h[128] = "";
    if (host) {
        snprintf(name, sizeof(name), host, port);
        snprintf(h, sizeof(h), "Host: %s\r\n", name);
    }
    if (origin) {
        snprintf(name, sizeof(name), origin, port);
        snprintf(o, sizeof(o), "Origin: %s\r\n", name);
    }
    snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\n%s%s%sContent-Length: %zu\r\nConnection: close\r\n\r\n%s", method, path,
             h, o, extra ? extra : "", strlen(body), body);
    return talk(port, from, req);
}
static reply_t get(const char *path, const char *extra) { /* as a browser of this computer */
    return ask_at(g_port, "127.0.0.1", "GET", path, "127.0.0.1:%u", NULL, extra, "");
}
static reply_t post(const char *path, const char *extra, const char *body) {
    return ask_at(g_port, "127.0.0.1", "POST", path, "127.0.0.1:%u", "http://127.0.0.1:%u", extra, body);
}

static const struct {
    const char *method, *path, *body;
} ROUTES[] = {{"GET", "/api/hub/state", ""},
              {"GET", "/api/hub/screen/picture/" SHOT, ""},
              {"POST", "/api/hub/prompt", "{\"id\":\"" PROMPT "\",\"accept\":true}"},
              {"POST", "/api/hub/friend", "{\"id\":\"" OTHER "\",\"op\":\"remote\",\"on\":true}"},
              {"POST", "/api/hub/echo/say", "{}"},
              {"POST", "/api/hub/ticket", ""},
              {"GET", "/api/hub/chat/media/" MEDIA "1", ""}};
#define ROUTE_COUNT (sizeof(ROUTES) / sizeof(ROUTES[0]))

/* Every route refuses, even with the local key. */
static void refused(uint16_t port, const char *from, const char *host, const char *origin, const char *more) {
    char extra[512];
    snprintf(extra, sizeof(extra), "%s%s", KEYED, more);
    for (size_t i = 0; i < ROUTE_COUNT; ++i) {
        assert(ask_at(port, from, ROUTES[i].method, ROUTES[i].path, host, origin, extra, ROUTES[i].body).status == 403);
    }
}

static void test_refusals(tr_host_t *host) {
    int answers = g_answers;
    /* missing or wrong key, or stale cookie */
    const char *wrong[] = {NULL, "X-GhostDesk-Local: nope\r\n", "Cookie: gd_hub=nope\r\n",
                           "Cookie: gd_hub=ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff\r\n",
                           "Cookie: tr_auth=A3K9M7\r\n"};
    for (size_t w = 0; w < sizeof(wrong) / sizeof(wrong[0]); ++w) {
        for (size_t i = 0; i < ROUTE_COUNT; ++i) {
            assert(ask_at(g_port, "127.0.0.1", ROUTES[i].method, ROUTES[i].path, "127.0.0.1:%u", "http://127.0.0.1:%u",
                          wrong[w], ROUTES[i].body).status == 403);
        }
    }
    /* wrong Host */
    const char *hosts[] = {"evil.example:%u", "127.0.0.1", "127.0.0.1:1", "[::1]:%u", "127.0.0.2:%u",
                           "localhost.evil.example:%u", "linux.ts.net"};
    for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
        refused(g_port, "127.0.0.1", hosts[i], "http://127.0.0.1:%u", "");
    }
    for (size_t i = 0; i < ROUTE_COUNT; ++i) { /* none at all */
        assert(ask_at(g_port, "127.0.0.1", ROUTES[i].method, ROUTES[i].path, NULL, NULL, KEYED, "").status == 403);
    }
    /* a peer that is not this computer's usual address */
    refused(g_port, "127.0.0.2", "127.0.0.1:%u", "http://127.0.0.1:%u", "");
    /* anything a proxy adds */
    const char *forwarded[] = {"X-Forwarded-For: 100.64.0.9\r\n", "X-Forwarded-Host: here.ts.net\r\n",
                               "Tailscale-User-Login: a@b.c\r\n", "Tailscale-Funnel-Request: ?1\r\n",
                               "x-forwarded-for: \r\n"};
    for (size_t i = 0; i < sizeof(forwarded) / sizeof(forwarded[0]); ++i) {
        refused(g_port, "127.0.0.1", "127.0.0.1:%u", "http://127.0.0.1:%u", forwarded[i]);
        assert(get("/hub/index.html", forwarded[i]).status == 403);
        assert(get("/tokens.css", forwarded[i]).status == 403);
    }
    /* the direct listener, with the access token or not */
    refused(g_direct, "127.0.0.1", "127.0.0.1:%u", "http://127.0.0.1:%u", "");
    assert(ask_at(g_direct, "127.0.0.1", "GET", "/hub/index.html", "127.0.0.1:%u", NULL, "Cookie: tr_auth=A3K9M7\r\n", "")
               .status == 404);
    /* direct mode */
    host->cfg.direct_mode = true;
    refused(g_port, "127.0.0.1", "127.0.0.1:%u", "http://127.0.0.1:%u", "");
    host->cfg.direct_mode = false;
    /* wrong or missing Origin on a POST, even with key */
    const char *origins[] = {NULL, "null", "http://127.0.0.1:1", "https://127.0.0.1:%u", "http://localhost:%u",
                             "http://127.0.0.1:%u.evil.example", "http://evil.example"};
    for (size_t o = 0; o < sizeof(origins) / sizeof(origins[0]); ++o) {
        for (size_t i = 2; i < ROUTE_COUNT - 1; ++i) { /* the last is a GET */
            assert(ask_at(g_port, "127.0.0.1", "POST", ROUTES[i].path, "127.0.0.1:%u", origins[o], KEYED, ROUTES[i].body)
                       .status == 403);
        }
    }
    assert(ask_at(g_port, "127.0.0.1", "DELETE", "/api/hub/echo/say", "127.0.0.1:%u", NULL, KEYED, "").status == 403);
    /* nothing happened */
    assert(g_answers == answers && !g_remote);
    /* retired hub page and static files are no longer served without local key */
    const char *closed[] = {"/", "/index.html", "/hub/index.html", "/hub/enter/abc", "/tokens.css",
                            "/display/1", "/api/status", "/api/peers", "/api/nearby", "/api/hub", "/api/x.json"};
    for (size_t i = 0; i < sizeof(closed) / sizeof(closed[0]); ++i) {
        assert(get(closed[i], NULL).status == 403);
        assert(get(closed[i], "Cookie: gd_hub=nope\r\n").status == 403);
    }
    assert(get("/hub/index.html", KEYED).status == 404);
    assert(get("/hub/enter/abc", KEYED).status == 404);
    assert(post("/tokens.css", NULL, "").status == 403);
    /* ticket endpoint is retired even with key and own Origin */
    assert(post("/api/hub/ticket", KEYED, "").status == 404);
    assert(get("/api/hub/ticket", KEYED).status == 404);
    assert(ask_at(g_port, "127.0.0.1", "POST", "/api/hub/ticket", "localhost:%u", "http://localhost:%u", KEYED, "")
               .status == 404);
    /* direct calls to tr_host_handle_hub return false for non-/api/hub/ paths */
    tailhttp_req_t non_hub = {.method = "GET", .path = "/hub/index.html"};
    assert(!tr_host_handle_hub(host, NULL, &non_hub, false));
}

static void test_routes(tr_host_t *host) {
    reply_t r = get("/api/hub/state", KEYED);
    assert(r.status == 200 && strstr(r.text, "\"self\":{\"name\":\"here\""));
    assert(strstr(r.text, "\"id\":\"" OTHER "\"") && strstr(r.text, "\"relation\":\"friend\",\"online\":true"));
    assert(strstr(r.text, "\"name\":\"Mum \\\"") && strstr(r.text, "\"relation\":\"own\",\"online\":false"));
    assert(strstr(r.text, "\"prompts\":[{\"id\":\"" PROMPT "\",\"service\":\"echo\""));
    assert(strstr(r.text, "\"services\":{\"echo\":{\"on\":true}}"));
    assert(ask_at(g_port, "127.0.0.1", "GET", "/api/hub/state", "localhost:%u", NULL, KEYED, "").status == 200);
    assert(ask_at(g_port, "127.0.0.1", "POST", "/api/hub/echo/say", "localhost:%u", "http://localhost:%u", KEYED, "{}")
               .status == 200);

    r = post("/api/hub/echo/say", KEYED, "{}");
    assert(r.status == 200 && strstr(r.text, "{\"said\":\"hi\"}"));
    assert(post("/api/hub/echo/quiet", KEYED, "{}").status == 200);
    r = post("/api/hub/echo/other", KEYED, "{}");
    assert(r.status == 409 && strstr(r.text, "Busy."));
    assert(post("/api/hub/echo/say", KEYED, "[1]").status == 400);
    assert(post("/api/hub/echo/Say", KEYED, "{}").status == 404);
    assert(post("/api/hub/none/say", KEYED, "{}").status == 404);
    assert(post("/api/hub/echo", KEYED, "{}").status == 404);
    assert(get("/api/hub/echo/say", KEYED).status == 404);

    r = get("/api/hub/screen/picture/" SHOT, KEYED);
    assert(r.status == 200 && strstr(r.text, "Content-Type: image/png\r\n") && strstr(r.text, "Cache-Control: no-store\r\n"));
    assert(strstr(r.text, "X-Content-Type-Options: nosniff\r\n") && strstr(r.text, "\r\n\r\n\x89PNG"));
    assert(get("/api/hub/screen/picture/", KEYED).status == 404 && get("/api/hub/screen/picture", KEYED).status == 404);
    assert(get("/api/hub/screen/picture/" SHOT "/", KEYED).status == 404);
    assert(post("/api/hub/screen/picture/" SHOT, KEYED, "{}").status == 404);

    r = get("/api/hub/chat/media/" MEDIA "1", KEYED);
    assert(r.status == 200 && strstr(r.text, "Content-Type: image/png\r\n") && strstr(r.text, "Cache-Control: no-store\r\n"));
    assert(strstr(r.text, "\r\n\r\n\x89PNG"));
    const char *none[] = {"2", "3", "4", "1/", ""};
    for (size_t i = 0; i < sizeof(none) / sizeof(none[0]); ++i) {
        char path[160];
        snprintf(path, sizeof(path), "/api/hub/chat/media/" MEDIA "%s", none[i]);
        r = get(path, KEYED);
        assert(r.status == 404 && !strstr(r.text, "<script>"));
    }

    assert(post("/api/hub/prompt", KEYED, "{\"id\":\"" PROMPT "\"}").status == 400);
    assert(post("/api/hub/prompt", KEYED, "{\"id\":\"" PROMPT "\\u0000\",\"accept\":true}").status == 400);
    assert(post("/api/hub/prompt", KEYED, "{\"id\":\"x\",\"accept\":true}").status == 404 && g_answers == 0);
    assert(post("/api/hub/prompt", KEYED, "{\"id\":\"" PROMPT "\",\"accept\":false}").status == 200 && g_answers == 1);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"x\",\"op\":\"ask\"}").status == 400);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" OTHER "\",\"op\":\"nope\"}").status == 400);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" OTHER "\",\"op\":\"remote\"}").status == 400);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" PEER "\",\"op\":\"remote\",\"on\":true}").status == 404);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" OTHER "\",\"op\":\"remote\",\"on\":true}").status == 200);
    assert(g_remote);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" OTHER "\",\"op\":\"ask\"}").status == 200);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" PEER "\",\"op\":\"ask\"}").status == 409);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" OTHER "\",\"op\":\"end\"}").status == 200);
    assert(post("/api/hub/friend", KEYED, "{\"id\":\"" PEER "\",\"op\":\"end\"}").status == 404);

    /* without nearby sharing */
    struct tr_host_nearby *h = host->nearby;
    host->nearby = NULL;
    assert(get("/api/hub/state", KEYED).status == 503);
    host->nearby = h;
}

/* ---- the permission route ---- */

#define ASK "/api/portal/authorize"

static void *ask_main(void *arg) {
    *(reply_t *)arg = post(ASK, KEYED, "{\"virtual\":false}");
    return NULL;
}

static void test_portal_route(void) {
    /* without the local key */
    assert(post(ASK, NULL, "{}").status == 403);
    assert(post(ASK, "Cookie: gd_hub=nope\r\n", "{}").status == 403);
    reply_t r = ask_at(g_direct, "127.0.0.1", "POST", ASK, "127.0.0.1:%u", "http://127.0.0.1:%u",
                       "Cookie: tr_auth=A3K9M7\r\n", "{}");
    assert(r.status == 403 && strstr(r.text, "Local access required."));
    assert(g_portal_asked == 0);

    r = post(ASK, KEYED, "{\"virtual\":true}");
    assert(r.status == 409 && strstr(r.text, "The permission was not given."));
    g_portal_allow = true;
    r = post(ASK, KEYED, "{\"virtual\":true}");
    assert(r.status == 200 && strstr(r.text, "{\"ok\":true,\"saved\":true,\"virtual\":true}"));

    static reply_t first;
    pthread_t thread;
    g_portal_hold = true;
    int before = g_portal_asked;
    assert(pthread_create(&thread, NULL, ask_main, &first) == 0);
    while (g_portal_asked == before) usleep(1000);
    r = post(ASK, KEYED, "{}");
    assert(r.status == 409 && strstr(r.text, "A permission window is already open."));
    g_portal_hold = false;
    assert(pthread_join(thread, NULL) == 0 && first.status == 200);
    assert(strstr(first.text, "\"virtual\":false"));
}

/* ---- waiting ---- */

typedef struct {
    char path[64];
    atomic_bool done;
    reply_t reply;
    pthread_t thread;
} waiter_t;

static void *wait_main(void *arg) {
    waiter_t *w = arg;
    w->reply = get(w->path, KEYED);
    w->done = true;
    return NULL;
}

static uint64_t version(void) {
    reply_t r = get("/api/hub/state", KEYED);
    const char *at = strstr(r.text, "\"version\":");
    assert(at);
    return strtoull(at + 10, NULL, 10);
}

/* R10: the word of each way. */
static void test_ways(void) {
    static const char *const words[] = {"lan", "bluetooth", "direct", "tailnet", "node", "internet", "router"};
    for (g_way = 0; g_way < 7; ++g_way) {
        char want[32];
        snprintf(want, sizeof(want), "\"route\":\"%s\"", words[g_way]);
        reply_t r = get("/api/hub/state", KEYED);
        assert(strstr(r.text, want));
        assert(strstr(r.text, "\"route\":\"\"")); /* the own device that is away */
    }
    g_way = 0;
}

static void test_waiting(tr_host_t *host) {
    static waiter_t w[GD_SERVICES_WAITING_MAX];
    uint64_t v = version();
    for (int i = 0; i < GD_SERVICES_WAITING_MAX; ++i) {
        snprintf(w[i].path, sizeof(w[i].path), "/api/hub/state?since=%llu", (unsigned long long)v);
        assert(pthread_create(&w[i].thread, NULL, wait_main, &w[i]) == 0);
    }
    usleep(500 * 1000);
    for (int i = 0; i < GD_SERVICES_WAITING_MAX; ++i) assert(!w[i].done);
    assert(get(w[0].path, KEYED).status == 503); /* the ninth */
    assert(version() == v);                         /* who does not wait still gets an answer */
    gd_services_changed(host->nearby->services);
    for (int i = 0; i < GD_SERVICES_WAITING_MAX; ++i) {
        assert(pthread_join(w[i].thread, NULL) == 0 && w[i].reply.status == 200);
    }
    assert(version() == v + 1);
    /* a host that stops lets them go */
    w[0].done = false;
    snprintf(w[0].path, sizeof(w[0].path), "/api/hub/state?since=%llu", (unsigned long long)(v + 1));
    assert(pthread_create(&w[0].thread, NULL, wait_main, &w[0]) == 0);
    usleep(300 * 1000);
    pthread_mutex_lock(&host->mu);
    host->stopping = true;
    pthread_mutex_unlock(&host->mu);
    time_t began = time(NULL);
    assert(pthread_join(w[0].thread, NULL) == 0 && w[0].reply.status == 200 && time(NULL) - began < 5);
}

static void file(const char *dir, const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    assert(f && fputs("x", f) >= 0 && fclose(f) == 0);
}

int main(void) {
    char dir[] = "/tmp/tr-host-hub-XXXXXX", settings[64];
    assert(mkdtemp(dir));
    snprintf(settings, sizeof(settings), "%s/settings.json", dir);
    assert(setenv("GHOSTDESK_SETTINGS_PATH", settings, 1) == 0);
    tr_host_t *host = calloc(1, sizeof(*host));
    assert(host);
    pthread_mutex_init(&host->mu, NULL);
    pthread_mutex_init(&host->direct_ctrl_mu, NULL);
    tr_host_grants_init(&host->grants);
    snprintf(host->local_key, sizeof(host->local_key), KEY);
    snprintf(host->direct_token, sizeof(host->direct_token), "A3K9M7");
    snprintf(host->web_dir, sizeof(host->web_dir), "%s", dir);
    file(dir, "tokens.css");
    file(dir, "index.html");

    static struct tr_host_nearby h;
    h.services = gd_services_new((tr_nearby_t *)(void *)&g_nearby, (tr_nearby_trust_t *)(void *)&g_nearby);
    const gd_service_ops_t echo = {.name = "echo", .state = echo_state, .action = echo_action, .stop = echo_stop};
    const gd_service_ops_t taken = {.name = "prompt"}, bad = {.name = "a/b"};
    assert(h.services && gd_services_add(h.services, &echo, NULL) && !gd_services_add(h.services, &echo, NULL));
    assert(!gd_services_add(h.services, &taken, NULL) && !gd_services_add(h.services, &bad, NULL));
    host->nearby = &h;
    host->hub = tr_host_hub_new();
    assert(host->hub && tr_host_start_http(host) == 0);
    g_port = tailhttp_port(host->http);
    host->direct_http = tr_host_start_direct_listener(host, 0);
    assert(g_port && host->direct_http);
    g_direct = tailhttp_port(host->direct_http);

    test_refusals(host);
    test_routes(host);
    test_portal_route();
    test_ways();
    test_waiting(host);

    tailhttp_stop(host->http);
    tailhttp_destroy(host->http);
    tailhttp_stop(host->direct_http);
    tailhttp_destroy(host->direct_http);
    tr_host_hub_free(host->hub);
    gd_services_free(h.services);
    assert(g_stopped);
    free(host);
    return 0;
}
