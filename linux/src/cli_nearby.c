#include "cli_commands.h"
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

static const char k_nearby_help[] =
    "Usage:\n"
    "  ghostdesk nearby [--json]            List nearby devices and waiting requests\n"
    "  ghostdesk nearby accept <transfer>   Accept a waiting request\n"
    "  ghostdesk nearby refuse <transfer>   Refuse a waiting request\n"
    "  ghostdesk nearby on|off              Show or hide this computer to nearby devices\n"
    "Options:\n"
    "  --port <N>                           Port of the local host (default: 7442)\n";

static const char k_send_help[] =
    "Usage:\n"
    "  ghostdesk send --to <name or code> <file>...\n"
    "Sends files to a nearby device, which is asked first. Stopping this command cancels.\n"
    "Options:\n"
    "  --to <name or code>  A device listed by 'ghostdesk nearby'\n"
    "  --notify             Also show a notification when sending cannot start\n"
    "  --port <N>           Port of the local host (default: 7442)\n"
    "  --                   Everything after this is a file\n";

static volatile sig_atomic_t g_interrupted = 0;

static void on_interrupt(int sig) {
    (void)sig;
    g_interrupted = 1;
}

/* ---- options and requests ---- */

static bool wants_help(int argc, char **argv) {
    for (int i = 0; i < argc && strcmp(argv[i], "--") != 0; ++i) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) return true;
    }
    return false;
}

static bool parse_port(const char *text, uint16_t *out) {
    char *end = NULL;
    long v = text ? strtol(text, &end, 10) : 0;
    if (!text || end == text || *end || v < 1 || v > 65535) {
        fprintf(stderr, "Invalid --port value\n");
        return false;
    }
    *out = (uint16_t)v;
    return true;
}

/* The parsed answer, or NULL after printing what went wrong (unless `quiet`). */
static tr_jv_t *request(uint16_t port, const char *method, const char *path, const char *body,
                        bool quiet) {
    char *text = gd_local_http_req(port, method, path, body);
    tr_jv_t *root = text ? tr_json_parse(text, strlen(text)) : NULL;
    free(text);
    const char *error = tr_jv_str(tr_jv_get(root, "error"), NULL);
    if (tr_jv_is_obj(root) && !error) return root;
    if (!quiet && error) {
        fprintf(stderr, "%s\n", error);
    } else if (!quiet) {
        fprintf(stderr, "GhostDesk is not running on port %u. Start it with: ghostdesk up\n",
                (unsigned)port);
    }
    tr_json_free(root);
    return NULL;
}

static bool act(uint16_t port, const char *path, const char *key, const char *transfer,
                const char *flag, bool value, bool quiet) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    if (key) tr_jb_kv_str(&jb, key, transfer);
    if (flag) tr_jb_kv_bool(&jb, flag, value);
    tr_jb_obj_end(&jb);
    char *body = tr_jb_take(&jb, NULL);
    tr_jv_t *root = body ? request(port, "POST", path, body, quiet) : NULL;
    free(body);
    bool ok = root != NULL;
    tr_json_free(root);
    return ok;
}

static const char *field(const tr_jv_t *obj, const char *key) {
    return tr_jv_str(tr_jv_get(obj, key), "");
}

/* A name chosen by another device. The result lasts for four more calls. */
static const char *shown(const tr_jv_t *obj, const char *key) {
    static char bufs[4][TR_NEARBY_DISPLAY_CAP];
    static size_t next;
    char *out = bufs[next++ % 4];
    tr_nearby_display_name(field(obj, key), out, sizeof(bufs[0]));
    return out;
}

/* Follows a code. */
static const char *via(const tr_jv_t *obj) {
    return strcmp(field(obj, "via"), "tailscale") == 0 ? " · Tailscale" : "";
}

/* ---- nearby ---- */

