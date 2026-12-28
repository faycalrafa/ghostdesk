#include "tr_host_hub.h"

#include "tr_host_internal.h"
#include "tr_host_nearby_internal.h"
#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STATE_WAIT_MS 25000

struct tr_host_hub {
    int unused;
};

tr_host_hub_t *tr_host_hub_new(void) {
    return calloc(1, sizeof(tr_host_hub_t));
}

void tr_host_hub_free(tr_host_hub_t *hub) {
    free(hub);
}

static void forbidden(tailhttp_conn_t *conn) {
    tailhttp_send_error(conn, 403, "Local access required.", NULL, false);
}

static uint16_t bound_port(const tr_host_t *host) {
    return host->http ? tailhttp_port(host->http) : host->cfg.port;
}

/* From a program of this computer, addressed to it by name. Tailscale Serve reaches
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

/* Only pictures, and only when the first bytes are what the message says they are. */
static bool send_media(void *user, const char *mime, const uint8_t *data, size_t len) {
    static const struct {
        const char *mime, *start;
        size_t at, n;
    } types[] = {{"image/jpeg", "\xff\xd8\xff", 0, 3}, {"image/png", "\x89PNG\r\n\x1a\n", 0, 8},
                 {"image/webp", "WEBP", 8, 4},          {"image/gif", "GIF8", 0, 4}};
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        if (strcmp(mime, types[i].mime) != 0 || len < types[i].at + types[i].n ||
            memcmp(data + types[i].at, types[i].start, types[i].n) != 0 ||
            (types[i].at && memcmp(data, "RIFF", 4) != 0)) {
            continue;
        }
        tailhttp_send_bytes(user, 200, types[i].mime, data, len, "Cache-Control: no-store\r\n");
        return true;
    }
    return false;
}

/* "<contact>/<message>" */
static bool media(gd_services_t *s, const char *rest, tailhttp_conn_t *conn) {
    char contact[33], message[33];
    if (strlen(rest) != 65 || rest[32] != '/') return false;
    memcpy(contact, rest, 32);
    memcpy(message, rest + 33, 33);
    contact[32] = '\0';
    return gd_services_chat_media(s, contact, message, send_media, conn);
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
    if (strncmp(req->path, "/api/hub/", 9) != 0) return false;
    bool get = strcmp(req->method, "GET") == 0, post = strcmp(req->method, "POST") == 0;
    if (!from_here(host, req, is_direct_req) || !has_key(host, req) || (!get && !own_origin(req))) {
        forbidden(conn);
        return true;
    }
    pthread_mutex_lock(&host->mu);
    struct tr_host_nearby *h = host->nearby;
    tr_host_hub_t *hub = host->hub;
    pthread_mutex_unlock(&host->mu);
    /* Requests end before tr_host_nearby_stop(), so both stay valid here. */
    gd_services_t *s = h ? h->services : NULL;

    const char *rest = req->path + strlen("/api/hub/");
    const char *picture = "screen/picture/"; /* then the channel */
    const char *file = "chat/media/";        /* then the contact and the message */
    const char *face = "face/";              /* then the person */
    if (!s || !hub) {
        tailhttp_send_error(conn, 503, "Nearby sharing is not available.", NULL, false);
    } else if (strcmp(rest, "ticket") == 0) {
        tailhttp_send_error(conn, 404, "Endpoint not implemented", NULL, false);
    } else if (get && strcmp(rest, "state") == 0) {
        handle_state(host, s, conn, req);
    } else if (get && strncmp(rest, picture, strlen(picture)) == 0) {
        if (!gd_services_picture(s, rest + strlen(picture), send_picture, conn)) {
            tailhttp_send_error(conn, 404, "That picture is no longer here.", NULL, false);
        }
    } else if (get && strncmp(rest, file, strlen(file)) == 0) {
        if (!media(s, rest + strlen(file), conn)) {
            tailhttp_send_error(conn, 404, "This file is not here.", NULL, false);
        }
    } else if (get && strncmp(rest, face, strlen(face)) == 0) {
        if (!gd_services_face(s, rest + strlen(face), send_media, conn)) {
            tailhttp_send_error(conn, 404, "This file is not here.", NULL, false);
        }
    } else if (post) {
        handle_post(s, conn, req, rest);
    } else {
        tailhttp_send_error(conn, 404, "Endpoint not implemented", NULL, false);
    }
    return true;
}
