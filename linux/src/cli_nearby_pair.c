#include "cli_nearby.h"

#include "nearby/tr_nearby_text.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>

#define POLL_MS 300
#define PASSKEY_CAP 512 /* more than 64 characters need */

/* ---- lists ---- */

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
    puts("Paired devices:");
    for (size_t i = 0; i < tr_jv_len(paired); ++i) {
        const tr_jv_t *d = tr_jv_at(paired, i), *near = listed(root, gd_nearby_field(d, "id"));
        printf("  %s%s  %s (%s)%s\n", gd_nearby_field(d, "code"), gd_nearby_via(near), gd_nearby_shown(d, "name"),
               gd_nearby_field(d, "type"), near ? "" : ", not nearby now");
    }
    puts("");
}

/* What the other device cannot choose comes first. */
static void print_number(const tr_jv_t *p, const char *indent) {
    char name[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_quoted_name(gd_nearby_field(p, "name"), name, sizeof(name));
    printf(TR_NEARBY_PAIR_HEADING "\n%sNumber %s · Code %s · %s\n", indent, gd_nearby_field(p, "number"),
           gd_nearby_field(p, "code"), name);
}

void gd_nearby_print_pairing(const tr_jv_t *root) {
    const tr_jv_t *p = tr_jv_get(root, "pairing");
    if (strcmp(gd_nearby_field(p, "state"), "compare") != 0) return;
    printf("\nRequest to pair:\n  %s  ", gd_nearby_field(p, "id"));
    print_number(p, "    ");
    printf("If the other device shows the same number: ghostdesk nearby accept <request>\n"
           "If not: ghostdesk nearby refuse <request>\n");
}

/* ---- answering ---- */

static bool answer(uint16_t port, const char *id, bool match, bool quiet) {
    return gd_nearby_act(port, "/api/nearby/pair-answer", "pairing", id, "accept", match, quiet);
}

bool gd_nearby_answer_pairing(uint16_t port, const char *id, bool match, int *result) {
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
    bool ours = strcmp(gd_nearby_field(tr_jv_get(root, "pairing"), "id"), id) == 0;
    tr_json_free(root);
    if (!ours) return false;
    *result = answer(port, id, match, false) ? 0 : 1;
    if (*result == 0) puts(match ? "Confirmed. The devices are paired once both have confirmed." : "Refused.");
    return true;
}

/* ---- pairing ---- */

typedef enum { INPUT_NONE, INPUT_ENDED, INPUT_YES, INPUT_NO } input_t;

/* Waits a moment for a line, of which only the start counts. */
static input_t read_answer(char *line, size_t cap, size_t *len) {
    struct pollfd p = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&p, 1, POLL_MS) <= 0) return INPUT_NONE;
    char buf[64];
    ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return INPUT_NONE;
    if (n <= 0) return INPUT_ENDED;
    for (ssize_t i = 0; i < n; ++i) {
        if (buf[i] == '\n') {
            line[*len] = '\0';
            return strcasecmp(line, "y") == 0 || strcasecmp(line, "yes") == 0 ? INPUT_YES : INPUT_NO;
        }
        if (buf[i] != '\r' && *len + 1 < cap) line[(*len)++] = buf[i];
    }
    return INPUT_NONE;
}

typedef struct {
    bool asked, reading, answered, waiting;
    char line[8];
    size_t len;
} dialog_t;

static void ask(dialog_t *d, const tr_jv_t *p) {
    d->asked = d->reading = true;
    print_number(p, "  ");
    /* What was typed before the number was there is no answer to it. */
    if (isatty(STDIN_FILENO)) (void)tcflush(STDIN_FILENO, TCIFLUSH);
    printf("Does the other device show the same number? [y/N] ");
    fflush(stdout);
}

/* One look at the pairing. Returns the exit code, or -1 while it goes on. */
static int follow_step(dialog_t *d, const tr_jv_t *p) {
    const char *state = gd_nearby_field(p, "state");
    bool paired = strcmp(state, "paired") == 0;
    if (strcmp(state, "compare") == 0 && !d->asked) {
        ask(d, p);
    } else if (strcmp(state, "confirmed") == 0 && !d->waiting) {
        d->waiting = true;
        if (d->reading && !d->answered) puts(""); /* answered elsewhere */
        d->reading = false;
        puts("Waiting for the other device to confirm.");
        fflush(stdout);
    } else if (paired || strcmp(state, "failed") == 0) {
        if (d->reading && !d->answered) puts("");
        fflush(stdout);
        if (paired) {
            printf("%s, code %s, is now paired. Its files are received without asking.\n",
                   gd_nearby_shown(p, "name"), gd_nearby_field(p, "code"));
        } else {
            fprintf(stderr, "%s\n", tr_nearby_pair_failure_text(gd_nearby_field(p, "reason")));
        }
        return paired ? 0 : 1;
    }
    return -1;
}

