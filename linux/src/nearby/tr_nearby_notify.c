#define TR_NEARBY_NOTIFY_INTERNAL
#include "tr_nearby_notify.h"

#include "tr_nearby_identity.h"
#include "tr_proc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PROGRESS_MS 1000
#define DIRECT_MS 2000 /* a button needs a notify-send that waits, so it is renewed less often */
#define NAME_CAP TR_NOTIFY_NAME_CAP
#define FILE_CAP NAME_CAP
#define BODY_CAP TR_NOTIFY_BODY_CAP
#define QUICK_MS TR_NOTIFY_QUICK_MS

typedef tr_notify_slot_t slot_t;

/* ---- notify-send ---- */

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* `extra` holds options. notify-send reads backslash escapes in the body, which
 * could bring back a "<" that was escaped, so each one is doubled here. */
tr_notify_result_t tr_notify_send(const atomic_bool *stop, int timeout_ms, const char *const *extra,
                                  const char *summary, const char *body, char out[16]) {
    char safe[BODY_CAP * 2];
    size_t o = 0;
    for (; *body && o + 3 < sizeof(safe); ++body) {
        if (*body == '\\') safe[o++] = '\\';
        safe[o++] = *body;
    }
    safe[o] = '\0';
    const char *argv[20] = {"notify-send", "-a", "GhostDesk"};
    size_t argc = 3;
    while (extra && *extra) argv[argc++] = *extra++;
    argv[argc++] = "--"; /* a name may start with a dash */
    argv[argc++] = summary;
    argv[argc] = safe;

    char *text = NULL;
    int code = -1;
    if (tr_proc_capture_cancellable(argv, timeout_ms, 4096, false, stop, &text, NULL, &code) != 0) {
        return TR_NOTIFY_ENDED;
    }
    if (out) snprintf(out, 16, "%.*s", (int)strcspn(text, "\r\n"), text);
    free(text);
    return code == 0 ? TR_NOTIFY_OK : TR_NOTIFY_REJECTED;
}

bool tr_notify_new(slot_t *s, const atomic_bool *stop, const char *option, const char *value,
                   const char *summary, const char *body) {
    const char *extra[] = {"-p", option, value, NULL};
    if (tr_notify_send(stop, QUICK_MS, extra, summary, body, s->notice) != TR_NOTIFY_OK ||
        strspn(s->notice, "0123456789") != strlen(s->notice)) {
        s->notice[0] = '\0';
    }
    return s->notice[0] != '\0';
}

static void files_text(const tr_nearby_transfer_t *t, char out[32]) {
    snprintf(out, 32, "%zu file%s", t->count, t->count == 1 ? "" : "s");
}

void tr_notify_name(const char *name, char out[NAME_CAP]) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, shown, sizeof(shown));
    tr_nearby_escape(shown, out, NAME_CAP);
}

void tr_notify_person(const char *user, const char *name, char out[TR_NOTIFY_PERSON_CAP]) {
    char shown[TR_NEARBY_PERSON_CAP];
    tr_nearby_person(user, name, shown);
    tr_nearby_escape(shown, out, TR_NOTIFY_PERSON_CAP);
}

const char *tr_notify_lookalike(const slot_t *s, const char *device_id, const char *user) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    return actions->stranger && actions->stranger(actions->user, device_id, user)
               ? "\nUses your username, but is not one of your devices."
               : "";
}

/* "<first file> and <n-1> more" */
static void contents_text(const tr_nearby_transfer_t *t, char out[FILE_CAP + 32]) {
    char file[FILE_CAP];
    tr_notify_name(t->file, file);
    if (t->count > 1) {
        snprintf(out, FILE_CAP + 32, "%s and %zu more", file, t->count - 1);
    } else {
        snprintf(out, FILE_CAP + 32, "%s", file);
    }
}

void tr_notify_ask(slot_t *s, const char *yes, const char *no, const char *summary, const char *body,
                   char out[16]) {
    /* A notification outlives its notify-send. Knowing its id beforehand lets the
     * next notice take its place when the question is answered elsewhere. */
    out[0] = '\0';
    if (!tr_notify_new(s, &s->answered, "-t", "60000", summary, body)) {
        (void)tr_notify_send(&s->answered, QUICK_MS, NULL, summary, body, NULL);
        return;
    }
    const char *extra[] = {"-t", "60000", "-r", s->notice, "-A", yes, "-A", no, NULL};
    if (tr_notify_send(&s->answered, TR_NOTIFY_PROMPT_MS, extra, summary, body, out) != TR_NOTIFY_OK) {
        out[0] = '\0';
        return;
    }
    s->notice[0] = '\0'; /* clicked or closed */
    if (atomic_load(&s->answered)) out[0] = '\0';
}

