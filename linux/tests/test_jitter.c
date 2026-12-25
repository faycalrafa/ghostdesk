/* The jitter buffer with a clock that the test moves. No sound device. */

#include "services/gd_jitter.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); \
            exit(1);                                                \
        }                                                           \
    } while (0)

enum { N = 4 };

static gd_jitter_t *g_j;
static uint64_t g_now;

static void reset(void) {
    gd_jitter_free(g_j);
    g_j = gd_jitter_new(N);
    CHECK(g_j);
    g_now = 1000;
}

static void push(unsigned seq, int value) {
    const int16_t b[N] = {(int16_t)value, (int16_t)value, (int16_t)value, (int16_t)value};
    gd_jitter_push(g_j, (uint16_t)seq, b, g_now);
}

/* One 20 ms step; the value of the block, 0 for silence. */
static int pull(void) {
    int16_t out[N];
    const bool sound = gd_jitter_pull(g_j, out, g_now);
    CHECK(out[0] == out[N - 1]);
    CHECK(sound || out[0] == 0);
    g_now += GD_JITTER_BLOCK_MS;
    return out[0];
}

/* Pushes and pulls `steps` blocks in time, from `seq`. */
static unsigned run(unsigned seq, int steps) {
    for (int i = 0; i < steps; i++) {
        push(seq++, 100);
        pull();
    }
    return seq;
}

static void test_order(void) {
    reset();
    push(11, 200); /* overtook the first one */
    CHECK(pull() == 0);
    push(10, 100);
    push(12, 300);
    CHECK(pull() == 100 && pull() == 200 && pull() == 300);
    CHECK(gd_jitter_delay_ms(g_j) == 60);
}

static void test_short_sound_plays(void) {
    reset();
    push(0, 100);
    CHECK(pull() == 0 && pull() == 0 && pull() == 0);
    CHECK(pull() == 100);
}

static void test_loss(void) {
    reset();
    push(0, 100);
    push(1, 200);
    push(4, 500);
    CHECK(pull() == 100 && pull() == 200);
    CHECK(pull() == 100); /* half, once */
    CHECK(pull() == 0);
    CHECK(pull() == 500);
    CHECK(gd_jitter_delay_ms(g_j) == 60); /* one gap */
}

static void test_late_and_double(void) {
    reset();
    push(5, 100);
    push(5, 900);
    push(6, 200);
    push(7, 300);
    CHECK(pull() == 100);
    push(5, 900); /* late */
    push(6, 900); /* double */
    CHECK(pull() == 200 && pull() == 300);
    CHECK(pull() == 150 && pull() == 0 && pull() == 0);
}

static void test_wrap(void) {
    reset();
    for (int i = 0; i < 6; i++) push(65533u + (unsigned)i, 100 + i);
    for (int i = 0; i < 6; i++) CHECK(pull() == 100 + i);
    unsigned seq = run(3, 70000);
    push(seq, 700);
    CHECK(pull() != 0);
}

static void test_end_of_talk(void) {
    reset();
    unsigned seq = run(0, 20);
    for (int i = 0; i < 100; i++) pull(); /* 2 s of nothing */
    CHECK(gd_jitter_delay_ms(g_j) == 60);
    seq = 30000; /* somebody else */
    push(seq, 100);
    push(seq + 1, 200);
    push(seq + 2, 300);
    CHECK(pull() == 100 && pull() == 200 && pull() == 300);
}

static void test_delayed_is_not_lost(void) {
    reset();
    push(0, 100);
    push(1, 200);
    push(2, 300);
    CHECK(pull() == 100 && pull() == 200 && pull() == 300);
    CHECK(pull() == 150 && pull() == 0); /* dry */
    push(3, 400);
    push(4, 500);
    push(5, 600);
    CHECK(pull() == 400 && pull() == 500 && pull() == 600);
}

static void test_grow_and_shrink(void) {
    reset();
    unsigned seq = run(0, 10);
    seq++; /* lost */
    seq = run(seq, 20);
    CHECK(gd_jitter_delay_ms(g_j) == 60);
    seq++; /* a second gap, 0.4 s later */
    seq = run(seq, 20);
    CHECK(gd_jitter_delay_ms(g_j) == 200);
    seq = run(seq, 500); /* 10 s without a gap */
    CHECK(gd_jitter_delay_ms(g_j) == 180);
    seq = run(seq, 500);
    CHECK(gd_jitter_delay_ms(g_j) == 160);
    seq = run(seq, 4000);
    CHECK(gd_jitter_delay_ms(g_j) == 60);
    seq++;
    seq = run(seq, 300); /* 6 s */
    seq++;
    run(seq, 20);
    CHECK(gd_jitter_delay_ms(g_j) == 60); /* too far apart */
}

static void test_burst_does_not_pile_up(void) {
    reset();
    for (int i = 0; i < 100; i++) push((unsigned)i, i + 1);
    CHECK(pull() >= 93);
}

int main(void) {
    CHECK(!gd_jitter_new(0) && !gd_jitter_new(GD_JITTER_BLOCK_MAX + 1));
    test_order();
    test_short_sound_plays();
    test_loss();
    test_late_and_double();
    test_wrap();
    test_end_of_talk();
    test_delayed_is_not_lost();
    test_grow_and_shrink();
    test_burst_does_not_pile_up();
    gd_jitter_free(g_j);
    puts("test_jitter: ok");
    return 0;
}
