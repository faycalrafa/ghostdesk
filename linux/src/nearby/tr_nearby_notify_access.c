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

/* ---- what services tell ---- */

/* Both are plain text from another device. Returns once notify-send did, or gave up. */
void tr_nearby_notify_text(tr_nearby_notify_t *n, const char *title, const char *body) {
    if (!n || atomic_load(&n->stop)) return;
    char summary[TR_NOTIFY_NAME_CAP], safe[TR_NOTIFY_BODY_CAP];
    tr_notify_name(title, summary);
    tr_nearby_escape(body, safe, sizeof(safe));
    (void)tr_notify_send(&n->stop, TR_NOTIFY_QUICK_MS, NULL, summary, safe, NULL);
}

/* ---- what services ask ---- */

/* What the other device wants, after "<person> ". The arguments are only looked at, never shown. */
static const char *wish(const tr_nearby_prompt_t *p) {
    static const char *const wishes[][2] = {{"friend", "wants to be your friend"},
                                            {"chat", "wants to chat with you"},
                                            {"remote", "wants to control this computer"},
                                            {"walkie", "wants to talk with you"},
                                            {"cast", "wants to play something here"},
                                            {"screen", "wants a picture of this screen"},
                                            {"link", "asks for a direct connection"}};
    if (strcmp(p->service, "av") == 0) {
        tr_jv_t *args = tr_json_parse(p->args, strlen(p->args));
        const char *mode = tr_jv_str(tr_jv_get(args, "mode"), "");
        const char *text = strcmp(mode, "mic") == 0      ? "wants to hear your microphone"
                           : strcmp(mode, "camera") == 0 ? "wants to see your camera"
                                                         : "wants to use your speakers";
        tr_json_free(args);
        return text;
    }
    if (strcmp(p->service, "live") == 0) {
        tr_jv_t *args = tr_json_parse(p->args, strlen(p->args));
        const char *want = tr_jv_str(tr_jv_get(args, "want"), "control");
        const char *text = strcmp(want, "view") == 0 ? "wants to see this screen"
                                                     : "wants to see and control this screen";
        tr_json_free(args);
        return text;
    }
    for (size_t i = 0; i < sizeof(wishes) / sizeof(wishes[0]); ++i) {
        if (strcmp(p->service, wishes[i][0]) == 0) return wishes[i][1];
    }
    return "wants to connect";
}

void tr_notify_show_request(tr_notify_slot_t *s) {
    const tr_nearby_notify_actions_t *actions = &s->owner->actions;
    const tr_nearby_prompt_t *p = &s->shown.prompt.ask;
    char person[TR_NOTIFY_PERSON_CAP], code[TR_NEARBY_CODE_LEN + 1] = "";
    char summary[TR_NOTIFY_PERSON_CAP + 64], body[TR_NOTIFY_BODY_CAP], out[16] = "";
    tr_notify_person(p->user, p->name, person);
    /* A request to be friends is state, not a waiting channel: it names the person (R4). */
    const bool request = strcmp(p->service, "request") == 0, call = strcmp(p->service, "call") == 0,
               live = strcmp(p->service, "live") == 0;
    char who[TR_NOTIFY_NAME_CAP], device[TR_NOTIFY_NAME_CAP];
    tr_notify_name(p->user[0] ? p->user : p->name, who);
    tr_notify_name(p->name, device);
    if (request) snprintf(summary, sizeof(summary), "%s wants to be friends", who);
    else if (call) tr_nearby_call_title(p->name, summary, sizeof(summary));
    else snprintf(summary, sizeof(summary), "%s %s", person, wish(p));
    if (s->shown.prompt.over) {
        if (s->notice[0]) tr_notify_end(s, NULL, summary, call ? "The call stopped ringing." : "The request ended.", out);
        return;
    }
    (void)tr_nearby_code(p->peer_id, code);
    snprintf(body, sizeof(body), "Device code %s%s", code, tr_notify_lookalike(s, p->peer_id, p->user));
    if (request) snprintf(body, sizeof(body), "%s · %s%s", device, code, tr_notify_lookalike(s, p->peer_id, p->user));
    if (strcmp(p->service, "link") == 0) { /* B5 */
        snprintf(body, sizeof(body), "To reach %s, this computer leaves its Wi-Fi for a while.\nDevice code %s%s",
                 person, code, tr_notify_lookalike(s, p->peer_id, p->user));
    }
    tr_notify_ask(s, request ? "allow=Accept" : call ? "allow=Answer" : live ? "allow=Open" : "allow=Allow",
                  strcmp(p->service, "chat") == 0 ? "refuse=Block"
                  : call                           ? "refuse=Decline"
                  : live                           ? "refuse=Not now"
                                                   : "refuse=Refuse",
                  summary, body, out);
    if (!actions->prompt_answer) return;
    if (strcmp(out, "allow") == 0) actions->prompt_answer(actions->user, p->id, true);
    if (strcmp(out, "refuse") == 0) actions->prompt_answer(actions->user, p->id, false);
}

void tr_nearby_notify_prompts(tr_nearby_notify_t *n, const tr_nearby_prompt_t *list, size_t count) {
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NOTIFY_SLOTS; ++i) {
        tr_notify_slot_t *s = &n->slots[i];
        if (!s->used || s->kind != TR_NOTIFY_PROMPT || s->latest.prompt.over) continue;
        size_t at = 0;
        while (at < count && strcmp(list[at].id, s->latest.prompt.ask.id) != 0) ++at;
        if (at < count) continue;
        s->latest.prompt.over = true;
        s->dirty = true;
        atomic_store(&s->answered, true);
    }
    for (size_t i = 0; i < count && !atomic_load(&n->stop); ++i) {
        tr_notify_slot_t *s = tr_notify_slot_locked(n, TR_NOTIFY_PROMPT, list[i].id);
        if (!s || s->latest.prompt.ask.id[0]) continue; /* shown already */
        s->latest.prompt.ask = list[i];
        s->dirty = true;
    }
    pthread_cond_broadcast(&n->cond);
    pthread_mutex_unlock(&n->mu);
}
