#include "util/gd_stop_watch.h"

#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static atomic_int g_calls = 0;
static atomic_int g_code = -1;

static void on_exit_hook(int code) {
    atomic_store(&g_code, code);
    atomic_fetch_add(&g_calls, 1);
}

static void sleep_ms(int ms) {
    struct timespec ts = {.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

int main(void) {
    int saved = dup(STDERR_FILENO);
    int fds[2];
    if (saved < 0 || pipe(fds) != 0) return 1;
    if (dup2(fds[1], STDERR_FILENO) < 0) return 1;
    close(fds[1]);

    gd_stop_watch_test_exit(on_exit_hook);
    gd_stop_watch_at("first");
    gd_stop_watch_begin(100, NULL);
    gd_stop_watch_at("nearby engine");

    for (int i = 0; i < 100 && atomic_load(&g_calls) == 0; ++i) sleep_ms(10);
    sleep_ms(150);

    fflush(stderr);
    dup2(saved, STDERR_FILENO);
    close(saved);

    int flags = fcntl(fds[0], F_GETFL, 0);
    if (flags >= 0) fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
    char buf[512] = {0};
    ssize_t n = read(fds[0], buf, sizeof(buf) - 1);
    close(fds[0]);
    if (n < 0) n = 0;
    buf[n] = '\0';

    if (atomic_load(&g_calls) != 1 || atomic_load(&g_code) != 0 ||
        !strstr(buf, "Lightsout did not end in time (step: nearby engine)")) {
        fprintf(stderr, "FAIL calls=%d code=%d stderr=%s\n",
                atomic_load(&g_calls), atomic_load(&g_code), buf);
        return 1;
    }
    puts("test_stop_watch: OK");
    return 0;
}
