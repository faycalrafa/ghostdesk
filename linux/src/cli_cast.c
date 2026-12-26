#include "cli_commands.h"
#include "cli_nearby.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define POLL_US 300000
#define WAIT_MS 120000 /* a friend has a minute to say yes, a web page half of one to be read */

static const char k_help[] =
    "Usage:\n"
    "  ghostdesk cast <device name or code> <file or address>\n"
    "                       Play a local video, song or picture, or an online video, there\n"
    "  ghostdesk cast stop  End the cast\n"
    "Options:\n"
    "  --port <N>           Port of the local host (default: 7442)\n";

/* The state of the cast within the whole state, which is kept in *root. */
static const tr_jv_t *cast_state(uint16_t port, tr_jv_t **root) {
    tr_json_free(*root);
    *root = gd_nearby_request(port, "GET", "/api/hub/state?since=0", NULL, false);
    return *root ? tr_jv_get(tr_jv_get(*root, "services"), "cast") : NULL;
}

/* Waits until the device shows the cast or it is clear why not. */
static int follow(uint16_t port, const char *name) {
    tr_jv_t *root = NULL;
    int result = 1;
    for (int waited = 0;; waited += POLL_US / 1000) {
        const tr_jv_t *cast = cast_state(port, &root);
        if (!cast) break;
        const char *phase = gd_nearby_field(cast, "phase");
        const tr_jv_t *r = tr_jv_at(tr_jv_get(cast, "receivers"), 0);
        const char *state = gd_nearby_field(r, "state");
        if (strcmp(phase, "casting") == 0 && state[0] && strcmp(state, "opening") != 0 &&
            strcmp(state, "closed") != 0) {
            printf("Casting %s to %s. End it with: ghostdesk cast stop\n", gd_nearby_shown(cast, "title"), name);
            result = 0;
            break;
        }
        if (strcmp(phase, "failed") == 0 || strcmp(phase, "ended") == 0) {
            const char *error = gd_nearby_field(cast, "error");
            if (!error[0]) error = gd_nearby_field(r, "error");
            fprintf(stderr, "%s\n", error[0] ? error : "The cast has ended.");
            break;
        }
        if (waited >= WAIT_MS) {
            printf("Still waiting for %s. 'ghostdesk cast stop' gives up.\n", name);
            result = 0;
            break;
        }
        usleep(POLL_US);
    }
    tr_json_free(root);
    return result;
}

static int cast(uint16_t port, const char *to, const char *what) {
    char path[PATH_MAX];
    if (!strstr(what, "://")) { /* the host reads it, from its own folder */
        if (!realpath(what, path)) {
            fprintf(stderr, "There is no file %s.\n", what);
            return 1;
        }
        what = path;
    }
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/hub/state?since=0", NULL, false);
    const tr_jv_t *device = root ? gd_nearby_find(root, "devices", to) : NULL;
    if (!device) {
        tr_json_free(root);
        return 1;
    }
    char name[256];
    snprintf(name, sizeof(name), "%s", gd_nearby_shown(device, "name"));
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_arr_begin(&jb, "devices");
    tr_jb_str(&jb, gd_nearby_field(device, "id"));
    tr_jb_arr_end(&jb);
    tr_jb_kv_str(&jb, "what", what);
    tr_jb_obj_end(&jb);
    char *body = tr_jb_take(&jb, NULL);
    tr_jv_t *started = body ? gd_nearby_request(port, "POST", "/api/hub/cast/start", body, false) : NULL;
    free(body);
    tr_json_free(root);
    if (!started) return 1;
    tr_json_free(started);
    return follow(port, name);
}

int gd_cmd_cast(int argc, char **argv) {
    if (gd_nearby_wants_help(argc, argv)) {
        fputs(k_help, stdout);
        return 0;
    }
    uint16_t port = 7442;
    const char *words[2] = {NULL, NULL};
    int count = 0;
    bool plain = false;
    for (int i = 0; i < argc; ++i) {
        if (!plain && strcmp(argv[i], "--") == 0) {
            plain = true;
        } else if (!plain && strcmp(argv[i], "--port") == 0) {
            if (!gd_nearby_parse_port(i + 1 < argc ? argv[++i] : NULL, &port)) return 1;
        } else if (count < 2) {
            words[count++] = argv[i];
        } else {
            count = 3;
            break;
        }
    }
    if (count == 1 && strcmp(words[0], "stop") == 0) {
        if (!gd_nearby_act(port, "/api/hub/cast/stop", NULL, NULL, NULL, false, false)) return 1;
        puts("The cast has ended.");
        return 0;
    }
    if (count != 2) {
        fputs(k_help, stderr);
        return 1;
    }
    return cast(port, words[0], words[1]);
}
