#include "services/gd_jitter.h"

#include <stdlib.h>
#include <string.h>

enum {
    SLOTS = 32, /* a power of two, so the wrap of the numbers keeps the places */
    MIN_BLOCKS = GD_JITTER_MIN_MS / GD_JITTER_BLOCK_MS,
    MAX_BLOCKS = GD_JITTER_MAX_MS / GD_JITTER_BLOCK_MS,
    SLACK_BLOCKS = 5,  /* more than this above the aim is thrown away */
    TWO_GAPS_MS = 5000,
    QUIET_MS = 10000,
    IDLE_MS = 1000,    /* nothing for this long: the next block starts afresh */
};

struct gd_jitter {
    size_t block;
    int16_t *data; /* SLOTS blocks */
    int16_t *last; /* the last block given */
    bool have[SLOTS];
    int queued;
    int target; /* blocks */
    uint16_t next, newest;
    bool started;  /* next means something */
    bool playing;  /* false while filling */
    bool played;   /* a block was given since the start */
    bool starved;  /* ran dry while playing */
    bool in_gap, can_repeat, had_gap;
    uint64_t wait_ms, dry_ms, gap_ms, calm_ms;
};

gd_jitter_t *gd_jitter_new(size_t block) {
    if (block == 0 || block > GD_JITTER_BLOCK_MAX) return NULL;
    gd_jitter_t *j = calloc(1, sizeof(*j));
    if (!j) return NULL;
    j->block = block;
    j->target = MIN_BLOCKS;
    j->data = calloc(SLOTS * block, sizeof(int16_t));
    j->last = calloc(block, sizeof(int16_t));
    if (!j->data || !j->last) {
        gd_jitter_free(j);
        return NULL;
    }
    return j;
}

void gd_jitter_free(gd_jitter_t *j) {
    if (!j) return;
    free(j->data);
    free(j->last);
    free(j);
}

int gd_jitter_delay_ms(const gd_jitter_t *j) { return j->target * GD_JITTER_BLOCK_MS; }

static void gap(gd_jitter_t *j, uint64_t now) {
    if (j->had_gap && now - j->gap_ms <= TWO_GAPS_MS && j->target < MAX_BLOCKS) {
        j->target = MAX_BLOCKS;
        j->playing = false; /* fill up to the new delay */
        j->wait_ms = now;
    }
    j->had_gap = true;
    j->gap_ms = j->calm_ms = now;
}

static void forget(gd_jitter_t *j, uint16_t seq) {
    if (j->have[seq % SLOTS]) j->queued--;
    j->have[seq % SLOTS] = false;
}

/* Moves the play position forward to `seq`, dropping what lies before. */
static void skip_to(gd_jitter_t *j, uint16_t seq) {
    if ((uint16_t)(seq - j->next) >= SLOTS) {
        memset(j->have, 0, sizeof(j->have));
        j->queued = 0;
        j->next = seq;
    }
    while (j->next != seq) forget(j, j->next++);
}

static void restart(gd_jitter_t *j, uint16_t seq) {
    memset(j->have, 0, sizeof(j->have));
    j->queued = 0;
    j->next = j->newest = seq;
    j->started = true;
    j->playing = j->played = j->starved = j->in_gap = j->can_repeat = false;
}

void gd_jitter_push(gd_jitter_t *j, uint16_t seq, const int16_t *samples, uint64_t now) {
    if (!j->started || (j->starved && j->queued == 0 && now - j->dry_ms >= IDLE_MS)) restart(j, seq);
    int ahead = (int16_t)(uint16_t)(seq - j->next);
    if (ahead < 0) {
        if (j->played || -ahead >= MIN_BLOCKS) return; /* late */
        j->next = seq; /* overtaken before the first one was given */
        ahead = 0;
    }
    if (ahead >= SLOTS) {
        skip_to(j, (uint16_t)(seq - j->target + 1));
        j->newest = seq;
    }
    if (j->have[seq % SLOTS]) return; /* double */
    if (j->queued == 0) {
        j->wait_ms = now;
        j->newest = seq;
    }
    if (j->starved) {
        j->starved = false;
        if (now - j->dry_ms < IDLE_MS) gap(j, now); /* it was only late, not the end */
    }
    memcpy(j->data + (seq % SLOTS) * j->block, samples, j->block * sizeof(int16_t));
    j->have[seq % SLOTS] = true;
    j->queued++;
    if ((int16_t)(uint16_t)(seq - j->newest) > 0) j->newest = seq;
    if ((int)(uint16_t)(j->newest - j->next) + 1 > j->target + SLACK_BLOCKS)
        skip_to(j, (uint16_t)(j->newest - j->target + 1));
}

/* The last block once more at half volume, then silence. */
static bool fill_hole(gd_jitter_t *j, int16_t *out) {
    if (!j->can_repeat) {
        memset(out, 0, j->block * sizeof(int16_t));
        return false;
    }
    j->can_repeat = false;
    for (size_t i = 0; i < j->block; i++) out[i] = (int16_t)(j->last[i] / 2);
    return true;
}

bool gd_jitter_pull(gd_jitter_t *j, int16_t *out, uint64_t now) {
    if (j->target > MIN_BLOCKS && now - j->calm_ms >= QUIET_MS) {
        j->target--;
        j->calm_ms = now;
        if (j->playing && j->queued > 1) skip_to(j, (uint16_t)(j->next + 1));
    }
    if (!j->playing) {
        const bool full = j->queued >= j->target;
        const bool waited = j->queued > 0 && now - j->wait_ms >= (uint64_t)gd_jitter_delay_ms(j);
        if (!full && !waited) return fill_hole(j, out);
        j->playing = true;
    }
    const unsigned at = j->next % SLOTS;
    if (j->have[at]) {
        memcpy(out, j->data + at * j->block, j->block * sizeof(int16_t));
        memcpy(j->last, out, j->block * sizeof(int16_t));
        forget(j, j->next++);
        j->played = j->can_repeat = true;
        j->in_gap = false;
        return true;
    }
    const bool sound = fill_hole(j, out);
    if (j->queued == 0) { /* dry: hold the position, so a delayed block is still in time */
        j->playing = false;
        j->starved = true;
        j->dry_ms = now;
    } else {
        j->next++;
        if (!j->in_gap) {
            j->in_gap = true;
            gap(j, now);
        }
    }
    return sound;
}
