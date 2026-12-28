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
#define SCAN_WAIT_S 6

/* Weak: the tests of this command link without the rest of the program. */
#pragma weak gd_cmd_find
#pragma weak gd_cmd_add

static const char k_nearby_help[] =
    "Usage:\n"
    "  ghostdesk nearby [--json]              List nearby devices and waiting requests\n"
    "  ghostdesk nearby scan                  Search every network now, then list\n"
    "  ghostdesk nearby find <username> <code> Look for a device over the internet\n"
    "  ghostdesk nearby add <code>            Find the person whose code this is ('ghostdesk code' prints yours)\n"
    "  ghostdesk nearby friends               List friends and requests to be friends\n"
    "  ghostdesk nearby friends accept|refuse <code>\n"
    "  ghostdesk nearby accept <request>      Accept files, or let a device control this computer\n"
    "  ghostdesk nearby refuse <request>      Refuse a waiting request\n"
    "  ghostdesk nearby pair <name or code>   Pair again with one of your devices\n"
    "  ghostdesk nearby unpair <name or code> Remove a paired device, also an absent one\n"
    "  ghostdesk nearby who everyone|paired|nobody\n"
    "                                         Who can see and reach this computer\n"
    "  ghostdesk nearby on|off                The same as who everyone and who nobody\n"
    "Options:\n"
    "  --port <N>                             Port of the local host (default: 7442)\n"
    "Devices with the same username and passkey pair by themselves: see 'ghostdesk account'.\n";

static const char k_send_help[] =
    "Usage:\n"
    "  ghostdesk send --to <name or code> <file>...\n"
    "Sends files to a nearby device, which is asked first. Stopping this command cancels.\n"
    "Options:\n"
    "  --to <name or code>  A device listed by 'ghostdesk nearby'\n"
    "  --notify             Also show a notification when sending cannot start\n"
    "  --port <N>           Port of the local host (default: 7442)\n"
    "  --                   Everything after this is a file\n";

volatile sig_atomic_t gd_nearby_interrupted = 0;

static void on_interrupt(int sig) {
    (void)sig;
    gd_nearby_interrupted = 1;
}

void gd_nearby_catch_signals(void) {
    struct sigaction sa = {.sa_handler = on_interrupt};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

/* ---- options and requests ---- */

bool gd_nearby_wants_help(int argc, char **argv) {
    for (int i = 0; i < argc && strcmp(argv[i], "--") != 0; ++i) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) return true;
    }
    return false;
}

bool gd_nearby_parse_port(const char *text, uint16_t *out) {
    char *end = NULL;
    long v = text ? strtol(text, &end, 10) : 0;
    if (!text || end == text || *end || v < 1 || v > 65535) {
        fprintf(stderr, "Invalid --port value\n");
        return false;
    }
    *out = (uint16_t)v;
    return true;
}

tr_jv_t *gd_nearby_request(uint16_t port, const char *method, const char *path, const char *body, bool quiet) {
    char *text = gd_local_http_req(port, method, path, body);
    tr_jv_t *root = text ? tr_json_parse(text, strlen(text)) : NULL;
    free(text);
    const char *error = tr_jv_str(tr_jv_get(root, "error"), NULL);
    if (tr_jv_is_obj(root) && !error) return root;
    if (!quiet && error) {
        fprintf(stderr, "%s\n", error);
    } else if (!quiet) {
        fprintf(stderr, "Lightsout is not running on port %u. Start it with: ghostdesk up\n",
                (unsigned)port);
    }
    tr_json_free(root);
    return NULL;
}

bool gd_nearby_act(uint16_t port, const char *path, const char *key, const char *id, const char *flag,
                   bool value, bool quiet) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    if (key) tr_jb_kv_str(&jb, key, id);
    if (flag) tr_jb_kv_bool(&jb, flag, value);
    tr_jb_obj_end(&jb);
    char *body = tr_jb_take(&jb, NULL);
    tr_jv_t *root = body ? gd_nearby_request(port, "POST", path, body, quiet) : NULL;
    free(body);
    bool ok = root != NULL;
    tr_json_free(root);
    return ok;
}

const char *gd_nearby_field(const tr_jv_t *obj, const char *key) {
    return tr_jv_str(tr_jv_get(obj, key), "");
}

const char *gd_nearby_shown(const tr_jv_t *obj, const char *key) {
    static char bufs[4][TR_NEARBY_DISPLAY_CAP];
    static size_t next;
    char *out = bufs[next++ % 4];
    tr_nearby_display_name(gd_nearby_field(obj, key), out, sizeof(bufs[0]));
    return out;
}

