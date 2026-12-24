#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "host/tr_ota.h"
#include "tr_json.h"
#include "tr_proc.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __linux__
#include <openssl/evp.h>
#endif

const char *gd_ota_platform_key(void) {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "linux-arm64";
#else
    return "linux-amd64";
#endif
}

const char *gd_ota_state_str(gd_ota_state_t st) {
    switch (st) {
        case GD_OTA_STATE_CHECKING: return "checking";
        case GD_OTA_STATE_AVAILABLE: return "available";
        case GD_OTA_STATE_DOWNLOADING: return "downloading";
        case GD_OTA_STATE_VERIFYING: return "verifying";
        case GD_OTA_STATE_INSTALLING: return "installing";
        case GD_OTA_STATE_READY: return "ready";
        case GD_OTA_STATE_ERROR: return "error";
        case GD_OTA_STATE_IDLE:
        default: return "idle";
    }
}

static bool is_hex64(const char *s) {
    if (!s || strlen(s) != 64) return false;
    for (size_t i = 0; i < 64; ++i) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

bool gd_ota_parse_manifest(const char *json, size_t json_len,
                           const char *current_version,
                           const char *platform_key,
                           tr_update_info_t *out) {
    if (!json || json_len == 0 || !current_version || !out) return false;
    memset(out, 0, sizeof(*out));
    snprintf(out->current, sizeof(out->current), "%s", current_version);

    tr_jv_t *root = tr_json_parse(json, json_len);
    if (!tr_jv_is_obj(root)) {
        tr_json_free(root);
        return false;
    }
    const char *ver = tr_jv_str(tr_jv_get(root, "version"), "");
    if (!ver[0]) {
        tr_json_free(root);
        return false;
    }
    snprintf(out->latest, sizeof(out->latest), "%s", ver[0] == 'v' ? ver + 1 : ver);
    const char *rurl = tr_jv_str(tr_jv_get(root, "releaseUrl"), "");
    if (rurl[0] && tr_update_is_safe_url(rurl)) {
        snprintf(out->release_url, sizeof(out->release_url), "%s", rurl);
    }
    const char *notes = tr_jv_str(tr_jv_get(root, "notes"), "");
    if (notes[0]) snprintf(out->notes, sizeof(out->notes), "%s", notes);

    const char *pkey = (platform_key && platform_key[0]) ? platform_key : gd_ota_platform_key();
    const tr_jv_t *plats = tr_jv_get(root, "platforms");
    const tr_jv_t *entry = tr_jv_get(plats, pkey);
    if (tr_jv_is_obj(entry)) {
        const char *purl = tr_jv_str(tr_jv_get(entry, "url"), "");
        const char *sha = tr_jv_str(tr_jv_get(entry, "sha256"), "");
        if (purl[0] && tr_update_is_safe_url(purl)) {
            snprintf(out->pkg_url, sizeof(out->pkg_url), "%s", purl);
        }
        if (is_hex64(sha)) {
            snprintf(out->sha256, sizeof(out->sha256), "%s", sha);
        }
    }
    tr_json_free(root);

    out->available = tr_update_semver_is_newer(out->latest, current_version) &&
                     out->pkg_url[0] != '\0' && is_hex64(out->sha256);
    return true;
}

int gd_ota_sha256_file(const char *path, char hex_out[65]) {
    if (!path || !hex_out) return -1;
    hex_out[0] = '\0';
#ifdef __linux__
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx) {
        fclose(fp);
        return -1;
    }
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
        EVP_MD_CTX_free(ctx);
        fclose(fp);
        return -1;
    }
    unsigned char buf[16384];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        if (EVP_DigestUpdate(ctx, buf, n) != 1) {
            EVP_MD_CTX_free(ctx);
            fclose(fp);
            return -1;
        }
    }
    bool io_err = ferror(fp) != 0;
    fclose(fp);
    unsigned char digest[32];
    unsigned int dlen = 0;
    if (io_err || EVP_DigestFinal_ex(ctx, digest, &dlen) != 1 || dlen != 32) {
        EVP_MD_CTX_free(ctx);
        return -1;
    }
    EVP_MD_CTX_free(ctx);
    static const char k_hex[] = "0123456789abcdef";
    for (unsigned int i = 0; i < 32; ++i) {
        hex_out[i * 2] = k_hex[(digest[i] >> 4) & 0x0f];
        hex_out[i * 2 + 1] = k_hex[digest[i] & 0x0f];
    }
    hex_out[64] = '\0';
    return 0;
#else
    (void)path;
    return -1;
#endif
}

