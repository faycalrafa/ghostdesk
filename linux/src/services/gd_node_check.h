#pragma once

/* Self-check of this computer for relaying and caching chores (contract R18). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_CHECK_ITEMS 7

typedef enum {
    GD_TIER_NONE = 0,
    GD_TIER_CACHE = 1,
    GD_TIER_FULL = 2,
} gd_check_tier_t;

typedef struct {
    char id[16];    /* disk, memory, metered, master, uplink, program, ports */
    bool ok;
    char value[64];
} gd_check_item_t;

typedef struct {
    int64_t at_ms;
    char ip[64];
    bool wan;
    gd_check_tier_t tier;
    double mbit;
    gd_check_item_t items[GD_CHECK_ITEMS];
    size_t count;
} gd_check_result_t;

struct gd_node;

/* Pure tier calculation following R18. */
gd_check_tier_t gd_node_check_tier(const gd_check_item_t *items, size_t count, bool masters_known, double mbit);
const char *gd_check_tier_name(gd_check_tier_t tier);

/* Local system measurements (gd_node_measure.c). */
void gd_node_measure_disk(const char *node_dir, int limit_mib, gd_check_item_t *out);
void gd_node_measure_memory(gd_check_item_t *out);
void gd_node_measure_metered(gd_check_item_t *out);

/* Persistence in <node_dir>/check.json (0600, atomic). */
bool gd_node_check_load(const char *node_dir, gd_check_result_t *out);
bool gd_node_check_save(const char *node_dir, const gd_check_result_t *res);

/* Starts one background check thread on `n`. False if one is already running. */
bool gd_node_check_run(struct gd_node *n);
bool gd_node_check_running(struct gd_node *n);