void tr_notify_end(slot_t *s, const char *button, const char *summary, const char *body, char out[16]) {
    const atomic_bool *stop = &s->owner->stop;
    const char *extra[5] = {NULL};
    size_t e = 0;
    out[0] = '\0';
    if (s->notice[0]) {
        extra[e++] = "-r";
        extra[e++] = s->notice;
    }
    if (button) {
        extra[e++] = "-A";
        extra[e++] = button;
    }
    tr_notify_result_t r =
        tr_notify_send(stop, button ? TR_NOTIFY_OPEN_MS : QUICK_MS, extra, summary, body, out);
    if (r == TR_NOTIFY_REJECTED && e > 0) (void)tr_notify_send(stop, QUICK_MS, NULL, summary, body, NULL);
    if (r != TR_NOTIFY_OK) out[0] = '\0';
}

static void show_prompt(slot_t *s) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_transfer_t *t = &s->shown.transfer;
    char contents[FILE_CAP + 32], size[24], code[TR_NEARBY_CODE_LEN + 1] = "", files[32];
    char person[TR_NOTIFY_PERSON_CAP], summary[TR_NOTIFY_PERSON_CAP + 64], body[BODY_CAP], out[16] = "";
    contents_text(t, contents);
    tr_nearby_size_text(t->total, size);
    (void)tr_nearby_code(t->peer_id, code);
    tr_notify_person(t->user, t->peer_name, person);
    files_text(t, files);
    snprintf(summary, sizeof(summary), "%s wants to send %s", person, files);
    snprintf(body, sizeof(body), "%s · %s\nDevice code %s%s%s", contents, size, code,
             t->via_tailnet ? " · Tailscale" : "", tr_notify_lookalike(s, t->peer_id, t->user));

    tr_notify_ask(s, "accept=Accept", "refuse=Refuse", summary, body, out);
    if (strcmp(out, "accept") == 0) actions->answer(actions->user, t->id, true);
    if (strcmp(out, "refuse") == 0) actions->answer(actions->user, t->id, false);
}

/* False when no more progress should be shown. With `button`, waits a while for a click. */
static bool show_step(slot_t *s, const char *name, const char *button, char out[16]) {
    const tr_nearby_transfer_t *t = &s->shown.transfer;
    char files[32], done[24], total[24], hint[32], summary[NAME_CAP + 64], body[BODY_CAP];
    unsigned percent = t->total ? (unsigned)(t->done * 100 / t->total) : 100;
    files_text(t, files);
    tr_nearby_size_text(t->done, done);
    tr_nearby_size_text(t->total, total);
    snprintf(hint, sizeof(hint), "int:value:%u", percent);
    snprintf(summary, sizeof(summary), "%s %s %s %s", t->incoming ? "Receiving" : "Sending", files,
             t->incoming ? "from" : "to", name);
    snprintf(body, sizeof(body), "%u%% · %s of %s", percent, done, total);
    if (!s->notice[0]) {
        /* Failing means an old notify-send, or nobody to show it: stop trying. */
        if (!tr_notify_new(s, &s->owner->stop, "-h", hint, summary, body)) return false;
        if (!button) return true;
    }
    if (!button) {
        const char *extra[] = {"-r", s->notice, "-h", hint, NULL};
        (void)tr_notify_send(&s->owner->stop, QUICK_MS, extra, summary, body, NULL);
        return true;
    }
    const char *extra[] = {"-t", "60000", "-r", s->notice, "-h", hint, "-A", button, NULL};
    int64_t began = now_ms();
    tr_notify_result_t r = tr_notify_send(&s->answered, DIRECT_MS, extra, summary, body, out);
    if (r == TR_NOTIFY_OK) s->notice[0] = '\0'; /* clicked or closed */
    if (r != TR_NOTIFY_ENDED) return false;
    out[0] = '\0';
    /* Ended too early, it did not run at all. */
    return atomic_load(&s->answered) || now_ms() - began >= DIRECT_MS / 2;
}

static void show_progress(slot_t *s, const char *name) {
    char out[16] = "";
    if (!s->quiet) s->quiet = !show_step(s, name, NULL, out);
}

/* Follows the transfer itself, so that the button is there even while nothing moves. */
static void show_direct(slot_t *s, const char *name) {
    tr_nearby_notify_t *n = s->owner;
    char out[16] = "";
    while (!s->quiet && !atomic_load(&s->answered)) {
        s->quiet = !show_step(s, name, "cancel=Cancel", out);
        pthread_mutex_lock(&n->mu);
        /* How it ended is shown by another call. */
        if (s->latest.transfer.state == TR_NEARBY_ACTIVE) {
            s->shown = s->latest;
            s->dirty = false;
        }
        pthread_mutex_unlock(&n->mu);
    }
    if (strcmp(out, "cancel") == 0) n->actions.cancel(n->actions.user, s->shown.transfer.id);
}

