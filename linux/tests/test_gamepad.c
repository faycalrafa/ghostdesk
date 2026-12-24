#include "input/tr_gamepad.h"

#include <linux/input.h>
#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define CAP 32

static struct input_event g_ev[CAP];
static size_t g_n;

static void diff(gd_gamepad_type_t type, gd_gamepad_state_t prev, gd_gamepad_state_t next) {
    memset(g_ev, 0, sizeof(g_ev));
    g_n = gd_gamepad_events(type, &prev, &next, g_ev, CAP);
}

/* Value of the only event with this type and code, or -100000 when absent. */
static int value_of(uint16_t type, uint16_t code) {
    for (size_t i = 0; i < g_n; ++i) {
        if (g_ev[i].type == type && g_ev[i].code == code) return g_ev[i].value;
    }
    return -100000;
}

static int test_decode(void) {
    const uint8_t msg[18] = { 0x21, 0x04, 0x03, 0x02, 0x01, 0x01, 0xc0,
                              0x00, 0x80, 0xff, 0x7f, 0xff, 0xff, 0x34, 0x12,
                              7, 255, 0 };
    uint32_t seq = 0;
    gd_gamepad_state_t s;
    memset(&s, 0, sizeof(s));
    CHECK(gd_gamepad_decode(msg, 17, &seq, &s));
    CHECK(seq == 0x01020304u);
    CHECK(s.buttons == 0x4001u); /* bit 15 masked off */
    CHECK(s.lx == -32768 && s.ly == 32767 && s.rx == -1 && s.ry == 0x1234);
    CHECK(s.lt == 7 && s.rt == 255);

    for (size_t len = 0; len <= sizeof(msg); ++len) {
        if (len != 17) CHECK(!gd_gamepad_decode(msg, len, &seq, &s));
    }
    uint8_t other[17];
    memcpy(other, msg, sizeof(other));
    other[0] = 0x20;
    CHECK(!gd_gamepad_decode(other, sizeof(other), &seq, &s));
    return 0;
}

static int test_sequence(void) {
    CHECK(gd_gamepad_seq_newer(5, 0));
    CHECK(gd_gamepad_seq_newer(0x90000000u, 0));
    CHECK(gd_gamepad_seq_newer(6, 5));
    CHECK(!gd_gamepad_seq_newer(5, 5));
    CHECK(!gd_gamepad_seq_newer(4, 5));
    CHECK(gd_gamepad_seq_newer(2, 0xfffffffeu));
    CHECK(!gd_gamepad_seq_newer(0xfffffffeu, 2));
    return 0;
}

static int test_buttons(void) {
    static const uint16_t xbox[11] = { 0x130, 0x131, 0x133, 0x134, 0x136, 0x137,
                                       0x13a, 0x13b, 0x13c, 0x13d, 0x13e };
    static const uint16_t ps[11] = { 0x130, 0x131, 0x134, 0x133, 0x136, 0x137,
                                     0x13a, 0x13b, 0x13c, 0x13d, 0x13e };
    const gd_gamepad_state_t none = { 0 };
    for (int i = 0; i < 11; ++i) {
        gd_gamepad_state_t held = { .buttons = (uint16_t)(1u << i) };
        diff(GD_GAMEPAD_XBOX, none, held);
        CHECK(g_n == 2 && value_of(EV_KEY, xbox[i]) == 1);
        CHECK(g_ev[1].type == EV_SYN && g_ev[1].code == SYN_REPORT);
        diff(GD_GAMEPAD_PLAYSTATION, none, held);
        CHECK(g_n == 2 && value_of(EV_KEY, ps[i]) == 1);
        diff(GD_GAMEPAD_XBOX, held, none);
        CHECK(g_n == 2 && value_of(EV_KEY, xbox[i]) == 0);
    }
    return 0;
}

