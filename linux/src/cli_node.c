#include "cli_commands.h"
#include "cli_nearby.h"
#include "tr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* `ghostdesk node on|off|relay on|off|check|status|log|traffic` (contracts R7, R18). */

static const char k_help[] =
    "Usage:\n"
    "  ghostdesk node [status]       On or off, space used, waiting messages, nodes in reach\n"
    "  ghostdesk node on|off         Keep and pass on sealed messages for others\n"
    "  ghostdesk node relay on|off   Relay calls for others\n"
    "  ghostdesk node check          Check what this computer can do\n"
    "  ghostdesk node traffic        What is being carried now\n"
    "  ghostdesk node log            What the node did\n"
    "Options:\n"
    "  --port <N>                    Port of the local host (default: 7442)\n";

static const char *item_label(const char *id) {
    if (strcmp(id, "disk") == 0) return "Storage";
    if (strcmp(id, "memory") == 0) return "Memory";
    if (strcmp(id, "metered") == 0) return "Unmetered";
    if (strcmp(id, "master") == 0) return "Master";
    if (strcmp(id, "uplink") == 0) return "Upload";
    if (strcmp(id, "program") == 0) return "Relay program";
    if (strcmp(id, "ports") == 0) return "Ports";
    return id;
}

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
    const tr_jv_t *chores = tr_jv_get(node, "chores");
    const tr_jv_t *listed = tr_jv_get(node, "listed");
    bool msg_on = tr_jv_bool(tr_jv_get(node, "on"), false);
    bool relay_on = tr_jv_bool(tr_jv_get(tr_jv_get(chores, "relay"), "on"), false);
    bool is_listed = tr_jv_bool(tr_jv_get(listed, "relay"), false) ||
                     tr_jv_bool(tr_jv_get(listed, "cache"), false);
    const tr_jv_t *score = tr_jv_get(listed, "score");
    printf("Node: %s\n", msg_on ? "on" : "off");
    printf("Messages: %s\n", msg_on ? "on" : "off");
    printf("Relay: %s\n", relay_on ? "on" : "off");
    if (is_listed && tr_jv_is_int(score)) {
        printf("Listed by the master: yes, %lld %%\n", (long long)tr_jv_i64(score, 0));
    } else {
        printf("Listed by the master: %s\n", is_listed ? "yes" : "no");
    }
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

static int run_check(uint16_t port) {
    tr_jv_t *start = gd_nearby_request(port, "POST", "/api/hub/node/check", "{}", false);
    if (!start) return 1;
    tr_json_free(start);
    for (int i = 0; i < 480; ++i) {
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/hub/state", NULL, false);
        if (!root) return 1;
        const tr_jv_t *chk = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "node"), "check");
        const char *st = tr_jv_str(tr_jv_get(chk, "state"), "none");
        if (strcmp(st, "running") != 0) {
            const tr_jv_t *items = tr_jv_get(chk, "items");
            for (size_t k = 0; k < tr_jv_len(items); ++k) {
                const tr_jv_t *it = tr_jv_at(items, k);
                printf("%s  %-14s  %s\n", tr_jv_bool(tr_jv_get(it, "ok"), false) ? "ok" : "no",
                       item_label(tr_jv_str(tr_jv_get(it, "id"), "")),
                       tr_jv_str(tr_jv_get(it, "value"), ""));
            }
            const char *tier = tr_jv_str(tr_jv_get(chk, "tier"), "none");
            const char *res = strcmp(tier, "full") == 0 ? "relay and messages" :
                              strcmp(tier, "cache") == 0 ? "messages only" : "not suitable";
            printf("Result: %s\n", res);
            bool done = strcmp(st, "done") == 0;
            tr_json_free(root);
            return done ? 0 : 1;
        }
        tr_json_free(root);
        usleep(250 * 1000);
    }
    fputs("The check did not finish in time.\n", stderr);
    return 1;
}

int gd_cmd_node(int argc, char **argv) {
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    const char *verb = NULL, *arg = NULL;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (!verb) {
            verb = argv[i];
        } else if (!arg) {
            arg = argv[i];
        } else {
            verb = "?";
        }
    }
    if (!verb) verb = "status";
    if (!arg && (strcmp(verb, "on") == 0 || strcmp(verb, "off") == 0)) {
        const bool on = verb[1] == 'n';
        if (!gd_nearby_act(port, "/api/hub/node/set", NULL, NULL, "on", on, false)) return 1;
        puts(on ? "This computer is a node now." : "This computer is no node now.");
        return 0;
    }
    if (strcmp(verb, "relay") == 0 && arg && (strcmp(arg, "on") == 0 || strcmp(arg, "off") == 0)) {
        const bool on = arg[1] == 'n';
        if (!gd_nearby_act(port, "/api/hub/node/set", NULL, NULL, "relay", on, false)) return 1;
        puts(on ? "This computer relays calls now." : "This computer stopped relaying calls.");
        return 0;
    }
    if (strcmp(verb, "check") == 0 && !arg) return run_check(port);
    if (strcmp(verb, "traffic") == 0 && !arg) {
        tr_jv_t *root = gd_nearby_request(port, "POST", "/api/hub/node/traffic", "{}", false);
        if (!root) return 1;
        const tr_jv_t *rows = tr_jv_get(root, "rows");
        size_t n = tr_jv_len(rows);
        if (!n) puts("Nothing is being carried.");
        else {
            printf("%-8s %-18s %-10s %-22s %10s %10s %s\n", "KIND", "PEER", "VIA", "LINK", "IN", "OUT", "STATUS");
            for (size_t i = 0; i < n; ++i) {
                const tr_jv_t *r = tr_jv_at(rows, i), *peer = tr_jv_get(r, "peer");
                const char *pn = tr_jv_str(tr_jv_get(peer, "name"), ""), *pc = tr_jv_str(tr_jv_get(peer, "code"), "");
                printf("%-8s %-18s %-10s %-22s %10lld %10lld %s\n", tr_jv_str(tr_jv_get(r, "kind"), ""),
                       pn[0] ? pn : pc, tr_jv_str(tr_jv_get(r, "via"), ""), tr_jv_str(tr_jv_get(r, "link"), ""),
                       (long long)tr_jv_i64(tr_jv_get(r, "in"), 0), (long long)tr_jv_i64(tr_jv_get(r, "out"), 0),
                       tr_jv_str(tr_jv_get(r, "status"), ""));
            }
        }
        tr_json_free(root);
        return 0;
    }
    if (arg || (strcmp(verb, "status") != 0 && strcmp(verb, "log") != 0)) {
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
