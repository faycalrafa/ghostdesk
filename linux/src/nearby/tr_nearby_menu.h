#pragma once

#include "tr_nearby.h"

#include <stddef.h>
#include <stdint.h>

/* "Send to GhostDesk" when right-clicking files in Dolphin, GNOME Files or Nemo, with one
 * entry per device. The entries are small files in the user's data folder. */

typedef struct tr_nearby_menu tr_nearby_menu_t;

/* `self` is the running program, as /proc/self/exe names it; `ota_dir` is where updates are
 * unpacked. The entries run the installed command and reach the host on `port`. A program
 * that is not installed, as in tests, needs XDG_DATA_HOME. NULL when there can be no menu;
 * the other functions accept that. */
tr_nearby_menu_t *tr_nearby_menu_start(const char *self, const char *ota_dir, uint16_t port);
/* Removes the entries. */
void tr_nearby_menu_stop(tr_nearby_menu_t *m);
/* Takes a copy and returns at once. Nothing is written before the first call. */
void tr_nearby_menu_update(tr_nearby_menu_t *m, const tr_nearby_device_t *devices, size_t count);
