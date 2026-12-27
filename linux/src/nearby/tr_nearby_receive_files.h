#pragma once

/* Shared by tr_nearby_receive.c and tr_nearby_receive_files.c only; include after tr_nearby.h. */

/* NULL when `total` fits in the Downloads folder with room to spare. */
const char *tr_nearby_space_problem(uint64_t total);
/* Runs an offer that passed every check, up to the last message, and closes `t`.
 * `direct`: without asking. */
void tr_nearby_run_request(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t, tr_nearby_entry_t *e,
                           const tr_nearby_offer_t *offer, bool direct);