bool gd_ota_base_dir(char *out, size_t cap) {
    if (!out || cap == 0) return false;
    const char *override = getenv("GHOSTDESK_OTA_DIR");
    if (override && override[0]) {
        int n = snprintf(out, cap, "%s", override);
        return n > 0 && (size_t)n < cap;
    }
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0]) {
        int n = snprintf(out, cap, "%s/ghostdesk/ota", xdg);
        return n > 0 && (size_t)n < cap;
    }
    const char *home = getenv("HOME");
    if (!home || !home[0]) return false;
    int n = snprintf(out, cap, "%s/.local/share/ghostdesk/ota", home);
    return n > 0 && (size_t)n < cap;
}

static bool read_small_trimmed(const char *path, char *out, size_t cap) {
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    size_t n = fread(out, 1, cap - 1, fp);
    fclose(fp);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' ' || out[n - 1] == '\t')) {
        out[--n] = '\0';
    }
    return n > 0;
}

bool gd_ota_should_reexec(const char *ota_dir,
                          const char *compiled_ver,
                          const char *self_exe,
                          char *target_exe_out,
                          size_t target_cap) {
    if (!ota_dir || !ota_dir[0] || !compiled_ver || !compiled_ver[0]) return false;
    char cur_link[PATH_MAX];
    int cn = snprintf(cur_link, sizeof(cur_link), "%s/current", ota_dir);
    if (cn <= 0 || (size_t)cn >= sizeof(cur_link)) return false;

    char real_cur[PATH_MAX];
    if (!realpath(cur_link, real_cur)) return false;

    char ver_path[PATH_MAX];
    char exe_path[PATH_MAX];
    if (snprintf(ver_path, sizeof(ver_path), "%s/VERSION", real_cur) >= (int)sizeof(ver_path)) return false;
    if (snprintf(exe_path, sizeof(exe_path), "%s/ghostdesk", real_cur) >= (int)sizeof(exe_path)) return false;

    char ota_ver[64] = {0};
    if (!read_small_trimmed(ver_path, ota_ver, sizeof(ota_ver))) return false;
    if (!tr_update_semver_is_newer(ota_ver, compiled_ver)) return false;
    if (access(exe_path, X_OK) != 0) return false;

    if (self_exe && self_exe[0]) {
        char real_self[PATH_MAX];
        if (realpath(self_exe, real_self) && strcmp(real_self, exe_path) == 0) {
            return false;
        }
    }
    if (target_exe_out && target_cap > 0) {
        int en = snprintf(target_exe_out, target_cap, "%s", exe_path);
        if (en <= 0 || (size_t)en >= target_cap) return false;
    }
    return true;
}

bool gd_ota_web_dir(const char *compiled_ver, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    char base[PATH_MAX];
    if (!gd_ota_base_dir(base, sizeof(base))) return false;
    if (compiled_ver && compiled_ver[0]) {
        char ver_path[PATH_MAX], ota_ver[64] = {0};
        if (snprintf(ver_path, sizeof(ver_path), "%s/current/VERSION", base) >= (int)sizeof(ver_path)) {
            return false;
        }
        if (!read_small_trimmed(ver_path, ota_ver, sizeof(ota_ver))) return false;
        if (tr_update_semver_is_newer(compiled_ver, ota_ver)) return false;
    }
    char web[PATH_MAX];
    char idx[PATH_MAX];
    if (snprintf(web, sizeof(web), "%s/current/web", base) >= (int)sizeof(web)) return false;
    if (snprintf(idx, sizeof(idx), "%s/index.html", web) >= (int)sizeof(idx)) return false;
    struct stat st;
    if (stat(idx, &st) == 0 && S_ISREG(st.st_mode)) {
        int n = snprintf(out, cap, "%s", web);
        return n > 0 && (size_t)n < cap;
    }
    return false;
}

void gd_ota_maybe_reexec(int argc, char **argv, const char *compiled_ver) {
    (void)argc;
    if (getenv("GHOSTDESK_NO_OTA_REEXEC")) {
        unsetenv("GHOSTDESK_NO_OTA_REEXEC");
        return;
    }
    char base[PATH_MAX];
    if (!gd_ota_base_dir(base, sizeof(base))) return;
    char self[PATH_MAX] = {0};
    ssize_t sl = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (sl > 0) self[sl] = '\0';
    char target[PATH_MAX];
    if (gd_ota_should_reexec(base, compiled_ver, self, target, sizeof(target))) {
        setenv("GHOSTDESK_NO_OTA_REEXEC", "1", 1);
        execv(target, argv);
    }
}

