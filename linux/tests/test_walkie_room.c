/* The rules of a walkie-talkie channel. */

#include "services/gd_tick.h"
#include "services/gd_walkie_room.h"

#undef NDEBUG
#include <assert.h>
#include <string.h>

/* The clock of the sound, on a test clock. */
static void ticks(void) {
    uint64_t clock = 0, next = 0;
    for (int i = 0; i < 3000; ++i) {
        clock += 3000; /* the work of one step */
        next = gd_tick_next(next, clock);
        if (next > clock) clock = next; /* asleep until then */
    }
    assert(clock >= 60000000 - 40000 && clock <= 60000000 + 40000);
    clock += 1000000; /* a stop of 1 s: one step at once, then in time again */
    next = gd_tick_next(next, clock);
    assert(next == clock);
    assert(gd_tick_next(next, clock) == clock + 20000);
}

int main(void) {
    ticks();
    gd_walkie_room_t r;
    gd_walkie_room_init(&r);
    for (int i = 1; i <= GD_WALKIE_MEMBERS_MAX; ++i) assert(gd_walkie_room_join(&r) == i);
    assert(gd_walkie_room_join(&r) == 0 && gd_walkie_room_count(&r) == 16); /* the 17th */

    /* Two ask at once: one gets it, and only that one is heard. */
    assert(gd_walkie_room_ask_floor(&r, 2, 1000) == GD_WALKIE_GRANTED);
    assert(gd_walkie_room_ask_floor(&r, 3, 1000) == GD_WALKIE_BUSY && r.floor == 2);
    assert(!gd_walkie_room_sound(&r, 3, 1010) && gd_walkie_room_sound(&r, 2, 1010));
    assert(!gd_walkie_room_sound(&r, 0, 1010) && !gd_walkie_room_sound(&r, 99, 1010));

    /* 60 s, with sound all the time; then that one waits 1 s. */
    uint64_t now = 1010;
    for (; now + 500 < 61000; now += 500) assert(gd_walkie_room_sound(&r, 2, now) && !gd_walkie_room_tick(&r, now));
    assert(gd_walkie_room_tick(&r, 61000) == 2 && r.floor == 0);
    assert(!gd_walkie_room_sound(&r, 2, 61001));
    assert(gd_walkie_room_ask_floor(&r, 2, 61500) == GD_WALKIE_WAIT);
    assert(gd_walkie_room_ask_floor(&r, 3, 61500) == GD_WALKIE_GRANTED); /* others need not */

    /* 1 s without sound. */
    assert(!gd_walkie_room_tick(&r, 62499) && gd_walkie_room_tick(&r, 62500) == 3);
    assert(gd_walkie_room_ask_floor(&r, 2, 62500) == GD_WALKIE_GRANTED);

    /* A release by another changes nothing; the speaker's own, and leaving, free the floor. */
    gd_walkie_room_release(&r, 3, 62600);
    assert(r.floor == 2);
    gd_walkie_room_release(&r, 2, 62600);
    assert(r.floor == 0 && gd_walkie_room_ask_floor(&r, 2, 63000) == GD_WALKIE_WAIT);
    assert(gd_walkie_room_ask_floor(&r, 4, 63000) == GD_WALKIE_GRANTED);
    gd_walkie_room_leave(&r, 4);
    assert(r.floor == 0 && gd_walkie_room_ask_floor(&r, 4, 63000) == GD_WALKIE_NOBODY);
    assert(gd_walkie_room_join(&r) == 4);

    char out[GD_WALKIE_CALLSIGN_CAP];
    assert(gd_walkie_text("a\nb", 3, 16, out) == 3 && strcmp(out, "a b") == 0);
    assert(gd_walkie_text("\xc3\xa9\xc3\xa9\xc3\xa9", 6, 2, out) == 3 && strcmp(out, "\xc3\xa9\xc3\xa9") == 0);
    assert(!gd_walkie_text("", 0, 16, out) && !gd_walkie_text("\xc0\xaf", 2, 16, out) && !out[0]);
    assert(!gd_walkie_text("\xed\xa0\x80", 3, 16, out) && !gd_walkie_text("\xe2\x82", 2, 16, out));
    return 0;
}
