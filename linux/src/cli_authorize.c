#include "cli_commands.h"
#include "capture/tr_portal_session.h"
#include "tr_json.h"
#include "tr_proc.h"
#include "util/gd_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GD_AUTHORIZE_PORT   7442
#define GD_AUTHORIZE_WAIT_S 75

/* KDE's own store already holds a line for GhostDesk's remote control. */
static bool preapproved(void) {
    const char *list[] = {"flatpak", "permissions", "kde-authorized", NULL};
    char *out = NULL;
    size_t len = 0;
    int ec = -1;
    (void)tr_proc_capture(list, 4000, 64 * 1024, true, &out, &len, &ec);
    bool found = false;
    char *save = NULL;
    for (char *line = out ? strtok_r(out, "\n", &save) : NULL; line && !found;
         line = strtok_r(NULL, "\n", &save)) {
        found = strstr(line, "remote-desktop") && strstr(line, "ghostdesk");
    }
    free(out);
    return found;
}

static void ask_preapproval(bool preapprove) {
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    if (!desktop || !strstr(desktop, "KDE") || !tr_proc_find_in_path("flatpak") || preapproved()) {
        return;
    }
    if (!preapprove) {
        if (!isatty(STDIN_FILENO)) return;
        printf("Let GhostDesk see and control this desktop without KDE asking again? "
               "Any program that runs as GhostDesk gets this right. [Y/n] ");
        fflush(stdout);
        char answer[16];
        if (!fgets(answer, sizeof(answer), stdin)) return;
        if (answer[0] != '\n' && answer[0] != 'y' && answer[0] != 'Y') return;
    }
    const char *set[] = {"flatpak", "permission-set", "kde-authorized", "remote-desktop",
                         "ghostdesk", "yes", NULL};
    char *out = NULL;
    size_t len = 0;
    int ec = -1;
    if (tr_proc_capture(set, 4000, 1024, true, &out, &len, &ec) == 0 && ec == 0) {
        printf("KDE will not ask again. To undo this: "
               "flatpak permission-remove kde-authorized remote-desktop ghostdesk\n");
    } else {
        fprintf(stderr, "Could not store the permission; KDE will ask as before.\n");
    }
    free(out);
}

/* The service asks, so that the desktop files the permission under GhostDesk. */
static int authorize_in_service(bool want_virtual) {
    char err[192] = {0};
    if (!gd_service_active()) {
        if (!gd_service_start(false, err, sizeof(err))) {
            fprintf(stderr, "The GhostDesk service did not start: %s\n", err);
            return 1;
        }
        for (int i = 0; i < 100; ++i) { /* until it listens */
            char *up = gd_local_http_req(GD_AUTHORIZE_PORT, "GET", "/api/status", NULL);
            if (up) {
                free(up);
                break;
            }
            usleep(100000);
        }
    }
    char *body = gd_local_http_req_wait(GD_AUTHORIZE_PORT, "POST", "/api/portal/authorize",
                                        want_virtual ? "{\"virtual\":true}" : "{\"virtual\":false}",
                                        GD_AUTHORIZE_WAIT_S);
    if (!body) {
        fprintf(stderr, "GhostDesk did not answer.\n");
        return 1;
    }
    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(body);
    if (!tr_jv_bool(tr_jv_get(root, "ok"), false)) {
        fprintf(stderr, "%s\n", tr_jv_str(tr_jv_get(root, "error"), "Authorization failed."));
        tr_json_free(root);
        return 1;
    }
    if (tr_jv_bool(tr_jv_get(root, "saved"), false)) {
        printf("Authorized desktop capture! Restore token saved.\n");
    } else {
        printf("Desktop session authorized (compositor did not return a persistent restore token).\n");
    }
    if (want_virtual && !tr_jv_bool(tr_jv_get(root, "virtual"), false)) {
        printf("Note: virtual display portal authorization skipped or unsupported by this compositor.\n");
    }
    tr_json_free(root);
    return 0;
}

static int authorize_here(bool want_virtual) {
    tr_portal_session_t *ps = tr_portal_phys_acquire(true);
    if (!ps) {
        fprintf(stderr, "Authorization cancelled or portal unavailable.\n");
        return 1;
    }
    bool has_combined_virtual = tr_portal_session_has_virtual_stream(ps);
    tr_portal_session_unref(ps);
    char tok[256] = {0};
    if (tr_portal_token_load(tok, sizeof(tok)) && tok[0]) {
        printf("Authorized desktop capture! Restore token saved.\n");
    } else {
        printf("Desktop session authorized (compositor did not return a persistent restore token).\n");
    }
    if (want_virtual && !has_combined_virtual) {
        printf("Requesting optional virtual/headless display permission...\n");
        fflush(stdout);
        tr_portal_session_t *vps = tr_portal_session_open_virtual(true);
        if (vps) {
            tr_portal_session_unref(vps);
            if (tr_portal_virtual_token_load(tok, sizeof(tok)) && tok[0]) {
                printf("Authorized virtual/headless capture! Restore token saved.\n");
            }
        } else {
            printf("Note: virtual display portal authorization skipped or unsupported by this compositor.\n");
        }
    }
    tr_portal_phys_close();
    return 0;
}

int gd_cmd_authorize(int argc, char **argv) {
    bool physical_only = false, force = false, preapprove = false;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--physical-only") == 0) physical_only = true;
        else if (strcmp(argv[i], "--force") == 0) force = true;
        else if (strcmp(argv[i], "--preapprove") == 0) preapprove = true;
    }
    ask_preapproval(preapprove);

    char vtok[256] = {0};
    bool want_virtual = !physical_only &&
                        (force || !tr_portal_virtual_token_load(vtok, sizeof(vtok)) || !vtok[0]);
    printf("Requesting one-time Wayland Remote Control permission for GhostDesk...\n"
           "In the popup, check 'Allow the application to do this without asking next time' and click Allow.\n");
    fflush(stdout);
    int rc = gd_service_usable() ? authorize_in_service(want_virtual) : authorize_here(want_virtual);
    if (rc == 0) {
        printf("Future SSH 'ghostdesk up' and '--headless' starts will reuse saved tokens without prompting.\n");
    }
    return rc;
}
