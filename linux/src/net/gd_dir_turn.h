#pragma once

/* Relay TURN credentials requested from the master directory (contract R16). */

#include "gd_dir.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char urls[128];
    char username[96];
    char credential[128];
    char wss[256];
} gd_turn_t;

void gd_dir_turn_want(gd_dir_t *d);
size_t gd_dir_turn(gd_dir_t *d, gd_turn_t out[2]);
/* This credential no longer works: the next wish asks for a new one. */
void gd_dir_turn_forget(gd_dir_t *d, const char *credential);

#ifdef GD_DIR_INTERNAL
typedef struct gd_dir_turn gd_dir_turn_t;

void gd_dir_turn_free(gd_dir_turn_t *t);
void gd_dir_turn_reset(gd_dir_t *d);
void gd_dir_turn_tick(gd_dir_t *d, int64_t now_ms);
bool gd_dir_turn_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms);
#endif
