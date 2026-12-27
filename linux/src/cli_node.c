#include "cli_commands.h"
#include "cli_nearby.h"
#include "tr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* `ghostdesk node on|off|status|log`: this computer keeps sealed messages for others (R7). */

static const char k_help[] =
    "Usage:\n"
    "  ghostdesk node [status]   On or off, space used, waiting messages, nodes in reach\n"
    "  ghostdesk node on|off     Keep and pass on sealed messages for others\n"
    "  ghostdesk node log        What the node did\n"
    "Options:\n"
    "  --port <N>                Port of the local host (default: 7442)\n";

static void print_log(const tr_jv_t *log) {
    for (size_t i = 0; i < tr_jv_len(log); ++i) {
        const tr_jv_t *e = tr_jv_at(log, i);
        time_t at = (time_t)(tr_jv_i64(tr_jv_get(e, "at"), 0) / 1000);
        struct tm tm;
        char when[24] = "";
        if (localtime_r(&at, &tm)) (void)strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
        printf("%s  %-9s", when, gd_nearby_shown(e, "ev"));
        if (tr_jv_get(e, "job")) printf("  job %s", gd_nearby_shown(e, "job"));
        if (tr_jv_get(e, "device")) printf("  %s", gd_nearby_shown(e, "device"));
        if (tr_jv_get(e, "why")) printf("  %s", gd_nearby_shown(e, "why"));
        if (tr_jv_get(e, "size")) printf("  %lld B", (long long)tr_jv_i64(tr_jv_get(e, "size"), 0));
        printf("\n");
    }
}

static void print_status(const tr_jv_t *node) {
    printf("Node: %s\n", tr_jv_bool(tr_jv_get(node, "on"), false) ? "on" : "off");
    printf("Space: %.1f of %lld MiB\n", (double)tr_jv_i64(tr_jv_get(node, "used"), 0) / (1024 * 1024),
           (long long)tr_jv_i64(tr_jv_get(node, "limit"), 0));
    printf("Waiting messages: %lld (own: %lld)\n", (long long)tr_jv_i64(tr_jv_get(node, "jobs"), 0),
           (long long)tr_jv_i64(tr_jv_get(node, "mine"), 0));
    const tr_jv_t *nodes = tr_jv_get(node, "nodes");
    size_t online = 0;
    for (size_t i = 0; i < tr_jv_len(nodes); ++i) online += tr_jv_bool(tr_jv_get(tr_jv_at(nodes, i), "online"), false);
    printf("Nodes in reach: %zu\n", online);
    for (size_t i = 0; i < tr_jv_len(nodes); ++i) {
        const tr_jv_t *d = tr_jv_at(nodes, i);
        if (tr_jv_bool(tr_jv_get(d, "online"), false)) printf("  %s\n", gd_nearby_shown(d, "name"));
    }
}

int gd_cmd_node(int argc, char **argv) {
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
        if (!gd_nearby_act(port, "/api/hub/node/set", NULL, NULL, "on", on, false)) return 1;
        puts(on ? "This computer is a node now." : "This computer is no node now.");
        return 0;
    }
    if (strcmp(verb, "status") != 0 && strcmp(verb, "log") != 0) {
        fputs(k_help, stderr);
        return 1;
    }
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/hub/state", NULL, false);
    if (!root) return 1;
    const tr_jv_t *node = tr_jv_get(tr_jv_get(root, "services"), "node");
    int result = tr_jv_is_obj(node) ? 0 : 1;
    if (result) fputs("The node is not available.\n", stderr);
    else if (verb[0] == 'l') print_log(tr_jv_get(node, "log"));
    else print_status(node);
    tr_json_free(root);
    return result;
}
