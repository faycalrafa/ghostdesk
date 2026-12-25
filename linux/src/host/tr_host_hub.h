#pragma once

#include "tailhttp/tailhttp.h"

#include <stdbool.h>

/* The local hub page of this computer (icm/docs/nearby-services.md, C3): who may reach it, and
 * its routes. Nothing here is for another computer. */

struct tr_host;
typedef struct tr_host_hub tr_host_hub_t;

/* Tickets and cookies, in memory only. */
tr_host_hub_t *tr_host_hub_new(void);
void tr_host_hub_free(tr_host_hub_t *hub);

/* Answers /api/hub/ and /hub/ requests, and the page's static files for a browser of this
 * computer. False, with nothing sent, for every other request. */
bool tr_host_handle_hub(struct tr_host *host, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                        bool is_direct_req);
