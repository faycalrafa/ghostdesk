#define TR_NEARBY_WIRE_INTERNAL
#include "tr_nearby_wire.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Length of the valid UTF-8 sequence at s, or 0. Rejects overlong forms,
 * surrogates and code points above U+10FFFF. */
static size_t utf8_seq(const unsigned char *s, size_t n) {
    if (s[0] < 0x80) return 1;
    size_t need;
    unsigned char lo = 0x80, hi = 0xBF;
    if (s[0] >= 0xC2 && s[0] <= 0xDF) {
        need = 2;
    } else if (s[0] >= 0xE0 && s[0] <= 0xEF) {
        need = 3;
        if (s[0] == 0xE0) lo = 0xA0;
        if (s[0] == 0xED) hi = 0x9F;
    } else if (s[0] >= 0xF0 && s[0] <= 0xF4) {
        need = 4;
        if (s[0] == 0xF0) lo = 0x90;
        if (s[0] == 0xF4) hi = 0x8F;
    } else {
        return 0;
    }
    if (n < need || s[1] < lo || s[1] > hi) return 0;
    for (size_t i = 2; i < need; ++i) {
        if ((s[i] & 0xC0) != 0x80) return 0;
    }
    return need;
}

/* Copies 1 to cap-1 bytes of UTF-8, with each control character (C0, DEL, C1,
 * and an escaped NUL) replaced by '_'. The result never grows. */
bool tr_nearby_wire_text(const char *src, size_t len, char *dst, size_t cap) {
    if (len == 0 || len >= cap) return false;
    const unsigned char *s = (const unsigned char *)src;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        size_t n = utf8_seq(s + i, len - i);
        if (n == 0) return false;
        bool control = (n == 1 && (s[i] < 0x20 || s[i] == 0x7F)) ||
                       (n == 2 && s[i] == 0xC2 && s[i + 1] < 0xA0);
        if (control) {
            dst[o++] = '_';
        } else {
            memcpy(dst + o, s + i, n);
            o += n;
        }
        i += n;
    }
    dst[o] = '\0';
    return true;
}

static bool copy_text_jv(const tr_jv_t *v, char *dst, size_t cap) {
    return tr_jv_is_str(v) && tr_nearby_wire_text(v->u.str.s, v->u.str.len, dst, cap);
}

/* Compares the whole string, so an escaped NUL cannot hide a suffix. */
bool tr_nearby_wire_is(const tr_jv_t *v, const char *want) {
    size_t n = strlen(want);
    return tr_jv_is_str(v) && v->u.str.len == n && memcmp(v->u.str.s, want, n) == 0;
}

void tr_nearby_wire_user(const tr_jv_t *root, char out[TR_NEARBY_USER_CAP]) {
    const tr_jv_t *v = tr_jv_get(root, "user");
    out[0] = '\0';
    if (tr_jv_is_str(v) && strlen(v->u.str.s) == v->u.str.len) (void)tr_nearby_user_clean(v->u.str.s, out);
}

static bool add_size(uint64_t *total, uint64_t size) {
    if (size > TR_NEARBY_SIZE_MAX || *total > TR_NEARBY_SIZE_MAX - size) return false;
    *total += size;
    return true;
}

tr_jv_t *tr_nearby_wire_parse(const char *json, size_t len) {
    if (!json || len == 0 || len > TR_NEARBY_FRAME_MAX) return NULL;
    tr_jv_t *root = tr_json_parse(json, len);
    if (root && !tr_jv_is_obj(root)) {
        tr_json_free(root);
        root = NULL;
    }
    return root;
}

static bool parse_files(const tr_jv_t *files, tr_nearby_offer_t *out) {
    if (!tr_jv_is_arr(files)) return false;
    size_t count = files->u.arr.count;
    if (count == 0 || count > TR_NEARBY_FILES_MAX) return false;
    out->files = (tr_nearby_file_t *)calloc(count, sizeof(*out->files));
    if (!out->files) return false;
    out->count = count;
    for (size_t i = 0; i < count; ++i) {
        const tr_jv_t *item = files->u.arr.items[i];
        if (!tr_jv_is_obj(item)) return false;
        if (!copy_text_jv(tr_jv_get(item, "name"), out->files[i].name,
                          sizeof(out->files[i].name))) {
            return false;
        }
        const tr_jv_t *size = tr_jv_get(item, "size");
        if (!tr_jv_is_int(size) || size->u.num.i < 0) return false;
        out->files[i].size = (uint64_t)size->u.num.i;
        if (!add_size(&out->total, out->files[i].size)) return false;
    }
    return true;
}

