#include "services/gd_walkie_room.h"

#include <string.h>

void gd_walkie_room_init(gd_walkie_room_t *r) { memset(r, 0, sizeof(*r)); }

static bool here(const gd_walkie_room_t *r, int member) {
    return member >= 1 && member <= GD_WALKIE_MEMBERS_MAX && r->in[member - 1];
}

int gd_walkie_room_join(gd_walkie_room_t *r) {
    for (int i = 0; i < GD_WALKIE_MEMBERS_MAX; ++i) {
        if (r->in[i]) continue;
        r->in[i] = true;
        r->paused_until[i] = 0;
        return i + 1;
    }
    return 0;
}

void gd_walkie_room_leave(gd_walkie_room_t *r, int member) {
    if (!here(r, member)) return;
    r->in[member - 1] = false;
    if (r->floor == member) r->floor = 0;
}

int gd_walkie_room_count(const gd_walkie_room_t *r) {
    int count = 0;
    for (int i = 0; i < GD_WALKIE_MEMBERS_MAX; ++i) count += r->in[i];
    return count;
}

gd_walkie_floor_t gd_walkie_room_ask_floor(gd_walkie_room_t *r, int member, uint64_t now) {
    if (!here(r, member)) return GD_WALKIE_NOBODY;
    (void)gd_walkie_room_tick(r, now);
    if (r->floor == member) return GD_WALKIE_GRANTED;
    if (r->floor) return GD_WALKIE_BUSY;
    if (now < r->paused_until[member - 1]) return GD_WALKIE_WAIT;
    r->floor = member;
    r->since = r->heard = now;
    return GD_WALKIE_GRANTED;
}

void gd_walkie_room_release(gd_walkie_room_t *r, int member, uint64_t now) {
    if (!here(r, member) || r->floor != member) return;
    r->floor = 0;
    r->paused_until[member - 1] = now + GD_WALKIE_PAUSE_MS;
}

int gd_walkie_room_tick(gd_walkie_room_t *r, uint64_t now) {
    const int member = r->floor;
    if (!member || (now - r->since < GD_WALKIE_TALK_MS && now - r->heard < GD_WALKIE_SILENCE_MS)) return 0;
    gd_walkie_room_release(r, member, now);
    return member;
}

bool gd_walkie_room_sound(gd_walkie_room_t *r, int member, uint64_t now) {
    (void)gd_walkie_room_tick(r, now);
    if (!member || r->floor != member) return false;
    r->heard = now;
    return true;
}

/* The bytes of the code point at `s`, or 0 when it is not UTF-8. */
static size_t point(const unsigned char *s, size_t left) {
    const size_t n = s[0] < 0x80 ? 1 : s[0] < 0xc2 ? 0 : s[0] < 0xe0 ? 2 : s[0] < 0xf0 ? 3 : s[0] < 0xf5 ? 4 : 0;
    if (!n || n > left) return 0;
    for (size_t i = 1; i < n; ++i) {
        if ((s[i] & 0xc0) != 0x80) return 0;
    }
    if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] > 0x9f) || (s[0] == 0xf0 && s[1] < 0x90) ||
        (s[0] == 0xf4 && s[1] > 0x8f)) {
        return 0;
    }
    return n;
}

size_t gd_walkie_text(const char *in, size_t len, size_t max, char *out) {
    size_t count = 0, used = 0;
    for (size_t i = 0; i < len; ++count) {
        const size_t n = point((const unsigned char *)in + i, len - i);
        if (!n) {
            out[0] = '\0';
            return 0;
        }
        if (count < max) {
            const bool control = (n == 1 && ((unsigned char)in[i] < 0x20 || in[i] == 0x7f)) ||
                                 (n == 2 && (unsigned char)in[i] == 0xc2 && (unsigned char)in[i + 1] < 0xa0);
            if (control) out[used++] = ' ';
            else {
                memcpy(out + used, in + i, n);
                used += n;
            }
        }
        i += n;
    }
    out[used] = '\0';
    return count;
}
