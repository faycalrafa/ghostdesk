#include "services/gd_cast_cache.h"

#include "services/gd_cast_source.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { SLOT_EMPTY, SLOT_LOADING, SLOT_READY };

typedef struct {
    uint64_t id;    /* of the source, 0 for none */
    uint64_t index; /* of the block in it */
    uint64_t used;
    uint32_t len;
    int state;
    int pins;
} slot_t;

struct gd_cast_cache {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int fd;
    unsigned count;
    uint64_t clock;
    uint64_t spool;
    slot_t slot[];
};

int gd_cast_tmpfile(void) {
    /* /var/tmp is on a disk; /tmp is often memory. */
    static const char *const dirs[] = {"/var/tmp", "/tmp"};
    for (size_t i = 0; i < 2; ++i) {
        char path[64];
        strcpy(path, dirs[i]);
        strcat(path, "/ghostdesk-cast-XXXXXX");
        int fd = mkostemp(path, O_CLOEXEC);
        if (fd < 0) continue;
        unlink(path);
        return fd;
    }
    return -1;
}

gd_cast_cache_t *gd_cast_cache_new(unsigned blocks) {
    if (blocks == 0 || blocks > GD_CAST_BLOCKS_MAX) return NULL;
    gd_cast_cache_t *c = calloc(1, sizeof(*c) + blocks * sizeof(c->slot[0]));
    if (!c) return NULL;
    c->fd = gd_cast_tmpfile();
    if (c->fd < 0) {
        free(c);
        return NULL;
    }
    c->count = blocks;
    pthread_mutex_init(&c->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&c->cv, &attr);
    pthread_condattr_destroy(&attr);
    return c;
}

void gd_cast_cache_free(gd_cast_cache_t *c) {
    if (!c) return;
    close(c->fd);
    pthread_cond_destroy(&c->cv);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

static void wait_a_little(gd_cast_cache_t *c) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_nsec += 100000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_nsec -= 1000000000L;
        ts.tv_sec++;
    }
    pthread_cond_timedwait(&c->cv, &c->mu, &ts);
}

static slot_t *find(gd_cast_cache_t *c, uint64_t id, uint64_t index) {
    for (unsigned i = 0; i < c->count; ++i) {
        slot_t *s = &c->slot[i];
        if (s->state != SLOT_EMPTY && s->id == id && s->index == index) return s;
    }
    return NULL;
}

/* An empty block, else the least recently used one nobody holds. */
static slot_t *victim(gd_cast_cache_t *c) {
    slot_t *old = NULL;
    for (unsigned i = 0; i < c->count; ++i) {
        slot_t *s = &c->slot[i];
        if (s->pins > 0 || s->state == SLOT_LOADING) continue;
        if (s->state == SLOT_EMPTY) return s;
        if (!old || s->used < old->used) old = s;
    }
    return old;
}

static off_t slot_at(const gd_cast_cache_t *c, const slot_t *s) {
    return (off_t)(s - c->slot) * (off_t)GD_CAST_BLOCK;
}

