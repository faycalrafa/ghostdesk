/* cap-exception: core module exceeding 500 lines */
#include "tr_panel_peer_actions.h"
#include "tr_panel_nearby.h"
#include "tr_panel_account.h"
#include "host/tr_ota.h"
#include "host/tr_update.h"
#include "tr_proc.h"
#include "util/tr_hypr.h"
enum {
    TR_CLIP_OP_NONE = 0,
    TR_CLIP_OP_SHARE_URL = 1,
    TR_CLIP_OP_DIRECT_URL = 2,
    TR_CLIP_OP_PEER_URL = 3,
    TR_CLIP_OP_AI_COPY = 4,
    TR_CLIP_OP_AI_TERM = 5,
    TR_CLIP_TIMEOUT_MS = 2000,
};

void tr_panel_show_toast(tr_wl_panel_t *p, const char *msg, int64_t duration_ms) {
    snprintf(p->state.toast_text, sizeof(p->state.toast_text), "%s", msg);
    p->state.toast_until_ms = tr_panel_monotonic_ms() + duration_ms;
    p->dirty = true;
}

static void panel_finalize_ai_fix(tr_wl_panel_t *p) {
    if (!p->pending_ai_fix.active ||
        !p->pending_ai_fix.copy_done ||
        !p->pending_ai_fix.term_done) {
        return;
    }
    p->pending_ai_fix.active = false;
    if (p->pending_ai_fix.term_ok) {
        char toast[96];
        snprintf(toast, sizeof(toast), "Opened %s to troubleshoot",
                 p->pending_ai_fix.cli[0] ? p->pending_ai_fix.cli : "AI CLI");
        tr_panel_show_toast(p, toast, 2400);
    } else if (p->pending_ai_fix.copy_ok) {
        tr_panel_show_toast(p, "Copied prompt for AI", 2400);
    } else {
        tr_panel_show_toast(p, "Clipboard copy failed", 2400);
    }
}

