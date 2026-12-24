#pragma once

#include "tr_panel_internal.h"

/* Files dragged from another program onto a nearby device in the panel. */

struct wl_registry;

/* From the registry. Never called in fuzz mode, which leaves the feature off. */
void tr_panel_drop_bind(tr_wl_panel_t *p, struct wl_registry *reg, uint32_t name, uint32_t version);
/* Starts listening once the seat is known. */
void tr_panel_drop_attach(tr_wl_panel_t *p);
/* Ends the worker and releases everything. Call before the panel's event
 * descriptor and display are closed. */
void tr_panel_drop_detach(tr_wl_panel_t *p);
/* Takes over what the worker has finished. Call on every turn of the event loop. */
void tr_panel_drop_poll(tr_wl_panel_t *p);

typedef struct {
    char *paths[256];
    size_t count;
    size_t skipped; /* entries that are not files on this computer */
} tr_panel_uri_list_t;

/* Decodes a text/uri-list in place; `paths` point into `text`, which needs room
 * for one more byte. NULL, or a sentence saying what is wrong. */
const char *tr_panel_uri_list_parse(char *text, size_t len, tr_panel_uri_list_t *out);
