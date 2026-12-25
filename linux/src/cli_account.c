#include "cli_commands.h"
#include "cli_nearby.h"
#include "nearby/tr_nearby_text.h"
#include "tr_proc.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define PASSKEY_CAP 512 /* more than 64 characters need */
#define POLL_US 300000

static const char k_account_help[] =
    "Usage:\n"
    "  ghostdesk account                      Show the username of your devices\n"
    "  ghostdesk account set <username>       Set username and passkey; devices with the same pair by themselves\n"
    "  ghostdesk account remove               Forget them, and unpair every device\n"
    "Options:\n"
    "  --port <N>                             Port of the local host (default: 7442)\n"
    "The passkey is typed when asked for, or read from standard input.\n";

static const char k_connect_help[] =
    "Usage:\n"
    "  ghostdesk connect <name or code>       Control a nearby computer; its owner is asked unless it is yours\n"
    "Options:\n"
    "  --port <N>                             Port of the local host (default: 7442)\n";

/* Reads one line without showing it on a terminal. The caller wipes `out`. */
static bool read_secret(const char *prompt, char out[PASSKEY_CAP]) {
    struct termios before, quiet;
    bool terminal = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &before) == 0;
    struct sigaction ignore = {.sa_handler = SIG_IGN}, stop;
    size_t len = 0;
    bool ended = false, fits = true;
    if (terminal) {
        /* Whatever ends this command must not leave the terminal silent. */
        gd_nearby_catch_signals();
        sigaction(SIGTSTP, &ignore, &stop);
        quiet = before;
        quiet.c_lflag &= ~(tcflag_t)ECHO;
        quiet.c_lflag |= ECHONL;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet) != 0) {
            sigaction(SIGTSTP, &stop, NULL);
            fprintf(stderr, "The passkey cannot be hidden on this terminal.\n");
            return false;
        }
        fputs(prompt, stderr);
    }
    while (!ended && !gd_nearby_interrupted) {
        char c;
        ssize_t n = read(STDIN_FILENO, &c, 1);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || c == '\n') {
            ended = true;
        } else if (c == '\0' || len + 1 >= PASSKEY_CAP) {
            fits = false;
        } else {
            out[len++] = c;
        }
    }
    if (len > 0 && out[len - 1] == '\r') len--;
    out[len] = '\0';
    if (terminal) {
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &before);
        sigaction(SIGTSTP, &stop, NULL);
    }
    if (gd_nearby_interrupted) return false;
    if (!fits || len == 0) {
        fprintf(stderr, "%s\n", fits ? "No passkey was given." : "A passkey needs 8 to 64 characters.");
        return false;
    }
    return true;
}

/* Posts {"user", "passkey"} and wipes the text of the request. */
static bool post_account(uint16_t port, const char *user, const char *passkey) {
    tr_jb_t jb;
    tr_jb_init(&jb, PASSKEY_CAP * 6 + 512); /* never grows, which would leave copies behind */
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "user", user);
    tr_jb_kv_str(&jb, "passkey", passkey);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *body = tr_jb_take(&jb, &len);
    tr_jv_t *root = body ? gd_nearby_request(port, "POST", "/api/nearby/account", body, false) : NULL;
    if (body) explicit_bzero(body, len);
    free(body);
    tr_json_free(root);
    return root != NULL;
}

static int set_account(uint16_t port, const char *user) {
    if (strlen(user) > 200) {
        fprintf(stderr, "A username needs 2 to 32 characters.\n");
        return 1;
    }
    char passkey[PASSKEY_CAP], again[PASSKEY_CAP] = "";
    bool ok = read_secret("Passkey: ", passkey);
    /* From a pipe there is nothing to mistype. */
    if (ok && isatty(STDIN_FILENO)) {
        ok = read_secret("The same again: ", again);
        if (ok && strcmp(passkey, again) != 0) {
            fprintf(stderr, "The two passkeys differ. Nothing was changed.\n");
            ok = false;
        }
    }
    ok = ok && post_account(port, user, passkey);
    explicit_bzero(passkey, sizeof(passkey));
    explicit_bzero(again, sizeof(again));
    if (ok) puts("Saved. Devices with the same username and passkey pair by themselves.");
    return ok ? 0 : 1;
}

