#include "test_nearby_util.h"

#include "nearby/tr_nearby_text.h"
#include "transfer/tr_transfer_internal.h"

#include <dirent.h>
#include <fcntl.h>
#include <net/if.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

char g_root[64], g_down[128], g_err[320];
tr_transfer_t *g_transfer;
tr_nearby_t *A, *B;
char g_out[17], g_in[17];

void tr_transfer_ensure_staging_dir(char *out, size_t cap) { snprintf(out, cap, "%s", g_root); }

void tr_transfer_prune_staging(const char *drops_dir, time_t max_age_sec, const char *skip_name) {
    (void)drops_dir;
    (void)max_age_sec;
    (void)skip_name;
}

const char *in_root(const char *leaf) {
    static char bufs[32][512];
    static size_t next;
    char *b = bufs[next++ % 32];
    snprintf(b, sizeof(bufs[0]), "%s/%s", g_root, leaf);
    return b;
}

const char *make_file(const char *leaf, size_t size) {
    const char *path = in_root(leaf);
    FILE *f = fopen(path, "wb");
    assert(f);
    unsigned x = 12345;
    for (size_t i = 0; i < size; ++i) {
        x = x * 1103515245u + 12345u;
        putc((int)(x >> 16) & 0xFF, f);
    }
    assert(fclose(f) == 0);
    return path;
}

void assert_saved(const char *source, const char *leaf) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", g_down, leaf);
    const char *files[2] = {source, path};
    unsigned char sums[2][32];
    static unsigned char buf[21u << 20];
    for (int i = 0; i < 2; ++i) {
        FILE *f = fopen(files[i], "rb");
        assert(f);
        size_t n = fread(buf, 1, sizeof(buf), f);
        fclose(f);
        assert(n < sizeof(buf) && EVP_Digest(buf, n, sums[i], NULL, EVP_sha256(), NULL) == 1);
    }
    assert(memcmp(sums[0], sums[1], 32) == 0);
}

int clean_downloads(void) {
    DIR *d = opendir(g_down);
    assert(d);
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        assert(!strstr(e->d_name, ".ghostdesk.part."));
        assert(unlinkat(dirfd(d), e->d_name, 0) == 0);
        count++;
    }
    closedir(d);
    return count;
}

static bool put(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    bool ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text);
    if (fd >= 0) close(fd);
    return ok;
}

static bool enter_network(void) {
    char uid[32], gid[32];
    snprintf(uid, sizeof(uid), "%u %u 1", (unsigned)getuid(), (unsigned)getuid());
    snprintf(gid, sizeof(gid), "%u %u 1", (unsigned)getgid(), (unsigned)getgid());
    if (unshare(CLONE_NEWUSER | CLONE_NEWNET) != 0) return false;
    if (!put("/proc/self/setgroups", "deny") || !put("/proc/self/uid_map", uid) || !put("/proc/self/gid_map", gid))
        return false;
    struct ifreq lo = {.ifr_name = "lo", .ifr_flags = IFF_UP | IFF_RUNNING};
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    bool up = fd >= 0 && ioctl(fd, SIOCSIFFLAGS, &lo) == 0;
    if (fd >= 0) close(fd);
    return up;
}

/* Some systems (Ubuntu's AppArmor) let a namespace be made and then refuse to set it up, which cannot
 * be undone: a child tries first, and where it fails the machine's network is used. */
void own_network(void) {
    int status = 0;
    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) _exit(enter_network() ? 0 : 1);
    assert(waitpid(child, &status, 0) == child);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return;
    bool entered = enter_network();
    assert(entered);
}

int count_fds(void) {
    int count = 0;
    DIR *d = opendir("/proc/self/fd");
    while (readdir(d)) count++;
    closedir(d);
    return count;
}

static void on_change(void *user, const tr_nearby_transfer_t *t) {
    (void)user;
    assert(strlen(t->id) == 16 && t->done <= t->total);
}

tr_nearby_t *start(const char *key, int answer_timeout_ms) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key,
                              .transfer = g_transfer, .answer_timeout_ms = answer_timeout_ms,
                              .on_change = on_change};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n && tr_nearby_port(n) != 0);
    return n;
}

void introduce(tr_nearby_t *a, tr_nearby_t *b) {
    tr_nearby_test_add_device(a, tr_nearby_id(b), tr_nearby_name(b), "127.0.0.1", tr_nearby_port(b));
}

tr_nearby_transfer_t get(tr_nearby_t *n, const char *id) {
    tr_nearby_transfer_t list[TR_NEARBY_TRANSFERS_MAX];
    size_t count = tr_nearby_transfers(n, list, TR_NEARBY_TRANSFERS_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, id) == 0) return list[i];
    }
    assert(!"transfer not listed");
    return list[0];
}

size_t waiting(void) {
    tr_nearby_transfer_t list[TR_NEARBY_TRANSFERS_MAX];
    size_t count = tr_nearby_transfers(B, list, TR_NEARBY_TRANSFERS_MAX), found = 0;
    for (size_t i = 0; i < count; ++i) {
        if (list[i].state != TR_NEARBY_WAITING || !list[i].incoming) continue;
        memcpy(g_in, list[i].id, sizeof(g_in));
        found++;
    }
    return found;
}

void ends(tr_nearby_t *n, tr_nearby_state_t state, const char *reason) {
    const char *id = n == A ? g_out : g_in;
    WAIT(get(n, id).state > TR_NEARBY_ACTIVE);
    tr_nearby_transfer_t t = get(n, id);
    if (t.state == state && strcmp(t.reason, reason) == 0) return;
    fprintf(stderr, "%s: got %s/%s, want %s/%s\n", n == A ? "A" : "B",
            tr_nearby_state_name(t.state), t.reason, tr_nearby_state_name(state), reason);
    abort();
}

bool send_to(const char *id, const char *const *paths, size_t count) {
    return tr_nearby_send(A, id, paths, count, g_out, g_err, sizeof(g_err));
}

void ask(const char *const *paths, size_t count) {
    introduce(A, B);
    assert(send_to(tr_nearby_id(B), paths, count));
    WAIT(waiting() > 0);
}

void ask_and_accept(const char *const *paths, size_t count) {
    ask(paths, count);
    assert(tr_nearby_answer(B, g_in, true));
}

void begin(int answer_timeout_ms) {
    A = start("a", 0);
    B = start("b", answer_timeout_ms);
}

void end(int saved) {
    tr_nearby_stop(A);
    tr_nearby_stop(B);
    A = B = NULL;
    assert(clean_downloads() == saved);
}
