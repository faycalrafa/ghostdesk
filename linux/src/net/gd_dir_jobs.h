#pragma once

/* Sealed messages carried through a master server to caching nodes (contract R19). */

#include "gd_dir.h"
#include "gd_net.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef void (*gd_dir_kept_fn)(void *user, const char *job);

bool gd_dir_give(gd_dir_t *d, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count,
                 int64_t till_s, const uint8_t *data, size_t len);
void gd_dir_jobs_hooks(gd_dir_t *d, gd_net_mail_fn mail, gd_dir_kept_fn kept, gd_net_done_fn done, void *user);

#ifdef GD_DIR_INTERNAL
typedef struct gd_dir_jobs gd_dir_jobs_t;

void gd_dir_jobs_free(gd_dir_jobs_t *j);
void gd_dir_jobs_reset(gd_dir_t *d);
void gd_dir_jobs_tick(gd_dir_t *d, int64_t now_ms);
bool gd_dir_jobs_msg(gd_dir_t *d, const char *type, const tr_jv_t *msg, int64_t now_ms);
#endif