static void panel_track_clip_copy(tr_wl_panel_t *p, pid_t pid, int kind,
                                  uint32_t gen, const char *peer_id) {
    if (!p || pid <= 0) return;
    int slot = -1;
    for (int i = 0; i < 4; ++i) {
        if (p->pending_clips[i].pid <= 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (int i = 0; i < 4; ++i) {
            if (gen != 0 && p->pending_clips[i].gen == gen) continue;
            if (slot < 0 || p->pending_clips[i].deadline_ms < p->pending_clips[slot].deadline_ms) {
                slot = i;
            }
        }
        if (slot < 0) slot = 0;
        int evicted_kind = p->pending_clips[slot].kind;
        uint32_t evicted_gen = p->pending_clips[slot].gen;
        int st = 0;
        (void)kill(p->pending_clips[slot].pid, SIGKILL);
        while (waitpid(p->pending_clips[slot].pid, &st, 0) < 0 && errno == EINTR) {}
        p->pending_clips[slot].pid = 0;
        if (p->pending_ai_fix.active && evicted_gen == p->pending_ai_fix.gen) {
            if (evicted_kind == TR_CLIP_OP_AI_COPY) {
                p->pending_ai_fix.copy_done = true;
                p->pending_ai_fix.copy_ok = false;
                panel_finalize_ai_fix(p);
            } else if (evicted_kind == TR_CLIP_OP_AI_TERM) {
                p->pending_ai_fix.term_done = true;
                p->pending_ai_fix.term_ok = false;
                panel_finalize_ai_fix(p);
            }
        }
    }
    p->pending_clips[slot].pid = pid;
    p->pending_clips[slot].kind = kind;
    p->pending_clips[slot].gen = gen;
    if (peer_id && peer_id[0]) {
        snprintf(p->pending_clips[slot].peer_id, sizeof(p->pending_clips[slot].peer_id), "%s", peer_id);
    } else {
        p->pending_clips[slot].peer_id[0] = '\0';
    }
    p->pending_clips[slot].deadline_ms = tr_panel_monotonic_ms() + TR_CLIP_TIMEOUT_MS;
}

static void panel_apply_clip_result(tr_wl_panel_t *p, int kind, uint32_t gen,
                                    const char *peer_id, bool ok, int64_t now) {
    if (kind == TR_CLIP_OP_AI_COPY || kind == TR_CLIP_OP_AI_TERM) {
        if (!p->pending_ai_fix.active || p->pending_ai_fix.gen != gen) return;
        if (kind == TR_CLIP_OP_AI_COPY) {
            p->pending_ai_fix.copy_done = true;
            p->pending_ai_fix.copy_ok = ok;
        } else {
            p->pending_ai_fix.term_done = true;
            p->pending_ai_fix.term_ok = ok;
        }
        panel_finalize_ai_fix(p);
        return;
    }
    if (!ok) {
        tr_panel_show_toast(p, "Clipboard copy failed", 2200);
        return;
    }
    if (kind == TR_CLIP_OP_SHARE_URL) {
        p->state.copied_until_ms = now + 1600;
        p->dirty = true;
    } else if (kind == TR_CLIP_OP_DIRECT_URL) {
        p->state.direct_copied_until_ms = now + 1600;
        p->dirty = true;
    } else if (kind == TR_CLIP_OP_PEER_URL) {
        if (peer_id && peer_id[0]) {
            for (size_t i = 0; i < p->state.peer_count; ++i) {
                if (strcmp(p->state.peers[i].id, peer_id) == 0) {
                    p->state.peers[i].copied_until_ms = now + 1600;
                    p->dirty = true;
                    break;
                }
            }
        }
    }
}

void tr_panel_poll_pending_clips(tr_wl_panel_t *p, int64_t now, bool *any_pending) {
    for (int i = 0; i < 4; ++i) {
        pid_t pid = p->pending_clips[i].pid;
        if (pid <= 0) continue;

        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == 0) {
            if (now >= p->pending_clips[i].deadline_ms) {
                (void)kill(pid, SIGKILL);
                while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
                int kind = p->pending_clips[i].kind;
                uint32_t gen = p->pending_clips[i].gen;
                char peer_id[128];
                snprintf(peer_id, sizeof(peer_id), "%s", p->pending_clips[i].peer_id);
                p->pending_clips[i].pid = -1;
                p->pending_clips[i].kind = TR_CLIP_OP_NONE;
                p->pending_clips[i].peer_id[0] = '\0';
                panel_apply_clip_result(p, kind, gen, peer_id, false, now);
            } else if (any_pending) {
                *any_pending = true;
            }
            continue;
        }
        if (r < 0 && errno == EINTR) {
            if (any_pending) *any_pending = true;
            continue;
        }

        bool ok = (r == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
        int kind = p->pending_clips[i].kind;
        uint32_t gen = p->pending_clips[i].gen;
        char peer_id[128];
        snprintf(peer_id, sizeof(peer_id), "%s", p->pending_clips[i].peer_id);
        p->pending_clips[i].pid = -1;
        p->pending_clips[i].kind = TR_CLIP_OP_NONE;
        p->pending_clips[i].peer_id[0] = '\0';
        panel_apply_clip_result(p, kind, gen, peer_id, ok, now);
    }
}

void tr_panel_cleanup_pending_clips(tr_wl_panel_t *p) {
    for (int i = 0; i < 4; ++i) {
        pid_t pid = p->pending_clips[i].pid;
        if (pid <= 0) continue;
        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == 0) {
            (void)kill(pid, SIGKILL);
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        }
        p->pending_clips[i].pid = -1;
        p->pending_clips[i].kind = TR_CLIP_OP_NONE;
    }
}

static void action_open_issue_sheet(tr_wl_panel_t *p) {
    snprintf(p->state.issue_text, sizeof(p->state.issue_text),
             "GhostDesk: v%s\n"
             "Host running: %s\n"
             "Direct enabled: %s (port %u)\n"
             "Displays: %d\n"
             "Direct error: %s\n"
             "Network error: %s\n"
             "URL: %s\n"
             "\nCheck logs: ~/.config/ghostdesk/host.log",
             p->state.version[0] ? p->state.version : GHOSTDESK_VERSION,
             p->state.host_running ? "yes" : "no",
             p->state.direct_enabled ? "yes" : "no",
             (unsigned)(p->state.direct_port ? p->state.direct_port : TR_DIRECT_DEFAULT_PORT),
             p->state.display_count,
             p->state.direct_error[0] ? p->state.direct_error : "none",
             p->state.network_error[0] ? p->state.network_error : "none",
             p->state.direct_url[0] ? p->state.direct_url : (p->state.url[0] ? p->state.url : "unavailable"));
    p->state.issue_sheet_open = true;
    p->state.addr_dropdown_open = false;
    tr_panel_relayout(p);
}

