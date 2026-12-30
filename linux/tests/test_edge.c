/* Tests for the managed edge child process (Slice 14, contract R18). */
#include "util/gd_edge.h"

#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    bool ready, seen, opened, stats, ended;
    char seen_txn[32];
    int ready_port;
    int opened_ports[2];
} ev_t;

static void on_ev(void *user, const char *type, const tr_jv_t *msg) {
    ev_t *e = user;
    pthread_mutex_lock(&e->mu);
    if (strcmp(type, "ready") == 0) {
        e->ready = true;
        e->ready_port = (int)tr_jv_i64(tr_jv_get(msg, "port"), 0);
    } else if (strcmp(type, "seen") == 0) {
        e->seen = true;
        snprintf(e->seen_txn, sizeof(e->seen_txn), "%s", tr_jv_str(tr_jv_get(msg, "txn"), ""));
    } else if (strcmp(type, "opened") == 0) {
        const tr_jv_t *a = tr_jv_get(msg, "ports");
        if (tr_jv_len(a) == 2) {
            e->opened = true;
            e->opened_ports[0] = (int)tr_jv_i64(tr_jv_at(a, 0), 0);
            e->opened_ports[1] = (int)tr_jv_i64(tr_jv_at(a, 1), 0);
        }
    } else if (strcmp(type, "stats") == 0) {
        e->stats = true;
    } else if (strcmp(type, "ended") == 0) {
        e->ended = true;
    }
    pthread_cond_broadcast(&e->cond);
    pthread_mutex_unlock(&e->mu);
}

static bool wait_flag(ev_t *e, bool *flag, int ms) {
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += ms / 1000;
    dl.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec += 1; dl.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&e->mu);
    while (!*flag) {
        if (pthread_cond_timedwait(&e->cond, &e->mu, &dl) != 0) break;
    }
    bool ok = *flag;
    pthread_mutex_unlock(&e->mu);
    return ok;
}

