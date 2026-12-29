/* Pace control for large chat downloads (R20): pure math over caller-supplied millisecond times. */

#include "gd_chat_pace.h"

#define RING_SIZE 64u
#define WINDOW_START 65536u
#define WINDOW_MIN 16384.0
#define WINDOW_MAX 4194304.0
#define STEP_MS 100
#define HEADROOM_MS 200

void gd_pace_init(gd_pace_t *p, uint64_t from) {
    *p = (gd_pace_t){
        .sent = from,
        .acked = from,
        .step_from = from,
        .step_ms = -1,
        .low_ms = -1,
        .rate = 0.0,
        .window = WINDOW_START,
    };
}

void gd_pace_sent(gd_pace_t *p, size_t bytes, int64_t now) {
    if (!bytes) return;
    p->sent += bytes;
    unsigned slot = p->at % RING_SIZE;
    p->ring[slot].end = p->sent;
    p->ring[slot].ms = now;
    p->at++;
}

void gd_pace_got(gd_pace_t *p, uint64_t total, int64_t now) {
    if (total <= p->acked || total > p->sent) return;
    p->acked = total;
    unsigned count = p->at < RING_SIZE ? p->at : RING_SIZE;
    for (unsigned i = 0; i < count; ++i) {
        unsigned slot = (p->at - 1u - i) % RING_SIZE;
        if (p->ring[slot].end <= total) {
            int64_t rtt = now - p->ring[slot].ms;
            if (rtt < 0) rtt = 0;
            if (p->low_ms < 0 || rtt < p->low_ms) p->low_ms = rtt;
            break;
        }
    }
    if (p->step_ms < 0) {
        p->step_ms = now;
        p->step_from = total;
        return;
    }
    int64_t dt = now - p->step_ms;
    if (dt >= STEP_MS) {
        double r = (double)(total - p->step_from) * 1000.0 / (double)dt;
        p->rate = p->rate > 0.0 ? 0.7 * p->rate + 0.3 * r : r;
        int64_t low = p->low_ms < 0 ? 0 : p->low_ms;
        double w = p->rate * (double)(low + HEADROOM_MS) / 1000.0;
        if (w < WINDOW_MIN) w = WINDOW_MIN;
        if (w > WINDOW_MAX) w = WINDOW_MAX;
        p->window = (size_t)w;
        p->step_from = total;
        p->step_ms = now;
    }
}

size_t gd_pace_room(const gd_pace_t *p) {
    uint64_t in_flight = p->sent > p->acked ? p->sent - p->acked : 0;
    return in_flight >= p->window ? 0 : p->window - (size_t)in_flight;
}

size_t gd_pace_packet(const gd_pace_t *p) {
    if (p->rate == 0.0) return 16384u;
    if (p->rate < 32768.0) return 4096u;
    if (p->rate < 1048576.0) return 16384u;
    return 65536u;
}