static void action_disconnect_session(tr_wl_panel_t *p, int idx) {
    if (idx < 0 || (size_t)idx >= p->state.connected_session_count) return;
    if (!p->state.host_running || p->state.host_port == 0) return;
    const char *sid = p->state.connected_sessions[idx].id;
    if (!sid[0]) return;
    char path[96];
    snprintf(path, sizeof(path), "/api/sessions/%s", sid);
    char resp[512];
    const char *rb = NULL;
    size_t rlen = 0;
    int code = 0;
    if (tr_panel_local_http_request(p->state.host_port, "DELETE", path, NULL, 1500,
                                    resp, sizeof(resp), &rb, &rlen, &code) && code == 200) {
        tr_panel_show_toast(p, "Device disconnected", 1600);
        tr_panel_invalidate_refresh(p);
        tr_panel_start_refresh_async(p);
    } else {
        tr_panel_show_toast(p, "Could not disconnect session", 2000);
    }
}

void tr_panel_action_copy_url(tr_wl_panel_t *p) {
    if (!p->state.url[0]) {
        tr_panel_show_toast(p, "No Share URL available", 1800);
        return;
    }
    pid_t pid = tr_omarchy_copy_text_spawn(p->state.url);
    if (pid > 0) {
        panel_track_clip_copy(p, pid, TR_CLIP_OP_SHARE_URL, 0, NULL);
    } else {
        tr_panel_show_toast(p, "Install wl-clipboard to copy", 2200);
    }
}

void tr_panel_action_copy_direct_url(tr_wl_panel_t *p) {
    if (!p->state.direct_url[0]) {
        tr_panel_show_toast(p, "No Direct Network URL available", 1800);
        return;
    }
    pid_t pid = tr_omarchy_copy_text_spawn(p->state.direct_url);
    if (pid > 0) {
        panel_track_clip_copy(p, pid, TR_CLIP_OP_DIRECT_URL, 0, NULL);
    } else {
        tr_panel_show_toast(p, "Install wl-clipboard to copy", 2200);
    }
}

void tr_panel_relayout(tr_wl_panel_t *p) {
    tr_panel_sync_size_limits(p);
    p->state.shadow_pad = tr_panel_compute_shadow_pad(p->compositor_sized,
                                                      p->state.server_decorations,
                                                      p->is_hypr_session);
    tr_panel_account_sync(p); /* a sheet that opened by itself asks for the keyboard */
    tr_panel_compute_layout(p->width, p->height, &p->state, &p->layout);
    double max_sc = tr_panel_max_peers_scroll(&p->layout, &p->state);
    if (p->scroll_y > max_sc) p->scroll_y = max_sc;
    p->dirty = true;
}

static void action_toggle_direct(tr_wl_panel_t *p) {
    if (!p->state.host_running || p->state.host_port == 0) {
        tr_panel_show_toast(p, "Start GhostDesk host to enable Direct Network", 2200);
        return;
    }
    p->state.port_editing = false;
    bool next = !p->state.direct_enabled;
    const char *payload = next ? "{\"enabled\":true}" : "{\"enabled\":false}";
    char err[128] = {0};
    if (!tr_panel_post_local_direct(p->state.host_port, payload, &p->state, err, sizeof(err))) {
        tr_panel_show_toast(p, err[0] ? err : "Failed to update Direct Network listener", 2200);
        return;
    }
    if (p->state.direct_enabled && p->state.direct_addr_count == 0) {
        p->state.direct_addr_count = tr_tailscale_local_ipv4s(p->state.direct_addrs, 8);
    }
    tr_panel_invalidate_refresh(p);
    tr_panel_update_direct_url_and_qr(&p->state);
    tr_panel_relayout(p);
}

