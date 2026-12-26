#include "tr_host_hub.h"

#include "tr_host_internal.h"
#include "tr_host_nearby_internal.h"
#include "tr_settings.h"

#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICKETS 8
#define TICKET_MS 30000ULL
#define COOKIES 8
#define COOKIE_S (12 * 60 * 60)
#define STATE_WAIT_MS 25000
#define COOKIE_NAME "gd_hub"

/* A ticket or a cookie: 64 hex digits; empty when free. */
typedef struct {
    char value[65];
    uint64_t until_ms;
} secret_t;

struct tr_host_hub {
    pthread_mutex_t mu;
    secret_t tickets[TICKETS];
    secret_t cookies[COOKIES];
};

tr_host_hub_t *tr_host_hub_new(void) {
    tr_host_hub_t *hub = calloc(1, sizeof(*hub));
    if (hub) pthread_mutex_init(&hub->mu, NULL);
    return hub;
}

void tr_host_hub_free(tr_host_hub_t *hub) {
    if (!hub) return;
    pthread_mutex_destroy(&hub->mu);
    OPENSSL_cleanse(hub, sizeof(*hub));
    free(hub);
}

/* Takes a free place, or that of the one that ends first. With the lock held. */
static bool mint(secret_t *list, size_t count, uint64_t now, uint64_t life_ms, char out[65]) {
    if (!tr_host_generate_random_hex(out, 32)) return false;
    secret_t *place = &list[0];
    for (size_t i = 0; i < count; ++i) {
        if (!list[i].value[0] || list[i].until_ms <= now) {
            place = &list[i];
            break;
        }
        if (list[i].until_ms < place->until_ms) place = &list[i];
    }
    memcpy(place->value, out, 65);
    place->until_ms = now + life_ms;
    return true;
}

/* The live entry that holds `value`, or NULL. With the lock held. */
static secret_t *match(secret_t *list, size_t count, uint64_t now, const char *value) {
    secret_t *found = NULL;
    for (size_t i = 0; i < count; ++i) {
        if (list[i].value[0] && list[i].until_ms > now && tailhttp_const_time_eq(list[i].value, value)) {
            found = &list[i];
        }
    }
    return found;
}

static void forbidden(tailhttp_conn_t *conn) {
    tailhttp_send_error(conn, 403, "Open this page again from the GhostDesk panel.", NULL, false);
}

static uint16_t bound_port(const tr_host_t *host) {
    return host->http ? tailhttp_port(host->http) : host->cfg.port;
}

/* From a program or browser of this computer, addressed to it by name. Tailscale Serve reaches
 * the host over loopback too, so what a proxy adds refuses the request. */
static bool from_here(const tr_host_t *host, const tailhttp_req_t *req, bool is_direct_req) {
    if (is_direct_req || host->cfg.direct_mode) return false;
    if (strcmp(req->peer_ip, "127.0.0.1") != 0 && strcmp(req->peer_ip, "::1") != 0) return false;
    static const char *const proxied[] = {"X-Forwarded-For", "X-Forwarded-Host", "Tailscale-User-Login",
                                          "Tailscale-Funnel-Request"};
    for (size_t i = 0; i < sizeof(proxied) / sizeof(proxied[0]); ++i) {
        if (tailhttp_header(req, proxied[i])) return false;
    }
    const char *name = tailhttp_header(req, "Host");
    if (!name) return false;
    char ip[32], local[32];
    snprintf(ip, sizeof(ip), "127.0.0.1:%u", (unsigned)bound_port(host));
    snprintf(local, sizeof(local), "localhost:%u", (unsigned)bound_port(host));
    return strcmp(name, ip) == 0 || strcmp(name, local) == 0;
}

static bool own_origin(const tailhttp_req_t *req) {
    const char *origin = tailhttp_header(req, "Origin"), *name = tailhttp_header(req, "Host");
    char expected[64];
    snprintf(expected, sizeof(expected), "http://%s", name ? name : "");
    return origin && strcmp(origin, expected) == 0;
}

