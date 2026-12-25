#include "tr_nearby_notify.h"

#include "tr_nearby_identity.h"
#include "tr_nearby_text.h"
#include "tr_proc.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Room for transfers that ended while their last notice still offers a button. */
#define SLOTS (TR_NEARBY_TRANSFERS_MAX * 2)
#define QUICK_MS 2000
#define PROMPT_MS 60000
#define OPEN_MS (10 * 60 * 1000)
#define PROGRESS_MS 1000
#define NAME_CAP (TR_NEARBY_DISPLAY_CAP * 5)
#define FILE_CAP NAME_CAP
#define BODY_CAP (NAME_CAP + FILE_CAP + 160)

typedef struct {
    tr_nearby_notify_t *owner;
    bool used;
    bool dirty; /* `latest` was not shown yet */
    bool busy;  /* being shown: the fields from `shown` on belong to that thread */
    tr_nearby_transfer_t latest;
    int64_t next_progress_ms;
    atomic_bool answered; /* ends the prompt */

    tr_nearby_transfer_t shown;
    char notice[16]; /* id of the notification on screen, empty when none */
    bool no_progress;
} slot_t;

struct tr_nearby_notify {
    char downloads[4096];
    void (*answer)(void *, const char *, bool);
    void *user;
    pthread_t worker;
    atomic_bool stop;
    pthread_mutex_t mu; /* guards the slots, apart from what is said above */
    pthread_cond_t cond;
    size_t busy;
    slot_t slots[SLOTS];
};

/* ---- notify-send ---- */

typedef enum { SEND_OK, SEND_REJECTED, SEND_ENDED } send_result_t;

/* `extra` holds options. notify-send reads backslash escapes in the body, which
 * could bring back a "<" that was escaped, so each one is doubled here. */
static send_result_t notify_send(const atomic_bool *stop, int timeout_ms, const char *const *extra,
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
        return SEND_ENDED;
    }
    if (out) snprintf(out, 16, "%.*s", (int)strcspn(text, "\r\n"), text);
    free(text);
    return code == 0 ? SEND_OK : SEND_REJECTED;
}

/* Shows a new notification and keeps its id; false when that is not possible. */
static bool show_new(slot_t *s, const atomic_bool *stop, const char *option, const char *value,
                     const char *summary, const char *body) {
    const char *extra[] = {"-p", option, value, NULL};
    if (notify_send(stop, QUICK_MS, extra, summary, body, s->notice) != SEND_OK ||
        strspn(s->notice, "0123456789") != strlen(s->notice)) {
        s->notice[0] = '\0';
    }
    return s->notice[0] != '\0';
}

static void files_text(const tr_nearby_transfer_t *t, char out[32]) {
    snprintf(out, 32, "%zu file%s", t->count, t->count == 1 ? "" : "s");
}

/* A name from another device, ready for a notification */
static void name_text(const char *name, char out[NAME_CAP]) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, shown, sizeof(shown));
    tr_nearby_escape(shown, out, NAME_CAP);
}

/* "<first file> and <n-1> more" */
static void contents_text(const tr_nearby_transfer_t *t, char out[FILE_CAP + 32]) {
    char file[FILE_CAP];
    name_text(t->file, file);
    if (t->count > 1) {
        snprintf(out, FILE_CAP + 32, "%s and %zu more", file, t->count - 1);
    } else {
        snprintf(out, FILE_CAP + 32, "%s", file);
    }
}

static void show_prompt(slot_t *s) {
    tr_nearby_notify_t *n = s->owner;
    const tr_nearby_transfer_t *t = &s->shown;
    char contents[FILE_CAP + 32], size[24], code[TR_NEARBY_CODE_LEN + 1] = "";
    char shown[TR_NEARBY_DISPLAY_CAP], name[NAME_CAP], summary[64], body[BODY_CAP], out[16] = "";
    contents_text(t, contents);
    tr_nearby_size_text(t->total, size);
    (void)tr_nearby_code(t->peer_id, code);
    tr_nearby_quoted_name(t->peer_name, shown, sizeof(shown));
    tr_nearby_escape(shown, name, sizeof(name));
    tr_nearby_heading((int64_t)t->count, summary);
    /* What the sender cannot choose comes first. */
    snprintf(body, sizeof(body), "Code %s%s · %s · %s · %s", code,
             t->via_tailnet ? " · Tailscale" : "", size, name, contents);

    /* A notification outlives its notify-send. Knowing its id beforehand lets the
     * next notice take its place when the request is answered elsewhere. */
    if (!show_new(s, &s->answered, "-t", "60000", summary, body)) {
        (void)notify_send(&s->answered, QUICK_MS, NULL, summary, body, NULL);
        return;
    }
    const char *extra[] = {"-t", "60000", "-r", s->notice, "-A", "accept=Accept",
                           "-A", "refuse=Refuse", NULL};
    if (notify_send(&s->answered, PROMPT_MS, extra, summary, body, out) != SEND_OK) return;
    s->notice[0] = '\0'; /* clicked or closed */
    if (atomic_load(&s->answered)) return;
    if (strcmp(out, "accept") == 0) n->answer(n->user, t->id, true);
    if (strcmp(out, "refuse") == 0) n->answer(n->user, t->id, false);
}