static void action_start_port_edit(tr_wl_panel_t *p) {
    p->state.port_editing = true;
    p->state.port_err = false;
    snprintf(p->state.port_buf, sizeof(p->state.port_buf), "%u",
             (unsigned)(p->state.direct_port ? p->state.direct_port : TR_DIRECT_DEFAULT_PORT));
    p->dirty = true;
}

void tr_panel_action_commit_port_edit(tr_wl_panel_t *p) {
    if (!p->state.port_editing) return;
    char *end = NULL;
    long val = strtol(p->state.port_buf, &end, 10);
    if (!p->state.port_buf[0] || !end || *end != '\0' ||
        !tr_settings_is_valid_direct_port((int)val, p->state.host_port)) {
        p->state.port_err = true;
        tr_panel_show_toast(p, "Port must be 1024-65535 (not 7443/17581)", 2400);
        return;
    }
    uint16_t cur = p->state.direct_port ? p->state.direct_port : TR_DIRECT_DEFAULT_PORT;
    if ((uint16_t)val == cur) {
        p->state.port_editing = false;
        p->state.port_err = false;
        p->dirty = true;
        return;
    }
    if (p->cfg.fuzz_steps > 0) {
        p->state.direct_port = (uint16_t)val;
        p->state.port_editing = false;
        p->state.port_err = false;
        tr_panel_update_direct_url_and_qr(&p->state);
        p->dirty = true;
        return;
    }
    if (!p->state.host_running || p->state.host_port == 0) {
        tr_panel_show_toast(p, "GhostDesk host is not running", 2000);
        return;
    }
    char payload[48];
    snprintf(payload, sizeof(payload), "{\"port\":%ld}", val);
    char err[128] = {0};
    if (!tr_panel_post_local_direct(p->state.host_port, payload, &p->state, err, sizeof(err))) {
        p->state.port_err = true;
        tr_panel_show_toast(p, err[0] ? err : "Failed to update Direct Network port", 2400);
        return;
    }
    p->state.port_editing = false;
    p->state.port_err = false;
    tr_panel_invalidate_refresh(p);
    tr_panel_update_direct_url_and_qr(&p->state);
    tr_panel_show_toast(p, "Direct Network port updated", 1800);
}

static void action_rotate_direct_token(tr_wl_panel_t *p) {
    if (!p->state.host_running || p->state.host_port == 0) {
        tr_panel_show_toast(p, "GhostDesk host is not running", 2000);
        return;
    }
    char err[128] = {0};
    if (!tr_panel_post_local_direct(p->state.host_port, "{\"rotate\":true}", &p->state, err, sizeof(err))) {
        tr_panel_show_toast(p, err[0] ? err : "Failed to rotate Direct Network token", 2000);
        return;
    }
    tr_panel_invalidate_refresh(p);
    tr_panel_update_direct_url_and_qr(&p->state);
    tr_panel_show_toast(p, "Direct Network token rotated", 1600);
}

typedef struct {
    tr_wl_panel_t *panel;
    bool enable;
} tr_autostart_job_t;

static void *autostart_toggle_worker(void *arg) {
    tr_autostart_job_t *job = (tr_autostart_job_t *)arg;
    tr_wl_panel_t *p = job->panel;
    bool ok = tr_panel_autostart_set_enabled(job->enable);

    if (p->autostart_mu_init) {
        pthread_mutex_lock(&p->autostart_mu);
        p->autostart_ok = ok;
        p->autostart_done = true;
        pthread_mutex_unlock(&p->autostart_mu);
    }
    if (p->wake_evfd >= 0) {
        uint64_t one = 1;
        ssize_t wr = write(p->wake_evfd, &one, sizeof(one));
        (void)wr;
    }
    free(job);
    return NULL;
}