static bool mkdir_p(const char *path) {
    char tmp[PATH_MAX];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return false;
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

bool gd_ota_check_remote(const char *current_version,
                         const atomic_bool *stop_flag,
                         tr_update_info_t *out,
                         char *err_out,
                         size_t err_cap) {
    if (err_out && err_cap > 0) err_out[0] = '\0';
    if (!out || !current_version || !current_version[0]) return false;
    const char *url = getenv("GHOSTDESK_UPDATE_URL");
    if (!url || !url[0]) url = GD_OTA_DEFAULT_MANIFEST_URL;
    if (!tr_update_is_safe_url(url)) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Invalid update manifest URL.");
        return false;
    }
    char ua[96];
    snprintf(ua, sizeof(ua), "GhostDesk/%s", current_version);
    const char *argv[] = {
        "curl", "-fsSL", "--max-time", "10", "--connect-timeout", "5",
        "-H", "Accept: application/json", "-H", "Cache-Control: no-cache",
        "-A", ua, "--", url, NULL
    };
    char *body = NULL;
    size_t len = 0;
    int ec = -1;
    int rc = tr_proc_capture_cancellable(argv, 12000, 256 * 1024, false, stop_flag, &body, &len, &ec);
    if (rc != 0 || ec != 0 || !body || len == 0) {
        free(body);
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Could not reach GitHub Releases.");
        return false;
    }
    bool ok = gd_ota_parse_manifest(body, len, current_version, gd_ota_platform_key(), out);
    free(body);
    if (!ok && err_out && err_cap > 0) {
        snprintf(err_out, err_cap, "Invalid update manifest.");
    }
    return ok;
}

static void sync_user_icons(const char *stage_dir);

bool gd_ota_download_and_stage(const tr_update_info_t *info,
                               const atomic_bool *stop_flag,
                               char *err_out,
                               size_t err_cap) {
    if (err_out && err_cap > 0) err_out[0] = '\0';
    if (!info || !info->latest[0] || !info->pkg_url[0] || !is_hex64(info->sha256)) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Missing OTA package metadata.");
        return false;
    }
    if (!tr_update_is_safe_url(info->pkg_url)) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Unsafe OTA package URL.");
        return false;
    }

    char base[PATH_MAX], tmp_dir[PATH_MAX], stage_dir[PATH_MAX], tgz[PATH_MAX], cur_tmp[PATH_MAX], cur_link[PATH_MAX];
    if (!gd_ota_base_dir(base, sizeof(base))) return false;
    snprintf(tmp_dir, sizeof(tmp_dir), "%s/tmp", base);
    snprintf(stage_dir, sizeof(stage_dir), "%s/v%s", base, info->latest);
    snprintf(tgz, sizeof(tgz), "%s/ghostdesk-ota-%s.tar.gz", tmp_dir, info->latest);
    snprintf(cur_tmp, sizeof(cur_tmp), "%s/.current.tmp.%ld", base, (long)getpid());
    snprintf(cur_link, sizeof(cur_link), "%s/current", base);

    if (!mkdir_p(tmp_dir) || !mkdir_p(stage_dir)) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Could not create OTA directory.");
        return false;
    }

    const char *dl_argv[] = {
        "curl", "-fsSL", "--max-time", "120", "--connect-timeout", "10",
        "-o", tgz, "--", info->pkg_url, NULL
    };
    char *out = NULL;
    size_t len = 0;
    int ec = -1;
    if (tr_proc_capture_cancellable(dl_argv, 125000, 4096, true, stop_flag, &out, &len, &ec) != 0 || ec != 0) {
        free(out);
        (void)unlink(tgz);
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Failed to download OTA bundle.");
        return false;
    }
    free(out);

    char actual_sha[65];
    if (gd_ota_sha256_file(tgz, actual_sha) != 0 || strcasecmp(actual_sha, info->sha256) != 0) {
        (void)unlink(tgz);
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "OTA SHA-256 verification failed.");
        return false;
    }

    const char *tar_argv[] = {"tar", "-xzf", tgz, "-C", stage_dir, "--no-same-owner", NULL};
    out = NULL; len = 0; ec = -1;
    int trc = tr_proc_capture(tar_argv, 30000, 4096, true, &out, &len, &ec);
    free(out);
    (void)unlink(tgz);
    if (trc != 0 || ec != 0) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Failed to extract OTA bundle.");
        return false;
    }

    char exe_path[PATH_MAX];
    snprintf(exe_path, sizeof(exe_path), "%s/ghostdesk", stage_dir);
    (void)chmod(exe_path, 0755);
    if (access(exe_path, X_OK) != 0) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "OTA bundle missing executable ghostdesk binary.");
        return false;
    }

    char target_name[96];
    snprintf(target_name, sizeof(target_name), "v%s", info->latest);
    (void)unlink(cur_tmp);
    if (symlink(target_name, cur_tmp) != 0 || rename(cur_tmp, cur_link) != 0) {
        (void)unlink(cur_tmp);
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Failed to activate OTA symlink.");
        return false;
    }

    /* Best-effort sync of bundled user-space SVG + 512x512 PNG icons (zero sudo). */
    sync_user_icons(stage_dir);
    return true;
}

