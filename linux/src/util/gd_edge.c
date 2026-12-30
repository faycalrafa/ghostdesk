/* Managed child process for `lightsout-relay` in MODE=edge (contract R18). */
#include "gd_edge.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define EDGE_LINE_MAX 65536u
#define EDGE_STOP_MS 2000

struct gd_edge {
    pid_t pid;
    int in_fd;
    int out_fd;
    gd_edge_fn fn;
    void *user;
    pthread_t thr;
    pthread_mutex_t mu;
    bool stopping;
};

static bool is_exec_file(const char *path) {
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

const char *gd_edge_program(void) {
    static _Thread_local char found[1024];
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    const char *env = getenv("GHOSTDESK_RELAY_BIN");
    if (env && env[0]) {
        if (!is_exec_file(env) || strlen(env) >= sizeof(found)) return NULL;
        snprintf(found, sizeof(found), "%s", env);
        return found;
    }
#endif
    char self[1024];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n > 0) {
        self[n] = '\0';
        char *slash = strrchr(self, '/');
        if (slash) {
            *slash = '\0';
            int w = snprintf(found, sizeof(found), "%s/lightsout-relay", self);
            if (w > 0 && (size_t)w < sizeof(found) && is_exec_file(found)) return found;
        }
    }
    static const char *const paths[] = {
        "/usr/lib/ghostdesk/lightsout-relay",
        "/usr/lib/ghostdesk-headless/lightsout-relay",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (is_exec_file(paths[i])) return paths[i];
    }
    return NULL;
}

static bool write_all_nosig(int fd, const char *buf, size_t len) {
    sigset_t block, prev;
    sigemptyset(&block);
    sigaddset(&block, SIGPIPE);
    bool masked = pthread_sigmask(SIG_BLOCK, &block, &prev) == 0;
    bool already = masked && sigismember(&prev, SIGPIPE) == 1;
    size_t off = 0;
    bool ok = true;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += (size_t)w;
    }
    if (masked) {
        if (!ok && errno == EPIPE && !already) {
            struct timespec zero = {0, 0};
            (void)sigtimedwait(&block, NULL, &zero);
        }
        (void)pthread_sigmask(SIG_SETMASK, &prev, NULL);
    }
    return ok;
}

static void emit_line(gd_edge_t *e, char *line, size_t len) {
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) --len;
    if (!len) return;
    tr_jv_t *v = tr_json_parse(line, len);
    if (tr_jv_is_obj(v)) {
        const char *type = tr_jv_str(tr_jv_get(v, "t"), "");
        if (e->fn) e->fn(e->user, type, v);
    }
    tr_json_free(v);
}

static void *reader_main(void *arg) {
    gd_edge_t *e = arg;
    char *line = malloc(EDGE_LINE_MAX + 1);
    size_t used = 0;
    bool skip = false;
    char buf[4096];
    for (;;) {
        ssize_t r = read(e->out_fd, buf, sizeof(buf));
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        for (ssize_t i = 0; i < r; ++i) {
            char c = buf[i];
            if (c == '\n') {
                if (line && !skip && used > 0) {
                    line[used] = '\0';
                    emit_line(e, line, used);
                }
                used = 0;
                skip = false;
            } else if (!skip && line) {
                if (used < EDGE_LINE_MAX) line[used++] = c;
                else skip = true;
            }
        }
    }
    free(line);
    pthread_mutex_lock(&e->mu);
    bool stopping = e->stopping;
    int fd = e->out_fd;
    e->out_fd = -1;
    pthread_mutex_unlock(&e->mu);
    if (fd >= 0) close(fd);
    if (!stopping && e->fn) {
        static const char ended[] = "{\"t\":\"ended\"}";
        tr_jv_t *v = tr_json_parse(ended, sizeof(ended) - 1);
        if (v) e->fn(e->user, "ended", v);
        tr_json_free(v);
    }
    return NULL;
}

static bool send_start_line(int fd, const gd_edge_conf_t *conf) {
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "start");
    tr_jb_kv_str(&jb, "secret", conf->secret);
    tr_jb_kv_str(&jb, "ip", conf->ip);
    tr_jb_kv_uint(&jb, "port", conf->port);
    tr_jb_kv_uint(&jb, "min", conf->min_port);
    tr_jb_kv_uint(&jb, "max", conf->max_port);
    if (conf->mbit > 0) tr_jb_kv_int(&jb, "mbit", conf->mbit);
    if (conf->month_gb > 0) tr_jb_kv_int(&jb, "month_gb", conf->month_gb);
    tr_jb_kv_uint(&jb, "used", conf->used);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (!json) return false;
    char *line = malloc(len + 2);
    bool ok = false;
    if (line) {
        memcpy(line, json, len);
        line[len] = '\n';
        ok = write_all_nosig(fd, line, len + 1);
        explicit_bzero(line, len + 1);
        free(line);
    }
    explicit_bzero(json, len);
    free(json);
    return ok;
}