void tr_panel_poll_autostart_result(tr_wl_panel_t *p) {
    if (!p || !p->autostart_thread_active || !p->autostart_mu_init) return;
    bool done = false;
    bool target = false;
    bool ok = false;
    pthread_mutex_lock(&p->autostart_mu);
    if (p->autostart_done) {
        done = true;
        target = p->autostart_target;
        ok = p->autostart_ok;
        p->autostart_done = false;
    }
    pthread_mutex_unlock(&p->autostart_mu);
    if (!done) return;

    pthread_join(p->autostart_thread, NULL);
    p->autostart_thread_active = false;
    if (ok) {
        p->state.launch_at_login = target;
        tr_panel_invalidate_refresh(p);
        p->dirty = true;
    } else {
        p->state.launch_at_login = !target;
        tr_panel_show_toast(p, "Could not update autostart entry", 2000);
        p->dirty = true;
    }
}

void tr_panel_cleanup_autostart(tr_wl_panel_t *p) {
    if (!p) return;
    if (p->autostart_thread_active) {
        pthread_join(p->autostart_thread, NULL);
        p->autostart_thread_active = false;
    }
    if (p->autostart_mu_init) {
        pthread_mutex_destroy(&p->autostart_mu);
        p->autostart_mu_init = false;
    }
}

static void action_toggle_launch_at_login(tr_wl_panel_t *p) {
    bool next = !p->state.launch_at_login;
    if (p->cfg.fuzz_steps > 0) {
        p->state.launch_at_login = next;
        p->dirty = true;
        return;
    }
    if (p->autostart_thread_active || !p->autostart_mu_init) return;

    tr_autostart_job_t *job = (tr_autostart_job_t *)calloc(1, sizeof(*job));
    if (!job) {
        tr_panel_show_toast(p, "Could not update autostart entry", 2000);
        return;
    }
    job->panel = p;
    job->enable = next;

    pthread_mutex_lock(&p->autostart_mu);
    p->autostart_done = false;
    p->autostart_target = next;
    p->autostart_ok = false;
    pthread_mutex_unlock(&p->autostart_mu);

    if (pthread_create(&p->autostart_thread, NULL, autostart_toggle_worker, job) != 0) {
        free(job);
        tr_panel_show_toast(p, "Could not update autostart entry", 2000);
        return;
    }
    p->autostart_thread_active = true;
    p->state.launch_at_login = next;
    tr_panel_invalidate_refresh(p);
    p->dirty = true;
}

typedef struct {
    tr_wl_panel_t *panel;
    bool host_running;
    uint16_t host_port;
    char latest[64];
    char pkg_url[320];
    char sha256[65];
} tr_update_launch_job_t;

static void *update_launch_worker(void *arg) {
    tr_update_launch_job_t *job = (tr_update_launch_job_t *)arg;
    tr_wl_panel_t *p = job->panel;

    char toast[96] = { 0 };
    if (job->host_running && job->host_port > 0) {
        char resp[2048];
        const char *rb = NULL;
        size_t rlen = 0;
        int code = 0;
        if (tr_panel_local_http_request(job->host_port, "POST", "/api/update/install", "{}", 10000,
                                        resp, sizeof(resp), &rb, &rlen, &code) && code == 200 && rb) {
            tr_jv_t *root = tr_json_parse(rb, rlen);
            const tr_jv_t *u = tr_jv_get(root, "update");
            const char *ust = tr_jv_str(tr_jv_get(u, "state"), "");
            if (strcmp(ust, "ready") == 0) {
                snprintf(toast, sizeof(toast), "Restarting GhostDesk...");
            } else {
                snprintf(toast, sizeof(toast), "Downloading update in app...");
            }
            tr_json_free(root);
        } else {
            snprintf(toast, sizeof(toast), "Failed to start in-app update");
        }
    } else {
        tr_update_info_t info;
        memset(&info, 0, sizeof(info));
        snprintf(info.latest, sizeof(info.latest), "%s", job->latest);
        snprintf(info.pkg_url, sizeof(info.pkg_url), "%s", job->pkg_url);
        snprintf(info.sha256, sizeof(info.sha256), "%s", job->sha256);
        char err[192] = { 0 };
        atomic_bool stop_flag = false;
        if (gd_ota_download_and_stage(&info, &stop_flag, err, sizeof(err))) {
            snprintf(toast, sizeof(toast), "Updated to v%s — restarting...", job->latest);
            gd_ota_request_restart();
        } else {
            snprintf(toast, sizeof(toast), "%s", err[0] ? err : "In-app update failed");
        }
    }

    if (p->update_mu_init) {
        pthread_mutex_lock(&p->update_mu);
        snprintf(p->update_toast, sizeof(p->update_toast), "%s", toast);
        p->update_done = true;
        pthread_mutex_unlock(&p->update_mu);
    }
    if (p->wake_evfd >= 0) {
        uint64_t one = 1;
        ssize_t wr = write(p->wake_evfd, &one, sizeof(one));
        (void)wr;
    }
    free(job);
    return NULL;
}

