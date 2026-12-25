#pragma once

#include "tr_panel_internal.h"

/* The way from the panel into the local hub page (icm/docs/nearby-services.md, C3). */

/* Opens the page of a nearby device in the browser. The host is asked for a ticket on a worker
 * thread; a click while one is on the way does nothing. */
void tr_panel_hub_open(tr_wl_panel_t *p, const char *device_id);
/* Opens the page, or says that it could not be, once the worker is done. */
void tr_panel_hub_poll(tr_wl_panel_t *p);
/* Waits for a worker that is still out and opens nothing. */
void tr_panel_hub_stop(tr_wl_panel_t *p);
