#include "tr_nearby_menu_files.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define NEW_FILE ".ghostdesk-new"

int tr_menu_open_dir(const char *path, bool create) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; create && *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        (void)mkdir(tmp, 0700);
        *p = '/';
    }
    if (create) (void)mkdir(tmp, 0700);
    return open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

/* Reads at most `cap` bytes of an ordinary file; -1 when it is none. */
static ssize_t read_file(int dir, const char *name, char *out, size_t cap, struct stat *st) {
    int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t len = -1;
    if (fstat(fd, st) == 0 && S_ISREG(st->st_mode)) {
        len = 0;
        while ((size_t)len < cap) {
            ssize_t got = read(fd, out + len, cap - (size_t)len);
            if (got <= 0) break;
            len += got;
        }
    }
    close(fd);
    return len;
}

/* Replaces the file in one step, unless it is already so. */
static bool write_file(int dir, const char *name, const char *text, size_t len) {
    struct stat st;
    char *old = malloc(len + 1);
    bool same = old && read_file(dir, name, old, len + 1, &st) == (ssize_t)len &&
                memcmp(old, text, len) == 0 && (st.st_mode & 07777) == 0755;
    free(old);
    if (same) return true;
    (void)unlinkat(dir, NEW_FILE, 0); /* left by a crash */
    int fd = openat(dir, NEW_FILE, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0700);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < len) {
        ssize_t put = write(fd, text + done, len - done);
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) break;
        done += (size_t)put;
    }
    /* Dolphin ignores files that are not executable. */
    bool ok = done == len && fchmod(fd, 0755) == 0;
    ok = close(fd) == 0 && ok && renameat(dir, NEW_FILE, dir, name) == 0;
    if (!ok) (void)unlinkat(dir, NEW_FILE, 0);
    return ok;
}

/* ---- whose they are ---- */

/* The port in our mark; 0 for a file of somebody else, or none. */
static uint16_t marked_port(int dir, const char *name) {
    char head[sizeof(TR_MENU_SHELL) + sizeof(TR_MENU_MARK) + 8];
    struct stat st;
    ssize_t len = read_file(dir, name, head, sizeof(head) - 1, &st);
    if (len < 0) return 0;
    head[len] = '\0';
    const char *p = strncmp(head, TR_MENU_SHELL, strlen(TR_MENU_SHELL)) == 0 ? head + strlen(TR_MENU_SHELL) : head;
    if (strncmp(p, TR_MENU_MARK, strlen(TR_MENU_MARK)) != 0) return 0;
    char *end;
    unsigned long port = strtoul(p + strlen(TR_MENU_MARK), &end, 10);
    return strncmp(end, ".\n", 2) == 0 && port <= UINT16_MAX ? (uint16_t)port : 0;
}

/* Does something answer at this port of this computer? */
static bool is_running(uint16_t port) {
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    struct timeval limit = {.tv_usec = 200000};
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    bool ok = fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0 &&
              connect(fd, (const struct sockaddr *)&sa, sizeof(sa)) == 0;
    if (fd >= 0) close(fd);
    return ok;
}

bool tr_menu_is_ours(int dir, const char *name, uint16_t own_port) {
    uint16_t port = marked_port(dir, name);
    return port != 0 && (port == own_port || !is_running(port));
}

bool tr_menu_is_anothers(int dir, const char *name, uint16_t own_port) {
    uint16_t port = marked_port(dir, name);
    return port != 0 && port != own_port && is_running(port);
}

DIR *tr_menu_list(int dir) {
    int fd = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    if (!d && fd >= 0) close(fd);
    return d;
}

void tr_menu_replace(int dir, const char *name, const char *text, size_t len, uint16_t own_port) {
    struct stat st;
    bool exists = fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) == 0;
    if (!exists || tr_menu_is_ours(dir, name, own_port)) (void)write_file(dir, name, text, len);
}