static void show_progress(slot_t *s, const char *name) {
    if (s->no_progress) return;
    const tr_nearby_transfer_t *t = &s->shown;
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
        s->no_progress = !show_new(s, &s->owner->stop, "-h", hint, summary, body);
        return;
    }
    const char *extra[] = {"-r", s->notice, "-h", hint, NULL};
    (void)notify_send(&s->owner->stop, QUICK_MS, extra, summary, body, NULL);
}

static void show_end(slot_t *s, const char *name) {
    tr_nearby_notify_t *n = s->owner;
    const tr_nearby_transfer_t *t = &s->shown;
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

    const char *extra[5] = {NULL};
    size_t e = 0;
    if (s->notice[0]) {
        extra[e++] = "-r";
        extra[e++] = s->notice;
    }
    bool offer_open = done && t->incoming;
    if (offer_open) {
        extra[e++] = "-A";
        extra[e++] = "open=Open folder";
    }
    send_result_t r = notify_send(&n->stop, offer_open ? OPEN_MS : QUICK_MS, extra, summary, body, out);
    if (r == SEND_REJECTED && e > 0) {
        (void)notify_send(&n->stop, QUICK_MS, NULL, summary, body, NULL);
    }
    if (strcmp(out, "open") == 0) {
        const char *open_folder[] = {"xdg-open", n->downloads, NULL};
        (void)tr_proc_spawn_detached(open_folder, NULL);
    }
}

/* ---- threads ---- */

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void release(slot_t *s) {
    tr_nearby_notify_t *n = s->owner;
    pthread_mutex_lock(&n->mu);
    s->busy = false;
    if (s->shown.state > TR_NEARBY_ACTIVE) s->used = false;
    n->busy--;
    pthread_cond_broadcast(&n->cond);
    pthread_mutex_unlock(&n->mu);
}

static void *show(void *arg) {
    slot_t *s = arg;
    char name[NAME_CAP];
    name_text(s->shown.peer_name, name);
    if (s->shown.state == TR_NEARBY_WAITING) {
        show_prompt(s);
    } else if (s->shown.state == TR_NEARBY_ACTIVE) {
        show_progress(s, name);
    } else {
        show_end(s, name);
    }
    release(s);
    return NULL;
}

/* A slot with something to show; otherwise `wake` tells when to look again. */
static slot_t *next_due(tr_nearby_notify_t *n, int64_t now, int64_t *wake) {
    for (size_t i = 0; i < SLOTS; ++i) {
        slot_t *s = &n->slots[i];
        if (!s->used || !s->dirty || s->busy) continue;
        if (s->latest.state != TR_NEARBY_ACTIVE || now >= s->next_progress_ms) return s;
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
        bool waits = s->shown.state == TR_NEARBY_WAITING ||
                     (s->shown.state == TR_NEARBY_DONE && s->shown.incoming);
        pthread_t thread;
        if (!waits) {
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

tr_nearby_notify_t *tr_nearby_notify_start(const char *downloads,
                                           void (*answer)(void *, const char *, bool), void *user) {
    tr_nearby_notify_t *n = calloc(1, sizeof(*n));
    if (!n) return NULL;
    snprintf(n->downloads, sizeof(n->downloads), "%s", downloads);
    n->answer = answer;
    n->user = user;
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
    for (size_t i = 0; i < SLOTS; ++i) atomic_store(&n->slots[i].answered, true);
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

void tr_nearby_notify_change(tr_nearby_notify_t *n, const tr_nearby_transfer_t *t) {
    /* Whoever sends from here knows that an answer is awaited. */
    if (!n || (!t->incoming && t->state == TR_NEARBY_WAITING)) return;
    pthread_mutex_lock(&n->mu);
    slot_t *s = NULL;
    for (size_t i = 0; i < SLOTS; ++i) {
        slot_t *c = &n->slots[i];
        if (c->used && strcmp(c->latest.id, t->id) == 0) {
            s = c;
            break;
        }
        if (!c->used && !s) s = c;
    }
    if (s && !atomic_load(&n->stop)) {
        if (!s->used) {
            memset(s, 0, sizeof(*s));
            s->owner = n;
            s->used = true;
            /* Short transfers show only their result. */
            s->next_progress_ms = now_ms() + PROGRESS_MS;
        }
        s->latest = *t;
        s->dirty = true;
        if (t->state != TR_NEARBY_WAITING) atomic_store(&s->answered, true);
        pthread_cond_broadcast(&n->cond);
    }
    pthread_mutex_unlock(&n->mu);
}