bool tr_nearby_offer_parse(const char *json, size_t len, tr_nearby_offer_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;

    const tr_jv_t *v = tr_jv_get(root, "v");
    const tr_jv_t *device = tr_jv_get(root, "device");
    bool ok = tr_jv_is_int(v) && v->u.num.i == 1 &&
              tr_nearby_wire_is(tr_jv_get(root, "type"), "offer") &&
              copy_text_jv(tr_jv_get(root, "name"), out->name, sizeof(out->name)) &&
              tr_jv_is_str(device) &&
              parse_files(tr_jv_get(root, "files"), out);
    if (ok) {
        snprintf(out->device, sizeof(out->device), "%s",
                 tr_nearby_wire_is(device, "phone") ? "phone" : "desktop");
        tr_nearby_wire_user(root, out->user);
        const tr_jv_t *tid = tr_jv_get(root, "tid");
        if (tid) {
            const char *ts = tr_jv_str(tid, "");
            if (strlen(ts) != 16 || strspn(ts, "0123456789abcdef") != 16) ok = false;
            else snprintf(out->tid, sizeof(out->tid), "%s", ts);
        }
    }
    if (!ok) tr_nearby_offer_free(out);
    tr_json_free(root);
    return ok;
}

void tr_nearby_offer_free(tr_nearby_offer_t *offer) {
    if (!offer) return;
    free(offer->files);
    memset(offer, 0, sizeof(*offer));
}

char *tr_nearby_offer_build(const tr_nearby_offer_t *offer) {
    if (!offer || !offer->files || offer->count == 0 || offer->count > TR_NEARBY_FILES_MAX) {
        return NULL;
    }
    char text[256];
    if (!tr_nearby_wire_text(offer->name, strnlen(offer->name, sizeof(offer->name)), text,
                   sizeof(offer->name))) {
        return NULL;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "offer");
    tr_jb_kv_str(&jb, "name", text);
    tr_jb_kv_str(&jb, "device", strcmp(offer->device, "phone") == 0 ? "phone" : "desktop");
    if (offer->user[0]) tr_jb_kv_str(&jb, "user", offer->user);
    if (offer->tid[0]) tr_jb_kv_str(&jb, "tid", offer->tid);
    tr_jb_kv_arr_begin(&jb, "files");
    uint64_t total = 0;
    for (size_t i = 0; i < offer->count; ++i) {
        const tr_nearby_file_t *f = &offer->files[i];
        if (!add_size(&total, f->size) ||
            !tr_nearby_wire_text(f->name, strnlen(f->name, sizeof(f->name)), text, sizeof(text))) {
            tr_jb_free(&jb);
            return NULL;
        }
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "name", text);
        tr_jb_kv_uint(&jb, "size", f->size);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json && len > TR_NEARBY_FRAME_MAX) {
        free(json);
        json = NULL;
    }
    return json;
}

tr_nearby_message_t tr_nearby_message_type(const char *json, size_t len) {
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    const tr_jv_t *type = root ? tr_jv_get(root, "type") : NULL;
    tr_nearby_message_t out = tr_nearby_wire_is(type, "hello")   ? TR_NEARBY_MESSAGE_HELLO
                              : tr_nearby_wire_is(type, "offer") ? TR_NEARBY_MESSAGE_OFFER
                              : tr_nearby_wire_is(type, "pair")  ? TR_NEARBY_MESSAGE_PAIR
                              : tr_nearby_wire_is(type, "connect") ? TR_NEARBY_MESSAGE_CONNECT
                              : tr_nearby_wire_is(type, "unpair")  ? TR_NEARBY_MESSAGE_UNPAIR
                              : tr_nearby_wire_is(type, "service") ? TR_NEARBY_MESSAGE_SERVICE
                              : tr_nearby_wire_is(type, "join")    ? TR_NEARBY_MESSAGE_JOIN
                                                                   : TR_NEARBY_MESSAGE_OTHER;
    tr_json_free(root);
    return out;
}

bool tr_nearby_join_parse(const char *json, size_t len, char token[33]) {
    token[0] = '\0';
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    const tr_jv_t *v = tr_jv_get(root, "v"), *t = tr_jv_get(root, "token");
    char name[64];
    bool ok = tr_jv_is_int(v) && v->u.num.i == 1 && tr_nearby_wire_is(tr_jv_get(root, "type"), "join") &&
              copy_text_jv(tr_jv_get(root, "name"), name, sizeof(name)) && tr_jv_is_str(tr_jv_get(root, "device")) &&
              tr_jv_is_str(t) && t->u.str.len == 32 && strspn(t->u.str.s, "0123456789abcdef") == 32;
    if (ok) memcpy(token, t->u.str.s, 33);
    tr_json_free(root);
    return ok;
}