static void show_end(slot_t *s, const char *name) {
    const tr_nearby_transfer_t *t = &s->shown.transfer;
    bool done = t->state == TR_NEARBY_DONE;
    /* Refused with the button of the prompt: there is nothing to tell. */
    if (t->incoming && strcmp(t->reason, "declined") == 0 && !s->notice[0]) return;

    char files[32], contents[FILE_CAP + 32], summary[NAME_CAP + 64], body[BODY_CAP], out[16] = "";
    const char *text = tr_nearby_outcome_text(t->incoming, tr_nearby_state_name(t->state), t->reason);
    files_text(t, files);
    contents_text(t, contents);
    if (done) {
        snprintf(summary, sizeof(summary), "%s %s %s %s", t->incoming ? "Received" : "Sent", files,
                 t->incoming ? "from" : "to", name);
        snprintf(body, sizeof(body), "%s · %s", contents, text);
    } else {
        snprintf(summary, sizeof(summary),
                 t->incoming ? "Files from %s were not received" : "Files were not sent to %s", name);
        snprintf(body, sizeof(body), "%s", text);
    }

    tr_notify_end(s, done && t->incoming ? "open=Open folder" : NULL, summary, body, out);
    if (strcmp(out, "open") == 0) {
        const char *open_folder[] = {"xdg-open", s->owner->downloads, NULL};
        (void)tr_proc_spawn_detached(open_folder, NULL);
    }
}

/* ---- threads ---- */

static bool is_over(const slot_t *s, const tr_notify_subject_t *x) {
    if (s->kind == TR_NOTIFY_PAIRING) return x->pairing.state >= TR_NEARBY_PAIR_PAIRED;
    if (s->kind == TR_NOTIFY_ACCESS) return x->access.state != TR_NEARBY_ACCESS_WAITING;
    if (s->kind == TR_NOTIFY_PROMPT) return x->prompt.over;
    return x->transfer.state > TR_NEARBY_ACTIVE;
}

static void release(slot_t *s) {
    tr_nearby_notify_t *n = s->owner;
    pthread_mutex_lock(&n->mu);
    s->busy = false;
    if (is_over(s, &s->shown)) s->used = false;
    n->busy--;
    pthread_cond_broadcast(&n->cond);
    pthread_mutex_unlock(&n->mu);
}

static void *show(void *arg) {
    slot_t *s = arg;
    char name[NAME_CAP];
    if (s->kind == TR_NOTIFY_PAIRING) {
        tr_notify_show_pairing(s);
    } else if (s->kind == TR_NOTIFY_ACCESS) {
        tr_notify_show_access(s);
    } else if (s->kind == TR_NOTIFY_PROMPT) {
        tr_notify_show_request(s);
    } else {
        tr_notify_name(s->shown.transfer.peer_name, name);
        tr_nearby_state_t state = s->shown.transfer.state;
        if (state == TR_NEARBY_WAITING) {
            show_prompt(s);
        } else if (state != TR_NEARBY_ACTIVE) {
            show_end(s, name);
        } else if (s->direct) {
            show_direct(s, name);
        } else {
            show_progress(s, name);
        }
    }
    release(s);
    return NULL;
}

/* Does showing this wait for a click? */
static bool has_button(const slot_t *s) {
    if (s->kind == TR_NOTIFY_PAIRING) return s->shown.pairing.state == TR_NEARBY_PAIR_PAIRED;
    if (s->kind == TR_NOTIFY_ACCESS) return s->shown.access.state == TR_NEARBY_ACCESS_WAITING;
    if (s->kind == TR_NOTIFY_PROMPT) return !s->shown.prompt.over;
    const tr_nearby_transfer_t *t = &s->shown.transfer;
    return t->state == TR_NEARBY_WAITING || (t->state == TR_NEARBY_DONE && t->incoming) ||
           (t->state == TR_NEARBY_ACTIVE && s->direct && !s->quiet);
}

/* A slot with something to show; otherwise `wake` tells when to look again. */
static slot_t *next_due(tr_nearby_notify_t *n, int64_t now, int64_t *wake) {
    for (size_t i = 0; i < TR_NOTIFY_SLOTS; ++i) {
        slot_t *s = &n->slots[i];
        if (!s->used || !s->dirty || s->busy) continue;
        if (s->kind != TR_NOTIFY_TRANSFER || s->latest.transfer.state != TR_NEARBY_ACTIVE || now >= s->next_progress_ms) {
            return s;
        }
        if (s->next_progress_ms < *wake) *wake = s->next_progress_ms;
    }
    return NULL;
}