static void print_waiting(const tr_jv_t *t) {
    char size[24], heading[64], name[TR_NEARBY_DISPLAY_CAP];
    int64_t count = tr_jv_i64(tr_jv_get(t, "count"), 0);
    tr_nearby_size_text((uint64_t)tr_jv_i64(tr_jv_get(t, "total"), 0), size);
    tr_nearby_heading(count, heading);
    tr_nearby_quoted_name(field(t, "name"), name, sizeof(name));
    /* What the sender cannot choose comes first. */
    printf("  %s  %s\n    Code %s%s · %s · %s\n    %s", field(t, "id"), heading, field(t, "code"), via(t),
           size, name, shown(t, "file"));
    if (count > 1) printf(" and %lld more", (long long)count - 1);
    printf("\n");
}

static void print_list(const tr_jv_t *root) {
    const tr_jv_t *devices = tr_jv_get(root, "devices"), *transfers = tr_jv_get(root, "transfers");
    printf("This computer: %s, code %s, %s\n\n", field(root, "name"), field(root, "code"),
           tr_jv_bool(tr_jv_get(root, "visible"), false) ? "visible to nearby devices" : "hidden");
    puts(tr_jv_len(devices) ? "Devices:"
                            : "No devices found nearby.\n"
                              "Devices must be on the same Wi-Fi or Tailscale network.");
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        printf("  %s%s  %s (%s)\n", field(d, "code"), via(d), shown(d, "name"), field(d, "type"));
    }
    bool any = false;
    for (size_t i = 0; i < tr_jv_len(transfers); ++i) {
        const tr_jv_t *t = tr_jv_at(transfers, i);
        if (!tr_jv_bool(tr_jv_get(t, "incoming"), false) || strcmp(field(t, "state"), "waiting") != 0) {
            continue;
        }
        if (!any) printf("\nWaiting requests:\n");
        any = true;
        print_waiting(t);
    }
    if (any) printf("Answer with: ghostdesk nearby accept|refuse <transfer>\n");
}

int gd_cmd_nearby(int argc, char **argv) {
    if (wants_help(argc, argv)) {
        fputs(k_nearby_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    bool json = false;
    const char *words[2] = {NULL, NULL};
    int count = 0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (strcmp(argv[i], "--json") == 0) {
            json = true;
        } else if (argv[i][0] != '-' && count < 2) {
            words[count++] = argv[i];
        } else {
            count = 3;
            break;
        }
    }
    if (count == 0) {
        tr_jv_t *root = request(port, "GET", "/api/nearby", NULL, false);
        if (!root) return 1;
        char *text = json ? gd_local_http_req(port, "GET", "/api/nearby", NULL) : NULL;
        if (text) puts(text);
        if (!json) print_list(root);
        bool ok = text || !json;
        free(text);
        tr_json_free(root);
        return ok ? 0 : 1;
    }
    bool accept = count == 2 && strcmp(words[0], "accept") == 0;
    bool on = count == 1 && strcmp(words[0], "on") == 0;
    if (!json && (accept || (count == 2 && strcmp(words[0], "refuse") == 0))) {
        if (!act(port, "/api/nearby/answer", "transfer", words[1], "accept", accept, false)) return 1;
        puts(accept ? "Accepted. The files are saved in Downloads." : "Refused.");
        return 0;
    }
    if (!json && (on || (count == 1 && strcmp(words[0], "off") == 0))) {
        if (!act(port, "/api/nearby/visible", NULL, NULL, "visible", on, false)) return 1;
        puts(on ? "Nearby devices can see this computer."
                : "This computer is hidden from nearby devices.");
        return 0;
    }
    fputs(k_nearby_help, stderr);
    return 1;
}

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
    return strcasecmp(field(d, key), to) == 0 || strcasecmp(shown(d, key), to) == 0;
}

