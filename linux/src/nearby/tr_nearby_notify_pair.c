#define TR_NEARBY_NOTIFY_INTERNAL
#include "tr_nearby_notify.h"

#include "tr_nearby_identity.h"

#include <stdio.h>
#include <string.h>

/* Notifications for pairing: the number to compare, and what came of it. */

/* Stands for a pause where otherwise the id of a pairing is. */
#define PAUSE_ID "pause"

static void show_number(tr_notify_slot_t *s) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_pairing_t *p = &s->shown.pairing;
    char code[TR_NEARBY_CODE_LEN + 1] = "", quoted[TR_NEARBY_DISPLAY_CAP], name[TR_NOTIFY_NAME_CAP];
    char body[TR_NOTIFY_BODY_CAP], out[16];
    (void)tr_nearby_code(p->peer_id, code);
    tr_nearby_quoted_name(p->peer_name, quoted, sizeof(quoted));
    tr_nearby_escape(quoted, name, sizeof(name));
    /* What the other device cannot choose comes first. */
    snprintf(body, sizeof(body), "Number %s · Code %s · %s", p->number, code, name);
    s->asked = true;
    tr_notify_ask(s, "match=They match", "refuse=Refuse", TR_NEARBY_PAIR_HEADING, body, out);
    if (strcmp(out, "match") == 0) actions->pair_answer(actions->user, p->id, true);
    if (strcmp(out, "refuse") == 0) {
        s->quiet = true; /* there is nothing left to tell */
        actions->pair_answer(actions->user, p->id, false);
    }
}

static void show_paired(tr_notify_slot_t *s, const char *name) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_pairing_t *p = &s->shown.pairing;
    char code[TR_NEARBY_CODE_LEN + 1] = "", summary[TR_NOTIFY_NAME_CAP + 64], body[96], out[16];
    (void)tr_nearby_code(p->peer_id, code);
    snprintf(summary, sizeof(summary), "%s is now paired", name);
    snprintf(body, sizeof(body), "Code %s · Its files are received without asking.", code);
    tr_notify_end(s, "remove=Remove", summary, body, out);
    if (strcmp(out, "remove") != 0 || !actions->unpair(actions->user, p->peer_id)) return;
    s->notice[0] = '\0'; /* that one was clicked */
    snprintf(summary, sizeof(summary), "%s is no longer paired", name);
    tr_notify_end(s, NULL, summary, TR_NEARBY_REMOVED_HINT, out);
}

void tr_notify_show_pairing(tr_notify_slot_t *s) {
    const tr_nearby_pairing_t *p = &s->shown.pairing;
    char name[TR_NOTIFY_NAME_CAP], summary[TR_NOTIFY_NAME_CAP + 64], out[16];
    if (strcmp(p->id, PAUSE_ID) == 0) {
        tr_notify_end(s, NULL, "Nearby sharing", TR_NEARBY_PAUSE_TEXT, out);
        return;
    }
    tr_notify_name(p->peer_name, name);
    if (p->state == TR_NEARBY_PAIR_COMPARE) {
        show_number(s);
    } else if (p->state == TR_NEARBY_PAIR_PAIRED) {
        show_paired(s, name);
    } else if (p->state == TR_NEARBY_PAIR_CONFIRMED) {
        /* Confirmed elsewhere: the buttons on screen no longer do anything. */
        if (s->notice[0]) {
            tr_notify_end(s, NULL, TR_NEARBY_PAIR_HEADING, "Confirmed here. Waiting for the other device.", out);
        }
    } else if (s->asked && !s->quiet) { /* otherwise whoever asked for it sees why */
        snprintf(summary, sizeof(summary), "Not paired with %s", name);
        tr_notify_end(s, NULL, summary, tr_nearby_pair_failure_text(p->reason), out);
    }
}

void tr_nearby_notify_pairing(tr_nearby_notify_t *n, const tr_nearby_pairing_t *p) {
    if (!n || p->state == TR_NEARBY_PAIR_CONNECTING) return;
    pthread_mutex_lock(&n->mu);
    tr_notify_slot_t *s = atomic_load(&n->stop) ? NULL : tr_notify_slot_locked(n, true, p->id);
    if (s) {
        s->latest.pairing = *p;
        s->dirty = true;
        if (p->state != TR_NEARBY_PAIR_COMPARE) atomic_store(&s->answered, true);
        pthread_cond_broadcast(&n->cond);
    }
    pthread_mutex_unlock(&n->mu);
}

void tr_nearby_notify_pause(tr_nearby_notify_t *n) {
    const tr_nearby_pairing_t pause = {.id = PAUSE_ID, .state = TR_NEARBY_PAIR_FAILED}; /* over, and without buttons */
    tr_nearby_notify_pairing(n, &pause);
}