static void *worker_main(void *arg) {
    tr_nearby_notify_t *n = arg;
    pthread_mutex_lock(&n->mu);
    while (!atomic_load(&n->stop)) {
        int64_t now = now_ms(), wake = INT64_MAX;
        slot_t *s = next_due(n, now, &wake);
        if (!s) {
            if (wake == INT64_MAX) {
                pthread_cond_wait(&n->cond, &n->mu);
            } else {
                struct timespec ts = {.tv_sec = wake / 1000, .tv_nsec = wake % 1000 * 1000000};
                pthread_cond_timedwait(&n->cond, &n->mu, &ts);
            }
            continue;
        }
        s->dirty = false;
        s->busy = true;
        s->shown = s->latest;
        s->next_progress_ms = now + PROGRESS_MS;
        n->busy++;
        pthread_mutex_unlock(&n->mu);
        /* Notices with buttons wait for a click, so they get their own thread. */
        pthread_t thread;
        if (!has_button(s)) {
            show(s);
        } else if (pthread_create(&thread, NULL, show, s) == 0) {
            pthread_detach(thread);
        } else {
            release(s);
        }
        pthread_mutex_lock(&n->mu);
    }
    pthread_mutex_unlock(&n->mu);
    return NULL;
}

tr_nearby_notify_t *tr_nearby_notify_start(const char *downloads, const tr_nearby_notify_actions_t *actions) {
    tr_nearby_notify_t *n = calloc(1, sizeof(*n));
    if (!n) return NULL;
    snprintf(n->downloads, sizeof(n->downloads), "%s", downloads);
    n->actions = *actions;
    pthread_mutex_init(&n->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&n->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (pthread_create(&n->worker, NULL, worker_main, n) == 0) return n;
    pthread_cond_destroy(&n->cond);
    pthread_mutex_destroy(&n->mu);
    free(n);
    return NULL;
}

void tr_nearby_notify_stop(tr_nearby_notify_t *n) {
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    atomic_store(&n->stop, true);
    for (size_t i = 0; i < TR_NOTIFY_SLOTS; ++i) atomic_store(&n->slots[i].answered, true);
    pthread_cond_broadcast(&n->cond);
    pthread_mutex_unlock(&n->mu);
    pthread_join(n->worker, NULL);
    pthread_mutex_lock(&n->mu);
    while (n->busy > 0) pthread_cond_wait(&n->cond, &n->mu);
    pthread_mutex_unlock(&n->mu);
    pthread_cond_destroy(&n->cond);
    pthread_mutex_destroy(&n->mu);
    free(n);
}

slot_t *tr_notify_slot_locked(tr_nearby_notify_t *n, tr_notify_kind_t kind, const char *id) {
    slot_t *s = NULL;
    for (size_t i = 0; i < TR_NOTIFY_SLOTS; ++i) {
        slot_t *c = &n->slots[i];
        const char *known = c->kind == TR_NOTIFY_PAIRING  ? c->latest.pairing.id
                            : c->kind == TR_NOTIFY_ACCESS ? c->latest.access.id
                            : c->kind == TR_NOTIFY_PROMPT ? c->latest.prompt.ask.id
                                                          : c->latest.transfer.id;
        if (c->used && c->kind == kind && strcmp(known, id) == 0) return c;
        if (!c->used && !s) s = c;
    }
    if (s) {
        memset(s, 0, sizeof(*s));
        s->owner = n;
        s->kind = kind;
        s->used = true;
    }
    return s;
}

void tr_nearby_notify_change(tr_nearby_notify_t *n, const tr_nearby_transfer_t *t) {
    /* Whoever sends from here knows that an answer is awaited. */
    if (!n || (!t->incoming && t->state == TR_NEARBY_WAITING)) return;
    pthread_mutex_lock(&n->mu);
    slot_t *s = atomic_load(&n->stop) ? NULL : tr_notify_slot_locked(n, TR_NOTIFY_TRANSFER, t->id);
    if (s) {
        if (!s->latest.transfer.id[0]) {
            s->direct = t->incoming && t->state == TR_NEARBY_ACTIVE;
            /* Short transfers show only their result, unless nobody expects them. */
            s->next_progress_ms = now_ms() + (s->direct ? 0 : PROGRESS_MS);
        }
        s->latest.transfer = *t;
        s->dirty = true;
        if (t->state != TR_NEARBY_WAITING && !(s->direct && t->state == TR_NEARBY_ACTIVE)) {
            atomic_store(&s->answered, true);
        }
        pthread_cond_broadcast(&n->cond);
    }
    pthread_mutex_unlock(&n->mu);
}