const char *gd_nearby_via(const tr_jv_t *obj) {
    if (strcmp(gd_nearby_field(obj, "via"), "reach") == 0 && gd_nearby_field(obj, "through")[0]) {
        static char through[16 + TR_NEARBY_DISPLAY_CAP];
        snprintf(through, sizeof(through), " · Through %s", gd_nearby_shown(obj, "through"));
        return through;
    }
    return strcmp(gd_nearby_field(obj, "via"), "tailscale") == 0 ? " · Tailscale" : "";
}

/* ---- nearby ---- */

static void print_waiting(const tr_jv_t *t) {
    char size[24], person[TR_NEARBY_PERSON_CAP];
    int64_t count = tr_jv_i64(tr_jv_get(t, "count"), 0);
    tr_nearby_size_text((uint64_t)tr_jv_i64(tr_jv_get(t, "total"), 0), size);
    gd_nearby_print_person(t, person);
    printf("  %s  %s wants to send %lld file%s\n    Device code %s%s · %s\n    %s", gd_nearby_field(t, "id"), person,
           (long long)count, count == 1 ? "" : "s", gd_nearby_field(t, "code"), gd_nearby_via(t), size,
           gd_nearby_shown(t, "file"));
    if (count > 1) printf(" and %lld more", (long long)count - 1);
    printf("\n");
}

static const char *reach_text(const tr_jv_t *root) {
    if (!tr_jv_bool(tr_jv_get(root, "visible"), false)) return "hidden";
    return strcmp(gd_nearby_field(root, "who"), "paired") == 0 ? "visible to paired devices only"
                                                              : "visible to nearby devices";
}

static void print_list(const tr_jv_t *root) {
    const tr_jv_t *devices = tr_jv_get(root, "devices"), *transfers = tr_jv_get(root, "transfers");
    const tr_jv_t *account = tr_jv_get(root, "account");
    printf("This computer: %s, code %s, %s", gd_nearby_field(root, "name"), gd_nearby_field(root, "code"),
           reach_text(root));
    if (tr_jv_is_obj(account)) printf(", username %s", gd_nearby_shown(account, "user"));
    printf("\n\n");
    gd_nearby_print_paired(root);
    if (!tr_jv_len(devices)) {
        puts("No devices found nearby.\nDevices need the same Wi-Fi or Tailscale network, or Bluetooth.");
    }
    bool others = false;
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        const tr_jv_t *d = tr_jv_at(devices, i);
        if (tr_jv_bool(tr_jv_get(d, "paired"), false)) continue; /* listed above */
        if (!others) puts("Other devices:");
        others = true;
        char person[TR_NEARBY_PERSON_CAP];
        gd_nearby_print_person(d, person);
        printf("  %s%s  %s (%s)\n", gd_nearby_field(d, "code"), gd_nearby_via(d), person, gd_nearby_field(d, "type"));
    }
    bool any = false;
    for (size_t i = 0; i < tr_jv_len(transfers); ++i) {
        const tr_jv_t *t = tr_jv_at(transfers, i);
        if (!tr_jv_bool(tr_jv_get(t, "incoming"), false) || strcmp(gd_nearby_field(t, "state"), "waiting") != 0) {
            continue;
        }
        if (!any) printf("\nWaiting requests:\n");
        any = true;
        print_waiting(t);
        gd_nearby_print_lookalike(root, t);
    }
    if (any) printf("Answer with: ghostdesk nearby accept|refuse <request>\n");
    gd_nearby_print_control(root);
}

/* Asks the host to search, waits for it and says what each network showed. */
static int scan(uint16_t port) {
    if (!gd_nearby_act(port, "/api/nearby/scan", NULL, NULL, NULL, false, false)) return 1;
    puts("Searching...");
    fflush(stdout);
    sleep(SCAN_WAIT_S);
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby", NULL, false);
    if (!root) return 1;
    const tr_jv_t *nets = tr_jv_get(root, "search");
    for (size_t i = 0; i < tr_jv_len(nets); ++i) {
        const tr_jv_t *s = tr_jv_at(nets, i);
        printf("%s (%s): beacon %lld, search %lld\n", gd_nearby_field(s, "net"), gd_nearby_field(s, "interface"),
               (long long)tr_jv_i64(tr_jv_get(s, "beacon"), 0), (long long)tr_jv_i64(tr_jv_get(s, "search"), 0));
    }
    puts("");
    print_list(root);
    tr_json_free(root);
    return 0;
}