static bool file_contains(const char *path, const char *needle) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char buf[16384];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    size_t nlen = strlen(needle);
    for (size_t i = 0; i + nlen <= n; ++i) {
        if (memcmp(buf + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void write_script(const char *path, const char *body) {
    FILE *f = fopen(path, "w");
    assert(f);
    fputs(body, f);
    fclose(f);
    assert(chmod(path, 0755) == 0);
}

static void test_normal_protocol_and_no_secret_leak(void) {
    const char *secret = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    assert(setenv("GHOSTDESK_RELAY_BIN", FAKE_EDGE, 1) == 0);
    const char *prog = gd_edge_program();
    assert(prog && strcmp(prog, FAKE_EDGE) == 0);

    ev_t ev = {0};
    pthread_mutex_init(&ev.mu, NULL);
    pthread_cond_init(&ev.cond, NULL);
    gd_edge_conf_t conf = {.port = 3478, .min_port = 49160, .max_port = 49165};
    snprintf(conf.secret, sizeof(conf.secret), "%s", secret);
    snprintf(conf.ip, sizeof(conf.ip), "203.0.113.7");
    gd_edge_t *e = gd_edge_start(&conf, on_ev, &ev);
    assert(e);
    assert(wait_flag(&ev, &ev.ready, 3000));
    assert(ev.ready_port == 3478);
    assert(wait_flag(&ev, &ev.stats, 3000));

    pid_t pid = gd_edge_pid(e);
    assert(pid > 0);
    char proc_env[128], proc_cmd[128];
    snprintf(proc_env, sizeof(proc_env), "/proc/%d/environ", (int)pid);
    snprintf(proc_cmd, sizeof(proc_cmd), "/proc/%d/cmdline", (int)pid);
    assert(!file_contains(proc_env, secret));
    assert(!file_contains(proc_cmd, secret));
    assert(file_contains(proc_env, "MODE=edge"));

    static const char exp[] = "{\"t\":\"expect\",\"txn\":\"0123456789abcdef01234567\"}";
    assert(gd_edge_say(e, exp, sizeof(exp) - 1));
    assert(wait_flag(&ev, &ev.seen, 3000));
    assert(strcmp(ev.seen_txn, "0123456789abcdef01234567") == 0);

    static const char op[] = "{\"t\":\"open\",\"n\":2}";
    assert(gd_edge_say(e, op, sizeof(op) - 1));
    assert(wait_flag(&ev, &ev.opened, 3000));
    assert(ev.opened_ports[0] == 49160 && ev.opened_ports[1] == 49161);

    int64_t t0 = mono_ms();
    gd_edge_stop(e);
    assert(mono_ms() - t0 < 2000);
    pthread_cond_destroy(&ev.cond);
    pthread_mutex_destroy(&ev.mu);
}

static void test_hang_is_killed(const char *dir) {
    char path[512];
    snprintf(path, sizeof(path), "%s/hang.sh", dir);
    write_script(path, "#!/bin/sh\ntrap '' TERM INT\nsleep 30\n");

    ev_t ev = {0};
    pthread_mutex_init(&ev.mu, NULL);
    pthread_cond_init(&ev.cond, NULL);
    gd_edge_conf_t conf = {.program = path, .port = 3478, .min_port = 49160, .max_port = 49161};
    snprintf(conf.secret, sizeof(conf.secret), "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    snprintf(conf.ip, sizeof(conf.ip), "203.0.113.7");
    gd_edge_t *e = gd_edge_start(&conf, on_ev, &ev);
    assert(e);
    int64_t t0 = mono_ms();
    gd_edge_stop(e);
    int64_t dt = mono_ms() - t0;
    assert(dt < 3000);
    pthread_cond_destroy(&ev.cond);
    pthread_mutex_destroy(&ev.mu);
}

static void test_dies_calls_ended(const char *dir) {
    char path[512];
    snprintf(path, sizeof(path), "%s/die.sh", dir);
    write_script(path, "#!/bin/sh\nread line\necho '{\"t\":\"ready\",\"port\":3478}'\nexit 1\n");

    ev_t ev = {0};
    pthread_mutex_init(&ev.mu, NULL);
    pthread_cond_init(&ev.cond, NULL);
    gd_edge_conf_t conf = {.program = path, .port = 3478, .min_port = 49160, .max_port = 49161};
    snprintf(conf.secret, sizeof(conf.secret), "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    snprintf(conf.ip, sizeof(conf.ip), "203.0.113.7");
    gd_edge_t *e = gd_edge_start(&conf, on_ev, &ev);
    assert(e);
    assert(wait_flag(&ev, &ev.ready, 3000));
    assert(wait_flag(&ev, &ev.ended, 3000));
    gd_edge_stop(e);
    pthread_cond_destroy(&ev.cond);
    pthread_mutex_destroy(&ev.mu);
}

static void test_start_emits_limits(const char *dir) {
    char script[512], out[512];
    snprintf(script, sizeof(script), "%s/capture.sh", dir);
    snprintf(out, sizeof(out), "%s/start.json", dir);
    char body[640];
    snprintf(body, sizeof(body), "#!/bin/sh\nread line\nprintf '%%s\\n' \"$line\" > '%s'\necho '{\"t\":\"ready\",\"port\":3478}'\ncat >/dev/null\n", out);
    write_script(script, body);

    ev_t ev = {0};
    pthread_mutex_init(&ev.mu, NULL);
    pthread_cond_init(&ev.cond, NULL);
    gd_edge_conf_t conf = {
        .program = script, .port = 3478, .min_port = 49160, .max_port = 49161,
        .mbit = 42, .month_gb = 500, .used = 123456789ULL,
    };
    snprintf(conf.secret, sizeof(conf.secret), "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    snprintf(conf.ip, sizeof(conf.ip), "203.0.113.7");
    gd_edge_t *e = gd_edge_start(&conf, on_ev, &ev);
    assert(e);
    assert(wait_flag(&ev, &ev.ready, 3000));
    gd_edge_stop(e);
    assert(file_contains(out, "\"mbit\":42"));
    assert(file_contains(out, "\"month_gb\":500"));
    assert(file_contains(out, "\"used\":123456789"));
    unlink(script);
    unlink(out);
    pthread_cond_destroy(&ev.cond);
    pthread_mutex_destroy(&ev.mu);
}

int main(void) {
    char tmpl[] = "/tmp/test-edge-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir);
    test_normal_protocol_and_no_secret_leak();
    test_hang_is_killed(dir);
    test_dies_calls_ended(dir);
    test_start_emits_limits(dir);
    assert(setenv("GHOSTDESK_RELAY_BIN", "/nonexistent/lightsout-relay", 1) == 0);
    assert(gd_edge_program() == NULL);
    char p1[512], p2[512];
    snprintf(p1, sizeof(p1), "%s/hang.sh", dir);
    snprintf(p2, sizeof(p2), "%s/die.sh", dir);
    unlink(p1);
    unlink(p2);
    rmdir(dir);
    puts("test_edge: ok");
    return 0;
}