/* The only device that `to` means, or NULL after printing why there is none. */
static const tr_jv_t *find_device(const tr_jv_t *root, const char *to) {
    /* Something that looks like a code is never compared with names: any device
     * could call itself by another one's code. */
    const char *key = is_code(to) ? "code" : "name";
    const tr_jv_t *devices = tr_jv_get(root, "devices"), *found = NULL;
    size_t matches = 0;
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (!is_meant(d, key, to)) continue;
        found = d;
        matches++;
    }
    if (matches == 1) return found;
    if (matches == 0) {
        fprintf(stderr, "No nearby device is called \"%s\". See: ghostdesk nearby\n", to);
    } else {
        fprintf(stderr, "%zu nearby devices are called \"%s\". Use a code instead:\n", matches, to);
    }
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (is_meant(d, key, to)) {
            fprintf(stderr, "  %s%s  %s (%s)\n", field(d, "code"), via(d), shown(d, "name"),
                    field(d, "type"));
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
        if (strcmp(field(tr_jv_at(list, i), "id"), id) == 0) return tr_jv_at(list, i);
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
    struct sigaction sa = {.sa_handler = on_interrupt};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    bool terminal = isatty(STDOUT_FILENO), cancelled = false, line = false;
    for (int misses = 0; misses < 5; usleep(POLL_US)) {
        if (g_interrupted && !cancelled) {
            cancelled = true;
            (void)act(port, "/api/nearby/cancel", "transfer", id, NULL, false, true);
        }
        tr_jv_t *root = request(port, "GET", "/api/nearby?follow=1", NULL, true);
        const tr_jv_t *t = find_transfer(root, id);
        const char *state = field(t, "state");
        if (!t) {
            misses++;
        } else if (strcmp(state, "active") == 0) {
            misses = 0;
            if (terminal) print_progress(t);
            line = terminal;
        } else if (strcmp(state, "waiting") != 0) {
            bool done = strcmp(state, "done") == 0;
            if (line) printf("\r\033[K");
            fflush(stdout);
            fprintf(done ? stdout : stderr, "%s\n",
                    tr_nearby_outcome_text(false, state, field(t, "reason")));
            tr_json_free(root);
            return done ? 0 : 1;
        } else {
            misses = 0;
        }
        tr_json_free(root);
    }
    if (line) printf("\n");
    fflush(stdout);
    fprintf(stderr, "GhostDesk stopped answering, so the result is unknown.\n");
    return 1;
}

/* For a menu, whose user sees no terminal. Later results are reported by the host. The text
 * is fixed: nothing that another device or a file name could shape. */
static void notify_not_sent(const char *why) {
    const char *argv[] = {"notify-send", "-a", "GhostDesk", "--", "Files not sent", why, NULL};
    char *out = NULL;
    int code = -1;
    (void)tr_proc_capture(argv, 2000, 256, true, &out, NULL, &code);
    free(out);
}

int gd_cmd_send(int argc, char **argv) {
    if (wants_help(argc, argv)) {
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
            if (!parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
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

    tr_jv_t *root = request(port, "GET", "/api/nearby", NULL, false);
    if (!root) {
        if (notify) notify_not_sent("GhostDesk is not running.");
        return 1;
    }
    const tr_jv_t *device = find_device(root, to);
    char *body = device ? build_request(field(device, "id"), argv, count) : NULL;
    tr_jv_t *sent = body ? request(port, "POST", "/api/nearby/send", body, false) : NULL;
    if (!sent && notify) {
        notify_not_sent(!device ? "That device is no longer nearby."
                        : !body ? "Only files can be sent, not folders or links."
                                : "Check that the files can be read, then try again.");
    }
    free(body);
    int result = 1;
    if (sent) {
        printf("Asking %s, code %s, to accept %d file%s.\n", shown(device, "name"),
               field(device, "code"), count, count == 1 ? "" : "s");
        fflush(stdout);
        result = follow(port, field(sent, "transfer"));
    }
    tr_json_free(sent);
    tr_json_free(root);
    return result;
}
