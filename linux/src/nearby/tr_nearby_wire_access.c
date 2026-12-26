#define TR_NEARBY_WIRE_INTERNAL
#include "tr_nearby_wire.h"

#include <stdio.h>
#include <string.h>

/* The messages that let a device control a computer, and the one that ends a pairing. */

static bool token_ok(const char *token) {
    return strlen(token) == 64 && strspn(token, "0123456789abcdef") == 64;
}

bool tr_nearby_access_url_ok(const char *url) {
    static const char scheme[] = "https://", suffix[] = ".ts.net";
    if (!url || strncmp(url, scheme, sizeof(scheme) - 1) != 0) return false;
    const char *host = url + sizeof(scheme) - 1;
    size_t len = strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.");
    size_t tail = sizeof(suffix) - 1;
    if (len <= tail || len > 253 || host[0] == '.' || memcmp(host + len - tail, suffix, tail) != 0) return false;
    for (size_t i = 1; i < len; ++i) {
        if (host[i] == '.' && host[i - 1] == '.') return false;
    }
    const char *rest = host + len;
    if (!*rest) return true;
    if (*rest++ != ':') return false;
    size_t digits = strspn(rest, "0123456789");
    long port = 0;
    for (size_t i = 0; i < digits && digits <= 5; ++i) port = port * 10 + (rest[i] - '0');
    return !rest[digits] && port >= 1 && port <= 65535;
}

bool tr_nearby_connect_parse(const char *json, size_t len, tr_nearby_connect_t *out) {
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    const tr_jv_t *v = tr_jv_get(root, "v"), *device = tr_jv_get(root, "device"), *name = tr_jv_get(root, "name");
    bool ok = tr_jv_is_int(v) && v->u.num.i == 1 && tr_nearby_wire_is(tr_jv_get(root, "type"), "connect") &&
              tr_jv_is_str(name) &&
              tr_nearby_wire_text(name->u.str.s, name->u.str.len, out->name, sizeof(out->name)) && tr_jv_is_str(device);
    if (ok) {
        snprintf(out->device, sizeof(out->device), "%s", tr_nearby_wire_is(device, "phone") ? "phone" : "desktop");
        tr_nearby_wire_user(root, out->user);
    } else {
        memset(out, 0, sizeof(*out));
    }
    tr_json_free(root);
    return ok;
}

char *tr_nearby_connect_build(const tr_nearby_connect_t *ask) {
    char name[sizeof(ask->name)];
    if (!tr_nearby_wire_text(ask->name, strnlen(ask->name, sizeof(ask->name)), name, sizeof(name))) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "connect");
    tr_jb_kv_str(&jb, "name", name);
    tr_jb_kv_str(&jb, "device", strcmp(ask->device, "phone") == 0 ? "phone" : "desktop");
    if (ask->user[0]) tr_jb_kv_str(&jb, "user", ask->user);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

/* One wrong field spoils the answer: part of a permission is none. */
bool tr_nearby_access_parse(const char *json, size_t len, tr_nearby_access_grant_t *out) {
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    const tr_jv_t *port = tr_jv_get(root, "port"), *token = tr_jv_get(root, "token"), *url = tr_jv_get(root, "url");
    bool ok = tr_nearby_wire_is(tr_jv_get(root, "type"), "access") && !port == !token && (port || url);
    if (ok && port) {
        ok = tr_jv_is_int(port) && port->u.num.i >= 1 && port->u.num.i <= UINT16_MAX && tr_jv_is_str(token) &&
             strlen(token->u.str.s) == token->u.str.len && token_ok(token->u.str.s);
        if (ok) {
            out->port = (uint16_t)port->u.num.i;
            memcpy(out->token, token->u.str.s, sizeof(out->token));
        }
    }
    if (ok && url) {
        ok = tr_jv_is_str(url) && url->u.str.len < sizeof(out->url) && strlen(url->u.str.s) == url->u.str.len &&
             tr_nearby_access_url_ok(url->u.str.s);
        if (ok) memcpy(out->url, url->u.str.s, url->u.str.len + 1);
    }
    if (!ok) memset(out, 0, sizeof(*out));
    tr_json_free(root);
    return ok;
}

char *tr_nearby_access_build(const tr_nearby_access_grant_t *g) {
    bool local = g->port != 0, served = g->url[0] != '\0';
    if ((!local && !served) || (local && !token_ok(g->token)) || (served && !tr_nearby_access_url_ok(g->url))) {
        return NULL;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "access");
    if (local) {
        tr_jb_kv_int(&jb, "port", g->port);
        tr_jb_kv_str(&jb, "token", g->token);
    }
    if (served) tr_jb_kv_str(&jb, "url", g->url);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

char *tr_nearby_unpair_build(bool left) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "unpair");
    if (left) tr_jb_kv_bool(&jb, "left", true);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

bool tr_nearby_unpair_left(const char *json, size_t len) {
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    bool left = root && tr_jv_bool(tr_jv_get(root, "left"), false);
    tr_json_free(root);
    return left;
}
