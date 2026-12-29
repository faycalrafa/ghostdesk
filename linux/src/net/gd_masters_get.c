/* Bounded non-blocking HTTPS GET on a detached thread (contract R16). */

#include "gd_masters.h"

#include "util/tr_curl.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct gd_get {
    char url[512];
    char body[GD_MASTERS_FILE_MAX + 1];
    size_t len;
    atomic_int state; /* 0 running, 200 ok, -1 failed */
    atomic_int refs;
};

typedef struct {
    char *buf;
    size_t len;
    bool overflow;
} get_buf_t;

void gd_get_drop(gd_get_t *g) {
    if (g && atomic_fetch_sub_explicit(&g->refs, 1, memory_order_acq_rel) == 1) free(g);
}

static size_t write_bounded(char *ptr, size_t size, size_t nmemb, void *userdata) {
    get_buf_t *b = userdata;
    if (size && nmemb > SIZE_MAX / size) {
        b->overflow = true;
        return 0;
    }
    size_t total = size * nmemb;
    if (total > GD_MASTERS_FILE_MAX - b->len) {
        b->overflow = true;
        return 0;
    }
    memcpy(b->buf + b->len, ptr, total);
    b->len += total;
    return total;
}

static void *fetch_main(void *arg) {
    gd_get_t *g = arg;
    int code = -1;
    const tr_curl_api_t *curl = tr_curl_get();
    void *h = curl ? curl->easy_init() : NULL;
    if (h) {
        get_buf_t buf = {.buf = g->body, .len = 0, .overflow = false};
        curl->easy_setopt(h, TR_CURLOPT_URL, g->url);
        curl->easy_setopt(h, TR_CURLOPT_PROTOCOLS, (long)TR_CURLPROTO_HTTPS);
        curl->easy_setopt(h, TR_CURLOPT_FOLLOWLOCATION, 0L);
        curl->easy_setopt(h, TR_CURLOPT_TIMEOUT_MS, 4000L);
        curl->easy_setopt(h, TR_CURLOPT_CONNECTTIMEOUT_MS, 4000L);
        curl->easy_setopt(h, TR_CURLOPT_NOSIGNAL, 1L);
        curl->easy_setopt(h, TR_CURLOPT_NOPROGRESS, 1L);
        curl->easy_setopt(h, TR_CURLOPT_WRITEFUNCTION, write_bounded);
        curl->easy_setopt(h, TR_CURLOPT_WRITEDATA, &buf);
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
        const char *ca = getenv("SSL_CERT_FILE");
        if (ca && ca[0]) curl->easy_setopt(h, TR_CURLOPT_CAINFO, ca);
#endif
        int rc = curl->easy_perform(h);
        long http = 0;
        (void)curl->easy_getinfo(h, TR_CURLINFO_RESPONSE_CODE, &http);
        if (rc == 0 && http == 200 && !buf.overflow) {
            g->body[buf.len] = '\0';
            g->len = buf.len;
            code = 200;
        }
        curl->easy_cleanup(h);
    }
    atomic_store_explicit(&g->state, code, memory_order_release);
    gd_get_drop(g);
    return NULL;
}

gd_get_t *gd_get_start(const char *url) {
    gd_get_t *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    if (!url || strncmp(url, "https://", 8) != 0 || strlen(url) >= sizeof(g->url) || !tr_curl_get()) {
        atomic_store_explicit(&g->state, -1, memory_order_relaxed);
        atomic_store_explicit(&g->refs, 1, memory_order_relaxed);
        return g;
    }
    snprintf(g->url, sizeof(g->url), "%s", url);
    atomic_store_explicit(&g->state, 0, memory_order_relaxed);
    atomic_store_explicit(&g->refs, 2, memory_order_relaxed);
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&thread, &attr, fetch_main, g) != 0) {
        atomic_store_explicit(&g->state, -1, memory_order_relaxed);
        atomic_store_explicit(&g->refs, 1, memory_order_relaxed);
    }
    pthread_attr_destroy(&attr);
    return g;
}

int gd_get_done(gd_get_t *g, char out[GD_MASTERS_FILE_MAX + 1], size_t *len) {
    if (!g) return -1;
    int st = atomic_load_explicit(&g->state, memory_order_acquire);
    if (st == 200) {
        if (out) {
            memcpy(out, g->body, g->len);
            out[g->len] = '\0';
        }
        if (len) *len = g->len;
    }
    return st;
}
