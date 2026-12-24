#pragma once

#include "tr_nearby.h"

#include <stdbool.h>

/* Desktop notifications for transfers, through notify-send. Without it, or
 * without a notification service, requests wait for the panel or a command. */

typedef struct tr_nearby_notify tr_nearby_notify_t;

/* `answer` runs on a thread of this module; `downloads` is opened on request.
 * NULL when no thread can be started. The other functions accept NULL. */
tr_nearby_notify_t *tr_nearby_notify_start(const char *downloads,
                                           void (*answer)(void *user, const char *transfer_id,
                                                          bool accept),
                                           void *user);
/* Ends every notify-send; no thread and no `answer` call is left afterwards. */
void tr_nearby_notify_stop(tr_nearby_notify_t *n);
/* Takes a copy and returns at once. */
void tr_nearby_notify_change(tr_nearby_notify_t *n, const tr_nearby_transfer_t *t);
