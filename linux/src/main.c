/* cap-exception: core module exceeding 500 lines */
#include "tr_capture.h"
#include "tr_encoder.h"
#include "cli_commands.h"
#include "cli_link.h"
#include "host/tr_host.h"
#include "host/tr_ota.h"
#include "session/tr_session_env.h"
#include "tr_json.h"
#include "tr_omarchy.h"
#ifndef GHOSTDESK_HEADLESS_ONLY
#include "cli_desktop.h"
#include "panel/tr_panel.h"
#include "tray/tr_tray_sni.h"
#endif
#include "tr_proc.h"
#include "tr_settings.h"
#include "tr_tailscale.h"
#include "util/gd_service.h"
#include "util/tr_diag.h"
#include "util/tr_hypr.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef GHOSTDESK_VERSION
#define GHOSTDESK_VERSION "2.0.0"
#endif

static volatile sig_atomic_t g_stop = 0;
static char **g_argv;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

/* In the foreground this keeps the process id, so systemd notices nothing. Returns only on failure. */
static void restart_in_place(void) {
    char self[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n > 0) {
        self[n] = '\0';
        execv(self, g_argv);
    }
    execvp(g_argv[0], g_argv);
    perror("Could not start GhostDesk again");
}

static bool dir_has_index(const char *dir) {
    if (!dir || !dir[0]) return false;
    char p[PATH_MAX];
    int n = snprintf(p, sizeof(p), "%s/index.html", dir);
    if (n <= 0 || (size_t)n >= sizeof(p)) return false;
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void resolve_default_web_dir(char *out, size_t cap) {
    char ota_web[PATH_MAX];
    if (gd_ota_web_dir(GHOSTDESK_VERSION, ota_web, sizeof(ota_web))) {
        snprintf(out, cap, "%s", ota_web);
        return;
    }
    const char *candidates[] = {
        "web",
        "../web",
        "/usr/share/ghostdesk/web",
        "/usr/local/share/ghostdesk/web",
        "/usr/share/ghostdesk/web",
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (dir_has_index(candidates[i])) {
            snprintf(out, cap, "%s", candidates[i]);
            return;
        }
    }
    snprintf(out, cap, "web");
}

static void print_help(void) {
    printf(
        "GhostDesk %s — A Faycal Rafa project\n"
        "https://github.com/faycalrafa/ghostdesk\n\n"
        "Usage:\n"
        "  ghostdesk                  Open Hub UI (or 'up' when headless)\n"
        "  ghostdesk up [options]     Start host server in background and show the link\n"
        "  ghostdesk start [options]  Alias for 'up'\n"
        "  ghostdesk stop             Stop running GhostDesk daemon/service\n"
        "  ghostdesk status           Show status, URL, token, diagnostics, and link\n"
        "  ghostdesk code [--raw]     Print current session code and URLs (SSH-friendly)\n"
        "  ghostdesk link [--port N]  Print the browser link and session code\n"
        "  ghostdesk authorize        One-time Wayland portal permission setup\n"
        "  ghostdesk update [--check] Check & install GitHub OTA update\n"
        "  ghostdesk screen <cmd>     Physical monitor DPMS: on | off | status\n"
        "  ghostdesk session <cmd>    Mode: open | virtual | new | stop-isolated | status\n"
        "  ghostdesk account [cmd]    Username and passkey of your devices: set <username> | remove\n"
        "  ghostdesk connect <name or code>\n"
        "                             Control a nearby computer\n"
        "  ghostdesk nearby [cmd]     Nearby devices: pair | unpair | who | accept | refuse | on | off\n"
        "  ghostdesk send --to <name or code> <file>...\n"
        "                             Send files to a nearby device\n"
        "  ghostdesk cast <name or code> <file or address> | stop\n"
        "                             Play it on a nearby device\n"
#ifndef GHOSTDESK_HEADLESS_ONLY
        "  ghostdesk panel [--classic] Open the desktop app when it is installed, else the Hub UI\n"
        "                             (--classic: always the Hub UI)\n"
#endif
        "  ghostdesk --version, -v    Print version\n"
        "  ghostdesk --help, -h       Show this help\n\n"
        "Options for 'up':\n"
        "  --foreground, -f           Run in foreground (for systemd or debugging)\n"
        "  --port <N>                 Local HTTP listen port (default: 7442)\n"
        "  --https-port <N>           Tailscale Serve HTTPS port (default: 7443)\n"
        "  --web-dir <DIR>            Path to web/ static assets\n"
        "  --headless                 Create a headless virtual output if no display exists\n"
        "  --direct                   Direct Network mode (0.0.0.0 + session token auth)\n"
        "  --token <TOKEN>            Custom token for --direct mode\n"
        "  --no-serve                 Do not run 'tailscale serve --bg'\n"
        "  --allow-local              Allow WebRTC offers from 127.0.0.1 (testing)\n",
        GHOSTDESK_VERSION);
}

typedef enum {
    STATUS_Q_OK = 0,
    STATUS_Q_NOT_RUNNING = 1,
    STATUS_Q_TIMEOUT = 2,
    STATUS_Q_BAD_RESPONSE = 3,
} status_query_err_t;

static tr_jv_t *query_local_status(uint16_t port, status_query_err_t *err_out) {
    if (err_out) *err_out = STATUS_Q_BAD_RESPONSE;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return NULL;

    struct timeval tv_conn = { .tv_sec = 0, .tv_usec = 500000 };
    struct timeval tv_recv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv_conn, sizeof(tv_conn));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv_recv, sizeof(tv_recv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == ECONNREFUSED || e == ENOENT) ? STATUS_Q_NOT_RUNNING : STATUS_Q_TIMEOUT;
        }
        return NULL;
    }

    char local_key[TR_LOCAL_KEY_HEX_LEN + 1] = {0};
    bool has_key = tr_settings_read_local_key(local_key, sizeof(local_key));
    char req[256];
    int rlen = 0;
    if (has_key) {
        rlen = snprintf(req, sizeof(req),
                        "GET /api/status HTTP/1.0\r\nHost: 127.0.0.1:%u\r\n"
                        "%s: %s\r\nConnection: close\r\n\r\n",
                        (unsigned)port, TR_LOCAL_KEY_HEADER, local_key);
    } else {
        rlen = snprintf(req, sizeof(req),
                        "GET /api/status HTTP/1.0\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n\r\n",
                        (unsigned)port);
    }
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) || send(fd, req, (size_t)rlen, 0) != rlen) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == EAGAIN || e == EWOULDBLOCK || e == ETIMEDOUT) ? STATUS_Q_TIMEOUT : STATUS_Q_BAD_RESPONSE;
        }
        return NULL;
    }

    const size_t cap = 65536;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        close(fd);
        return NULL;
    }

    size_t total = 0;
    bool timed_out = false;
    while (total + 1 < cap) {
        ssize_t n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT) timed_out = true;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';

    if (timed_out) {
        free(buf);
        if (err_out) *err_out = STATUS_Q_TIMEOUT;
        return NULL;
    }

    if (strncmp(buf, "HTTP/1.", 7) != 0) {
        free(buf);
        return NULL;
    }
    const char *sp = strchr(buf, ' ');
    if (!sp || atoi(sp + 1) != 200) {
        free(buf);
        return NULL;
    }

    const char *body = strstr(buf, "\r\n\r\n");
    if (!body) {
        free(buf);
        return NULL;
    }
    body += 4;

    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(buf);
    if (root && tr_jv_is_obj(root)) {
        if (err_out) *err_out = STATUS_Q_OK;
        return root;
    }
    tr_json_free(root);
    return NULL;
}

