#include "cli_nearby.h"

#include "nearby/tr_nearby_account.h"
#include "nearby/tr_nearby_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define POLL_US 300000

/* The parts of 'ghostdesk nearby' about own devices and requests to control. */

static const tr_jv_t *listed(const tr_jv_t *root, const char *id) {
    const tr_jv_t *devices = tr_jv_get(root, "devices");
    for (size_t i = 0; i < tr_jv_len(devices); ++i) {
        if (strcmp(gd_nearby_field(tr_jv_at(devices, i), "id"), id) == 0) return tr_jv_at(devices, i);
    }
    return NULL;
}

void gd_nearby_print_paired(const tr_jv_t *root) {
    const tr_jv_t *paired = tr_jv_get(root, "pairedDevices");
    if (!tr_jv_len(paired)) return;
    puts("Your devices:");
    for (size_t i = 0; i < tr_jv_len(paired); ++i) {
        const tr_jv_t *d = tr_jv_at(paired, i), *near = listed(root, gd_nearby_field(d, "id"));
        printf("  %s%s  %s (%s)%s\n", gd_nearby_field(d, "code"), gd_nearby_via(near), gd_nearby_shown(d, "name"),
               gd_nearby_field(d, "type"), near ? "" : ", not nearby now");
    }
    puts("");
}

void gd_nearby_print_person(const tr_jv_t *obj, char out[TR_NEARBY_PERSON_CAP]) {
    tr_nearby_person(gd_nearby_field(obj, "user"), gd_nearby_field(obj, "name"), out);
}

static bool waits_for_us(const tr_jv_t *a) {
    return tr_jv_bool(tr_jv_get(a, "incoming"), false) && strcmp(gd_nearby_field(a, "state"), "waiting") == 0;
}

void gd_nearby_print_lookalike(const tr_jv_t *root, const tr_jv_t *obj) {
    const char *own = gd_nearby_field(tr_jv_get(root, "account"), "user");
    if (!tr_nearby_user_equal(own, gd_nearby_field(obj, "user"))) return;
    const tr_jv_t *paired = tr_jv_get(root, "pairedDevices");
    for (size_t i = 0; i < tr_jv_len(paired); ++i) {
        if (strcmp(gd_nearby_field(tr_jv_at(paired, i), "id"), gd_nearby_field(obj, "peerId")) == 0) return;
    }
    puts("    Uses your username, but is not one of your devices.");
}

void gd_nearby_print_control(const tr_jv_t *root) {
    const tr_jv_t *list = tr_jv_get(root, "access");
    bool any = false;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *a = tr_jv_at(list, i);
        if (!waits_for_us(a)) continue;
        char person[TR_NEARBY_PERSON_CAP];
        gd_nearby_print_person(a, person);
        if (!any) puts("\nRequests to control this computer:");
        any = true;
        printf("  %s  %s wants to control this computer\n    Device code %s\n", gd_nearby_field(a, "id"), person,
               gd_nearby_field(a, "code"));
        gd_nearby_print_lookalike(root, a);
    }
    if (any) puts("They see the screen and use mouse and keyboard until you disconnect them.\n"
                  "Answer with: ghostdesk nearby accept|refuse <request>");
}

bool gd_nearby_answer_control(uint16_t port, const char *id, bool accept, int *result) {
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
    const tr_jv_t *list = tr_jv_get(root, "access");
    bool ours = false;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        ours = ours || strcmp(gd_nearby_field(tr_jv_at(list, i), "id"), id) == 0;
    }
    tr_json_free(root);
    if (!ours) return false;
    *result = gd_nearby_act(port, "/api/nearby/access-answer", "access", id, "accept", accept, false) ? 0 : 1;
    if (*result == 0) puts(accept ? "Allowed. Disconnect them in the panel when they are done." : "Refused.");
    return true;
}

/* Follows the pairing to its end. */
static int follow(uint16_t port, const char *id) {
    for (int misses = 0; misses < 5; usleep(POLL_US)) {
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
        const tr_jv_t *p = tr_jv_get(root, "pairing");
        bool ours = strcmp(gd_nearby_field(p, "id"), id) == 0;
        misses = ours ? 0 : misses + 1;
        int result = -1;
        if (ours && strcmp(gd_nearby_field(p, "state"), "paired") == 0) {
            printf("%s, code %s, is now one of your devices.\n", gd_nearby_shown(p, "name"), gd_nearby_field(p, "code"));
            result = 0;
        } else if (ours && strcmp(gd_nearby_field(p, "state"), "failed") == 0) {
            fflush(stdout);
            fprintf(stderr, "%s\n", tr_nearby_pair_failure_text(gd_nearby_field(p, "reason")));
            result = 1;
        }
        tr_json_free(root);
        if (result >= 0) return result;
    }
    fprintf(stderr, "GhostDesk stopped answering, so the result is unknown. See: ghostdesk nearby\n");
    return 1;
}

int gd_nearby_pair(uint16_t port, const char *to) {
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
        started = body ? gd_nearby_request(port, "POST", "/api/nearby/pair", body, false) : NULL;
        free(body);
    }
    int result = 1;
    if (started) {
        printf("Pairing with %s, code %s.\n", gd_nearby_shown(device, "name"), gd_nearby_field(device, "code"));
        fflush(stdout);
        result = follow(port, gd_nearby_field(started, "pairing"));
    }
    tr_json_free(started);
    tr_json_free(root);
    return result;
}

int gd_nearby_unpair(uint16_t port, const char *to) {
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, false);
    const tr_jv_t *device = root ? gd_nearby_find(root, "pairedDevices", to) : NULL;
    bool ok = device && gd_nearby_act(port, "/api/nearby/unpair", "id", gd_nearby_field(device, "id"), NULL,
                                      false, false);
    if (ok) {
        printf("%s, code %s, was removed. To add it again: ghostdesk nearby pair <name or code>\n",
               gd_nearby_shown(device, "name"), gd_nearby_field(device, "code"));
    }
    tr_json_free(root);
    return ok ? 0 : 1;
}

int gd_nearby_set_who(uint16_t port, const char *who) {
    static const char *const choices[][2] = {
        {"everyone", "Nearby devices can see this computer."},
        {"paired", "Only paired devices can reach this computer."},
        {"nobody", "This computer is hidden from nearby devices."},
    };
    for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); ++i) {
        if (strcmp(who, choices[i][0]) != 0) continue;
        if (!gd_nearby_act(port, "/api/nearby/who", "who", who, NULL, false, false)) return 1;
        puts(choices[i][1]);
        return 0;
    }
    fprintf(stderr, "Choose everyone, paired or nobody.\n");
    return 1;
}
