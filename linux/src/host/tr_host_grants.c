#include "tr_host_grants.h"

#include <stdio.h>
#include <string.h>
#include <sys/random.h>

#include <openssl/crypto.h>

void tr_host_grants_init(tr_host_grants_t *g) {
    memset(g, 0, sizeof(*g));
    pthread_mutex_init(&g->mu, NULL);
}

void tr_host_grants_destroy(tr_host_grants_t *g) {
    pthread_mutex_destroy(&g->mu);
    OPENSSL_cleanse(g->slot, sizeof(g->slot));
}

static bool expired(const tr_host_grant_t *s, uint64_t now) {
    if (s->paired) return now >= s->used_ms + TR_HOST_GRANT_PAIRED_MS;
    return now >= s->used_ms + TR_HOST_GRANT_IDLE_MS || now >= s->issued_ms + TR_HOST_GRANT_LIFE_MS;
}

static void drop(tr_host_grant_t *s) { OPENSSL_cleanse(s, sizeof(*s)); }

static bool new_token(char out[65]) {
    uint8_t bytes[32];
    size_t have = 0;
    while (have < sizeof(bytes)) {
        ssize_t n = getrandom(bytes + have, sizeof(bytes) - have, 0);
        if (n <= 0) return false;
        have += (size_t)n;
    }
    for (size_t i = 0; i < sizeof(bytes); ++i) snprintf(out + i * 2, 3, "%02x", bytes[i]);
    OPENSSL_cleanse(bytes, sizeof(bytes));
    return true;
}

bool tr_host_grants_issue(tr_host_grants_t *g, const char *device_id, const char *ip, bool paired,
                          uint64_t now_ms, char out_token[65]) {
    out_token[0] = '\0';
    if (!device_id || !device_id[0] || !ip || !ip[0] || !new_token(out_token)) return false;
    pthread_mutex_lock(&g->mu);
    tr_host_grant_t *s = &g->slot[0];
    for (size_t i = 0; i < TR_HOST_GRANTS_MAX; ++i) {
        tr_host_grant_t *c = &g->slot[i];
        if (!c->used || expired(c, now_ms)) {
            s = c;
            break;
        }
        if (c->used_ms < s->used_ms) s = c;
    }
    drop(s);
    s->used = true;
    s->paired = paired;
    s->issued_ms = s->used_ms = now_ms;
    snprintf(s->device_id, sizeof(s->device_id), "%s", device_id);
    snprintf(s->ip, sizeof(s->ip), "%s", ip);
    memcpy(s->token, out_token, sizeof(s->token));
    pthread_mutex_unlock(&g->mu);
    return true;
}

bool tr_host_grants_check(tr_host_grants_t *g, const char *token, const char *ip, uint64_t now_ms,
                          char device_id[33]) {
    if (device_id) device_id[0] = '\0';
    if (!token || strlen(token) != 64 || !ip) return false;
    bool ok = false;
    pthread_mutex_lock(&g->mu);
    for (size_t i = 0; i < TR_HOST_GRANTS_MAX; ++i) {
        tr_host_grant_t *s = &g->slot[i];
        /* Every place is compared, in constant time, whatever it holds. */
        bool same = CRYPTO_memcmp(s->token, token, 64) == 0;
        if (!same || !s->used || strcmp(s->ip, ip) != 0 || expired(s, now_ms)) continue;
        s->used_ms = now_ms;
        if (device_id) memcpy(device_id, s->device_id, sizeof(s->device_id));
        ok = true;
    }
    pthread_mutex_unlock(&g->mu);
    return ok;
}

bool tr_host_grants_used(tr_host_grants_t *g, const char *device_id, uint64_t now_ms) {
    bool any = false;
    pthread_mutex_lock(&g->mu);
    for (size_t i = 0; device_id && i < TR_HOST_GRANTS_MAX; ++i) {
        tr_host_grant_t *s = &g->slot[i];
        if (!s->used || strcmp(s->device_id, device_id) != 0 || expired(s, now_ms)) continue;
        s->used_ms = now_ms;
        any = true;
    }
    pthread_mutex_unlock(&g->mu);
    return any;
}

typedef enum { ALL, DEVICE, STRANGER, EXPIRED } which_t;

static void forget(tr_host_grants_t *g, which_t which, const char *device_id, uint64_t now_ms) {
    pthread_mutex_lock(&g->mu);
    for (size_t i = 0; i < TR_HOST_GRANTS_MAX; ++i) {
        tr_host_grant_t *s = &g->slot[i];
        if (!s->used) continue;
        bool ours = device_id && strcmp(s->device_id, device_id) == 0;
        if (which == ALL || (which == DEVICE && ours) || (which == STRANGER && ours && !s->paired) ||
            (which == EXPIRED && expired(s, now_ms))) {
            drop(s);
        }
    }
    pthread_mutex_unlock(&g->mu);
}

void tr_host_grants_forget(tr_host_grants_t *g, const char *device_id) { forget(g, DEVICE, device_id, 0); }
void tr_host_grants_forget_stranger(tr_host_grants_t *g, const char *device_id) {
    forget(g, STRANGER, device_id, 0);
}
void tr_host_grants_forget_all(tr_host_grants_t *g) { forget(g, ALL, NULL, 0); }
void tr_host_grants_expire(tr_host_grants_t *g, uint64_t now_ms) { forget(g, EXPIRED, NULL, now_ms); }

size_t tr_host_grants_count(tr_host_grants_t *g) {
    size_t n = 0;
    pthread_mutex_lock(&g->mu);
    for (size_t i = 0; i < TR_HOST_GRANTS_MAX; ++i) n += g->slot[i].used;
    pthread_mutex_unlock(&g->mu);
    return n;
}
