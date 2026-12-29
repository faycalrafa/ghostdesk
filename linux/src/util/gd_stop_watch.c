#include "util/gd_stop_watch.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

typedef void (*gd_stop_late_fn)(void);
#ifdef TR_NEARBY_TEST_HOOKS
typedef void (*gd_stop_exit_fn)(int);
static _Atomic(gd_stop_exit_fn) g_exit_fn = NULL;
#endif

static _Atomic(const char *) g_step = "start";
static atomic_bool g_started = false;
static atomic_int g_wait_ms = 0;
static _Atomic(gd_stop_late_fn) g_late = NULL;

void gd_stop_watch_at(const char *step) {
    atomic_store(&g_step, step ? step : "unknown");
}

#ifdef TR_NEARBY_TEST_HOOKS
void gd_stop_watch_test_exit(void (*fn)(int)) {
    atomic_store(&g_exit_fn, fn);
}
#endif

static void *watch_main(void *arg) {
    (void)arg;
    int ms = atomic_load(&g_wait_ms);
    if (ms > 0) {
        struct timespec rem = {.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L};
        while (nanosleep(&rem, &rem) == -1 && errno == EINTR) {
        }
    }
    const char *step = atomic_load(&g_step);
    fprintf(stderr, "Lightsout did not end in time (step: %s)\n", step ? step : "unknown");
    fflush(stderr);
    gd_stop_late_fn late = atomic_load(&g_late);
    if (late) late();
#ifdef TR_NEARBY_TEST_HOOKS
    gd_stop_exit_fn ex = atomic_load(&g_exit_fn);
    if (ex) {
        ex(0);
        return NULL;
    }
#endif
    _exit(0);
}

void gd_stop_watch_begin(int ms, void (*late)(void)) {
    bool expected = false;
    if (!atomic_compare_exchange_strong(&g_started, &expected, true)) return;
    atomic_store(&g_wait_ms, ms);
    atomic_store(&g_late, late);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    if (pthread_create(&t, &attr, watch_main, NULL) != 0) {
        atomic_store(&g_started, false);
    }
    pthread_attr_destroy(&attr);
}