static bool wire_ipv4_shareable(const char *s, size_t len, char out[16]) {
    if (!s || len == 0 || len >= 16) return false;
    char buf[16];
    memcpy(buf, s, len);
    buf[len] = '\0';
    struct in_addr in = {0};
    if (inet_pton(AF_INET, buf, &in) != 1) return false;
    uint32_t h = ntohl(in.s_addr);
    uint8_t a = (uint8_t)(h >> 24), b = (uint8_t)((h >> 16) & 0xFF);
    bool lan = (a == 10) || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) ||
               (a == 169 && b == 254);
    bool tailnet = (a == 100 && (b & 0xC0) == 0x40);
    if (!lan && !tailnet) return false;
    return inet_ntop(AF_INET, &in, out, 16) != NULL;
}

static size_t parse_ip_list(const tr_jv_t *arr, char out[][16], size_t cap) {
    if (!tr_jv_is_arr(arr)) return 0;
    size_t n = 0;
    for (size_t i = 0; i < arr->u.arr.count && n < cap; ++i) {
        const tr_jv_t *it = arr->u.arr.items[i];
        char ip[16];
        if (!tr_jv_is_str(it) || !wire_ipv4_shareable(it->u.str.s, it->u.str.len, ip)) continue;
        bool dup = false;
        for (size_t k = 0; k < n && !dup; ++k) dup = strcmp(out[k], ip) == 0;
        if (!dup) memcpy(out[n++], ip, sizeof(ip));
    }
    return n;
}

static void parse_hello_mesh(const tr_jv_t *root, tr_nearby_hello_t *out) {
    out->ip_count = parse_ip_list(tr_jv_get(root, "ips"), out->ips, TR_NEARBY_HELLO_IPS_MAX);
    const tr_jv_t *peers = tr_jv_get(root, "peers");
    if (!tr_jv_is_arr(peers)) return;
    for (size_t i = 0; i < peers->u.arr.count && out->peer_count < TR_NEARBY_HELLO_PEERS_MAX; ++i) {
        const tr_jv_t *p = peers->u.arr.items[i];
        if (!tr_jv_is_obj(p)) continue;
        const tr_jv_t *port = tr_jv_get(p, "port");
        if (!tr_jv_is_int(port) || port->u.num.i < 1 || port->u.num.i > UINT16_MAX) continue;
        tr_nearby_peer_hint_t hint = {.port = (uint16_t)port->u.num.i};
        hint.ip_count = parse_ip_list(tr_jv_get(p, "ips"), hint.ips, TR_NEARBY_PEER_IPS_MAX);
        if (hint.ip_count > 0) out->peers[out->peer_count++] = hint;
    }
}

bool tr_nearby_hello_parse(const char *json, size_t len, bool answer, tr_nearby_hello_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;

    const tr_jv_t *v = tr_jv_get(root, "v");
    const tr_jv_t *name = tr_jv_get(root, "name");
    const tr_jv_t *device = tr_jv_get(root, "device");
    const tr_jv_t *port = answer ? NULL : tr_jv_get(root, "port");
    bool ok = tr_nearby_wire_is(tr_jv_get(root, "type"), "hello") &&
              (answer ? name && device : tr_jv_is_int(v) && v->u.num.i == 1) &&
              (!name || copy_text_jv(name, out->name, sizeof(out->name))) &&
              (!device || tr_jv_is_str(device)) &&
              (!port || (tr_jv_is_int(port) && port->u.num.i >= 1 && port->u.num.i <= UINT16_MAX));
    if (ok && (answer || (name && device && port))) {
        snprintf(out->device, sizeof(out->device), "%s",
                 tr_nearby_wire_is(device, "phone") ? "phone" : "desktop");
        tr_nearby_wire_user(root, out->user);
        if (port) out->port = (uint16_t)port->u.num.i;
        parse_hello_mesh(root, out);
    } else {
        memset(out, 0, sizeof(*out)); /* part of an introduction is none */
    }
    tr_json_free(root);
    return ok;
}

static void build_ip_array(tr_jb_t *jb, const char *key, const char ips[][16], size_t count, size_t cap) {
    size_t lim = count < cap ? count : cap;
    bool opened = false;
    for (size_t i = 0; i < lim; ++i) {
        char norm[16];
        if (!wire_ipv4_shareable(ips[i], strnlen(ips[i], 16), norm)) continue;
        if (!opened) {
            tr_jb_kv_arr_begin(jb, key);
            opened = true;
        }
        tr_jb_str(jb, norm);
    }
    if (opened) tr_jb_arr_end(jb);
}

