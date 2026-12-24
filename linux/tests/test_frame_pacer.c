#include "capture/tr_frame_pacer.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
        return 1; \
    } \
} while (0)

#define START_US 1000000LL
#define SPAN_US 10000000LL
#define STEP_US 100LL

/* Counts sends over ten seconds. input_us == 0 means one first frame and nothing after. */
static int run(int fps, bool steady, int64_t input_us, int64_t *min_gap) {
    gd_frame_pacer_t p = {0};
    int sends = 0;
    int64_t last = 0;
    int64_t gap = SPAN_US;

    for (int64_t t = START_US; t < START_US + SPAN_US; t += STEP_US) {
        if (input_us == 0) {
            if (t == START_US) p.fresh = true;
        } else if (t / input_us != (t - STEP_US) / input_us) {
            p.fresh = true;
        }
        if (gd_frame_pacer_take(&p, t, fps, steady)) {
            if (sends > 0 && t - last < gap) gap = t - last;
            last = t;
            sends++;
        }
    }
    if (min_gap) *min_gap = gap;
    return sends;
}

int main(void) {
    int n;
    int64_t gap = 0;

    n = run(30, true, 0, &gap);
    CHECK(n >= 299 && n <= 301);
    CHECK(gap >= 33000);
    n = run(60, true, 0, NULL);
    CHECK(n >= 599 && n <= 601);
    n = run(30, true, 6944, NULL);
    CHECK(n >= 299 && n <= 301);
    n = run(60, true, 6944, NULL);
    CHECK(n >= 599 && n <= 601);

    n = run(30, false, 6944, NULL);
    CHECK(n >= 290 && n <= 301);
    n = run(60, false, 6944, NULL);
    CHECK(n >= 580 && n <= 601);
    n = run(30, false, 500000, NULL);
    CHECK(n >= 19 && n <= 21);
    CHECK(run(30, false, 0, NULL) == 1);

    /* A stall skips the missed slots instead of bursting. */
    gd_frame_pacer_t stall = { .next_us = 1000000 };
    CHECK(gd_frame_pacer_take(&stall, 2000000, 30, true));
    CHECK(!gd_frame_pacer_take(&stall, 2000001, 30, true));

    gd_frame_pacer_t idle = {0};
    CHECK(gd_frame_pacer_wake_us(&idle, false) == 0);
    CHECK(gd_frame_pacer_wake_us(&idle, true) != 0);

    printf("test_frame_pacer: ok\n");
    return 0;
}
