#include "tr_panel_pairing.h"
#include "nearby/tr_nearby_text.h"

#include <stdio.h>
#include <string.h>

/* What the host says about pairing, and what of that opens or ends a sheet. */

const char *const tr_panel_who_names[] = {"everyone", "paired", "nobody"};

static const char *str(const tr_jv_t *v, const char *key) { return tr_jv_str(tr_jv_get(v, key), ""); }

static void copy_name(const tr_jv_t *v, char out[64]) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(str(v, "name"), shown, sizeof(shown));
    snprintf(out, 64, "%s", shown);
}

void tr_panel_pairing_parse(const tr_jv_t *root, tr_panel_state_t *st) {
    st->nearby_who = tr_jv_bool(tr_jv_get(root, "visible"), false) ? TR_PANEL_WHO_EVERYONE : TR_PANEL_WHO_NOBODY;
    for (int i = 0; i < 3; ++i) {
        if (strcmp(str(root, "who"), tr_panel_who_names[i]) == 0) st->nearby_who = (tr_panel_who_t)i;
    }
    st->nearby_passkey = tr_jv_bool(tr_jv_get(root, "passkey"), false);

    const tr_jv_t *paired = tr_jv_get(root, "pairedDevices");
    st->nearby_paired_count = 0;
    for (size_t i = 0; i < tr_jv_len(paired) && i < TR_PANEL_PAIRED_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(paired, i);
        tr_panel_paired_t *d = &st->nearby_paired[st->nearby_paired_count++];
        snprintf(d->id, sizeof(d->id), "%s", str(v, "id"));
        snprintf(d->code, sizeof(d->code), "%s", str(v, "code"));
        copy_name(v, d->name);
    }

    const tr_jv_t *v = tr_jv_get(root, "pairing");
    tr_panel_pairing_t *with = &st->nearby_pairing;
    memset(with, 0, sizeof(*with));
    if (!tr_jv_is_obj(v)) return;
    snprintf(with->id, sizeof(with->id), "%s", str(v, "id"));
    snprintf(with->peer_id, sizeof(with->peer_id), "%s", str(v, "peerId"));
    snprintf(with->code, sizeof(with->code), "%s", str(v, "code"));
    copy_name(v, with->name);
    snprintf(with->state, sizeof(with->state), "%s", str(v, "state"));
    snprintf(with->number, sizeof(with->number), "%s", str(v, "number"));
    snprintf(with->reason, sizeof(with->reason), "%s", str(v, "reason"));
    with->incoming = tr_jv_bool(tr_jv_get(v, "incoming"), false);
}

static bool is(const tr_panel_pairing_t *with, const char *state) { return strcmp(with->state, state) == 0; }

bool tr_panel_pairing_over(const tr_panel_pairing_t *with) {
    return !with->id[0] || is(with, "paired") || is(with, "failed");
}

bool tr_panel_pairing_unasked(const tr_panel_pairing_t *with) {
    return with->incoming && is(with, "paired") && !with->number[0];
}

bool tr_panel_pairing_busy(const tr_panel_state_t *st) {
    return !tr_panel_pairing_over(&st->nearby_pairing) ||
           (st->pair.sheet == TR_PANEL_SHEET_PAIR && !tr_panel_pairing_over(&st->pair.with));
}

/* Never over another pairing, not even a failed one: whoever has just compared its number would
 * confirm the next device with the same click. */
static bool may_interrupt(const tr_panel_state_t *st) {
    return (st->pair.sheet == TR_PANEL_SHEET_NONE || st->pair.sheet == TR_PANEL_SHEET_SETTINGS) &&
           !st->issue_sheet_open && !st->update_sheet_open && !st->addr_dropdown_open && !st->port_editing;
}

static bool listed(const tr_panel_state_t *st, const char *id) {
    for (size_t i = 0; i < st->nearby_paired_count; ++i) {
        if (strcmp(st->nearby_paired[i].id, id) == 0) return true;
    }
    return false;
}

/* Is there something about this pairing that the owner should see without having asked? */
static bool is_news(const tr_panel_state_t *st, const tr_panel_pairing_t *with) {
    if (strcmp(with->id, st->pair.dismissed) == 0) return false;
    return (with->incoming && is(with, "compare")) || (tr_panel_pairing_unasked(with) && listed(st, with->peer_id));
}

static void follow(tr_panel_state_t *st, const tr_panel_pairing_t *now) {
    tr_panel_pairing_t *with = &st->pair.with;
    if (tr_panel_pairing_over(with)) return;
    if (strcmp(with->id, now->id) == 0) {
        *with = *now;
    } else { /* the host forgot it */
        snprintf(with->state, sizeof(with->state), "failed");
        with->reason[0] = '\0';
    }
}

void tr_panel_pairing_merge(tr_panel_state_t *dst, const tr_panel_state_t *src, int64_t now) {
    bool moved = dst->nearby_paired_count != src->nearby_paired_count || dst->nearby_passkey != src->nearby_passkey;
    bool removing = strcmp(dst->pair.removing, TR_PAIR_PASSKEY_ITEM) == 0 && src->nearby_passkey;
    for (size_t i = 0; i < src->nearby_paired_count; ++i) {
        moved = moved || strcmp(dst->nearby_paired[i].id, src->nearby_paired[i].id) != 0;
        removing = removing || strcmp(dst->pair.removing, src->nearby_paired[i].id) == 0;
    }
    dst->nearby_who = src->nearby_who;
    dst->nearby_passkey = src->nearby_passkey;
    dst->nearby_paired_count = src->nearby_paired_count;
    memcpy(dst->nearby_paired, src->nearby_paired, sizeof(dst->nearby_paired));
    dst->nearby_pairing = src->nearby_pairing;
    if (!removing) dst->pair.removing[0] = '\0';

    tr_panel_pairing_t before = dst->pair.with;
    const tr_panel_pairing_t *with = &dst->nearby_pairing;
    /* An answer that did not arrive says nothing about the pairing. */
    if (dst->pair.sheet == TR_PANEL_SHEET_PAIR && src->nearby_available) {
        follow(dst, with);
        /* Removed elsewhere: nothing on this sheet is true any more. */
        if (tr_panel_pairing_unasked(&dst->pair.with) && !listed(dst, dst->pair.with.peer_id)) {
            dst->pair.sheet = TR_PANEL_SHEET_NONE;
        }
    }
    if (src->nearby_available && !dst->pair.followed) {
        dst->pair.followed = true;
        /* What ended before the panel opened is not news. */
        if (tr_panel_pairing_over(with)) memcpy(dst->pair.dismissed, with->id, sizeof(with->id));
    }
    if (is_news(dst, with) && may_interrupt(dst)) {
        dst->pair.sheet = TR_PANEL_SHEET_PAIR;
        dst->pair.with = *with;
        dst->pair.error[0] = dst->pair.removing[0] = '\0';
    }
    moved = moved || strcmp(before.id, dst->pair.with.id) != 0 || strcmp(before.state, dst->pair.with.state) != 0;
    if (moved && dst->pair.sheet != TR_PANEL_SHEET_NONE) dst->pair.moved_ms = now;
}