static bool has_key(const tr_host_t *host, const tailhttp_req_t *req) {
    const char *key = tailhttp_header(req, TR_LOCAL_KEY_HEADER);
    return key && host->local_key[0] && tailhttp_const_time_eq(key, host->local_key);
}

static bool has_cookie(tr_host_hub_t *hub, const tailhttp_req_t *req) {
    char value[80] = "";
    if (!hub || !tailhttp_cookie(req, COOKIE_NAME, value, sizeof(value)) || strlen(value) != 64) return false;
    pthread_mutex_lock(&hub->mu);
    bool ok = match(hub->cookies, COOKIES, tr_host_now_ms(), value) != NULL;
    pthread_mutex_unlock(&hub->mu);
    return ok;
}

/* ---- the way in ---- */

static void handle_ticket(tr_host_hub_t *hub, tailhttp_conn_t *conn) {
    char value[65], json[96];
    pthread_mutex_lock(&hub->mu);
    bool ok = mint(hub->tickets, TICKETS, tr_host_now_ms(), TICKET_MS, value);
    pthread_mutex_unlock(&hub->mu);
    if (!ok) {
        tailhttp_send_error(conn, 500, "No ticket could be made.", NULL, false);
        return;
    }
    int len = snprintf(json, sizeof(json), "{\"ticket\":\"%s\"}", value);
    tailhttp_send_json(conn, 200, json, (size_t)len, NULL);
}

static void handle_enter(tr_host_hub_t *hub, tailhttp_conn_t *conn, const char *ticket) {
    char cookie[65], headers[320];
    uint64_t now = tr_host_now_ms();
    pthread_mutex_lock(&hub->mu);
    secret_t *t = strlen(ticket) == 64 ? match(hub->tickets, TICKETS, now, ticket) : NULL;
    if (t) OPENSSL_cleanse(t, sizeof(*t)); /* once only */
    bool ok = t && mint(hub->cookies, COOKIES, now, COOKIE_S * 1000ULL, cookie);
    pthread_mutex_unlock(&hub->mu);
    if (!ok) {
        forbidden(conn);
        return;
    }
    snprintf(headers, sizeof(headers),
             "Location: /hub/index.html\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
             "Set-Cookie: " COOKIE_NAME "=%s; HttpOnly; SameSite=Strict; Path=/api/hub\r\n",
             cookie);
    tailhttp_send_bytes(conn, 303, "text/plain", "", 0, headers);
}

/* The public files of the web folder that the page is made of. */
static bool page_file(const char *path) {
    if (strncmp(path, "/api/", 5) == 0) return false;
    if (strncmp(path, "/hub/", 5) == 0) return true;
    static const char *const kinds[] = {".js", ".css", ".json", ".svg", ".png"};
    const char *dot = strrchr(path, '.');
    for (size_t i = 0; dot && i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        if (strcmp(dot, kinds[i]) == 0) return true;
    }
    return false;
}

/* ---- the routes ---- */

static bool stopping(void *user) {
    tr_host_t *host = user;
    pthread_mutex_lock(&host->mu);
    bool stop = host->stopping;
    pthread_mutex_unlock(&host->mu);
    return stop;
}

static void reply(tailhttp_conn_t *conn, int status, tr_jb_t *out, const char *err) {
    size_t len = 0;
    char *json = tr_jb_take(out, &len);
    if (status != 200) {
        tailhttp_send_error(conn, status, err[0] ? err : "This did not work.", NULL, false);
    } else {
        tailhttp_send_json(conn, 200, json && len ? json : "{}", json && len ? len : 2, NULL);
    }
    free(json);
}

