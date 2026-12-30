#pragma once

/* Shared by tr_nearby_receive.c and tr_nearby_receive_files.c only; include after tr_nearby.h. */

/* NULL when `total` fits in the Downloads folder with room to spare. */
const char *tr_nearby_space_problem(uint64_t total);
/* Is it a transfer that began before (R27)? True when it is refused, with the reason in `refusal`. */
bool tr_nearby_part_known(tr_nearby_t *n, const tr_nearby_transfer_t *init, tr_nearby_offer_t *offer,
                          tr_nearby_part_info_t *part, tr_nearby_part_verdict_t *known, const char **refusal);
/* Runs an offer that passed every check, up to the last message, and closes `t`.
 * `direct`: without asking. `part`: where a transfer goes on, or NULL. */
void tr_nearby_run_request(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t, tr_nearby_entry_t *e,
                           const tr_nearby_offer_t *offer, bool direct, const tr_nearby_part_info_t *part);
