#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* File access inside a shared folder, for a device that is not trusted with anything else
 * (icm/docs/nearby-services.md, C7). `root` is the open shared folder and every `rel` comes from
 * the other device: relative, never through a link, never out of the folder. Failures are the
 * reason words of C7; NULL means done. */

#define GD_SHARE_PATH_MAX 1024
#define GD_SHARE_PARTS_MAX 32
#define GD_SHARE_NAME_BYTES 256 /* of one file name, with its end */
#define GD_SHARE_PAGE 500
#define GD_SHARE_DELETE_MAX 10000
#define GD_SHARE_SPARE (UINT64_C(64) << 20)
#define GD_SHARE_SIZE_MAX ((UINT64_C(1) << 53) - 1)

/* The code points of `s`, or -1 when it is not UTF-8 or holds a control character or NUL. */
int gd_share_text(const char *s, size_t len);
/* A path the other device may name. "" is the shared folder itself. */
bool gd_share_path_ok(const char *rel, size_t len);
/* The name of an upload that is under way, which the other side never sees. */
bool gd_share_hidden(const char *name);

/* Opens a shared folder, by a path without links. -1 when it cannot be, or must not be. */
int gd_share_open_root(const char *path);

typedef struct {
    char name[GD_SHARE_NAME_BYTES];
    bool dir;
    uint64_t size;
    int64_t mtime; /* Unix seconds */
} gd_share_entry_t;

/* The first GD_SHARE_PAGE names after `after` ("" from the start), by bytes. */
const char *gd_share_list(int root, const char *rel, const char *after, gd_share_entry_t out[GD_SHARE_PAGE],
                          size_t *count, bool *more);
const char *gd_share_get(int root, const char *rel, int *fd, uint64_t *size);

/* An upload: written beside its target and given its name only when whole. */
typedef struct {
    int dir, fd; /* both -1 when there is none */
    bool replace;
    uint64_t size, done, checked;
    char temp[40];
    char name[GD_SHARE_NAME_BYTES];
} gd_share_put_t;

const char *gd_share_put_begin(int root, const char *rel, uint64_t size, bool replace, gd_share_put_t *out);
const char *gd_share_put_write(gd_share_put_t *put, const void *data, size_t len);
/* `name`: what the file is called now. Without `replace` a taken name becomes "name (2).ext". */
const char *gd_share_put_finish(gd_share_put_t *put, char name[GD_SHARE_NAME_BYTES]);
/* Removes what was written; safe when there is none. */
void gd_share_put_abort(gd_share_put_t *put);

const char *gd_share_mkdir(int root, const char *rel, char name[GD_SHARE_NAME_BYTES]);
const char *gd_share_rename(int root, const char *rel, const char *to);
/* `stop`, unless NULL, is asked at every 64th entry of a folder; when it says so, the delete ends
 * with "permission" and leaves the rest. */
const char *gd_share_delete(int root, const char *rel, bool recursive, bool (*stop)(void *), void *user);
/* Removes uploads that were left behind more than a day ago. */
void gd_share_clean(int root, bool (*stopping)(void *), void *user);

#ifdef GD_SHARE_TEST_HOOKS
void gd_share_test_no_openat2(bool on); /* as on a kernel without it */
/* Called inside gd_share_list with the folder, and inside a delete, before it asks, with NULL. */
void gd_share_test_hook(void (*hook)(const char *rel));
#endif
