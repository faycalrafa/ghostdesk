#include "gd_remote_wire.h"

#include <linux/input-event-codes.h>
#include <pthread.h>
#include <string.h>

static int16_t be16(const uint8_t *p) { return (int16_t)(uint16_t)((uint16_t)p[0] << 8 | p[1]); }

/* Well formed, without NUL: what is typed or looked up as it is. */
static bool utf8_ok(const uint8_t *s, size_t len) {
    static const uint32_t low[4] = {1, 0x80, 0x800, 0x10000};
    for (size_t i = 0; i < len;) {
        uint8_t c = s[i++];
        int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
        if (more < 0 || len - i < (size_t)more) return false;
        uint32_t cp = more ? c & (0x3fu >> more) : c;
        for (int k = 0; k < more; ++k, ++i) {
            if ((s[i] & 0xc0) != 0x80) return false;
            cp = cp << 6 | (s[i] & 0x3f);
        }
        if (cp < low[more] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    }
    return true;
}

gd_remote_result_t gd_remote_decode(uint8_t kind, const uint8_t *data, size_t len, gd_remote_event_t *out) {
    memset(out, 0, sizeof(*out));
    out->kind = kind;
    out->data = data;
    out->len = len;
    switch (kind) {
    case GD_REMOTE_ACTION:
        if (len != 2 || data[1] > 1) return GD_REMOTE_INVALID;
        out->code = data[0];
        out->down = data[1];
        return data[0] >= 1 && data[0] <= 19 ? GD_REMOTE_OK : GD_REMOTE_IGNORE;
    case GD_REMOTE_MOVE:
    case GD_REMOTE_SCROLL:
        if (len != 4) return GD_REMOTE_INVALID;
        out->dx = be16(data);
        out->dy = be16(data + 2);
        return GD_REMOTE_OK;
    case GD_REMOTE_BUTTON:
        if (len != 2 || data[0] > 2 || data[1] > 1) return GD_REMOTE_INVALID;
        out->code = data[0];
        out->down = data[1];
        return GD_REMOTE_OK;
    case GD_REMOTE_TEXT:
        return len >= 1 && len <= GD_REMOTE_TEXT_MAX && utf8_ok(data, len) ? GD_REMOTE_OK : GD_REMOTE_INVALID;
    case GD_REMOTE_KEY:
        if (len < 3 || len > 2 + 24 || data[0] > 1 || data[1] > 15) return GD_REMOTE_INVALID;
        for (size_t i = 2; i < len; ++i) {
            if (data[i] <= 0x20 || data[i] >= 0x7f) return GD_REMOTE_INVALID;
        }
        out->down = data[0];
        out->mods = data[1];
        memcpy(out->dom, data + 2, len - 2);
        return GD_REMOTE_OK;
    case GD_REMOTE_POINT:
        if (len != 5 || data[0] > 2) return GD_REMOTE_INVALID;
        out->code = data[0];
        out->x = (uint16_t)be16(data + 1);
        out->y = (uint16_t)be16(data + 3);
        return GD_REMOTE_OK;
    case GD_REMOTE_PAD_CONNECT:
        return len == 2 && data[0] == kind && (data[1] == 1 || data[1] == 2) ? GD_REMOTE_OK : GD_REMOTE_INVALID;
    case GD_REMOTE_PAD_STATE:
        return len == 17 && data[0] == kind ? GD_REMOTE_OK : GD_REMOTE_INVALID;
    case GD_REMOTE_PAD_DISCONNECT:
        return len == 1 && data[0] == kind ? GD_REMOTE_OK : GD_REMOTE_INVALID;
    default:
        return GD_REMOTE_IGNORE;
    }
}

bool gd_remote_droppable(uint8_t kind, const uint8_t *data, size_t len) {
    if (kind == GD_REMOTE_POINT) return len && data[0] == 0;
    return kind == GD_REMOTE_MOVE || kind == GD_REMOTE_SCROLL || kind == GD_REMOTE_PAD_STATE;
}

uint32_t gd_remote_action_key(uint8_t action) {
    static const uint16_t keys[] = {
        0,          KEY_UP,           KEY_DOWN,       KEY_LEFT,      KEY_RIGHT,        KEY_ENTER,
        KEY_BACK,   KEY_LEFTMETA,     KEY_COMPOSE,    KEY_VOLUMEUP,  KEY_VOLUMEDOWN,   KEY_MUTE,
        KEY_PLAYPAUSE, KEY_NEXTSONG,  KEY_PREVIOUSSONG, KEY_STOPCD,  KEY_FASTFORWARD,  KEY_REWIND,
    };
    return action < sizeof(keys) / sizeof(keys[0]) ? keys[action] : 0;
}

/* ---- held ---- */

static const uint16_t k_mods[4] = {KEY_LEFTSHIFT, KEY_LEFTCTRL, KEY_LEFTALT, KEY_LEFTMETA};

static size_t find(const gd_remote_held_t *h, uint32_t code) {
    size_t i = 0;
    while (i < h->keys && h->key[i].code != code) ++i;
    return i;
}

static void drop(gd_remote_held_t *h, const gd_remote_out_t *out, size_t i) {
    uint8_t implied = h->key[i].implied;
    out->key(out->user, h->key[i].code, false);
    h->key[i] = h->key[--h->keys];
    for (int m = 3; m >= 0; --m) {
        /* Not one that the sender holds itself. */
        if ((implied & (1u << m)) && find(h, k_mods[m]) == h->keys) out->key(out->user, k_mods[m], false);
    }
}

void gd_remote_hold_key(gd_remote_held_t *h, const gd_remote_out_t *out, uint32_t code, uint8_t mods, bool down,
                        int64_t now_ms) {
    size_t i = find(h, code);
    if (!down) {
        if (i < h->keys) drop(h, out, i);
        return;
    }
    if (i < h->keys) {
        h->key[i].until = now_ms + GD_REMOTE_HOLD_MS;
        return;
    }
    if (!code || h->keys == GD_REMOTE_HELD_MAX) return;
    uint8_t implied = 0;
    for (int m = 0; m < 4; ++m) {
        if (!(mods & (1u << m)) || code == k_mods[m] || find(h, k_mods[m]) < h->keys) continue;
        implied |= (uint8_t)(1u << m);
        out->key(out->user, k_mods[m], true);
    }
    h->key[h->keys].code = (uint16_t)code;
    h->key[h->keys].implied = implied;
    h->key[h->keys++].until = now_ms + GD_REMOTE_HOLD_MS;
    out->key(out->user, code, true);
}

void gd_remote_hold_button(gd_remote_held_t *h, const gd_remote_out_t *out, int i, bool down, int64_t now_ms) {
    if (i < 0 || i > 2) return;
    bool was = h->button[i] != 0;
    h->button[i] = down ? now_ms + GD_REMOTE_HOLD_MS : 0;
    if (was != down) out->button(out->user, i, down);
}

void gd_remote_hold_point(gd_remote_held_t *h, const gd_remote_out_t *out, uint8_t phase, uint16_t x, uint16_t y,
                          int64_t now_ms) {
    if (phase == 2) {
        if (!h->point) return;
        h->point = 0;
    } else if (phase == 1 || h->point) {
        h->point = now_ms + GD_REMOTE_HOLD_MS;
    }
    h->point_x = x;
    h->point_y = y;
    out->point(out->user, x, y, h->point != 0);
}

void gd_remote_held_tick(gd_remote_held_t *h, const gd_remote_out_t *out, int64_t now_ms) {
    for (size_t i = h->keys; i-- > 0;) {
        if (i < h->keys && now_ms >= h->key[i].until) drop(h, out, i);
    }
    for (int i = 0; i < 3; ++i) {
        if (h->button[i] && now_ms >= h->button[i]) gd_remote_hold_button(h, out, i, false, now_ms);
    }
    if (h->point && now_ms >= h->point) gd_remote_hold_point(h, out, 2, h->point_x, h->point_y, now_ms);
}

void gd_remote_release_all(gd_remote_held_t *h, const gd_remote_out_t *out) {
    while (h->keys) drop(h, out, h->keys - 1);
    for (int i = 0; i < 3; ++i) gd_remote_hold_button(h, out, i, false, 0);
    gd_remote_hold_point(h, out, 2, h->point_x, h->point_y, 0);
}

/* ---- the shared picture ---- */

static pthread_mutex_t g_area_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int x, y, w, h, total_w, total_h;
} g_area;

void gd_remote_area(int x, int y, int w, int h, int total_w, int total_h) {
    pthread_mutex_lock(&g_area_mu);
    g_area.x = x;
    g_area.y = y;
    g_area.w = w;
    g_area.h = h;
    g_area.total_w = total_w;
    g_area.total_h = total_h;
    pthread_mutex_unlock(&g_area_mu);
}

static uint16_t along(uint16_t part, int at, int size, int total) {
    if (size <= 0 || total <= 0) return part;
    int64_t v = ((int64_t)at * 65535 + (int64_t)part * size) / total;
    return (uint16_t)(v < 0 ? 0 : v > 65535 ? 65535 : v);
}

void gd_remote_area_map(uint16_t *x, uint16_t *y) {
    pthread_mutex_lock(&g_area_mu);
    *x = along(*x, g_area.x, g_area.w, g_area.total_w);
    *y = along(*y, g_area.y, g_area.h, g_area.total_h);
    pthread_mutex_unlock(&g_area_mu);
}
