#pragma once

/* Two instances on this computer, for the nearby sharing tests. */

#define TR_NEARBY_INTERNAL
#include "nearby/tr_nearby.h"

#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

#define WAIT(cond) \
    for (int i_ = 0; !(cond); ++i_, usleep(1000)) assert(i_ < 20000)

extern char g_root[64], g_down[128], g_err[320];
extern tr_transfer_t *g_transfer;
extern tr_nearby_t *A, *B;       /* A sends to B */
extern char g_out[17], g_in[17]; /* the same transfer, as each side lists it */

const char *in_root(const char *leaf);
/* `size` bytes that look random and are always the same. */
const char *make_file(const char *leaf, size_t size);
void assert_saved(const char *source, const char *leaf);
/* Removes what was saved and returns how many files that was; none may be partial. */
int clean_downloads(void);
int count_fds(void);
/* A loopback of its own, when the system allows it: thousands of closed connections and the
 * ports of other test runs on the machine's would disturb this one. First thing in main(). */
void own_network(void);

tr_nearby_t *start(const char *key, int answer_timeout_ms);
void introduce(tr_nearby_t *a, tr_nearby_t *b);
tr_nearby_transfer_t get(tr_nearby_t *n, const char *id);
/* Counts requests waiting at B and puts one of them in g_in. */
size_t waiting(void);
/* Waits for the end of the current transfer, which must be this one. */
void ends(tr_nearby_t *n, tr_nearby_state_t state, const char *reason);
bool send_to(const char *id, const char *const *paths, size_t count);
void ask(const char *const *paths, size_t count);
void ask_and_accept(const char *const *paths, size_t count);
void begin(int answer_timeout_ms);
void end(int saved);

/* A peer under full control of the test. */
#define OK(io) assert((io) == TR_NEARBY_IO_OK)
#define ONE "[{\"name\":\"x\",\"size\":1}]"

typedef struct {
    tr_nearby_identity_t identity;
    SSL_CTX *ctx;
    tr_nearby_tls_t t;
} raw_t;

int64_t soon(void); /* a deadline no working test reaches */
void raw_identity(raw_t *r, const char *key);
/* A connection to B from 127.0.0.`host`. */
int connect_from(int host);
/* Connects to B and asks to send `files`, a JSON list; NULL: says nothing. */
void raw_offer_from(raw_t *r, int host, const char *key, const char *files);
void raw_offer(raw_t *r, const char *key, const char *files);
/* Asks on a connection that has said nothing yet. */
void raw_ask(raw_t *r, const char *files);
void raw_accepted(raw_t *r, const char *files);
void raw_bytes(raw_t *r, const char *bytes, size_t len);
void raw_expect(raw_t *r, const char *type, const char *reason);
void raw_close(raw_t *r);

/* test_nearby_peer.c: what a peer that breaks the rules can do */
void test_wrong_size(void);
void test_bad_requests(void);
void test_stuck_receiver(void);

/* test_nearby_hostile.c: what a peer that means harm can do */
void test_endless_records(void);
void test_slow_sender(void);
void test_foreign_keys(void);
void test_who_may_connect(void);
void test_limits(void);
void test_lan_interfaces(void);
void test_forged_goodbyes(void);
