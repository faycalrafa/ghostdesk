#pragma once

/* Permissions that let one nearby device in: a random token bound to the device and to its
 * IPv4 address. Memory only. Every function may be called from any thread; the lock here is
 * taken last. Times come from the caller, in milliseconds of one steady clock. */

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_HOST_GRANTS_MAX 64
#define TR_HOST_GRANT_PAIRED_MS (24ULL * 60 * 60 * 1000)  /* after its last use */
#define TR_HOST_GRANT_IDLE_MS (120ULL * 1000)             /* others, without a request */
#define TR_HOST_GRANT_LIFE_MS (12ULL * 60 * 60 * 1000)    /* others, in all */

typedef struct {
    bool used, paired;
    char device_id[33];
    char ip[46];
    char token[65];
    uint64_t issued_ms, used_ms;
} tr_host_grant_t;

typedef struct {
    pthread_mutex_t mu;
    tr_host_grant_t slot[TR_HOST_GRANTS_MAX];
} tr_host_grants_t;

void tr_host_grants_init(tr_host_grants_t *g);
void tr_host_grants_destroy(tr_host_grants_t *g);
/* A new permission; when all places are taken, the one unused longest goes. */
bool tr_host_grants_issue(tr_host_grants_t *g, const char *device_id, const char *ip, bool paired,
                          uint64_t now_ms, char out_token[65]);
/* Is `token` a permission of `ip` that still holds? Counts as use. `device_id` may be NULL. */
bool tr_host_grants_check(tr_host_grants_t *g, const char *token, const char *ip, uint64_t now_ms,
                          char device_id[33]);
/* A session of this device is open, or starts. False when the device has no permission. */
bool tr_host_grants_used(tr_host_grants_t *g, const char *device_id, uint64_t now_ms);
void tr_host_grants_forget(tr_host_grants_t *g, const char *device_id);
/* Only the permissions of this device that it got without being paired. */
void tr_host_grants_forget_stranger(tr_host_grants_t *g, const char *device_id);
void tr_host_grants_forget_all(tr_host_grants_t *g);
void tr_host_grants_expire(tr_host_grants_t *g, uint64_t now_ms);
size_t tr_host_grants_count(tr_host_grants_t *g);
