#include "cli_commands.h"
#include "cli_nearby.h"
#include "tr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* `ghostdesk internet on|off|status`, `ghostdesk nearby find` (R6) and the code of R13. */

#define FIND_WAIT_S 25 /* the host gives up after 18 s */

/* The answer of a `net` action, or NULL after printing why there is none. */
static tr_jv_t *ask_net(uint16_t port, const char *action, const char *body) {
    char path[64];
    snprintf(path, sizeof(path), "/api/hub/net/%s", action);
    char *text = body ? gd_local_http_req_wait(port, "POST", path, body, FIND_WAIT_S) : NULL;
    tr_jv_t *root = text ? tr_json_parse(text, strlen(text)) : NULL;
    free(text);
    const char *error = tr_jv_str(tr_jv_get(root, "error"), NULL);
    if (tr_jv_is_obj(root) && !error) return root;
    if (error) fprintf(stderr, "%s\n", error);
    else fprintf(stderr, "Lightsout is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
    tr_json_free(root);
    return NULL;
}

int gd_cmd_person_code(uint16_t port) {
    tr_jv_t *root = ask_net(port, "code", "{}");
    if (!root) return 1;
    printf("Your code:     %s\n", gd_nearby_field(root, "text"));
    tr_json_free(root);
    return 0;
}

int gd_cmd_add(uint16_t port, const char *code) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "text", code);
    tr_jb_obj_end(&jb);
    char *body = tr_jb_take(&jb, NULL);
    tr_jv_t *root = ask_net(port, "open", body);
    free(body);
    if (!root) return 1;
    const tr_jv_t *found = tr_jv_get(root, "found");
    const char *name = gd_nearby_shown(found, gd_nearby_field(found, "user")[0] ? "user" : "name");
    if (tr_jv_bool(tr_jv_get(root, "friends"), false)) {
        printf("You and %s are friends now.\n", name);
    } else if (tr_jv_get(root, "friends")) {
        printf("Asked %s to be your friend.\n", name);
    } else {
        printf("Found: %s (%s)\nDevice id: %s\n", gd_nearby_shown(found, "name"), gd_nearby_shown(found, "user"),
               gd_nearby_field(found, "id"));
        if (strcmp(gd_nearby_field(found, "relation"), "friend") != 0) {
            puts("Ask to be friends in the Lightsout window.");
        }
    }
    tr_json_free(root);
    return 0;
}

static const char k_help[] =
    "Usage:\n"
    "  ghostdesk internet [status]   On or off, and how it is connected\n"
    "  ghostdesk internet on|off     Let people who know your username and device code reach you\n"
    "Options:\n"
    "  --port <N>                    Port of the local host (default: 7442)\n"
    "To look for somebody: ghostdesk nearby find <username> <code>\n";

static void print_dir_nodes(const tr_jv_t *arr, const char *title, const char *name_key) {
    size_t n = tr_jv_len(arr);
    if (!n) {
        printf("%s: none\n", title);
        return;
    }
    printf("%s, closest first:\n", title);
    for (size_t i = 0; i < n; ++i) {
        const tr_jv_t *item = tr_jv_at(arr, i);
        const char *name = gd_nearby_field(item, name_key);
        if (!name[0]) name = gd_nearby_field(item, "id");
        const char *reg = gd_nearby_field(item, "region");
        const tr_jv_t *rtt = tr_jv_get(item, "rtt");
        if (tr_jv_is_int(rtt) && tr_jv_i64(rtt, -1) >= 0) {
            printf("  %s  %s  %lld ms\n", name, reg, (long long)tr_jv_i64(rtt, 0));
        } else {
            printf("  %s  %s  no answer\n", name, reg);
        }
    }
}

static void print_status(const tr_jv_t *net) {
    printf("Reach me over the internet: %s\n", tr_jv_bool(tr_jv_get(net, "on"), false) ? "on" : "off");
    if (!tr_jv_bool(tr_jv_get(net, "on"), false)) return;
    printf("State: %s\nRelays connected: %lld\nDHT: %s\n", gd_nearby_field(net, "state"),
           (long long)tr_jv_i64(tr_jv_get(net, "relays"), 0), tr_jv_bool(tr_jv_get(net, "dht"), false) ? "yes" : "no");
    if (gd_nearby_field(net, "nat")[0]) printf("Router: %s\n", gd_nearby_field(net, "nat"));
    const tr_jv_t *dir = tr_jv_get(net, "directory");
    if (!tr_jv_is_obj(dir)) return;
    const tr_jv_t *src = tr_jv_get(dir, "source");
    if (tr_jv_is_obj(src)) printf("Master: %s (%s)\n", gd_nearby_field(src, "id"), gd_nearby_field(src, "region"));
    else puts("Master: none online");
    print_dir_nodes(tr_jv_get(dir, "relays"), "Relays", "endpoint");
    print_dir_nodes(tr_jv_get(dir, "caches"), "Message nodes", "id");
}

int gd_cmd_internet(int argc, char **argv) {
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    const char *verb = NULL;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (!verb) {
            verb = argv[i];
        } else {
            verb = "?";
        }
    }
    if (!verb) verb = "status";
    if (strcmp(verb, "on") == 0 || strcmp(verb, "off") == 0) {
        const bool on = verb[1] == 'n';
        if (!gd_nearby_act(port, "/api/hub/net/set", NULL, NULL, "on", on, false)) return 1;
        puts(on ? "People with your username and device code can reach this computer."
                : "Nothing goes over the internet for finding any more.");
        return 0;
    }
    if (strcmp(verb, "status") != 0) {
        fputs(k_help, stderr);
        return 1;
    }
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/hub/state", NULL, false);
    if (!root) return 1;
    const tr_jv_t *net = tr_jv_get(tr_jv_get(root, "services"), "net");
    int result = tr_jv_is_obj(net) ? 0 : 1;
    if (result) fputs("This is not available.\n", stderr);
    else print_status(net);
    tr_json_free(root);
    return result;
}

int gd_cmd_find(uint16_t port, const char *user, const char *code) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "user", user);
    tr_jb_kv_str(&jb, "code", code);
    tr_jb_obj_end(&jb);
    char *body = tr_jb_take(&jb, NULL);
    char *text = body ? gd_local_http_req_wait(port, "POST", "/api/hub/net/find", body, FIND_WAIT_S) : NULL;
    free(body);
    tr_jv_t *root = text ? tr_json_parse(text, strlen(text)) : NULL;
    free(text);
    const tr_jv_t *found = tr_jv_get(root, "found");
    const char *error = tr_jv_str(tr_jv_get(root, "error"), NULL);
    if (tr_jv_is_obj(found)) {
        printf("Found: %s (%s)\nDevice id: %s\n", gd_nearby_shown(found, "name"), gd_nearby_shown(found, "user"),
               gd_nearby_field(found, "id"));
    } else if (error) {
        fprintf(stderr, "%s\n", error);
    } else {
        fprintf(stderr, "Lightsout is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
    }
    int result = tr_jv_is_obj(found) ? 0 : 1;
    tr_json_free(root);
    return result;
}
