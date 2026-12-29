/* Local measurements for the node self-check: disk, memory, metered (contract R18). */
#include "gd_node_check.h"
#include "tr_proc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define DISK_TEST_BYTES (8u * 1024u * 1024u)
#define DISK_CHUNK_BYTES (64u * 1024u)
#define DISK_MIN_MBPS 5.0
#define DISK_EXTRA_BYTES (1024ULL * 1024ULL * 1024ULL)
#define MEM_MIN_MIB 512ULL

static int64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void gd_node_measure_disk(const char *node_dir, int limit_mib, gd_check_item_t *out) {
    *out = (gd_check_item_t){.id = "disk", .ok = false};
    if (!node_dir || !node_dir[0]) {
        snprintf(out->value, sizeof(out->value), "no folder");
        return;
    }
    (void)mkdir(node_dir, 0700);
    struct statvfs stv;
    uint64_t need = ((uint64_t)(limit_mib > 0 ? limit_mib : 200) << 20) + DISK_EXTRA_BYTES;
    if (statvfs(node_dir, &stv) != 0) {
        snprintf(out->value, sizeof(out->value), "unreadable");
        return;
    }
    uint64_t avail = (uint64_t)stv.f_bavail * (uint64_t)stv.f_frsize;
    if (avail < need) {
        snprintf(out->value, sizeof(out->value), "%.1f GiB free", (double)avail / (double)(1024ULL << 20));
        return;
    }
    char path[1024];
    int n = snprintf(path, sizeof(path), "%s/check.tmp", node_dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        snprintf(out->value, sizeof(out->value), "path too long");
        return;
    }
    int fd = open(path, O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) {
        snprintf(out->value, sizeof(out->value), "cannot write");
        return;
    }
    uint8_t *buf = malloc(DISK_CHUNK_BYTES);
    bool io_ok = buf != NULL;
    if (buf) memset(buf, 0xA5, DISK_CHUNK_BYTES);
    int64_t t0 = mono_ns();
    for (size_t done = 0; io_ok && done < DISK_TEST_BYTES; ) {
        ssize_t w = write(fd, buf, DISK_CHUNK_BYTES);
        if (w < 0) {
            if (errno == EINTR) continue;
            io_ok = false;
        } else {
            done += (size_t)w;
        }
    }
    if (io_ok && fsync(fd) != 0) io_ok = false;
#ifdef POSIX_FADV_DONTNEED
    if (io_ok) (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    if (io_ok && lseek(fd, 0, SEEK_SET) != 0) io_ok = false;
    for (size_t done = 0; io_ok && done < DISK_TEST_BYTES; ) {
        ssize_t r = read(fd, buf, DISK_CHUNK_BYTES);
        if (r < 0) {
            if (errno == EINTR) continue;
            io_ok = false;
        } else if (r == 0) {
            io_ok = false;
        } else {
            done += (size_t)r;
        }
    }
    int64_t t1 = mono_ns();
    free(buf);
    close(fd);
    (void)unlink(path);
    if (!io_ok) {
        snprintf(out->value, sizeof(out->value), "io error");
        return;
    }
    double secs = (double)(t1 - t0) / 1e9;
    if (secs < 0.001) secs = 0.001;
    double mbps = ((double)DISK_TEST_BYTES / 1e6) / secs;
    out->ok = mbps >= DISK_MIN_MBPS;
    snprintf(out->value, sizeof(out->value), "%.0f MB/s", mbps);
}

void gd_node_measure_memory(gd_check_item_t *out) {
    *out = (gd_check_item_t){.id = "memory", .ok = false};
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) {
        snprintf(out->value, sizeof(out->value), "unknown");
        return;
    }
    char line[256];
    unsigned long long kb = 0;
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "MemAvailable:", 13) == 0) {
            if (sscanf(line + 13, "%llu", &kb) == 1) found = true;
            break;
        }
    }
    fclose(f);
    if (!found) {
        snprintf(out->value, sizeof(out->value), "unknown");
        return;
    }
    unsigned long long mib = kb / 1024ULL;
    out->ok = mib >= MEM_MIN_MIB;
    snprintf(out->value, sizeof(out->value), "%llu MiB free", mib);
}

void gd_node_measure_metered(gd_check_item_t *out) {
    *out = (gd_check_item_t){.id = "metered", .ok = true};
    static const char *const argv[] = {"nmcli", "-t", "-g", "GENERAL.METERED", "device", "show", NULL};
    char *buf = NULL;
    size_t len = 0;
    int code = 0;
    if (tr_proc_capture(argv, 3000, 65536, false, &buf, &len, &code) != 0 || code != 0) {
        free(buf);
        snprintf(out->value, sizeof(out->value), "unknown");
        return;
    }
    bool metered = false;
    for (char *p = buf; p && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        if (strncasecmp(p, "yes", 3) == 0) {
            metered = true;
            break;
        }
        p = nl ? nl + 1 : NULL;
    }
    free(buf);
    out->ok = !metered;
    snprintf(out->value, sizeof(out->value), "%s", metered ? "metered" : "unmetered");
}
