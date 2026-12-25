#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* What is cast, read once: 1 MiB blocks of remote sources in an unlinked temporary file, the
 * least recently used out first. Safe from any thread. */

#define GD_CAST_BLOCK (1u << 20)
#define GD_CAST_BLOCKS_MAX 512u

typedef struct gd_cast_cache gd_cast_cache_t;
struct gd_cast_source;

/* `blocks`: 1 to GD_CAST_BLOCKS_MAX. It must outlive its sources. */
gd_cast_cache_t *gd_cast_cache_new(unsigned blocks);
void gd_cast_cache_free(gd_cast_cache_t *c);

/* Reads at most `len` bytes at `offset` of any source, waiting for them. Returns the count
 * (which stops at a block's end), 0 past the end, -1 when they cannot be had or `stop`. */
ssize_t gd_cast_cache_read(gd_cast_cache_t *c, struct gd_cast_source *source, uint64_t offset, void *buf,
                           size_t len, const atomic_bool *stop);

/* For the sources: keeps block `index` of source `id`; forgets a source. */
void gd_cast_cache_put(gd_cast_cache_t *c, uint64_t id, uint64_t index, const void *data, size_t len);
void gd_cast_cache_drop(gd_cast_cache_t *c, uint64_t id);
/* Downloads of servers without ranges share one budget of as many bytes as the blocks. */
bool gd_cast_cache_reserve(gd_cast_cache_t *c, size_t bytes);
void gd_cast_cache_release(gd_cast_cache_t *c, uint64_t bytes);
/* An unlinked temporary file, -1 on failure. */
int gd_cast_tmpfile(void);
