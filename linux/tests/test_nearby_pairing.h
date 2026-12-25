#pragma once

/* Two instances that can pair, and a raw third device, for the pairing tests. The id of A is
 * always the smaller one, as that decides who asks when both do. */

#include "test_nearby_util.h"

#include <stdatomic.h>

#define KEY "correct horse"
#define HELLO "{\"v\":1,\"type\":\"hello\"}"
#define OFFER "{\"v\":1,\"type\":\"offer\",\"name\":\"r\",\"device\":\"phone\",\"files\":" ONE "}"

extern tr_nearby_trust_t *g_ta, *g_tb;
extern atomic_int g_told;   /* pairings that B's owner was told about */
extern atomic_int g_pauses; /* of automatic pairing, that B's owner was told about */
extern char g_pid[17];      /* the pairing that was started last */
/* The account of both instances, and one with another passkey. Made once: deriving is slow. */
extern tr_nearby_account_t g_acct, g_other;
extern raw_t g_raw;         /* a third device */
extern bool (*g_tailnet)(void *, tr_nearby_tailnet_t *, const atomic_bool *);

void begin_trust(int a_ms, int b_ms);
void end_trust(int saved);
bool trusts(tr_nearby_trust_t *t, const char *id);
void add(tr_nearby_trust_t *t, const char *id);
bool none_paired(void);
tr_nearby_pairing_t now(tr_nearby_t *n);
void pair_with(tr_nearby_t *n, const char *id);
void pair_ends(tr_nearby_t *n, tr_nearby_pair_state_t state, const char *reason);
void account(tr_nearby_trust_t *t, const tr_nearby_account_t *a);
/* Forgets strikes. */
void forgive(tr_nearby_t *n);

/* ---- the raw device ---- */

/* Connects to B from 127.0.0.`host`. */
void raw_open(int host);
void say(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind, const uint8_t *hash);
tr_nearby_step_t hear(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind);
/* Asks B to pair, with the account of `side`. */
void raw_pair_ask(tr_nearby_tls_t *t, tr_nearby_srp_t *side);
/* `reason`: of a refusal; NULL when a hello is due */
void raw_first(int host, const char *json, const char *reason);
/* A raw device that A finds. Returns its socket. */
int raw_listen(uint16_t *port);
void raw_take(int fd);
tr_nearby_pair_ask_t raw_asked(void);

/* test_nearby_pairing_owner.c: the owner's latest decision, and what strangers cannot use up */
void test_late_choice(void);
void test_silent_crowd(void);
void test_wrong_passkeys(void);
void test_longer_pauses(void);
void test_easy_passkeys(void);
void test_pairing_text(void);
