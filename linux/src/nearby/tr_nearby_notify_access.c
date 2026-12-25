#define TR_NEARBY_NOTIFY_INTERNAL
#include "tr_nearby_notify.h"

#include "tr_nearby_identity.h"

#include <stdio.h>
#include <string.h>

/* The question whether another device may control this computer. */

void tr_notify_show_access(tr_notify_slot_t *s) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_access_t *a = &s->shown.access;
    char person[TR_NOTIFY_PERSON_CAP], code[TR_NEARBY_CODE_LEN + 1] = "";
    char summary[TR_NOTIFY_PERSON_CAP + 64], body[TR_NOTIFY_BODY_CAP], out[16] = "";
    tr_notify_person(a->user, a->name, person);
    snprintf(summary, sizeof(summary), "%s wants to control this computer", person);
    if (a->state != TR_NEARBY_ACCESS_WAITING) {
        /* Answered elsewhere, or given up: the buttons on screen no longer do anything. */
        if (s->notice[0]) {
            tr_notify_end(s, NULL, summary,
                          a->state == TR_NEARBY_ACCESS_GRANTED       ? "Allowed."
                          : strcmp(a->reason, "declined") == 0 ? "Refused."
                                                               : "The request ended.",
                          out);
        }
        return;
    }
    (void)tr_nearby_code(a->peer_id, code);
    snprintf(body, sizeof(body),
             "They see the screen and use mouse and keyboard until you disconnect them.\nDevice code %s%s", code,
             tr_notify_lookalike(s, a->peer_id, a->user));
    tr_notify_ask(s, "allow=Allow", "refuse=Refuse", summary, body, out);
    if (strcmp(out, "allow") == 0) actions->access_answer(actions->user, a->id, true);
    if (strcmp(out, "refuse") == 0) actions->access_answer(actions->user, a->id, false);
}

void tr_nearby_notify_access(tr_nearby_notify_t *n, const tr_nearby_access_t *a) {
    if (!n || !a->incoming) return;
    pthread_mutex_lock(&n->mu);
    tr_notify_slot_t *s = atomic_load(&n->stop) ? NULL : tr_notify_slot_locked(n, TR_NOTIFY_ACCESS, a->id);
    /* Whoever was never asked, such as a paired device, is not mentioned at all. */
    if (s && !s->latest.access.id[0] && a->state != TR_NEARBY_ACCESS_WAITING) {
        s->used = false;
    } else if (s) {
        s->latest.access = *a;
        s->dirty = true;
        if (a->state != TR_NEARBY_ACCESS_WAITING) atomic_store(&s->answered, true);
        pthread_cond_broadcast(&n->cond);
    }
    pthread_mutex_unlock(&n->mu);
}
