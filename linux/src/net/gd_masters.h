#pragma once

/* List of master servers (R16): compiled built-in list, cached file, and bounded HTTPS fetch. */

#include <stdbool.h>
#include <stddef.h>

#define GD_MASTERS_MAX 32
#define GD_MASTERS_FILE_MAX 8000

typedef struct {
    char id[33], signal_url[256], api_url[256], region[33];
    double lat, lon;
    bool placed;
    int tier;
} gd_master_t;

typedef struct {
    gd_master_t m[GD_MASTERS_MAX];
    size_t count;
} gd_masters_t;

size_t gd_masters_parse(const char *json, size_t len, int tier, gd_masters_t *out); /* appends what is valid and new */
void gd_masters_load(gd_masters_t *out);                                           /* compiled, then the cache file */
bool gd_masters_keep(const char *json, size_t len); /* writes the cache, only a file with version 1 */

typedef struct gd_get gd_get_t;
gd_get_t *gd_get_start(const char *url);
int gd_get_done(gd_get_t *g, char out[GD_MASTERS_FILE_MAX + 1], size_t *len); /* 0 running, 200, or -1 */
void gd_get_drop(gd_get_t *g);
