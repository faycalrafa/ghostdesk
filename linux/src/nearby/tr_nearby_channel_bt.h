#pragma once

#include "tr_nearby_channel.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define TR_NEARBY_CH_HEAD 4

typedef struct tr_nearby_packet {
    struct tr_nearby_packet *next;
    size_t len; /* on the wire */
    bool droppable;
    uint8_t wire[]; /* length, kind, payload */
} tr_nearby_packet_t;

typedef struct {
    tr_nearby_packet_t *head, *tail;
    size_t count, bytes;
} tr_nearby_queue_t;

/* Bluetooth channel limits (contract B3). */
static inline size_t tr_nearby_bt_queue_limit(bool via_bluetooth) {
    return via_bluetooth ? TR_NEARBY_BT_QUEUE_BYTES : TR_NEARBY_QUEUE_BYTES;
}

static inline void tr_nearby_q_clear(tr_nearby_queue_t *q) {
    while (q->head) {
        tr_nearby_packet_t *p = q->head;
        q->head = p->next;
        free(p);
    }
    q->tail = NULL;
    q->count = q->bytes = 0;
}

static inline tr_nearby_packet_t *tr_nearby_q_packet(uint8_t kind, const void *data, size_t len, bool droppable) {
    tr_nearby_packet_t *p = (tr_nearby_packet_t *)malloc(sizeof(*p) + TR_NEARBY_CH_HEAD + 1 + len);
    if (!p) return NULL;
    p->next = NULL;
    p->len = TR_NEARBY_CH_HEAD + 1 + len;
    p->droppable = droppable;
    uint32_t n = (uint32_t)(len + 1);
    for (int i = 0; i < TR_NEARBY_CH_HEAD; ++i) p->wire[i] = (uint8_t)(n >> (24 - 8 * i));
    p->wire[TR_NEARBY_CH_HEAD] = kind;
    if (len) memcpy(p->wire + TR_NEARBY_CH_HEAD + 1, data, len);
    return p;
}

static inline void tr_nearby_q_append(tr_nearby_queue_t *q, tr_nearby_packet_t *p) {
    if (q->tail) q->tail->next = p;
    else q->head = p;
    q->tail = p;
    q->count++;
    q->bytes += p->len;
}

static inline tr_nearby_packet_t *tr_nearby_q_pop(tr_nearby_queue_t *q) {
    tr_nearby_packet_t *p = q->head;
    if (p) {
        q->head = p->next;
        if (!q->head) q->tail = NULL;
        q->count--;
        q->bytes -= p->len;
    }
    return p;
}

static inline bool tr_nearby_q_drop_oldest(tr_nearby_queue_t *q) {
    for (tr_nearby_packet_t *p = q->head, *before = NULL; p; before = p, p = p->next) {
        if (!p->droppable) continue;
        if (before) before->next = p->next;
        else q->head = p->next;
        if (q->tail == p) q->tail = before;
        q->count--;
        q->bytes -= p->len;
        free(p);
        return true;
    }
    return false;
}

static inline bool tr_nearby_q_crowded(const tr_nearby_queue_t *q) {
    size_t waiting = 0;
    for (const tr_nearby_packet_t *p = q->head; p; p = p->next) waiting += p->droppable;
    return waiting >= TR_NEARBY_QUEUE_DROPPABLE;
}

static inline bool tr_nearby_q_reason_ok(const char *s) {
    size_t len = s ? strnlen(s, 16) : 0;
    return len > 0 && len < 16 && strspn(s, "abcdefghijklmnopqrstuvwxyz") == len;
}

/* Tracks distinct Bluetooth devices seen among open channels. */
typedef struct {
    char devices[TR_NEARBY_BT_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count;
    bool saw_target;
    bool dup_pair;
} tr_nearby_bt_slots_t;

static inline void tr_nearby_bt_slots_add(tr_nearby_bt_slots_t *s, const char *ch_dev, const char *ch_svc,
                                          bool ch_bt, const char *want_dev, const char *want_svc) {
    if (!ch_bt) return;
    if (strcmp(ch_dev, want_dev) == 0) {
        s->saw_target = true;
        if (ch_svc && want_svc && strcmp(ch_svc, want_svc) == 0) s->dup_pair = true;
        return;
    }
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->devices[i], ch_dev) == 0) return;
    }
    if (s->count < TR_NEARBY_BT_DEVICES_MAX) {
        memcpy(s->devices[s->count], ch_dev, TR_NEARBY_ID_LEN + 1);
        s->count++;
    }
}

static inline bool tr_nearby_bt_slots_full(const tr_nearby_bt_slots_t *s) {
    return s->dup_pair || (!s->saw_target && s->count >= TR_NEARBY_BT_DEVICES_MAX);
}