static int show_account(uint16_t port) {
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, false);
    if (!root) return 1;
    const tr_jv_t *account = tr_jv_get(root, "account");
    if (tr_jv_is_obj(account)) printf("Username: %s\n", gd_nearby_shown(account, "user"));
    else puts("No username and passkey are set. Set them with: ghostdesk account set <username>");
    tr_json_free(root);
    return 0;
}

int gd_cmd_account(int argc, char **argv) {
    uint16_t port = 7442;
    const char *words[2] = {NULL, NULL};
    int count = 0;
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_account_help, stdout);
        return 0;
    }
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (argv[i][0] != '-' && count < 2) {
            words[count++] = argv[i];
        } else {
            count = 3;
            break;
        }
    }
    if (count == 0) return show_account(port);
    if (count == 2 && strcmp(words[0], "set") == 0) return set_account(port, words[1]);
    if (count == 1 && strcmp(words[0], "remove") == 0) {
        tr_jv_t *root = gd_nearby_request(port, "POST", "/api/nearby/account", "{\"user\":null}", false);
        if (root) puts("Removed. Your devices are no longer paired with this computer.");
        tr_json_free(root);
        return root ? 0 : 1;
    }
    fputs(k_account_help, stderr);
    return 1;
}

/* ---- connect ---- */

static void open_url(const char *url) {
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) return;
    const char *argv[] = {"xdg-open", url, NULL};
    (void)tr_proc_spawn_detached(argv, NULL);
}

/* One look at the request: the exit code, or -1 while it goes on. */
static int look(const tr_jv_t *a) {
    const char *state = gd_nearby_field(a, "state");
    if (strcmp(state, "waiting") == 0) return -1;
    if (strcmp(state, "granted") != 0) {
        fflush(stdout);
        fprintf(stderr, "%s\n", tr_nearby_access_failure_text(gd_nearby_field(a, "reason")));
        return 1;
    }
    puts(gd_nearby_field(a, "url"));
    fflush(stdout);
    open_url(gd_nearby_field(a, "url"));
    return 0;
}

static int follow(uint16_t port, const char *id) {
    gd_nearby_catch_signals();
    bool cancelled = false;
    for (int misses = 0; misses < 5; usleep(POLL_US)) {
        if (gd_nearby_interrupted && !cancelled) {
            cancelled = true;
            (void)gd_nearby_act(port, "/api/nearby/access-cancel", "access", id, NULL, false, true);
        }
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
        const tr_jv_t *list = tr_jv_get(root, "access"), *a = NULL;
        for (size_t i = 0; i < tr_jv_len(list) && !a; ++i) {
            if (strcmp(gd_nearby_field(tr_jv_at(list, i), "id"), id) == 0) a = tr_jv_at(list, i);
        }
        misses = a ? 0 : misses + 1;
        int result = a ? look(a) : -1;
        tr_json_free(root);
        if (result >= 0) return result;
    }
    fprintf(stderr, "GhostDesk stopped answering, so the result is unknown.\n");
    return 1;
}

int gd_cmd_connect(int argc, char **argv) {
    uint16_t port = 7442;
    const char *to = NULL;
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_connect_help, stdout);
        return 0;
    }
    bool valid = true;
    for (int i = 0; i < argc && valid; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (argv[i][0] != '-' && !to) {
            to = argv[i];
        } else {
            valid = false;
        }
    }
    if (!valid || !to) {
        fputs(k_connect_help, stderr);
        return 1;
    }
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby", NULL, false);
    const tr_jv_t *device = root ? gd_nearby_find(root, "devices", to) : NULL;
    tr_jv_t *started = NULL;
    if (device) {
        tr_jb_t jb;
        tr_jb_init(&jb, 64);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", gd_nearby_field(device, "id"));
        tr_jb_obj_end(&jb);
        char *body = tr_jb_take(&jb, NULL);
        started = body ? gd_nearby_request(port, "POST", "/api/nearby/connect", body, false) : NULL;
        free(body);
    }
    int result = 1;
    if (started) {
        fprintf(stderr, "Asking %s, code %s.\n", gd_nearby_shown(device, "name"), gd_nearby_field(device, "code"));
        result = follow(port, gd_nearby_field(started, "access"));
    }
    tr_json_free(started);
    tr_json_free(root);
    return result;
}