static void build_hello_mesh(tr_jb_t *jb, const tr_nearby_hello_t *hello) {
    if (hello->ip_count > 0) build_ip_array(jb, "ips", hello->ips, hello->ip_count, TR_NEARBY_HELLO_IPS_MAX);
    size_t peers = hello->peer_count < TR_NEARBY_HELLO_PEERS_MAX ? hello->peer_count : TR_NEARBY_HELLO_PEERS_MAX;
    bool opened = false;
    for (size_t i = 0; i < peers; ++i) {
        const tr_nearby_peer_hint_t *p = &hello->peers[i];
        if (p->port == 0 || p->ip_count == 0) continue;
        char valid[TR_NEARBY_PEER_IPS_MAX][16];
        size_t vc = 0, lim = p->ip_count < TR_NEARBY_PEER_IPS_MAX ? p->ip_count : TR_NEARBY_PEER_IPS_MAX;
        for (size_t k = 0; k < lim; ++k) {
            if (wire_ipv4_shareable(p->ips[k], strnlen(p->ips[k], 16), valid[vc])) vc++;
        }
        if (vc == 0) continue;
        if (!opened) {
            tr_jb_kv_arr_begin(jb, "peers");
            opened = true;
        }
        tr_jb_obj_begin(jb);
        tr_jb_kv_int(jb, "port", p->port);
        build_ip_array(jb, "ips", valid, vc, TR_NEARBY_PEER_IPS_MAX);
        tr_jb_obj_end(jb);
    }
    if (opened) tr_jb_arr_end(jb);
}

char *tr_nearby_hello_build(const tr_nearby_hello_t *hello, bool answer) {
    if (!hello) return NULL;
    bool named = answer || hello->port != 0;
    char name[sizeof(hello->name)];
    if (named && !tr_nearby_wire_text(hello->name, strnlen(hello->name, sizeof(hello->name)), name, sizeof(name))) {
        return NULL;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    if (!answer) tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "hello");
    if (named) {
        tr_jb_kv_str(&jb, "name", name);
        tr_jb_kv_str(&jb, "device", strcmp(hello->device, "phone") == 0 ? "phone" : "desktop");
        if (hello->user[0]) tr_jb_kv_str(&jb, "user", hello->user);
        if (!answer) tr_jb_kv_int(&jb, "port", hello->port);
        build_hello_mesh(&jb, hello);
    }
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

static const char *known_reason(const char *reason) {
    static const char *const reasons[] = {"declined", "timeout", "busy", "limit", "space",
                                          "hidden", "invalid", "size", "storage",
                                          "nopasskey", "passkey", "unavailable",
                                          "unpaired", "off", "full", "permission", "slow", "radio", "missing",
                                          "paused", "changed"};
    for (size_t i = 0; reason && i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        if (strcmp(reason, reasons[i]) == 0) return reasons[i];
    }
    return NULL;
}

bool tr_nearby_reply_parse(const char *json, size_t len, tr_nearby_reply_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->file = -1;
    out->at = -1;
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;

    static const char *const types[] = {"accept", "refuse", "done", "error"};
    const tr_jv_t *type = tr_jv_get(root, "type");
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        if (tr_nearby_wire_is(type, types[i])) snprintf(out->type, sizeof(out->type), "%s", types[i]);
    }
    bool ok = out->type[0] != '\0';
    if (strcmp(out->type, "done") == 0) {
        const tr_jv_t *saved = tr_jv_get(root, "saved");
        ok = tr_jv_is_int(saved) && saved->u.num.i >= 0;
        if (ok) out->saved = saved->u.num.i;
    } else if (strcmp(out->type, "accept") == 0) {
        const tr_jv_t *fv = tr_jv_get(root, "file");
        const tr_jv_t *av = tr_jv_get(root, "at");
        if (fv || av) {
            ok = tr_jv_is_int(fv) && tr_jv_is_int(av) && fv->u.num.i >= 0 && av->u.num.i >= 0;
            if (ok) { out->file = fv->u.num.i; out->at = av->u.num.i; }
        }
    } else if (strcmp(out->type, "refuse") == 0 || strcmp(out->type, "error") == 0) {
        const char *reason = known_reason(tr_jv_str(tr_jv_get(root, "reason"), NULL));
        if (reason) snprintf(out->reason, sizeof(out->reason), "%s", reason);
    }
    if (!ok) memset(out, 0, sizeof(*out));
    tr_json_free(root);
    return ok;
}

char *tr_nearby_reply_build(const char *type, const char *reason, int64_t saved) {
    if (!type) return NULL;
    bool done = strcmp(type, "done") == 0;
    bool negative = strcmp(type, "refuse") == 0 || strcmp(type, "error") == 0;
    if (!done && !negative && strcmp(type, "accept") != 0) return NULL;
    if ((done && saved < 0) || (negative && !known_reason(reason))) return NULL;

    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", type);
    if (negative) tr_jb_kv_str(&jb, "reason", reason);
    if (done) tr_jb_kv_int(&jb, "saved", saved);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

char *tr_nearby_accept_build(size_t file, uint64_t at) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "accept");
    tr_jb_kv_uint(&jb, "file", file);
    tr_jb_kv_uint(&jb, "at", at);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}