static bool has_executable_in_path(const char *name) {
    const char *path = getenv("PATH");
    if (!path || !path[0]) return false;
    const char *p = path;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t dir_len = colon ? (size_t)(colon - p) : strlen(p);
        if (dir_len > 0 && dir_len + 1 + strlen(name) + 1 < PATH_MAX) {
            char full[PATH_MAX];
            memcpy(full, p, dir_len);
            full[dir_len] = '/';
            strcpy(full + dir_len + 1, name);
            if (access(full, X_OK) == 0) return true;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return false;
}

static const char *probe_pipewire_state(void) {
#ifndef GHOSTDESK_HAS_PIPEWIRE
    return "disabled";
#else
    const char *remote = getenv("PIPEWIRE_REMOTE");
    if (!remote || !remote[0]) remote = "pipewire-0";
    const char *dirs[2] = { getenv("PIPEWIRE_RUNTIME_DIR"), getenv("XDG_RUNTIME_DIR") };
    for (int i = 0; i < 2; ++i) {
        if (!dirs[i] || !dirs[i][0]) continue;
        char sock[PATH_MAX];
        int n = snprintf(sock, sizeof(sock), "%s/%s", dirs[i], remote);
        if (n > 0 && (size_t)n < sizeof(sock) && access(sock, F_OK) == 0) {
            return "ok";
        }
    }
    return "no-socket";
#endif
}

static bool probe_gbm_available(void) {
    bool has_rw_node = false;
    for (int idx = 128; idx <= 135; ++idx) {
        char dev[32];
        snprintf(dev, sizeof(dev), "/dev/dri/renderD%d", idx);
        if (access(dev, R_OK | W_OK) == 0) {
            has_rw_node = true;
            break;
        }
    }
    if (!has_rw_node) return false;
    void *gbm = dlopen("libgbm.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!gbm) return false;
    dlclose(gbm);
    return true;
}

static void print_local_diagnostics(void) {
    char sys_line[256];
    tr_diag_format_system_line(sys_line, sizeof(sys_line));
    printf("System:     %s\n", sys_line);

    const char *sess_type = getenv("XDG_SESSION_TYPE");
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    const char *wl_dpy = getenv("WAYLAND_DISPLAY");
    const char *hypr_sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    printf("Env:        %s/%s, WAYLAND_DISPLAY=%s, hyprland=%s\n",
           (sess_type && sess_type[0]) ? sess_type : "unset",
           (desktop && desktop[0]) ? desktop : "unset",
           (wl_dpy && wl_dpy[0]) ? wl_dpy : "unset",
           (hypr_sig && hypr_sig[0]) ? "yes" : "no");

    char render_nodes[192];
    tr_diag_format_render_nodes(render_nodes, sizeof(render_nodes));

    tr_encoder_probe_t enc;
    tr_encoder_probe(&enc);
    const char *codecs = "none";
    if (enc.hevc && enc.h264) codecs = "H265,H264";
    else if (enc.hevc) codecs = "H265";
    else if (enc.h264) codecs = "H264";

    const char *gbm_state = probe_gbm_available() ? "yes" : "no";
    if (enc.vendor[0]) {
        printf("GPU/Enc:    %s, encoder=%s (%s), codecs=%s, gbm=%s\n",
               render_nodes, enc.backend, enc.vendor, codecs, gbm_state);
    } else {
        printf("GPU/Enc:    %s, encoder=%s, codecs=%s, gbm=%s\n",
               render_nodes, enc.backend, codecs, gbm_state);
    }

    const char *pw_state = probe_pipewire_state();
    bool has_wl_clip = has_executable_in_path("wl-copy") && has_executable_in_path("wl-paste");
    const char *portal_state = tr_diag_probe_portal();
    printf("Subsystems: pipewire=%s, portal=%s, wl-clipboard=%s\n",
           pw_state, portal_state, has_wl_clip ? "ok" : "missing");
    printf("Logs:       journalctl --user -u " GD_SERVICE_UNIT " -n 50 --no-pager\n");
}

static void append_meta(char *buf, size_t cap, size_t *len, const char *part) {
    if (!part || !part[0] || *len + 1 >= cap) return;
    int n = snprintf(buf + *len, cap - *len, "%s%s", *len > 0 ? ", " : "", part);
    if (n > 0) {
        size_t added = (size_t)n;
        *len = (*len + added < cap) ? (*len + added) : (cap - 1);
    }
}

static const char *detect_platform_tag(const tr_jv_t *status_root) {
    if (status_root != NULL) {
        if (tr_jv_is_obj(tr_jv_get(status_root, "omarchy"))) {
            return "linux/omarchy";
        }
    } else {
        tr_omarchy_theme_t omarchy;
        if (tr_omarchy_read_theme(&omarchy) && omarchy.detected) {
            return "linux/omarchy";
        }
    }
    if (tr_hypr_detect()) {
        return "linux/hyprland";
    }
    return "linux/wayland";
}

static int cmd_status(int argc, char **argv) {
    uint16_t port = 7442;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v > 0 && v <= 65535) port = (uint16_t)v;
        }
    }

    status_query_err_t qerr = STATUS_Q_OK;
    tr_jv_t *root = query_local_status(port, &qerr);

    printf("GhostDesk %s (%s)\n", GHOSTDESK_VERSION, detect_platform_tag(root));

    if (!root) {
        if (qerr == STATUS_Q_NOT_RUNNING) {
            printf("Status:     Not running (start with: ghostdesk up)\n");
        } else if (qerr == STATUS_Q_TIMEOUT) {
            printf("Status:     Unresponsive (timed out querying 127.0.0.1:%u/api/status)\n", (unsigned)port);
        } else {
            printf("Status:     Error (invalid response from 127.0.0.1:%u/api/status)\n", (unsigned)port);
        }
        tr_direct_settings_t ds;
        tr_settings_load_direct(&ds);
        if (ds.token[0]) {
            printf("Token:      %s\n", ds.token);
        }
        print_local_diagnostics();
        return 1;
    }

    printf("Status:     Running\n");

    const char *url = tr_jv_str(tr_jv_get(root, "url"), "");
    printf("URL:        %s\n", url[0] ? url : "(unavailable)");

    const tr_jv_t *direct = tr_jv_get(root, "direct");
    bool direct_enabled = tr_jv_bool(tr_jv_get(direct, "enabled"), false);
    int64_t direct_port = tr_jv_i64(tr_jv_get(direct, "port"), 7444);
    const char *direct_token = tr_jv_str(tr_jv_get(direct, "token"), "");
    if (direct_enabled) {
        printf("Direct:     enabled (port %lld)\n", (long long)direct_port);
    } else {
        printf("Direct:     disabled\n");
    }
    if (direct_token[0]) {
        printf("Token:      %s\n", direct_token);
    }

    const tr_jv_t *displays = tr_jv_get(root, "displays");
    size_t disp_count = tr_jv_is_arr(displays) ? tr_jv_len(displays) : 0;
    if (disp_count > 0) {
        printf("Displays:   %zu\n", disp_count);
        for (size_t i = 0; i < disp_count; ++i) {
            const tr_jv_t *d = tr_jv_at(displays, i);
            const char *name = tr_jv_str(tr_jv_get(d, "name"), "");
            if (!name[0]) name = tr_jv_str(tr_jv_get(d, "id"), "Display");
            int64_t w = tr_jv_i64(tr_jv_get(d, "width"), 0);
            int64_t h = tr_jv_i64(tr_jv_get(d, "height"), 0);
            int64_t pw = tr_jv_i64(tr_jv_get(d, "pixelWidth"), 0);
            int64_t ph = tr_jv_i64(tr_jv_get(d, "pixelHeight"), 0);
            int64_t hz = tr_jv_i64(tr_jv_get(d, "refreshRate"), 0);

            char meta[256];
            meta[0] = '\0';
            size_t mlen = 0;
            char tmp[64];
            if (w > 0 && h > 0) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld", (long long)w, (long long)h);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (pw > 0 && ph > 0 && (pw != w || ph != h)) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld px", (long long)pw, (long long)ph);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (hz > 0) {
                snprintf(tmp, sizeof(tmp), "%lldHz", (long long)hz);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (tr_jv_bool(tr_jv_get(d, "primary"), false)) append_meta(meta, sizeof(meta), &mlen, "primary");
            if (tr_jv_bool(tr_jv_get(d, "isVirtual"), false)) append_meta(meta, sizeof(meta), &mlen, "virtual");
            if (mlen > 0) {
                printf("  - %s (%s)\n", name, meta);
            } else {
                printf("  - %s\n", name);
            }
        }
    } else {
        printf("Displays:   none\n");
    }

    const tr_jv_t *sessions = tr_jv_get(root, "sessions");
    size_t sess_count = tr_jv_is_arr(sessions) ? tr_jv_len(sessions) : 0;
    int64_t conns = tr_jv_i64(tr_jv_get(root, "connections"), 0);
    bool any_relayed = false;
    char relay_regions[128];
    relay_regions[0] = '\0';
    size_t rlen = 0;

    if (sess_count > 0) {
        printf("Sessions:\n");
        for (size_t i = 0; i < sess_count; ++i) {
            const tr_jv_t *s = tr_jv_at(sessions, i);
            int64_t w = tr_jv_i64(tr_jv_get(s, "width"), 0);
            int64_t h = tr_jv_i64(tr_jv_get(s, "height"), 0);
            int64_t fps = tr_jv_i64(tr_jv_get(s, "fps"), 0);
            const char *enc = tr_jv_str(tr_jv_get(s, "encoder"), "");
            const char *cap = tr_jv_str(tr_jv_get(s, "capture"), "");
            const char *npath = tr_jv_str(tr_jv_get(s, "networkPath"), "");
            bool is_direct = tr_jv_bool(tr_jv_get(s, "direct"), false);
            const char *cstate = tr_jv_str(tr_jv_get(s, "connectionState"), "");
            const char *istate = tr_jv_str(tr_jv_get(s, "iceState"), "");
            const tr_jv_t *frames_v = tr_jv_get(s, "framesEncoded");

            if (strncmp(npath, "relay:", 6) == 0) {
                any_relayed = true;
                const char *reg = npath + 6;
                if (reg[0] && !strstr(relay_regions, reg)) {
                    append_meta(relay_regions, sizeof(relay_regions), &rlen, reg);
                }
            }

            char meta[384];
            meta[0] = '\0';
            size_t mlen = 0;
            char tmp[64];
            if (w > 0 && h > 0) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld", (long long)w, (long long)h);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (fps > 0) {
                snprintf(tmp, sizeof(tmp), "%lldfps", (long long)fps);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (enc[0]) append_meta(meta, sizeof(meta), &mlen, enc);
            if (cap[0]) append_meta(meta, sizeof(meta), &mlen, cap);
            if (npath[0]) append_meta(meta, sizeof(meta), &mlen, npath);
            else if (is_direct) append_meta(meta, sizeof(meta), &mlen, "direct");
            if (cstate[0]) append_meta(meta, sizeof(meta), &mlen, cstate);
            if (istate[0] && strcmp(istate, "connected") != 0) {
                snprintf(tmp, sizeof(tmp), "ice=%s", istate);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (tr_jv_is_num(frames_v)) {
                snprintf(tmp, sizeof(tmp), "frames=%lld", (long long)tr_jv_i64(frames_v, 0));
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (mlen > 0) {
                printf("  - %s\n", meta);
            } else {
                const char *sid = tr_jv_str(tr_jv_get(s, "id"), "active");
                printf("  - %s\n", sid[0] ? sid : "active");
            }
        }
    } else if (conns > 0) {
        printf("Sessions:   %lld\n", (long long)conns);
    } else {
        printf("Sessions:   none\n");
    }

    const char *last_err = tr_jv_str(tr_jv_get(root, "lastSessionError"), "");
    if (last_err[0]) {
        printf("LastError:  %s\n", last_err);
    }
    const char *net_err = tr_jv_str(tr_jv_get(root, "networkError"), "");
    if (net_err[0]) {
        printf("NetworkError: %s\n", net_err);
    }

    print_local_diagnostics();

    if (any_relayed) {
        printf("\nHints:\n");
        if (relay_regions[0]) {
            printf("  - Active session is relayed via DERP (%s). Run `tailscale netcheck` and check proxy bypass (Tailscale app, 100.64.0.0/10, fd7a:115c:a1e0::/48), IPv6, or router UPnP/NAT-PMP.\n",
                   relay_regions);
        } else {
            printf("  - Active session is relayed via DERP. Run `tailscale netcheck` and check proxy bypass (Tailscale app, 100.64.0.0/10, fd7a:115c:a1e0::/48), IPv6, or router UPnP/NAT-PMP.\n");
        }
    }

    (void)gd_cli_print_link(root);

    tr_json_free(root);
    return 0;
}

#ifndef GHOSTDESK_HEADLESS_ONLY
typedef struct {
    tr_host_t *host;
    uint16_t port;
} tray_ctx_t;

static void tray_cb_open_panel(void *ud) {
    (void)ud;
    const char *argv[] = {"ghostdesk", "panel", NULL};
    (void)tr_proc_spawn_detached_check(argv, NULL, 100);
}

static void tray_cb_copy_code(void *ud) {
    tray_ctx_t *ctx = (tray_ctx_t *)ud;
    if (ctx && ctx->host) {
        const char *tok = tr_host_direct_token(ctx->host);
        if (tok && tok[0]) (void)tr_omarchy_copy_text_spawn(tok);
    }
}

static void tray_cb_check_updates(void *ud) {
    tray_ctx_t *ctx = (tray_ctx_t *)ud;
    if (ctx && ctx->port > 0) {
        char *r = gd_local_http_req(ctx->port, "POST", "/api/update/check", "{}");
        free(r);
    }
}

static void tray_cb_stop_host(void *ud) {
    (void)ud;
    g_stop = 1;
}
#endif

/* The lines after a start; st is the new host's status, NULL while it does not answer. */
static void print_started_links(tr_jv_t *st, const tr_host_config_t *cfg) {
    if (st) {
        const char *url = tr_jv_str(tr_jv_get(st, "url"), "");
        const char *tok = tr_jv_str(tr_jv_get(tr_jv_get(st, "direct"), "token"), "");
        if (url[0]) printf("  Viewer URL: %s\n", url);
        if (tok[0]) printf("  Token:      %s\n", tok);
        (void)gd_cli_print_link(st);
        tr_json_free(st);
    } else {
        printf("  Local HTTP: http://%s:%u\n", cfg->direct_mode ? "0.0.0.0" : "127.0.0.1", (unsigned)cfg->port);
    }
}

/* False when the service did not start: the caller starts the host itself. */
static bool start_in_service(const tr_host_config_t *cfg) {
    char err[256] = "";
    if (!gd_service_start(false, err, sizeof(err))) {
        fprintf(stderr, "The GhostDesk service did not start: %s\n", err);
        return false;
    }
    tr_jv_t *st = NULL;
    for (int i = 0; i < 50 && !st; ++i) {
        usleep(100000);
        status_query_err_t qerr = STATUS_Q_OK;
        st = query_local_status(cfg->port, &qerr);
    }
    printf("GhostDesk %s started\n", GHOSTDESK_VERSION);
    print_started_links(st, cfg);
    printf("  Logs:       journalctl --user -u " GD_SERVICE_UNIT "\n");
    printf("  Stop:       ghostdesk stop\n");
    return true;
}

static int cmd_up(int argc, char **argv) {
    tr_host_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = 7442;
    cfg.https_port = TR_TS_DEFAULT_HTTPS_PORT;
    bool foreground = false;

    char default_web[PATH_MAX];
    resolve_default_web_dir(default_web, sizeof(default_web));
    cfg.web_dir = default_web;

    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--foreground") == 0 || strcmp(argv[i], "-f") == 0) {
            foreground = true;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --port value\n");
                return 1;
            }
            cfg.port = (uint16_t)p;
        } else if (strcmp(argv[i], "--https-port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --https-port value\n");
                return 1;
            }
            cfg.https_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--web-dir") == 0 && i + 1 < argc) {
            cfg.web_dir = argv[++i];
        } else if (strcmp(argv[i], "--headless") == 0) {
            cfg.headless = true;
        } else if (strcmp(argv[i], "--direct") == 0) {
            cfg.direct_mode = true;
        } else if (strcmp(argv[i], "--token") == 0 && i + 1 < argc) {
            cfg.direct_token = argv[++i];
        } else if (strcmp(argv[i], "--no-serve") == 0) {
            cfg.no_serve = true;
        } else if (strcmp(argv[i], "--no-qr") == 0) {
            /* Accepted so existing scripts and services keep working. */
        } else if (strcmp(argv[i], "--allow-local") == 0) {
            cfg.allow_local_offer = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    /* An installation that updated itself still runs under the old service name. */
    if (foreground && gd_service_hand_over()) return 0;

    if (!foreground) {
        char self[PATH_MAX] = "";
        if (readlink("/proc/self/exe", self, sizeof(self) - 1) < 0) self[0] = '\0';
        bool service = gd_service_wants(argc, argv, self, true) && gd_service_usable();

        status_query_err_t qerr = STATUS_Q_OK;
        tr_jv_t *existing = query_local_status(cfg.port, &qerr);
        if (existing) {
            const char *existing_ver = tr_jv_str(tr_jv_get(existing, "version"), "");
            if (existing_ver[0] && tr_update_semver_is_newer(GHOSTDESK_VERSION, existing_ver)) {
                printf("Stopping older GhostDesk v%s to launch v%s...\n", existing_ver, GHOSTDESK_VERSION);
                tr_json_free(existing);
                (void)gd_cmd_stop(0, NULL);
                usleep(300000);
            } else if (service && !gd_service_active()) {
                printf("Moving the running GhostDesk into its service...\n");
                tr_json_free(existing);
                (void)gd_cmd_stop(0, NULL);
                usleep(300000);
            } else {
                const char *url = tr_jv_str(tr_jv_get(existing, "url"), "");
                const char *tok = tr_jv_str(tr_jv_get(tr_jv_get(existing, "direct"), "token"), "");
                printf("GhostDesk is already running on port %u\n", (unsigned)cfg.port);
                if (url[0]) printf("  Viewer URL: %s\n", url);
                if (tok[0]) printf("  Token:      %s\n", tok);
                (void)gd_cli_print_link(existing);
                tr_json_free(existing);
                return 0;
            }
        }

        if (service && start_in_service(&cfg)) return 0;

        char cfg_dir[PATH_MAX], log_path[PATH_MAX], pid_path[PATH_MAX];
        if (tr_settings_config_dir(cfg_dir, sizeof(cfg_dir))) {
            (void)mkdir(cfg_dir, 0700);
        }
        if (!gd_log_file_path(log_path, sizeof(log_path))) snprintf(log_path, sizeof(log_path), "/tmp/ghostdesk.log");
        if (!gd_pid_file_path(pid_path, sizeof(pid_path))) pid_path[0] = '\0';

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            return 1;
        }
        if (pid > 0) {
            if (pid_path[0]) {
                char pbuf[32];
                int plen = snprintf(pbuf, sizeof(pbuf), "%ld\n", (long)pid);
                if (plen > 0) (void)tr_settings_write_atomic_0600(pid_path, pbuf, (size_t)plen);
            }
            tr_jv_t *st = NULL;
            for (int i = 0; i < 30; ++i) {
                usleep(100000);
                st = query_local_status(cfg.port, &qerr);
                if (st) break;
            }
            printf("GhostDesk %s started (PID %ld)\n", GHOSTDESK_VERSION, (long)pid);
            print_started_links(st, &cfg);
            printf("  Logs:       %s\n", log_path);
            printf("  Stop:       ghostdesk stop\n");
            return 0;
        }

        (void)setsid();
        int log_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        int null_fd = open("/dev/null", O_RDONLY);
        if (null_fd >= 0) { dup2(null_fd, STDIN_FILENO); close(null_fd); }
        if (log_fd >= 0) {
            dup2(log_fd, STDOUT_FILENO);
            dup2(log_fd, STDERR_FILENO);
            close(log_fd);
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    tr_host_t *host = tr_host_create(&cfg);
    if (!host) {
        fprintf(stderr, "Failed to initialize GhostDesk host\n");
        return 1;
    }
    if (tr_host_start(host) != 0) {
        fprintf(stderr, "Failed to start HTTP server on port %u\n", (unsigned)cfg.port);
        tr_host_destroy(host);
        return 1;
    }

#ifndef GHOSTDESK_HEADLESS_ONLY
    tray_ctx_t tctx = { .host = host, .port = tr_host_http_port(host) };
    gd_tray_cfg_t tcfg = {
        .host_port = tctx.port,
        .on_open_panel = tray_cb_open_panel,
        .on_copy_code = tray_cb_copy_code,
        .on_check_updates = tray_cb_check_updates,
        .on_stop_host = tray_cb_stop_host,
        .userdata = &tctx,
    };
    gd_tray_t *tray = gd_tray_start(&tcfg);
#endif

    printf("GhostDesk %s running\n", GHOSTDESK_VERSION);
    printf("  Local HTTP: http://%s:%u\n",
           cfg.direct_mode ? "0.0.0.0" : "127.0.0.1",
           (unsigned)tr_host_http_port(host));
    printf("  Viewer URL: %s\n", tr_host_url(host));
    if (cfg.direct_mode) {
        printf("  Token:      %s\n", tr_host_direct_token(host));
    }
    if (isatty(STDOUT_FILENO)) {
        status_query_err_t qerr = STATUS_Q_OK;
        tr_jv_t *st = query_local_status(tr_host_http_port(host), &qerr);
        if (st) {
            (void)gd_cli_print_link(st);
            tr_json_free(st);
        }
    }
    fflush(stdout);

    struct timespec ts = { .tv_sec = 0, .tv_nsec = 200000000L };
    gd_session_env_t desktop;
    bool found_desktop = false;
    for (unsigned tick = 1; !g_stop && !found_desktop; ++tick) {
        nanosleep(&ts, NULL);
        if (tick % 5 == 0 && !cfg.headless && gd_session_env_find(&desktop)) {
            found_desktop = tr_host_is_idle(host);
        }
    }

    printf(found_desktop ? "\nThe desktop is up. Starting GhostDesk again to use it...\n"
                         : "\nShutting down GhostDesk...\n");
    fflush(stdout);
#ifndef GHOSTDESK_HEADLESS_ONLY
    gd_tray_stop(tray);
#endif
    tr_host_destroy(host);
    if (found_desktop && !g_stop) {
        gd_session_env_apply(&desktop);
        restart_in_place();
    }
    if (!foreground) {
        char pid_path[PATH_MAX];
        if (gd_pid_file_path(pid_path, sizeof(pid_path))) (void)unlink(pid_path);
    }
    return 0;
}

#ifndef GHOSTDESK_HEADLESS_ONLY
static int cmd_panel(int argc, char **argv) {
    if (argc == 0) gd_desktop_open(GD_DESKTOP_PROGRAM);
    tr_panel_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.host_port = 7442;
    cfg.preview_scale = 2;

    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --port value\n");
                return 1;
            }
            cfg.host_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--classic") == 0) {
            continue; /* any option keeps the panel */
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            cfg.theme_path = argv[++i];
        } else if (strcmp(argv[i], "--render-preview") == 0 && i + 1 < argc) {
            cfg.render_preview_path = argv[++i];
        } else if (strcmp(argv[i], "--preview-update-sheet") == 0) {
            cfg.preview_update_sheet = true;
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            int s = atoi(argv[++i]);
            if (s < 1 || s > 4) {
                fprintf(stderr, "Invalid --scale value (expected 1..4)\n");
                return 1;
            }
            cfg.preview_scale = s;
        } else if (strcmp(argv[i], "--fuzz-seed") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Invalid --fuzz-seed value\n");
                return 1;
            }
            const char *s = argv[++i];
            char *end = NULL;
            errno = 0;
            unsigned long long v = strtoull(s, &end, 0);
            if (s[0] < '0' || s[0] > '9' || errno != 0 || !end || *end != '\0') {
                fprintf(stderr, "Invalid --fuzz-seed value\n");
                return 1;
            }
            cfg.fuzz_seed = (uint64_t)v;
        } else if (strcmp(argv[i], "--fuzz-steps") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Invalid --fuzz-steps value\n");
                return 1;
            }
            const char *s = argv[++i];
            char *end = NULL;
            errno = 0;
            long long v = strtoll(s, &end, 10);
            if (s[0] < '0' || s[0] > '9' || errno != 0 || !end || *end != '\0' || v < 1 || v > INT_MAX) {
                fprintf(stderr, "Invalid --fuzz-steps value\n");
                return 1;
            }
            cfg.fuzz_steps = (int)v;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    if (cfg.render_preview_path && cfg.render_preview_path[0]) {
        return tr_panel_render_preview(&cfg);
    }
    return tr_panel_run(&cfg);
}
#endif