static void handle_state(tr_host_t *host, gd_services_t *s, tailhttp_conn_t *conn, const tailhttp_req_t *req) {
    char since[24] = "";
    (void)tailhttp_query_param(req, "since", since, sizeof(since));
    tr_nearby_looking(gd_services_nearby(s));
    if (!gd_services_wait(s, strtoull(since, NULL, 10), STATE_WAIT_MS, stopping, host)) {
        tailhttp_send_error(conn, 503, "Too many pages are open.", NULL, false);
        return;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    gd_services_state(s, &jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void send_picture(void *user, const uint8_t *png, size_t len) {
    /* tailhttp adds "nosniff" to every answer. */
    tailhttp_send_bytes(user, 200, "image/png", png, len, "Cache-Control: no-store\r\n");
}

static void handle_post(gd_services_t *s, tailhttp_conn_t *conn, const tailhttp_req_t *req, const char *rest) {
    tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
    const char *slash = strchr(rest, '/');
    char service[16] = "", err[320] = "";
    int status = 404;
    tr_jb_t out;
    tr_jb_init(&out, 0);
    if (strcmp(rest, "prompt") == 0) {
        status = gd_services_prompt(s, body, err, sizeof(err));
    } else if (strcmp(rest, "friend") == 0) {
        status = gd_services_friend(s, body, err, sizeof(err));
    } else if (slash && (size_t)(slash - rest) < sizeof(service)) {
        memcpy(service, rest, (size_t)(slash - rest));
        status = gd_services_action(s, service, slash + 1, body, &out, err, sizeof(err));
    } else {
        snprintf(err, sizeof(err), "Endpoint not implemented");
    }
    reply(conn, status, &out, err);
    tr_json_free(body);
}

bool tr_host_handle_hub(struct tr_host *host, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                        bool is_direct_req) {
    bool api = strncmp(req->path, "/api/hub/", 9) == 0;
    bool get = strcmp(req->method, "GET") == 0, post = strcmp(req->method, "POST") == 0;
    if (!api && strncmp(req->path, "/hub/", 5) != 0) {
        /* A browser of this computer is no proxy and holds no key: only the page's files. */
        if (!get || !page_file(req->path) || !from_here(host, req, is_direct_req)) return false;
        tailhttp_serve_static(conn, host->web_dir, req->path);
        return true;
    }
    if (!from_here(host, req, is_direct_req)) {
        forbidden(conn);
        return true;
    }
    pthread_mutex_lock(&host->mu);
    struct tr_host_nearby *h = host->nearby;
    tr_host_hub_t *hub = host->hub;
    pthread_mutex_unlock(&host->mu);
    /* Requests end before tr_host_nearby_stop(), so both stay valid here. */
    gd_services_t *s = h ? h->services : NULL;
    const char *enter = "/hub/enter/";

    if (!api) {
        if (!get) {
            forbidden(conn);
        } else if (strncmp(req->path, enter, strlen(enter)) != 0) {
            tailhttp_serve_static(conn, host->web_dir, req->path);
        } else if (hub) {
            handle_enter(hub, conn, req->path + strlen(enter));
        } else {
            forbidden(conn);
        }
        return true;
    }
    const char *rest = req->path + strlen("/api/hub/");
    const char *picture = "screen/picture/"; /* then the channel */
    bool ticket = strcmp(rest, "ticket") == 0;
    /* A ticket only for who holds the local key; the rest also for who came in with one. */
    bool allowed = ticket ? tr_host_is_local_request(host, req, is_direct_req)
                          : has_key(host, req) || has_cookie(hub, req);
    if (!allowed || (!get && !own_origin(req))) {
        forbidden(conn);
    } else if (!s || !hub) {
        tailhttp_send_error(conn, 503, "Nearby sharing is not available.", NULL, false);
    } else if (ticket && post) {
        handle_ticket(hub, conn);
    } else if (get && strcmp(rest, "state") == 0) {
        handle_state(host, s, conn, req);
    } else if (get && strncmp(rest, picture, strlen(picture)) == 0) {
        if (!gd_services_picture(s, rest + strlen(picture), send_picture, conn)) {
            tailhttp_send_error(conn, 404, "That picture is no longer here.", NULL, false);
        }
    } else if (post && !ticket) {
        handle_post(s, conn, req, rest);
    } else {
        tailhttp_send_error(conn, 404, "Endpoint not implemented", NULL, false);
    }
    return true;
}
