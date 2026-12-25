#define TR_NEARBY_NOTIFY_INTERNAL
#include "tr_nearby_notify.h"

#include <stdio.h>
#include <string.h>

/* Notifications for pairing, which happens by itself: only what came of it, and the pause.
 * Failures are told to whoever asked, never here. */

/* Stands for a pause where otherwise the id of a pairing is. */
#define PAUSE_ID "pause"

static void show_paired(tr_notify_slot_t *s, const char *name) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_pairing_t *p = &s->shown.pairing;
    char summary[TR_NOTIFY_NAME_CAP + 64], out[16];
    snprintf(summary, sizeof(summary), "%s is now one of your devices", name);
    tr_notify_end(s, "remove=Remove", summary, "It can send files and control this computer.", out);
    if (strcmp(out, "remove") != 0 || !actions->unpair(actions->user, p->peer_id)) return;
    s->notice[0] = '\0'; /* that one was clicked */
    snprintf(summary, sizeof(summary), "%s was removed", name);
    tr_notify_end(s, NULL, summary, "It is no longer one of your devices.", out);
}

void tr_notify_show_pairing(tr_notify_slot_t *s) {
    const tr_nearby_pairing_t *p = &s->shown.pairing;
    char name[TR_NOTIFY_NAME_CAP], out[16];
    if (strcmp(p->id, PAUSE_ID) == 0) {
        tr_notify_end(s, NULL, "Nearby sharing", TR_NEARBY_PAUSE_TEXT, out);
        return;
    }
    tr_notify_name(p->peer_name, name);
    if (p->state == TR_NEARBY_PAIR_PAIRED) show_paired(s, name);
}

static void post(tr_nearby_notify_t *n, const tr_nearby_pairing_t *p) {
    pthread_mutex_lock(&n->mu);
    tr_notify_slot_t *s = atomic_load(&n->stop) ? NULL : tr_notify_slot_locked(n, TR_NOTIFY_PAIRING, p->id);
    if (s) {
        s->latest.pairing = *p;
        s->dirty = true;
        pthread_cond_broadcast(&n->cond);
    }
    pthread_mutex_unlock(&n->mu);
}

void tr_nearby_notify_pairing(tr_nearby_notify_t *n, const tr_nearby_pairing_t *p) {
    if (n && p->state == TR_NEARBY_PAIR_PAIRED) post(n, p);
}

void tr_nearby_notify_pause(tr_nearby_notify_t *n) {
    const tr_nearby_pairing_t pause = {.id = PAUSE_ID, .state = TR_NEARBY_PAIR_FAILED}; /* over, and without buttons */
    if (n) post(n, &pause);
}