int main(int argc, char **argv) {
    g_argv = argv;
    gd_ota_maybe_reexec(argc, argv, GHOSTDESK_VERSION);
    if (argc < 2) {
#ifndef GHOSTDESK_HEADLESS_ONLY
        const char *wl = getenv("WAYLAND_DISPLAY");
        if (wl && wl[0] != '\0') {
            return cmd_panel(0, NULL);
        }
#endif
        return cmd_up(0, NULL);
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0) {
        printf("ghostdesk %s (%s)%s\n", GHOSTDESK_VERSION, detect_platform_tag(NULL),
#ifdef GHOSTDESK_HEADLESS_ONLY
               " [headless-cli]"
#else
               ""
#endif
        );
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_help();
        return 0;
    }
    if (strcmp(argv[1], "status") == 0) {
        return cmd_status(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "code") == 0) {
        return gd_cmd_code(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "link") == 0) {
        return gd_cmd_link(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "qr") == 0) {
        fprintf(stderr, "QR codes were removed. This is the link:\n");
        return gd_cmd_link(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "stop") == 0) {
        return gd_cmd_stop(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "authorize") == 0) {
        return gd_cmd_authorize(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "update") == 0) {
        return gd_cmd_update(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "screen") == 0) {
        return gd_cmd_screen(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "session") == 0) {
        return gd_cmd_session(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "account") == 0) {
        return gd_cmd_account(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "connect") == 0) {
        return gd_cmd_connect(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "nearby") == 0) {
        return gd_cmd_nearby(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "cast") == 0) {
        return gd_cmd_cast(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "send") == 0) {
        return gd_cmd_send(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "panel") == 0) {
#ifndef GHOSTDESK_HEADLESS_ONLY
        return cmd_panel(argc - 2, argv + 2);
#else
        fprintf(stderr, "Hub UI is disabled in ghostdesk-cli (headless build). Use 'ghostdesk-cli up' or install the full 'ghostdesk' package.\n");
        return 1;
#endif
    }
#ifndef GHOSTDESK_HEADLESS_ONLY
    if (strcmp(argv[1], "--render-preview") == 0) {
        return cmd_panel(argc - 1, argv + 1);
    }
#endif
    if (strcmp(argv[1], "up") == 0 || strcmp(argv[1], "start") == 0) {
        return cmd_up(argc - 2, argv + 2);
    }
    fprintf(stderr, "Unknown command: %s\n\n", argv[1]);
    print_help();
    return 1;
}
