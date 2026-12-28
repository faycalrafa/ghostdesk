/* The bytes of R13 and their text. */
#include "tr_invite.h"

#include <stdio.h>
#include <string.h>

#define BYTES_MAX 192 /* (TR_INVITE_TEXT_MAX - 15) * 3 / 4 */
#define NAME_SHORT 16

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

bool tr_invite_compact(const char *text, char *out, size_t cap) {
    size_t o = 0;
    for (; text && *text; ++text) {
        if (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') continue;
        if (o + 1 >= cap) return false;
        out[o++] = *text;
    }
    if (cap) out[o] = '\0';
    return cap != 0;
}

static uint32_t crc32_of(const uint8_t *data, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int k = 0; k < 8; ++k) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool id_bytes(const char *id, uint8_t out[16]) {
    if (strlen(id) != 32) return false;
    for (size_t i = 0; i < 16; ++i) {
        const int high = digit(id[2 * i]), low = digit(id[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = (uint8_t)(high << 4 | low);
    }
    return true;
}

/* The longest start of `text` of at most `max` bytes that ends between two characters. */
static size_t border(const char *text, size_t max) {
    size_t len = strlen(text);
    if (len <= max) return len;
    len = max;
    while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) len--;
    return len;
}

static size_t size_of(const tr_invite_t *v) {
    return 29 + strlen(v->user) + strlen(v->name) + 6 * v->ep_count + 22 * v->node_count;
}

static void put_ep(uint8_t *out, const tr_invite_ep_t *ep) {
    memcpy(out, ep->ip, 4);
    out[4] = (uint8_t)(ep->port >> 8);
    out[5] = (uint8_t)ep->port;
}

bool tr_invite_text(tr_invite_t *v, char out[TR_INVITE_TEXT_MAX + 1]) {
    if (v->ep_count > TR_INVITE_EP_MAX || v->node_count > TR_INVITE_NODE_MAX || strlen(v->user) > 64 ||
        strlen(v->name) > 63) {
        return false;
    }
    if (size_of(v) > BYTES_MAX) v->name[border(v->name, NAME_SHORT)] = '\0';
    while (size_of(v) > BYTES_MAX && v->node_count) v->node_count--;
    while (size_of(v) > BYTES_MAX && v->ep_count) v->ep_count--;
    while (size_of(v) > BYTES_MAX && v->name[0]) v->name[border(v->name, strlen(v->name) - 1)] = '\0';

    uint8_t b[BYTES_MAX];
    size_t o = 0;
    b[o++] = 1;
    if (!id_bytes(v->id, b + o)) return false;
    o += 16;
    for (int shift = 24; shift >= 0; shift -= 8) b[o++] = (uint8_t)((uint32_t)v->at >> shift);
    const char *const texts[] = {v->user, v->name};
    for (size_t i = 0; i < 2; ++i) {
        const size_t len = strlen(texts[i]);
        b[o++] = (uint8_t)len;
        memcpy(b + o, texts[i], len);
        o += len;
    }
    b[o++] = (uint8_t)v->ep_count;
    for (size_t i = 0; i < v->ep_count; ++i, o += 6) put_ep(b + o, &v->ep[i]);
    b[o++] = (uint8_t)v->node_count;
    for (size_t i = 0; i < v->node_count; ++i, o += 22) {
        if (!id_bytes(v->node[i].id, b + o)) return false;
        put_ep(b + o + 16, &v->node[i].ep);
    }
    const uint32_t crc = crc32_of(b, o);
    for (int shift = 24; shift >= 0; shift -= 8) b[o++] = (uint8_t)(crc >> shift);

    size_t t = (size_t)snprintf(out, TR_INVITE_TEXT_MAX + 1, "%s", TR_INVITE_PREFIX);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < o; ++i) {
        acc = (acc << 8 | b[i]) & 0xFFFFFF;
        for (bits += 8; bits >= 6; bits -= 6) out[t++] = B64[acc >> (bits - 6) & 63];
    }
    if (bits) out[t++] = B64[acc << (6 - bits) & 63];
    out[t] = '\0';
    return true;
}

/* ---- reading ---- */

typedef struct {
    const uint8_t *p;
    size_t left;
} reader_t;

static const uint8_t *take(reader_t *r, size_t n) {
    if (n > r->left) return NULL;
    const uint8_t *at = r->p;
    r->p += n;
    r->left -= n;
    return at;
}

/* Valid UTF-8 without control characters. */
static bool plain(const uint8_t *s, size_t len) {
    for (size_t i = 0; i < len;) {
        uint32_t c = s[i], low = 0;
        size_t more = 0;
        if (c >= 0xF0 && c <= 0xF4) more = 3, c &= 7, low = 0x10000;
        else if (c >= 0xE0 && c <= 0xEF) more = 2, c &= 15, low = 0x800;
        else if (c >= 0xC2 && c <= 0xDF) more = 1, c &= 31, low = 0x80;
        else if (c >= 0x80) return false;
        if (i + more >= len) return false;
        for (size_t k = 1; k <= more; ++k) {
            if ((s[i + k] & 0xC0) != 0x80) return false;
            c = c << 6 | (s[i + k] & 0x3Fu);
        }
        if (c < low || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF) || c < 0x20 || (c >= 0x7F && c < 0xA0)) {
            return false;
        }
        i += more + 1;
    }
    return true;
}

