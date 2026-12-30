#include "cli_commands.h"
#include "cli_nearby.h"
#include "nearby/tr_nearby_text.h"
#include "tr_json.h"
#include "tr_proc.h"

#include <ctype.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define POLL_US 300000

static const char k_send_help[] =
    "Usage:\n"
    "  ghostdesk send --to <name or code> <file>...\n"
    "Sends files to a nearby device, which is asked first. Stopping this command cancels.\n"
    "Options:\n"
    "  --to <name or code>  A device listed by 'ghostdesk nearby'\n"
    "  --notify             Also show a notification when sending cannot start\n"
    "  --port <N>           Port of the local host (default: 7442)\n"
    "  --                   Everything after this is a file\n";

/* ---- send ---- */

/* XXXX-XXXX-XXXX-XXXX */
static bool is_code(const char *s) {
    if (strlen(s) != 19) return false;
    for (int i = 0; i < 19; ++i) {
        if (i % 5 == 4 ? s[i] != '-' : !isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

/* Names are compared as people see them too, so one with hidden characters cannot
 * stand beside the name it imitates: both match, and only the code will do. */
static bool is_meant(const tr_jv_t *d, const char *key, const char *to) {
    return strcasecmp(gd_nearby_field(d, key), to) == 0 || strcasecmp(gd_nearby_shown(d, key), to) == 0;
}

const tr_jv_t *gd_nearby_find(const tr_jv_t *root, const char *list, const char *to) {
    /* Something that looks like a code is never compared with names: any device
     * could call itself by another one's code. */
    const char *key = is_code(to) ? "code" : "name";
    const tr_jv_t *devices = tr_jv_get(root, list), *found = NULL;
    size_t matches = 0;
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (!is_meant(d, key, to)) continue;
        found = d;
        matches++;
    }
    if (matches == 1) return found;
    const char *kind = strcmp(list, "devices") == 0 ? "nearby" : strcmp(list, "asked") == 0 ? "asking" : "paired";
    if (matches == 0) {
        fprintf(stderr, "No %s device is called \"%s\". See: ghostdesk nearby\n", kind, to);
    } else {
        fprintf(stderr, "%zu %s devices are called \"%s\". Use a code instead:\n", matches, kind, to);
    }
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (is_meant(d, key, to)) {
            fprintf(stderr, "  %s%s  %s (%s)\n", gd_nearby_field(d, "code"), gd_nearby_via(d), gd_nearby_shown(d, "name"),
                    gd_nearby_field(d, "type"));
        }
    }
    return NULL;
}

/* {"id", "files"} with full paths; NULL after printing which file is the problem. */
static char *build_request(const char *id, char *const *files, int count) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", id);
    tr_jb_kv_arr_begin(&jb, "files");
    for (int i = 0; i < count; ++i) {
        char path[PATH_MAX];
        struct stat st;
        /* realpath() would follow a link that the host refuses to send. */
        if (lstat(files[i], &st) != 0 || S_ISLNK(st.st_mode) || !realpath(files[i], path)) {
            fprintf(stderr, "%s is not a file that can be sent.\n", files[i]);
            tr_jb_free(&jb);
            return NULL;
        }
        tr_jb_str(&jb, path);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

static const tr_jv_t *find_transfer(const tr_jv_t *root, const char *id) {
    const tr_jv_t *list = tr_jv_get(root, "transfers");
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        if (strcmp(gd_nearby_field(tr_jv_at(list, i), "id"), id) == 0) return tr_jv_at(list, i);
    }
    return NULL;
}

static void print_progress(const tr_jv_t *t) {
    char done_text[24], total_text[24];
    uint64_t done = (uint64_t)tr_jv_i64(tr_jv_get(t, "done"), 0);
    uint64_t total = (uint64_t)tr_jv_i64(tr_jv_get(t, "total"), 0);
    tr_nearby_size_text(done, done_text);
    tr_nearby_size_text(total, total_text);
    printf("\r\033[K%u%%  %s of %s", total ? (unsigned)(done * 100 / total) : 100u, done_text,
           total_text);
    fflush(stdout);
}

/* Follows the transfer to its end. */
static int follow(uint16_t port, const char *id) {
    gd_nearby_catch_signals();
    bool terminal = isatty(STDOUT_FILENO), cancelled = false, line = false, told = false;
    for (int misses = 0; misses < 5; usleep(POLL_US)) {
        if (gd_nearby_interrupted && !cancelled) {
            cancelled = true;
            (void)gd_nearby_act(port, "/api/nearby/cancel", "transfer", id, NULL, false, true);
        }
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
        const tr_jv_t *t = find_transfer(root, id);
        const char *state = gd_nearby_field(t, "state");
        if (!t) {
            misses++;
        } else if (strcmp(state, "active") == 0) {
            misses = 0;
            if (terminal) print_progress(t);
            line = terminal;
            told = false;
        } else if (strcmp(state, "paused") == 0) { /* it goes on by itself; this command keeps following */
            misses = 0;
            if (line) printf("\n");
            line = false;
            if (!told) puts(gd_nearby_field(t, "by")[0] ? "Paused." : "The connection was lost. Trying again...");
            told = true;
            fflush(stdout);
        } else if (strcmp(state, "waiting") != 0) {
            bool done = strcmp(state, "done") == 0;
            if (line) printf("\r\033[K");
            fflush(stdout);
            fprintf(done ? stdout : stderr, "%s\n",
                    tr_nearby_outcome_text(false, state, gd_nearby_field(t, "reason")));
            tr_json_free(root);
            return done ? 0 : 1;
        } else {
            misses = 0;
        }
        tr_json_free(root);
    }
    if (line) printf("\n");
    fflush(stdout);
    fprintf(stderr, "Lightsout stopped answering, so the result is unknown.\n");
    return 1;
}

/* For a menu, whose user sees no terminal. Later results are reported by the host. The text
 * is fixed: nothing that another device or a file name could shape. */
static void notify_not_sent(const char *why) {
    const char *argv[] = {"notify-send", "-a", "Lightsout", "--", "Files not sent", why, NULL};
    char *out = NULL;
    int code = -1;
    (void)tr_proc_capture(argv, 2000, 256, true, &out, NULL, &code);
    free(out);
}

int gd_cmd_send(int argc, char **argv) {
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_send_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    const char *to = NULL;
    bool options = true, valid = true, notify = false;
    int count = 0; /* files, gathered at the start of argv */
    for (int i = 0; i < argc && valid; ++i) {
        if (options && strcmp(argv[i], "--") == 0) {
            options = false;
        } else if (options && strcmp(argv[i], "--notify") == 0) {
            notify = true;
        } else if (options && strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (options && strcmp(argv[i], "--to") == 0) {
            valid = i + 1 < argc;
            if (valid) to = argv[++i];
        } else if (options && argv[i][0] == '-') {
            valid = false;
        } else {
            argv[count++] = argv[i];
        }
    }
    if (!valid || !to || !to[0] || count == 0) {
        fputs(k_send_help, stderr);
        return 1;
    }

    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby", NULL, false);
    if (!root) {
        if (notify) notify_not_sent("Lightsout is not running.");
        return 1;
    }
    const tr_jv_t *device = gd_nearby_find(root, "devices", to);
    char *body = device ? build_request(gd_nearby_field(device, "id"), argv, count) : NULL;
    tr_jv_t *sent = body ? gd_nearby_request(port, "POST", "/api/nearby/send", body, false) : NULL;
    if (!sent && notify) {
        notify_not_sent(!device ? "That device is no longer nearby."
                        : !body ? "Only files can be sent, not folders or links."
                                : "Check that the files can be read, then try again.");
    }
    free(body);
    int result = 1;
    if (sent) {
        printf("Asking %s, code %s, to accept %d file%s.\n", gd_nearby_shown(device, "name"),
               gd_nearby_field(device, "code"), count, count == 1 ? "" : "s");
        fflush(stdout);
        result = follow(port, gd_nearby_field(sent, "transfer"));
    }
    tr_json_free(sent);
    tr_json_free(root);
    return result;
}
