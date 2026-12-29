#pragma once

/* Self-test measurements over the directory master connection (contracts R17, R18). */

#include "gd_dir.h"

#include <stdbool.h>
#include <stdint.h>

/* 10 pings within 10 s: returns 1 pass (>=9 answered, median <=300 ms), 0 fail, -1 unavailable/timeout. */
int gd_dir_check_master(gd_dir_t *d, int *answered_out, int *median_ms_out);

/* Sends `selftest` for three endpoints of one public IPv4. Returns 0 on answer, -1 on error/timeout.
 * It first waits, up to a minute, until the master takes another one. */
int gd_dir_check_selftest(gd_dir_t *d, const char *ep0, const char *ep1, const char *ep2, bool reached[3]);

/* Sends 32 x 32768 bytes after `speed_go`. Returns 0 with `*mbit_out` set, or -1 on error/timeout.
 * Within 10 min on one connection it gives the last result: the master refuses a second test. */
int gd_dir_check_speed(gd_dir_t *d, double *mbit_out);

#ifdef GD_DIR_INTERNAL
typedef struct gd_dir_check gd_dir_check_t;

void gd_dir_check_free(gd_dir_check_t *c);
void gd_dir_check_reset(gd_dir_t *d);
void gd_dir_check_tick(gd_dir_t *d, int64_t now_ms);
bool gd_dir_check_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms);
bool gd_dir_check_active(gd_dir_t *d);
#endif