gd_edge_t *gd_edge_start(const gd_edge_conf_t *conf, gd_edge_fn fn, void *user) {
    if (!conf || !conf->secret[0] || !conf->ip[0] || !conf->port || !conf->min_port ||
        conf->max_port < conf->min_port) return NULL;
    const char *prog = (conf->program && conf->program[0]) ? conf->program : gd_edge_program();
    if (!prog || !is_exec_file(prog)) return NULL;
    int in_p[2] = {-1, -1}, out_p[2] = {-1, -1};
    if (pipe2(in_p, O_CLOEXEC) != 0) return NULL;
    if (pipe2(out_p, O_CLOEXEC) != 0) {
        close(in_p[0]); close(in_p[1]);
        return NULL;
    }
    gd_edge_t *e = calloc(1, sizeof(*e));
    if (!e) {
        close(in_p[0]); close(in_p[1]);
        close(out_p[0]); close(out_p[1]);
        return NULL;
    }
    pthread_mutex_init(&e->mu, NULL);
    e->fn = fn;
    e->user = user;
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid < 0) {
        close(in_p[0]); close(in_p[1]);
        close(out_p[0]); close(out_p[1]);
        pthread_mutex_destroy(&e->mu);
        free(e);
        return NULL;
    }
    if (pid == 0) {
        (void)setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != parent) _exit(127);
        if (dup2(in_p[0], STDIN_FILENO) < 0 || dup2(out_p[1], STDOUT_FILENO) < 0) _exit(127);
        int dn = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (dn >= 0) {
            (void)dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        if (in_p[0] > 2) close(in_p[0]);
        if (in_p[1] > 2) close(in_p[1]);
        if (out_p[0] > 2) close(out_p[0]);
        if (out_p[1] > 2) close(out_p[1]);
        char *const argv[] = {(char *)prog, NULL};
#ifdef GHOSTDESK_TEST_HOOKS
        /* The isolated networks of the tests use addresses that a relay refuses. */
        char *const envp[] = {"MODE=edge", "ALLOW_PRIVATE_PEERS=1", NULL};
#else
        char *const envp[] = {"MODE=edge", NULL};
#endif
        execve(prog, argv, envp);
        _exit(127);
    }
    close(in_p[0]);
    close(out_p[1]);
    e->pid = pid;
    e->in_fd = in_p[1];
    e->out_fd = out_p[0];
    if (pthread_create(&e->thr, NULL, reader_main, e) != 0) {
        close(e->in_fd);
        close(e->out_fd);
        kill(pid, SIGKILL);
        (void)waitpid(pid, NULL, 0);
        pthread_mutex_destroy(&e->mu);
        free(e);
        return NULL;
    }
    (void)send_start_line(e->in_fd, conf);
    return e;
}

bool gd_edge_say(gd_edge_t *e, const char *json, size_t len) {
    if (!e || !json || !len || len > EDGE_LINE_MAX) return false;
    bool need_nl = json[len - 1] != '\n';
    pthread_mutex_lock(&e->mu);
    int fd = e->stopping ? -1 : e->in_fd;
    bool ok = false;
    if (fd >= 0) {
        ok = write_all_nosig(fd, json, len) && (!need_nl || write_all_nosig(fd, "\n", 1));
    }
    pthread_mutex_unlock(&e->mu);
    return ok;
}

pid_t gd_edge_pid(const gd_edge_t *e) {
    return e ? e->pid : -1;
}

void gd_edge_stop(gd_edge_t *e) {
    if (!e) return;
    pthread_mutex_lock(&e->mu);
    e->stopping = true;
    int in_fd = e->in_fd;
    e->in_fd = -1;
    pthread_mutex_unlock(&e->mu);
    if (in_fd >= 0) close(in_fd);

    int status = 0;
    bool reaped = false;
    struct timespec ts = {0, 20 * 1000 * 1000};
    for (int elapsed = 0; elapsed < EDGE_STOP_MS; elapsed += 20) {
        pid_t w = waitpid(e->pid, &status, WNOHANG);
        if (w == e->pid || (w < 0 && errno == ECHILD)) {
            reaped = true;
            break;
        }
        nanosleep(&ts, NULL);
    }
    if (!reaped) {
        if (kill(-e->pid, SIGKILL) != 0) kill(e->pid, SIGKILL);
        while (waitpid(e->pid, &status, 0) < 0 && errno == EINTR) {}
    }
    (void)pthread_join(e->thr, NULL);
    pthread_mutex_lock(&e->mu);
    int out_fd = e->out_fd;
    e->out_fd = -1;
    pthread_mutex_unlock(&e->mu);
    if (out_fd >= 0) close(out_fd);
    pthread_mutex_destroy(&e->mu);
    free(e);
}
