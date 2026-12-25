#pragma once

#include "gd_share_fs.h"
#include "nearby/tr_nearby_identity.h"
#include "tr_json.h"

#include <limits.h>

/* What this computer shares, kept in shares.json (icm/docs/nearby-services.md, C7). Not safe
 * from several threads: the service locks around it. */

typedef enum { GD_SHARE_READ, GD_SHARE_ADD, GD_SHARE_FULL } gd_share_level_t;

/* The level's word, and back. */
const char *gd_share_level_name(gd_share_level_t level);
bool gd_share_level_parse(const char *word, gd_share_level_t *out);
/* Whether `level` permits the request `t` ("list", "get", "put", "mkdir", "rename", "delete");
 * `replace` as of "put". False for anything else. */
bool gd_share_allowed(gd_share_level_t level, const char *t, bool replace);

/* An absolute path that must not be shared: see C7 and the settings, keys and system folders. */
bool gd_share_forbidden(const char *path);
/* `path` as it really is, when it is a folder that may be shared. */
bool gd_share_resolve(const char *path, char out[PATH_MAX]);
#define GD_SHARES_MAX 32
#define GD_SHARE_DEVICES_MAX 128 /* paired devices and friends */
#define GD_SHARE_ID_LEN 16
#define GD_SHARE_LABEL_MAX 48 /* code points of a share's name */
#define GD_SHARE_LABEL_CAP (4 * GD_SHARE_LABEL_MAX + 1)

typedef struct {
    char id[GD_SHARE_ID_LEN + 1];
    char name[GD_SHARE_LABEL_CAP];
    char path[PATH_MAX]; /* without links, as it was when added */
    gd_share_level_t level;
    size_t devices;
    char device[GD_SHARE_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
} gd_share_t;

typedef struct {
    char file[PATH_MAX];
    bool unread; /* there is a file that could not be read: it is not written over */
    size_t count;
    gd_share_t list[GD_SHARES_MAX];
} gd_share_store_t;

/* A damaged file is set aside with ".damaged" and shares nothing. */
void gd_share_store_load(gd_share_store_t *s, const char *file);
/* False when nothing was written. */
bool gd_share_store_save(const gd_share_store_t *s);

gd_share_t *gd_share_store_find(gd_share_store_t *s, const char *id);
bool gd_share_store_names(const gd_share_t *share, const char *device);
bool gd_share_label_ok(const tr_jv_t *v);
bool gd_share_device_ok(const tr_jv_t *v);
/* Adds "shares": those that name `device`, with id, name and level. */
void gd_share_store_offer(const gd_share_store_t *s, const char *device, tr_jb_t *jb);