void tr_panel_poll_update_result(tr_wl_panel_t *p) {
    if (!p || !p->update_thread_active || !p->update_mu_init) return;
    bool done = false;
    char toast[96] = { 0 };
    pthread_mutex_lock(&p->update_mu);
    if (p->update_done) {
        done = true;
        snprintf(toast, sizeof(toast), "%s", p->update_toast);
        p->update_done = false;
        p->update_toast[0] = '\0';
    }
    pthread_mutex_unlock(&p->update_mu);
    if (!done) return;

    pthread_join(p->update_thread, NULL);
    p->update_thread_active = false;
    if (toast[0]) {
        tr_panel_show_toast(p, toast, 2000);
    }
}

void tr_panel_cleanup_update(tr_wl_panel_t *p) {
    if (!p) return;
    if (p->update_thread_active) {
        pthread_join(p->update_thread, NULL);
        p->update_thread_active = false;
    }
    if (p->update_mu_init) {
        pthread_mutex_destroy(&p->update_mu);
        p->update_mu_init = false;
    }
}

static void action_run_update(tr_wl_panel_t *p) {
    if (!p->state.update_available || !p->state.update_latest[0]) return;
    if (p->update_thread_active || !p->update_mu_init) return;

    tr_update_launch_job_t *job = (tr_update_launch_job_t *)calloc(1, sizeof(*job));
    if (!job) return;
    job->panel = p;
    job->host_running = p->state.host_running;
    job->host_port = p->state.host_port ? p->state.host_port : (p->cfg.host_port ? p->cfg.host_port : 7442);
    snprintf(job->latest, sizeof(job->latest), "%s", p->state.update_latest);
    snprintf(job->pkg_url, sizeof(job->pkg_url), "%s", p->state.update_pkg_url);
    snprintf(job->sha256, sizeof(job->sha256), "%s", p->state.update_sha256);

    pthread_mutex_lock(&p->update_mu);
    p->update_done = false;
    p->update_toast[0] = '\0';
    pthread_mutex_unlock(&p->update_mu);

    if (pthread_create(&p->update_thread, NULL, update_launch_worker, job) == 0) {
        p->update_thread_active = true;
    } else {
        free(job);
        tr_panel_show_toast(p, "Failed to launch update", 2000);
    }
}

static void action_peer_copy_url(tr_wl_panel_t *p, int idx) {
    if (idx < 0 || (size_t)idx >= p->state.peer_count) return;
    tr_panel_peer_t *peer = &p->state.peers[idx];
    if (!peer->url[0]) return;
    pid_t pid = tr_omarchy_copy_text_spawn(peer->url);
    if (pid > 0) {
        panel_track_clip_copy(p, pid, TR_CLIP_OP_PEER_URL, 0, peer->id);
    } else {
        tr_panel_show_toast(p, "Install wl-clipboard to copy", 2200);
    }
}