static bool write_at(int fd, const void *data, size_t len, off_t at) {
    const char *p = data;
    while (len > 0) {
        ssize_t n = pwrite(fd, p, len, at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        at += n;
        len -= (size_t)n;
    }
    return true;
}

void gd_cast_cache_put(gd_cast_cache_t *c, uint64_t id, uint64_t index, const void *data, size_t len) {
    if (len == 0 || len > GD_CAST_BLOCK) return;
    pthread_mutex_lock(&c->mu);
    slot_t *s = find(c, id, index) ? NULL : victim(c);
    if (s) {
        *s = (slot_t){.id = id, .index = index, .state = SLOT_LOADING};
        pthread_mutex_unlock(&c->mu);
        bool ok = write_at(c->fd, data, len, slot_at(c, s));
        pthread_mutex_lock(&c->mu);
        s->len = (uint32_t)len;
        s->used = ++c->clock;
        s->state = ok && s->id == id ? SLOT_READY : SLOT_EMPTY;
        pthread_cond_broadcast(&c->cv);
    }
    pthread_mutex_unlock(&c->mu);
}

void gd_cast_cache_drop(gd_cast_cache_t *c, uint64_t id) {
    pthread_mutex_lock(&c->mu);
    for (unsigned i = 0; i < c->count; ++i) {
        slot_t *s = &c->slot[i];
        if (s->id != id) continue;
        s->id = 0;
        if (s->state == SLOT_READY) s->state = SLOT_EMPTY;
    }
    pthread_mutex_unlock(&c->mu);
}

bool gd_cast_cache_reserve(gd_cast_cache_t *c, size_t bytes) {
    pthread_mutex_lock(&c->mu);
    bool ok = c->spool + bytes <= (uint64_t)c->count * GD_CAST_BLOCK;
    if (ok) c->spool += bytes;
    pthread_mutex_unlock(&c->mu);
    return ok;
}

void gd_cast_cache_release(gd_cast_cache_t *c, uint64_t bytes) {
    pthread_mutex_lock(&c->mu);
    c->spool -= bytes < c->spool ? bytes : c->spool;
    pthread_mutex_unlock(&c->mu);
}

static ssize_t copy_out(int fd, void *buf, size_t len, off_t at) {
    ssize_t n;
    do {
        n = pread(fd, buf, len, at);
    } while (n < 0 && errno == EINTR);
    return n > 0 ? n : -1;
}

ssize_t gd_cast_cache_read(gd_cast_cache_t *c, gd_cast_source_t *source, uint64_t offset, void *buf,
                           size_t len, const atomic_bool *stop) {
    ssize_t direct;
    if (len == 0) return 0;
    if (gd_cast_source_direct(source, offset, buf, len, stop, &direct)) return direct;

    uint64_t id = gd_cast_source_id(source), index = offset / GD_CAST_BLOCK;
    int64_t size = gd_cast_source_size(source);
    if (size < 0) return -1;
    if (offset >= (uint64_t)size) return 0;
    size_t within = (size_t)(offset % GD_CAST_BLOCK);
    uint64_t start = index * GD_CAST_BLOCK;
    size_t block = (uint64_t)size - start < GD_CAST_BLOCK ? (size_t)((uint64_t)size - start) : GD_CAST_BLOCK;
    if (len > block - within) len = block - within;

    pthread_mutex_lock(&c->mu);
    for (;;) {
        if ((stop && atomic_load(stop)) || gd_cast_source_reason(source)) break;
        slot_t *s = find(c, id, index);
        if (s && s->state == SLOT_READY) {
            s->pins++;
            s->used = ++c->clock;
            off_t at = slot_at(c, s) + (off_t)within;
            bool whole = s->len == block;
            pthread_mutex_unlock(&c->mu);
            ssize_t n = whole ? copy_out(c->fd, buf, len, at) : -1;
            pthread_mutex_lock(&c->mu);
            s->pins--;
            pthread_cond_broadcast(&c->cv);
            pthread_mutex_unlock(&c->mu);
            return n;
        }
        /* Another reader downloads it, or every block is busy. */
        if (s || !(s = victim(c))) {
            wait_a_little(c);
            continue;
        }
        *s = (slot_t){.id = id, .index = index, .state = SLOT_LOADING};
        pthread_mutex_unlock(&c->mu);
        unsigned char *data = malloc(block);
        bool ok = data && gd_cast_source_fetch(source, start, block, data, stop) &&
                  write_at(c->fd, data, block, slot_at(c, s));
        free(data);
        pthread_mutex_lock(&c->mu);
        s->len = (uint32_t)block;
        s->used = ++c->clock;
        s->state = ok && s->id == id ? SLOT_READY : SLOT_EMPTY;
        pthread_cond_broadcast(&c->cv);
        if (!ok) break;
    }
    pthread_mutex_unlock(&c->mu);
    return -1;
}