static int test_axes(void) {
    const gd_gamepad_state_t none = { 0 };
    const gd_gamepad_state_t ext = { .lx = -32768, .ly = 32767, .rx = 32767,
                                     .ry = -32768, .lt = 255, .rt = 1 };
    diff(GD_GAMEPAD_XBOX, none, ext);
    CHECK(value_of(EV_ABS, ABS_X) == -32768 && value_of(EV_ABS, ABS_Y) == 32767);
    CHECK(value_of(EV_ABS, ABS_RX) == 32767 && value_of(EV_ABS, ABS_RY) == -32768);
    CHECK(value_of(EV_ABS, ABS_Z) == 255 && value_of(EV_ABS, ABS_RZ) == 1);
    CHECK(value_of(EV_KEY, BTN_TL2) == -100000);
    CHECK(g_n == 7);

    diff(GD_GAMEPAD_PLAYSTATION, none, ext);
    CHECK(value_of(EV_ABS, ABS_X) == 0 && value_of(EV_ABS, ABS_Y) == 255);
    CHECK(value_of(EV_ABS, ABS_RX) == 255 && value_of(EV_ABS, ABS_RY) == 0);
    CHECK(value_of(EV_KEY, BTN_TL2) == 1 && value_of(EV_KEY, BTN_TR2) == 1);
    CHECK(g_n == 9);

    diff(GD_GAMEPAD_PLAYSTATION, ext, none);
    CHECK(value_of(EV_ABS, ABS_X) == 128 && value_of(EV_ABS, ABS_Y) == 128);
    CHECK(value_of(EV_KEY, BTN_TL2) == 0 && value_of(EV_KEY, BTN_TR2) == 0);

    /* Centre: stick jitter below one PlayStation step emits nothing. */
    const gd_gamepad_state_t jitter = { .lx = 255 };
    diff(GD_GAMEPAD_PLAYSTATION, none, jitter);
    CHECK(g_n == 0);
    return 0;
}

static int test_hat(void) {
    const gd_gamepad_state_t none = { 0 };
    const gd_gamepad_state_t up_left = { .buttons = (1u << 11) | (1u << 13) };
    const gd_gamepad_state_t down_right = { .buttons = (1u << 12) | (1u << 14) };
    const gd_gamepad_state_t opposite = { .buttons = 0x7800u };
    diff(GD_GAMEPAD_XBOX, none, up_left);
    CHECK(value_of(EV_ABS, ABS_HAT0X) == -1 && value_of(EV_ABS, ABS_HAT0Y) == -1);
    diff(GD_GAMEPAD_PLAYSTATION, none, down_right);
    CHECK(value_of(EV_ABS, ABS_HAT0X) == 1 && value_of(EV_ABS, ABS_HAT0Y) == 1);
    diff(GD_GAMEPAD_XBOX, none, opposite);
    CHECK(g_n == 0);
    diff(GD_GAMEPAD_XBOX, up_left, opposite);
    CHECK(value_of(EV_ABS, ABS_HAT0X) == 0 && value_of(EV_ABS, ABS_HAT0Y) == 0);
    CHECK(g_n == 3);
    return 0;
}

static int test_changes_only(void) {
    const gd_gamepad_state_t held = { .buttons = 1, .lx = 1000, .lt = 9 };
    gd_gamepad_state_t next = held;
    diff(GD_GAMEPAD_XBOX, held, held);
    CHECK(g_n == 0);
    next.ly = -500;
    diff(GD_GAMEPAD_XBOX, held, next);
    CHECK(g_n == 2 && value_of(EV_ABS, ABS_Y) == -500);
    CHECK(gd_gamepad_events(GD_GAMEPAD_XBOX, &held, &next, g_ev, 1) == 0);
    return 0;
}

int main(void) {
    if (test_decode() || test_sequence() || test_buttons() || test_axes() ||
        test_hat() || test_changes_only()) {
        return 1;
    }
    puts("test_gamepad: all checks passed");
    return 0;
}
