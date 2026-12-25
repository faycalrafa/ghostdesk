#pragma once

/* Shared by test_nearby_channel.c and test_nearby_channel_raw.c. */

#include "test_nearby_util.h"

#include <stdatomic.h>

#define SEQ 2 /* a packet kind of the test's own service: four bytes of sequence, then filling */

typedef struct {
    atomic_int opened, closed, got, bad, json;
    atomic_long last; /* sequence number of the newest packet */
    atomic_bool block;
    _Atomic(tr_nearby_channel_t *) channel; /* kept */
    char reason[16]; /* read once `closed` counts it */
    tr_nearby_service_ask_t ask;
    char args[128], answer[128];
} side_t;

extern side_t SA, SB;
extern atomic_int g_verdict; /* what the test service's judge says */

void begin_channels(bool paired, int answer_ms);
void end_channels(void);
void forgive(void); /* B's strikes */
void closes(side_t *s, int count, const char *reason);
/* Waits until B has this many requests for its owner and returns the last one. */
tr_nearby_prompt_t prompted(size_t count);

/* test_nearby_channel_raw.c: a peer that breaks the rules, or comes in numbers */
void test_prompts_full(void);
void test_bad_packets(void);
void test_limits_of_channels(void);
