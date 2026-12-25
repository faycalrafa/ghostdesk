#pragma once

/* Shared by cli_nearby.c and cli_nearby_pair.c only. */

#include "tr_json.h"

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

/* The parsed answer, or NULL after printing what went wrong (unless `quiet`). */
tr_jv_t *gd_nearby_request(uint16_t port, const char *method, const char *path, const char *body, bool quiet);
/* Posts {key: id, flag: value}; both are optional. */
bool gd_nearby_act(uint16_t port, const char *path, const char *key, const char *id, const char *flag,
                   bool value, bool quiet);
const char *gd_nearby_field(const tr_jv_t *obj, const char *key);
/* A name chosen by another device. The result lasts for four more calls. */
const char *gd_nearby_shown(const tr_jv_t *obj, const char *key);
/* Follows a code. */
const char *gd_nearby_via(const tr_jv_t *obj);
/* The only device in the list `key` that `to` means, or NULL after printing why there is none. */
const tr_jv_t *gd_nearby_find(const tr_jv_t *root, const char *key, const char *to);

/* From here on SIGINT and SIGTERM only set the flag. */
void gd_nearby_catch_signals(void);
extern volatile sig_atomic_t gd_nearby_interrupted;

/* The paired devices, and a pairing whose number waits to be compared, for the list. */
void gd_nearby_print_paired(const tr_jv_t *root);
void gd_nearby_print_pairing(const tr_jv_t *root);
/* True when `id` is the present pairing, which then was answered: `result` is the exit code. */
bool gd_nearby_answer_pairing(uint16_t port, const char *id, bool match, int *result);

int gd_nearby_pair(uint16_t port, const char *to, bool with_passkey);
int gd_nearby_unpair(uint16_t port, const char *to);
int gd_nearby_set_passkey(uint16_t port, bool remove);
int gd_nearby_set_who(uint16_t port, const char *who);
