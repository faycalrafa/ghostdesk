/* Pace control (R20) over simulated links. */
#include "services/gd_chat_pace.h"

#include <assert.h>
#include <stdio.h>
#include <stdint.h>

typedef struct {
    uint64_t end;
    int64_t arrive_ms;
} receipt_t;

typedef struct {
    receipt_t q[8192];
    unsigned head, tail;
    uint64_t free_us;
} link_sim_t;

static void sim_run_delay(gd_pace_t *p, uint64_t rate_bps, int64_t rtt_ms, int64_t init_delay_ms, int64_t end_ms) {
    link_sim_t sim = {.free_us = (uint64_t)init_delay_ms * 1000u};
    for (int64_t now = 0; now <= end_ms; ++now) {
        while (sim.head != sim.tail && sim.q[sim.head & 8191u].arrive_ms <= now) {
            gd_pace_got(p, sim.q[sim.head & 8191u].end, now);
            sim.head++;
        }
        while (now < end_ms && gd_pace_room(p) >= gd_pace_packet(p)) {
            size_t pkt = gd_pace_packet(p);
            gd_pace_sent(p, pkt, now);
            uint64_t now_us = (uint64_t)now * 1000u;
            uint64_t start_us = sim.free_us > now_us ? sim.free_us : now_us;
            uint64_t ser_us = ((uint64_t)pkt * 1000000u + rate_bps - 1u) / rate_bps;
            uint64_t done_us = start_us + ser_us;
            sim.free_us = done_us;
            int64_t arrive_ms = (int64_t)((done_us + 999u) / 1000u) + rtt_ms;
            sim.q[sim.tail & 8191u] = (receipt_t){.end = p->sent, .arrive_ms = arrive_ms};
            sim.tail++;
            assert(sim.tail - sim.head < 8192u);
        }
    }
}

static void sim_run(gd_pace_t *p, uint64_t rate_bps, int64_t rtt_ms, int64_t end_ms) {
    sim_run_delay(p, rate_bps, rtt_ms, 0, end_ms);
}

static void test_slow_link(void) {
    gd_pace_t p;
    gd_pace_init(&p, 0);
    sim_run(&p, 32000, 80, 20000);
    size_t pkt = gd_pace_packet(&p);
    uint64_t inflight = p.sent - p.acked;
    printf("slow 32KB/s 80ms: rate=%.0f low=%lld window=%zu pkt=%zu inflight=%llu\n",
           p.rate, (long long)p.low_ms, p.window, pkt, (unsigned long long)inflight);
    assert(pkt == 4096u);
    /* R20 clamps window >= 16 KiB (16384), so with a 4 KiB packet in-flight reaches 12 KiB + pkt. */
    assert(inflight <= (12u << 10) + pkt);
}

static void test_fast_link(void) {
    gd_pace_t p;
    gd_pace_init(&p, 0);
    sim_run(&p, 70000000, 1, 1000);
    printf("fast 70MB/s 1ms: rate=%.0f low=%lld window=%zu pkt=%zu inflight=%llu\n",
           p.rate, (long long)p.low_ms, p.window, gd_pace_packet(&p), (unsigned long long)(p.sent - p.acked));
    assert(p.window >= 4194304u || p.window >= (size_t)(p.rate * 0.2));
}

static void test_wan2m(void) {
    gd_pace_t p;
    gd_pace_init(&p, 0);
    sim_run_delay(&p, 250000, 80, 400, 10000);
    printf("wan2m 250KB/s 80ms +400ms: rate=%.0f low=%lld window=%zu pkt=%zu inflight=%llu\n",
           p.rate, (long long)p.low_ms, p.window, gd_pace_packet(&p), (unsigned long long)(p.sent - p.acked));
    assert(p.window >= 32768u);
    assert(p.rate >= 180000.0);
}

static void test_bad_receipts(void) {
    gd_pace_t p;
    gd_pace_init(&p, 1000);
    assert(gd_pace_room(&p) == 65536u && gd_pace_packet(&p) == 16384u);
    gd_pace_sent(&p, 4096, 100);
    gd_pace_got(&p, 5097, 200);
    gd_pace_got(&p, UINT64_MAX, 200);
    gd_pace_got(&p, 1000, 200);
    gd_pace_got(&p, 999, 200);
    assert(p.acked == 1000 && p.low_ms == -1 && p.rate == 0.0 && p.window == 65536u);
    gd_pace_got(&p, 5096, 200);
    assert(p.acked == 5096 && p.low_ms == 100 && p.rate == 0.0 && p.window == 65536u);
    gd_pace_sent(&p, 4096, 200);
    gd_pace_got(&p, 9192, 350);
    assert(p.rate > 0.0);
}

int main(void) {
    test_bad_receipts();
    test_slow_link();
    test_fast_link();
    test_wan2m();
    puts("test_chat_pace: ok");
    return 0;
}