/* `friends`, and `friends accept|refuse <code or name>`; the page's state says who is who. */
static int friends(uint16_t port, const char *verb, const char *to) {
    static const char *const lists[][2] = {{"friends", "Friends"}, {"asked", "Want to be friends"}, {"asks", "Asked"}};
    const bool accept = verb && strcmp(verb, "accept") == 0;
    if (verb && (!to || (!accept && strcmp(verb, "refuse") != 0))) {
        fputs(k_nearby_help, stderr);
        return 1;
    }
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/hub/state", NULL, false);
    if (!root) return 1;
    int result = 0;
    for (size_t k = 0; !verb && k < sizeof(lists) / sizeof(lists[0]); ++k) {
        const tr_jv_t *list = tr_jv_get(root, lists[k][0]);
        if (tr_jv_len(list)) printf("%s:\n", lists[k][1]);
        for (size_t i = 0; i < tr_jv_len(list); ++i) {
            const tr_jv_t *f = tr_jv_at(list, i);
            const bool user = gd_nearby_field(f, "user")[0] != '\0';
            printf("  %s  %s (%s)%s\n", gd_nearby_field(f, "code"), gd_nearby_shown(f, user ? "user" : "name"),
                   gd_nearby_shown(f, "name"), tr_jv_bool(tr_jv_get(f, "online"), false) ? " · online" : "");
        }
    }
    if (verb) {
        const tr_jv_t *found = gd_nearby_find(root, "asked", to);
        result = !found;
        if (found) {
            char body[128];
            snprintf(body, sizeof(body), "{\"op\":\"%s\",\"key\":\"%.32s\"}", verb, gd_nearby_field(found, "key"));
            tr_jv_t *done = gd_nearby_request(port, "POST", "/api/hub/friend", body, false);
            result = !done;
            tr_json_free(done);
            if (!result) puts(accept ? "You are friends now." : "Refused.");
        }
    }
    tr_json_free(root);
    return result;
}

int gd_cmd_nearby(int argc, char **argv) {
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_nearby_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    bool json = false;
    const char *words[3] = {NULL, NULL, NULL};
    int count = 0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (strcmp(argv[i], "--json") == 0) {
            json = true;
        } else if (argv[i][0] != '-' && count < 3) {
            words[count++] = argv[i];
        } else {
            count = 4;
            break;
        }
    }
    if (count > 0 && count < 4 && strcmp(words[0], "passkey") == 0) { /* of 1.9 */
        fprintf(stderr, "Use: ghostdesk account set <username>\n");
        return 2;
    }
    if (count == 0) {
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby", NULL, false);
        if (!root) return 1;
        char *text = json ? gd_local_http_req(port, "GET", "/api/nearby", NULL) : NULL;
        if (text) puts(text);
        if (!json) print_list(root);
        bool ok = text || !json;
        free(text);
        tr_json_free(root);
        return ok ? 0 : 1;
    }
    if (gd_cmd_find && !json && count == 3 && strcmp(words[0], "find") == 0) return gd_cmd_find(port, words[1], words[2]);
    if (gd_cmd_add && !json && count == 2 && strcmp(words[0], "add") == 0) return gd_cmd_add(port, words[1]);
    if (!json && count <= 3 && strcmp(words[0], "friends") == 0) return friends(port, words[1], words[2]);
    const char *verb = !json && count < 3 ? words[0] : "", *what = count == 2 ? words[1] : NULL;
    if (!what && strcmp(verb, "scan") == 0) return scan(port);
    if (what && strcmp(verb, "pair") == 0) return gd_nearby_pair(port, what);
    bool accept = strcmp(verb, "accept") == 0;
    if (what && (accept || strcmp(verb, "refuse") == 0)) {
        int result = 1;
        if (gd_nearby_answer_control(port, what, accept, &result)) return result;
        if (!gd_nearby_act(port, "/api/nearby/answer", "transfer", what, "accept", accept, false)) return 1;
        puts(accept ? "Accepted. The files are saved in Downloads." : "Refused.");
        return 0;
    }
    if (what && strcmp(verb, "unpair") == 0) return gd_nearby_unpair(port, what);
    if (what && strcmp(verb, "who") == 0) return gd_nearby_set_who(port, what);
    if (!what && strcmp(verb, "on") == 0) return gd_nearby_set_who(port, "everyone");
    if (!what && strcmp(verb, "off") == 0) return gd_nearby_set_who(port, "nobody");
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
    bool terminal = isatty(STDOUT_FILENO), cancelled = false, line = false;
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