/* Follows the pairing to its end, asking for the number on the way. */
static int follow(uint16_t port, const char *id) {
    dialog_t d = {0};
    bool cancelled = false;
    gd_nearby_catch_signals();
    for (int misses = 0; misses < 5;) {
        if (gd_nearby_interrupted && !cancelled) {
            cancelled = true;
            (void)answer(port, id, false, true);
        }
        tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby?follow=1", NULL, true);
        const tr_jv_t *p = tr_jv_get(root, "pairing");
        bool ours = strcmp(gd_nearby_field(p, "id"), id) == 0;
        misses = ours ? 0 : misses + 1;
        int result = ours ? follow_step(&d, p) : -1;
        tr_json_free(root);
        if (result >= 0) return result;
        if (!d.reading || d.answered) {
            (void)poll(NULL, 0, POLL_MS);
            continue;
        }
        input_t in = read_answer(d.line, sizeof(d.line), &d.len);
        if (in == INPUT_ENDED) {
            d.reading = false;
            printf("\nAnswer with: ghostdesk nearby accept|refuse %s\n", id);
            fflush(stdout);
        } else if (in != INPUT_NONE) {
            d.answered = true;
            (void)answer(port, id, in == INPUT_YES, true);
        }
    }
    fprintf(stderr, "GhostDesk stopped answering, so the result is unknown. See: ghostdesk nearby\n");
    return 1;
}

/* ---- passkeys ---- */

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
        fprintf(stderr, "%s\n", fits ? "No passkey was given." : "A passkey needs 6 to 64 characters.");
        return false;
    }
    return true;
}

/* Posts {"id", "passkey"}, of which `id` may be NULL, and wipes the text of the request. */
static tr_jv_t *post_passkey(uint16_t port, const char *path, const char *id, const char *passkey) {
    tr_jb_t jb;
    tr_jb_init(&jb, PASSKEY_CAP * 6 + 256); /* never grows, which would leave copies behind */
    tr_jb_obj_begin(&jb);
    if (id) tr_jb_kv_str(&jb, "id", id);
    tr_jb_kv_str(&jb, "passkey", passkey);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *body = tr_jb_take(&jb, &len);
    tr_jv_t *root = body ? gd_nearby_request(port, "POST", path, body, false) : NULL;
    if (body) explicit_bzero(body, len);
    free(body);
    return root;
}

/* ---- commands ---- */

int gd_nearby_pair(uint16_t port, const char *to, bool with_passkey) {
    tr_jv_t *root = gd_nearby_request(port, "GET", "/api/nearby", NULL, false);
    const tr_jv_t *device = root ? gd_nearby_find(root, "devices", to) : NULL;
    if (!device) {
        tr_json_free(root);
        return 1;
    }
    const char *id = gd_nearby_field(device, "id");
    tr_jv_t *started = NULL;
    if (with_passkey) {
        char passkey[PASSKEY_CAP];
        if (read_secret("Passkey of the other device: ", passkey)) {
            started = post_passkey(port, "/api/nearby/pair", id, passkey);
        }
        explicit_bzero(passkey, sizeof(passkey));
    } else {
        tr_jb_t jb;
        tr_jb_init(&jb, 64);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", id);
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
        printf("%s, code %s, is no longer paired.\n", gd_nearby_shown(device, "name"),
               gd_nearby_field(device, "code"));
        if (tr_jv_bool(tr_jv_get(root, "passkey"), false)) puts(TR_NEARBY_REMOVED_HINT);
    }
    tr_json_free(root);
    return ok ? 0 : 1;
}

int gd_nearby_set_passkey(uint16_t port, bool remove) {
    if (remove) {
        tr_jv_t *root = gd_nearby_request(port, "POST", "/api/nearby/passkey", "{\"passkey\":null}", false);
        if (root) puts("The passkey is removed. Devices are paired by comparing a number.");
        tr_json_free(root);
        return root ? 0 : 1;
    }
    char passkey[PASSKEY_CAP], again[PASSKEY_CAP] = "";
    bool ok = read_secret("New passkey: ", passkey);
    const char *easy = ok ? tr_nearby_easy_passkey(passkey) : NULL;
    if (easy) {
        fprintf(stderr, "%s\n", easy);
        ok = false;
    }
    /* From a pipe there is nothing to mistype. */
    if (ok && isatty(STDIN_FILENO)) {
        ok = read_secret("The same again: ", again);
        if (ok && strcmp(passkey, again) != 0) {
            fprintf(stderr, "The two passkeys differ. Nothing was changed.\n");
            ok = false;
        }
    }
    tr_jv_t *root = ok ? post_passkey(port, "/api/nearby/passkey", NULL, passkey) : NULL;
    explicit_bzero(passkey, sizeof(passkey));
    explicit_bzero(again, sizeof(again));
    if (root) puts("The passkey is set. Whoever types it on a nearby device is paired at once.");
    tr_json_free(root);
    return root ? 0 : 1;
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
