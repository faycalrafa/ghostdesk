#pragma once

#include <pthread.h>

/* ---- the raw peer: it has no services, and its `node` channel is the test's own ---- */

static tr_nearby_channel_t *_Atomic g_raw;
static atomic_int g_replies;
static char g_last[512];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static tr_nearby_verdict_t raw_judge(void *u, const tr_nearby_service_ask_t *a, const char **r, char **args) {
    (void)u, (void)a, (void)r, (void)args;
    return TR_NEARBY_TURN_AWAY;
}

static void raw_open(void *u, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *a, const tr_jv_t *args) {
    (void)u, (void)a, (void)args;
    atomic_store(&g_raw, tr_nearby_channel_ref(c));
}

static void raw_packet(void *u, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)u, (void)c;
    if (kind != TR_NEARBY_PACKET_JSON) return;
    /* A job for the raw peer is put to it too: only answers are kept. */
    if (memmem(data, len, "\"put\"", 5) || memmem(data, len, "\"end\"", 5)) return;
    pthread_mutex_lock(&g_mu);
    snprintf(g_last, sizeof(g_last), "%.*s", (int)len, (const char *)data);
    pthread_mutex_unlock(&g_mu);
    atomic_fetch_add(&g_replies, 1);
}

static void raw_shut(void *u, tr_nearby_channel_t *c, const char *reason) { (void)u, (void)c, (void)reason; }

static void say(const char *json) {
    assert(tr_nearby_channel_send(atomic_load(&g_raw), TR_NEARBY_PACKET_JSON, json, strlen(json), false));
}

/* A put of 10 bytes, and what came back. */
static void raw_put(const char *job, const char *to, const char *reply) {
    int before = atomic_load(&g_replies);
    char json[512];
    snprintf(json, sizeof(json), "{\"t\":\"put\",\"job\":\"%s\",\"to\":[\"%s\"],\"till\":%lld,\"size\":10}", job, to,
             (long long)time(NULL) + 3600);
    say(json);
    assert(tr_nearby_channel_send(atomic_load(&g_raw), 0x90, "0123456789", 10, false));
    snprintf(json, sizeof(json), "{\"t\":\"end\",\"job\":\"%s\"}", job);
    say(json);
    if (!reply) return;
    WAIT(atomic_load(&g_replies) > before);
    pthread_mutex_lock(&g_mu);
    assert(strstr(g_last, reply));
    pthread_mutex_unlock(&g_mu);
}

static void raw_done(const gd_node_done_t *d) {
    char json[600];
    snprintf(json, sizeof(json),
             "{\"t\":\"done\",\"list\":[{\"job\":\"%s\",\"by\":\"%s\",\"key\":\"%s\",\"at\":%lld,\"sig\":\"%s\"}]}",
             d->job, d->by, d->key, (long long)d->at, d->sig);
    say(json);
}