void tr_panel_handle_click(tr_wl_panel_t *p, tr_hit_t hit) {
    if (p->state.port_editing && hit.kind != TR_HIT_DIRECT_PORT) {
        p->state.port_editing = false;
        p->state.port_err = false;
        p->dirty = true;
    }
    switch (hit.kind) {
    case TR_HIT_CLOSE_BTN:
        p->running = false;
        break;
    case TR_HIT_HOST_TOGGLE: {
        char self_exe[PATH_MAX];
        ssize_t sl = readlink("/proc/self/exe", self_exe, sizeof(self_exe) - 1);
        const char *exe = "ghostdesk";
        if (sl > 0) {
            self_exe[sl] = '\0';
            if (access(self_exe, X_OK) == 0) exe = self_exe;
        }
        if (p->state.host_running) {
            const char *stop_argv[] = {exe, "stop", NULL};
            (void)tr_proc_spawn_detached_check(stop_argv, NULL, 150);
            tr_panel_show_toast(p, "Stopping GhostDesk…", 1800);
            p->state.host_running = false;
        } else {
            const char *start_argv[] = {exe, "up", NULL};
            (void)tr_proc_spawn_detached_check(start_argv, NULL, 150);
            tr_panel_show_toast(p, "Starting GhostDesk…", 1800);
            p->state.host_running = true;
        }
        p->dirty = true;
        break;
    }
    case TR_HIT_CODE_TOGGLE:
        p->state.token_revealed = !p->state.token_revealed;
        p->dirty = true;
        break;
    case TR_HIT_CODE_COPY:
        if (p->state.direct_token[0]) {
            pid_t cpid = tr_omarchy_copy_text_spawn(p->state.direct_token);
            if (cpid > 0) {
                panel_track_clip_copy(p, cpid, TR_CLIP_OP_DIRECT_URL, 0, NULL);
                tr_panel_show_toast(p, "Session code copied", 1800);
            } else {
                tr_panel_show_toast(p, "Install wl-clipboard to copy", 2200);
            }
        }
        break;
    case TR_HIT_TAB_TAILSCALE:
        if (p->state.share_tab != TR_TAB_TAILSCALE) {
            p->state.share_tab = TR_TAB_TAILSCALE;
            if (p->cfg.fuzz_steps == 0) (void)tr_settings_save_share_tab_is_direct(false);
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_TAB_DIRECT:
        if (p->state.share_tab != TR_TAB_DIRECT) {
            p->state.share_tab = TR_TAB_DIRECT;
            if (p->cfg.fuzz_steps == 0) (void)tr_settings_save_share_tab_is_direct(true);
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_COPY_BTN:
    case TR_HIT_QR_BADGE:
        tr_panel_action_copy_url(p);
        break;
    case TR_HIT_ISSUE_INFO:
    case TR_HIT_AI_FIX:
        action_open_issue_sheet(p);
        break;
    case TR_HIT_ISSUE_SHEET_COPY:
        if (p->state.issue_text[0]) {
            pid_t cpid = tr_omarchy_copy_text_spawn(p->state.issue_text);
            if (cpid > 0) {
                panel_track_clip_copy(p, cpid, TR_CLIP_OP_DIRECT_URL, 0, NULL);
                tr_panel_show_toast(p, "Issue details copied", 1800);
            } else {
                tr_panel_show_toast(p, "Install wl-clipboard to copy", 2200);
            }
        }
        break;
    case TR_HIT_ISSUE_SHEET_CLOSE:
    case TR_HIT_ISSUE_SHEET_BACKDROP:
        if (p->state.issue_sheet_open) {
            p->state.issue_sheet_open = false;
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_DIRECT_TOGGLE:
        action_toggle_direct(p);
        break;
    case TR_HIT_DIRECT_PORT:
        action_start_port_edit(p);
        break;
    case TR_HIT_DIRECT_ADDR:
        if (p->state.direct_addr_count > 1) {
            p->state.addr_dropdown_open = !p->state.addr_dropdown_open;
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_DIRECT_ADDR_ITEM:
        if (hit.peer_index >= 0 && (size_t)hit.peer_index < p->state.direct_addr_count) {
            p->state.direct_addr_index = (size_t)hit.peer_index;
            p->state.addr_dropdown_open = false;
            tr_panel_update_direct_url_and_qr(&p->state);
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_ADDR_DROPDOWN_BACKDROP:
        if (p->state.addr_dropdown_open) {
            p->state.addr_dropdown_open = false;
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_SESSION_DISCONNECT:
        action_disconnect_session(p, hit.peer_index);
        break;
    case TR_HIT_DIRECT_COPY:
    case TR_HIT_DIRECT_QR:
        tr_panel_action_copy_direct_url(p);
        break;
    case TR_HIT_DIRECT_ROTATE:
        action_rotate_direct_token(p);
        break;
    case TR_HIT_FOOTER_UPDATE:
        if (p->state.update_available && p->state.update_latest[0]) {
            p->state.update_sheet_open = !p->state.update_sheet_open;
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_UPDATE_SHEET_NOW:
        p->state.update_sheet_open = false;
        tr_panel_relayout(p);
        action_run_update(p);
        break;
    case TR_HIT_UPDATE_SHEET_LATER:
    case TR_HIT_UPDATE_SHEET_BACKDROP:
        if (p->state.update_sheet_open) {
            p->state.update_sheet_open = false;
            tr_panel_relayout(p);
        }
        break;
    case TR_HIT_FOOTER_VERSION: {
        char resp[2048];
        const char *rb = NULL;
        size_t rlen = 0;
        int code = 0;
        if (tr_panel_local_http_request(p->cfg.host_port ? p->cfg.host_port : 7442,
                                        "POST", "/api/update/check", "{}", 8000,
                                        resp, sizeof(resp), &rb, &rlen, &code) && code == 200 && rb) {
            tr_jv_t *root = tr_json_parse(rb, rlen);
            const tr_jv_t *u = tr_jv_get(root, "update");
            const char *latest = tr_jv_str(tr_jv_get(u, "available"), "");
            if (latest[0]) {
                p->state.update_available = true;
                snprintf(p->state.update_latest, sizeof(p->state.update_latest), "%s", latest);
                snprintf(p->state.update_state, sizeof(p->state.update_state), "%s",
                         tr_jv_str(tr_jv_get(u, "state"), "available"));
                snprintf(p->state.update_notes, sizeof(p->state.update_notes), "%s",
                         tr_jv_str(tr_jv_get(u, "notes"), ""));
                snprintf(p->state.update_release_url, sizeof(p->state.update_release_url), "%s",
                         tr_jv_str(tr_jv_get(u, "releaseUrl"), ""));
                snprintf(p->state.update_pkg_url, sizeof(p->state.update_pkg_url), "%s",
                         tr_jv_str(tr_jv_get(u, "pkgUrl"), ""));
                snprintf(p->state.update_sha256, sizeof(p->state.update_sha256), "%s",
                         tr_jv_str(tr_jv_get(u, "sha256"), ""));
                snprintf(p->state.update_error, sizeof(p->state.update_error), "%s",
                         tr_jv_str(tr_jv_get(u, "error"), ""));
                p->state.update_sheet_open = true;
                tr_panel_relayout(p);
            } else {
                char msg[96];
                snprintf(msg, sizeof(msg), "GhostDesk v%s — Up to date",
                         p->state.version[0] ? p->state.version : GHOSTDESK_VERSION);
                tr_panel_show_toast(p, msg, 1800);
            }
            tr_json_free(root);
        } else {
            char msg[96];
            snprintf(msg, sizeof(msg), "GhostDesk v%s",
                     p->state.version[0] ? p->state.version : GHOSTDESK_VERSION);
            tr_panel_show_toast(p, msg, 1800);
        }
        break;
    }
    case TR_HIT_LAUNCH_LOGIN:
        action_toggle_launch_at_login(p);
        break;
    case TR_HIT_PAIRING_BUTTON:
        tr_panel_account_click(p, hit.peer_index);
        break;
    case TR_HIT_NEARBY_SETTINGS:
    case TR_HIT_NEARBY_PAIR:
    case TR_HIT_NEARBY_ACCEPT:
    case TR_HIT_NEARBY_REFUSE:
    case TR_HIT_NEARBY_CANCEL:
    case TR_HIT_NEARBY_CONNECT:
    case TR_HIT_NEARBY_ACCESS_ALLOW:
    case TR_HIT_NEARBY_ACCESS_REFUSE:
        tr_panel_nearby_click(p, hit);
        break;
    case TR_HIT_PEER_NAME:
        action_peer_copy_url(p, hit.peer_index);
        break;
    case TR_HIT_PEER_ACTION:
    case TR_HIT_PEER_ROW:
        tr_panel_action_peer_click(p, hit.peer_index);
        break;
    default:
        break;
    }
}