static void copy_file_best_effort(const char *src, const char *dst) {
    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) return;
    int out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd >= 0) {
        char ibuf[4096];
        ssize_t r;
        while ((r = read(in_fd, ibuf, sizeof(ibuf))) > 0) {
            ssize_t ign = write(out_fd, ibuf, (size_t)r);
            (void)ign;
        }
        close(out_fd);
    }
    close(in_fd);
}

static void sync_user_icons(const char *stage_dir) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) return;
    char svg_dir[PATH_MAX], png_dir[PATH_MAX], hicolor[PATH_MAX], src[PATH_MAX], dst[PATH_MAX];
    if (snprintf(svg_dir, sizeof(svg_dir), "%s/.local/share/icons/hicolor/scalable/apps", home) < (int)sizeof(svg_dir) &&
        mkdir_p(svg_dir)) {
        static const char *const k_svgs[] = { "ghostdesk-tray.svg", "ghostdesk.svg" };
        for (size_t i = 0; i < 2; ++i) {
            if (snprintf(src, sizeof(src), "%s/icons/%s", stage_dir, k_svgs[i]) < (int)sizeof(src) &&
                snprintf(dst, sizeof(dst), "%s/%s", svg_dir, k_svgs[i]) < (int)sizeof(dst)) {
                copy_file_best_effort(src, dst);
            }
        }
    }
    if (snprintf(png_dir, sizeof(png_dir), "%s/.local/share/icons/hicolor/512x512/apps", home) < (int)sizeof(png_dir) &&
        mkdir_p(png_dir)) {
        if (snprintf(src, sizeof(src), "%s/icons/ghostdesk-512.png", stage_dir) < (int)sizeof(src) &&
            snprintf(dst, sizeof(dst), "%s/ghostdesk.png", png_dir) < (int)sizeof(dst)) {
            copy_file_best_effort(src, dst);
        }
    }
    if (snprintf(hicolor, sizeof(hicolor), "%s/.local/share/icons/hicolor", home) < (int)sizeof(hicolor)) {
        (void)utimensat(AT_FDCWD, hicolor, NULL, 0);
        if (tr_proc_find_in_path("gtk-update-icon-cache")) {
            const char *cargv[] = {"gtk-update-icon-cache", "-q", "-t", "-f", hicolor, NULL};
            char *cout = NULL; size_t clen = 0; int cec = -1;
            (void)tr_proc_capture(cargv, 4000, 1024, true, &cout, &clen, &cec);
            free(cout);
        }
    }
    if (tr_proc_find_in_path("kbuildsycoca6")) {
        const char *kargv[] = {"kbuildsycoca6", NULL};
        (void)tr_proc_spawn_detached_check(kargv, NULL, 100);
    } else if (tr_proc_find_in_path("kbuildsycoca5")) {
        const char *kargv[] = {"kbuildsycoca5", NULL};
        (void)tr_proc_spawn_detached_check(kargv, NULL, 100);
    }
}

void gd_ota_request_restart(void) {
    bool use_systemd = false;
    const char *inv = getenv("INVOCATION_ID");
    if (tr_proc_find_in_path("systemctl")) {
        if (inv && inv[0]) {
            use_systemd = true;
        } else {
            const char *chk[] = {"systemctl", "--user", "is-active", "--quiet", "ghostdesk-host.service", NULL};
            char *cout = NULL; size_t clen = 0; int cec = -1;
            if (tr_proc_capture(chk, 2000, 256, true, &cout, &clen, &cec) == 0 && cec == 0) {
                use_systemd = true;
            }
            free(cout);
        }
    }
    if (use_systemd) {
        const char *argv[] = {"systemctl", "--user", "restart", "--no-block", "ghostdesk-host.service", NULL};
        (void)tr_proc_spawn_detached_check(argv, NULL, 150);
        return;
    }
    const char *argv[] = {
        "sh", "-c",
        "sleep 0.4; ghostdesk stop >/dev/null 2>&1; "
        "i=0; while [ \"$i\" -lt 20 ] && pgrep -u \"$(id -u)\" -f 'ghostdesk (up|start)' >/dev/null 2>&1; do sleep 0.1; i=$((i+1)); done; "
        "BIN=\"$HOME/.local/share/ghostdesk/ota/current/ghostdesk\"; "
        "if [ -x \"$BIN\" ]; then exec \"$BIN\" up; else exec ghostdesk up; fi",
        NULL
    };
    (void)tr_proc_spawn_detached_check(argv, NULL, 150);
}