static bool get_text(reader_t *r, size_t max, char *out) {
    const uint8_t *len = take(r, 1);
    const uint8_t *s = len && *len <= max ? take(r, *len) : NULL;
    if (!s || !plain(s, *len)) return false;
    memcpy(out, s, *len);
    out[*len] = '\0';
    return true;
}

static void get_id(const uint8_t *in, char out[33]) {
    for (size_t i = 0; i < 16; ++i) snprintf(out + 2 * i, 3, "%02x", in[i]);
}

static bool get_ep(const uint8_t *in, tr_invite_ep_t *ep) {
    memcpy(ep->ip, in, 4);
    ep->port = (uint16_t)(in[4] << 8 | in[5]);
    const bool zero = !(in[0] | in[1] | in[2] | in[3]);
    const bool broadcast = (in[0] & in[1] & in[2] & in[3]) == 255;
    return in[0] != 127 && (in[0] & 0xF0) != 0xE0 && !broadcast && !(zero && ep->port);
}

static bool read_fields(reader_t r, tr_invite_t *v) {
    const uint8_t *version = take(&r, 1), *id = take(&r, 16), *at = take(&r, 4);
    if (!at || *version != 1) return false;
    get_id(id, v->id);
    v->at = (int64_t)((uint32_t)at[0] << 24 | (uint32_t)at[1] << 16 | (uint32_t)at[2] << 8 | at[3]);
    if (!get_text(&r, 64, v->user) || !get_text(&r, 63, v->name)) return false;
    const uint8_t *count = take(&r, 1);
    if (!count || *count > TR_INVITE_EP_MAX) return false;
    for (v->ep_count = 0; v->ep_count < *count; ++v->ep_count) {
        const uint8_t *ep = take(&r, 6);
        if (!ep || !get_ep(ep, &v->ep[v->ep_count])) return false;
    }
    count = take(&r, 1);
    if (!count || *count > TR_INVITE_NODE_MAX) return false;
    for (v->node_count = 0; v->node_count < *count; ++v->node_count) {
        const uint8_t *node = take(&r, 22);
        if (!node || !get_ep(node + 16, &v->node[v->node_count].ep)) return false;
        get_id(node, v->node[v->node_count].id);
    }
    return r.left == 0;
}

bool tr_invite_parse(const char *text, tr_invite_t *out) {
    char t[TR_INVITE_TEXT_MAX + 1];
    const size_t prefix = strlen(TR_INVITE_PREFIX);
    memset(out, 0, sizeof(*out));
    if (!tr_invite_compact(text, t, sizeof(t)) || strncmp(t, TR_INVITE_PREFIX, prefix) != 0) return false;
    uint8_t b[BYTES_MAX];
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    const size_t len = strlen(t + prefix);
    if (len % 4 == 1) return false;
    for (size_t i = 0; i < len; ++i) {
        const char *at = strchr(B64, t[prefix + i]);
        if (!at) return false;
        acc = (acc << 6 | (uint32_t)(at - B64)) & 0xFFFFFF;
        if ((bits += 6) < 8) continue;
        bits -= 8;
        if (o == sizeof(b)) return false;
        b[o++] = (uint8_t)(acc >> bits);
    }
    if (o < 4) return false;
    o -= 4;
    const uint32_t crc = (uint32_t)b[o] << 24 | (uint32_t)b[o + 1] << 16 | (uint32_t)b[o + 2] << 8 | b[o + 3];
    if (crc != crc32_of(b, o) || !read_fields((reader_t){.p = b, .left = o}, out)) {
        memset(out, 0, sizeof(*out));
        return false;
    }
    return true;
}
