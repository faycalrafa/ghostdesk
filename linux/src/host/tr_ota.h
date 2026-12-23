#pragma once

#include "host/tr_update.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GD_OTA_DEFAULT_MANIFEST_URL \
    "https://github.com/faycalrafa/ghostdesk/releases/latest/download/latest.json"

typedef enum {
    GD_OTA_STATE_IDLE = 0,
    GD_OTA_STATE_CHECKING = 1,
    GD_OTA_STATE_AVAILABLE = 2,
    GD_OTA_STATE_DOWNLOADING = 3,
    GD_OTA_STATE_VERIFYING = 4,
    GD_OTA_STATE_INSTALLING = 5,
    GD_OTA_STATE_READY = 6,
    GD_OTA_STATE_ERROR = 7,
} gd_ota_state_t;

typedef struct {
    gd_ota_state_t state;
    bool available;
    bool auto_update;
    float progress;
    char current[64];
    char latest[64];
    char notes[512];
    char release_url[320];
    char pkg_url[320];
    char sha256[65];
    char error[192];
} gd_ota_status_t;

/* Return canonical OTA platform key ("linux-amd64" or "linux-arm64"). */
const char *gd_ota_platform_key(void);

/* Parse GhostDesk latest.json manifest for a specific platform key. */
bool gd_ota_parse_manifest(const char *json, size_t json_len,
                           const char *current_version,
                           const char *platform_key,
                           tr_update_info_t *out);

/* Compute lowercase hex SHA-256 of a file using OpenSSL EVP (0 on success). */
int gd_ota_sha256_file(const char *path, char hex_out[65]);

/* Check if OTA current dir contains a strictly newer binary than compiled_ver. */
bool gd_ota_should_reexec(const char *ota_dir,
                          const char *compiled_ver,
                          const char *self_exe,
                          char *target_exe_out,
                          size_t target_cap);

/* Return ~/.local/share/ghostdesk/ota directory path. */
bool gd_ota_base_dir(char *out, size_t cap);

/* Return ~/.local/share/ghostdesk/ota/current/web if valid and >= compiled_ver, else false. */
bool gd_ota_web_dir(const char *compiled_ver, char *out, size_t cap);

/* Transparently exec() staged OTA binary if newer than compiled TAILREMOTE_VERSION. */
void gd_ota_maybe_reexec(int argc, char **argv, const char *compiled_ver);

/* Return human-readable state string for JSON responses. */
const char *gd_ota_state_str(gd_ota_state_t st);

/* Fetch latest.json manifest from GitHub Releases (respecting GHOSTDESK_UPDATE_URL). */
bool gd_ota_check_remote(const char *current_version,
                         const atomic_bool *stop_flag,
                         tr_update_info_t *out,
                         char *err_out,
                         size_t err_cap);

/* Download, verify SHA-256, extract, and symlink-swap OTA bundle into ~/.local/share/ghostdesk/ota/. */
bool gd_ota_download_and_stage(const tr_update_info_t *info,
                               const atomic_bool *stop_flag,
                               char *err_out,
                               size_t err_cap);

/* Schedule restart of ghostdesk-host.service if running under systemd user manager. */
void gd_ota_request_restart(void);

#ifdef __cplusplus
}
#endif
