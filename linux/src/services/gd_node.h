#pragma once

#include "gd_services.h"
#include "nearby/tr_nearby_identity.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The computer as a node (contract R7, passing on in R3): sealed messages kept for others until
 * their receiver appears. gd_node.c the service and its messages; gd_node_store.c the files;
 * gd_node_log.c the log; gd_node_peers.c the nodes in reach and what is sent; gd_node_page.c state
 * and actions. */

#define GD_NODE_JOB_LEN 64 /* lower-case hex */
#define GD_NODE_TO_MAX 64
#define GD_NODE_DATA_MAX 1200000u /* a sealed job */
#define GD_NODE_KEEP_S (48 * 3600)
#define GD_NODE_GIVER_MAX (5u * 1024 * 1024)

/* ---- the store (not safe from several threads: the service holds its lock) ---- */

typedef struct {
    char job[GD_NODE_JOB_LEN + 1];
    char to[GD_NODE_TO_MAX][TR_NEARBY_ID_LEN + 1];
    size_t to_count;
    int64_t till, at; /* Unix seconds; `at`: when it was kept, in ms */
    size_t size;
    char giver[TR_NEARBY_ID_LEN + 1]; /* person id, else device id */
    char from[TR_NEARBY_ID_LEN + 1];  /* the device that put it, or empty */
    int rel;                          /* tr_nearby_relation_t of the giver */
    /* in memory */
    uint64_t rev;
    int64_t claimed_ms, tried_ms;
} gd_node_job_t;

typedef struct {
    char job[GD_NODE_JOB_LEN + 1], by[TR_NEARBY_ID_LEN + 1];
    char key[92], sig[104]; /* base64 */
    int64_t at;             /* as signed */
    int64_t seen;           /* when we took it, seconds */
    char gdev[TR_NEARBY_ID_LEN + 1]; /* who gave us the job and is still to be told, or empty */
    uint64_t rev;
} gd_node_done_t;

typedef struct gd_node_store gd_node_store_t;
typedef enum { GD_NODE_KEPT, GD_NODE_FULL, GD_NODE_LIMIT, GD_NODE_BAD } gd_node_put_t;
/* A job that goes: `why` is "expired" or "full". */
typedef void (*gd_node_gone_fn)(void *user, const gd_node_job_t *job, const char *why);

bool gd_node_job_valid(const char *job);
/* The files under `dir`. Damaged files go away; expired ones too, and are told to `gone`. */
gd_node_store_t *gd_node_store_open(const char *dir, int64_t now_s, gd_node_gone_fn gone, void *user);
void gd_node_store_close(gd_node_store_t *s);
/* GD_NODE_KEPT as well when it is held already. Strangers' oldest jobs make room. */
gd_node_put_t gd_node_store_put(gd_node_store_t *s, const gd_node_job_t *head, const uint8_t *data,
                                uint64_t limit, gd_node_gone_fn gone, void *user);
/* The sealed bytes, which the caller frees; NULL when not held. */
uint8_t *gd_node_store_get(gd_node_store_t *s, const char *job, size_t *len);
bool gd_node_store_drop(gd_node_store_t *s, const char *job);
void gd_node_store_expire(gd_node_store_t *s, int64_t now_s, gd_node_gone_fn gone, void *user);
/* Oldest first; valid until the next change. */
size_t gd_node_store_list(gd_node_store_t *s, gd_node_job_t ***out);
gd_node_job_t *gd_node_store_find(gd_node_store_t *s, const char *job);
uint64_t gd_node_store_used(const gd_node_store_t *s);
uint64_t gd_node_store_rev(const gd_node_store_t *s); /* grows with every new job or done */
/* False when it is known already (the same job by the same device). Kept after _save(). */
bool gd_node_store_done_add(gd_node_store_t *s, const gd_node_done_t *d);
/* The done of this job by one of `to`, or NULL. */
const gd_node_done_t *gd_node_store_done_has(gd_node_store_t *s, const char *job,
                                             const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count);
size_t gd_node_store_done_list(gd_node_store_t *s, gd_node_done_t **out); /* oldest first */
void gd_node_store_done_save(gd_node_store_t *s);

/* ---- done: signed by the device key of the receiver ---- */

bool gd_node_done_make(const tr_nearby_identity_t *own, const char *job, int64_t at, gd_node_done_t *out);
/* The form, that `key` is the key of the device `by`, and the signature. */
bool gd_node_done_check(const gd_node_done_t *d);

/* ---- the service ---- */

typedef struct gd_node gd_node_t;

/* A job for this device came in (Slice 21). True once it is taken: `done` is then given. */
typedef bool (*gd_node_receive_fn)(void *user, const char *from, const char *job, const uint8_t *data, size_t len);
/* Of a job given or held here: a node keeps it (`device` is that node), or its receiver `device`
 * has it. */
typedef void (*gd_node_event_fn)(void *user, const char *job, const char *device);

gd_node_t *gd_node_new(gd_services_t *s, tr_nearby_trust_t *trust);
void gd_node_serve(gd_node_t *n);
/* Called without a lock, on threads of the service. */
void gd_node_hooks(gd_node_t *n, gd_node_receive_fn receive, gd_node_event_fn kept, gd_node_event_fn done,
                   void *user);
/* Hands a sealed job to the nodes: kept here when this computer is a node, else put to at most 3
 * nodes in reach, own first. False for a bad job or when 64 wait already. */
bool gd_node_give(gd_node_t *n, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count,
                  int64_t till_s, const uint8_t *data, size_t len);
#ifdef TR_NEARBY_TEST_HOOKS
/* What the receive hook says to a job for this device. */
bool gd_node_test_receive(gd_node_t *n, const char *job, const uint8_t *data, size_t len);
#endif
/* The registry of the services, or NULL. */
gd_node_t *gd_services_node(gd_services_t *s);
