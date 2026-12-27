#include "gd_walkie_internal.h"

#include <stdlib.h>
#include <string.h>

/* Who is let into the walkie-talkie, asked about, or turned away. */

static bool was_kicked(const gd_walkie_t *w, const char *id) {
    for (int i = 0; i < MEMBERS; ++i) {
        if (strcmp(w->kicked[i], id) == 0) return true;
    }
    return false;
}

/* After the owner's yes the service layer asks here once more, and lets in unless the answer is to
 * turn away: a second "ask the owner" asks nobody. */
tr_nearby_verdict_t gd_walkie_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                    char **answer_args) {
    gd_walkie_t *w = user;
    const char *op = tr_jv_str(tr_jv_get(ask->args, "op"), "");
    const bool status = strcmp(op, "status") == 0, join = strcmp(op, "join") == 0;
    /* A live talk from a chat: the contact answers for itself, the switch does not matter. */
    char contact[GD_CHAT_ID_LEN + 1] = "";
    gd_talk_t talk = GD_TALK_ASK;
    if (strcmp(op, "invite") == 0 && w->people.talk_of && tr_jv_bool(tr_jv_get(ask->args, "direct"), false)) {
        talk = w->people.talk_of(w->people.user, ask->id, contact);
    }
    const bool direct = contact[0] != '\0';
    /* Any device of a known person may ask for a live talk (K7), not only the one that is a friend. */
    const bool stranger = ask->relation == TR_NEARBY_STRANGER &&
                          !(direct && w->people.knows && w->people.knows(w->people.user, ask->id));
    /* Channels are for everyone around; who may reach this device at all, the engine has decided. */
    const bool open_to_all = status || join;
    bool ask_owner = false;
    char mine[GD_WALKIE_CALLSIGN_CAP];
    tr_jb_t jb;
    gd_walkie_begin(&jb, NULL);
    pthread_mutex_lock(&w->mu);
    if (stranger && !open_to_all) *reason = "unpaired";
    else if (direct ? talk == GD_TALK_OFF : !open_to_all && !w->on) *reason = "off";
    else if (direct && w->role != IDLE) *reason = "busy";
    else if (!open_to_all && strcmp(op, "invite") != 0) *reason = "invalid";
    else if (join && (w->role != OWNER || w->direct[0] || strcmp(tr_jv_str(tr_jv_get(ask->args, "channel"), ""), w->id) != 0))
        *reason = "ended";
    else if (join && gd_walkie_room_count(&w->room) >= MEMBERS) *reason = "full";
    else if (ask->via_bluetooth && (join || strcmp(op, "invite") == 0) &&
             (!gd_voice_available() || !gd_walkie_has_opus(tr_jv_get(ask->args, "codecs")) ||
              (join && !w->opus))) {
        *reason = "slow";
    }
    if (join) ask_owner = w->locked || was_kicked(w, ask->id);
    tr_jb_kv_str(&jb, "callsign", gd_walkie_callsign_of(w, mine));
    if (join) tr_jb_kv_str(&jb, "name", w->name);
    if (!status) gd_walkie_add_codecs(&jb, "codecs");
    if (status) {
        tr_jb_kv_arr_begin(&jb, "channels");
        if (w->role == OWNER && !w->direct[0]) {
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "id", w->id);
            tr_jb_kv_str(&jb, "name", w->name);
            tr_jb_kv_str(&jb, "owner", mine);
            tr_jb_kv_int(&jb, "count", gd_walkie_room_count(&w->room));
            tr_jb_kv_bool(&jb, "locked", w->locked);
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
    }
    pthread_mutex_unlock(&w->mu);
    tr_jb_obj_end(&jb);
    free(*answer_args);
    *answer_args = tr_jb_take(&jb, NULL);
    if (*reason) return TR_NEARBY_TURN_AWAY;
    if (join) return ask_owner ? TR_NEARBY_ASK_OWNER : TR_NEARBY_LET_IN;
    return status || (direct && talk == GD_TALK_ON) ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}
