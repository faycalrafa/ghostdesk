#include "tr_panel_account.h"
#include "nearby/tr_nearby_text.h"

#include <stdio.h>
#include <string.h>

/* What the host says about the account, and what of that opens the setup. */

const char *const tr_panel_who_names[] = {"everyone", "paired", "nobody"};

static const char *str(const tr_jv_t *v, const char *key) { return tr_jv_str(tr_jv_get(v, key), ""); }

/* A name that somebody else may have chosen */
static void copy_shown(const tr_jv_t *v, const char *key, char out[64]) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    out[0] = '\0';
    if (!str(v, key)[0]) return;
    tr_nearby_display_name(str(v, key), shown, sizeof(shown));
    snprintf(out, 64, "%s", shown);
}

void tr_panel_account_parse(const tr_jv_t *root, tr_panel_state_t *st) {
    st->nearby_who = tr_jv_bool(tr_jv_get(root, "visible"), false) ? TR_PANEL_WHO_EVERYONE : TR_PANEL_WHO_NOBODY;
    for (int i = 0; i < 3; ++i) {
        if (strcmp(str(root, "who"), tr_panel_who_names[i]) == 0) st->nearby_who = (tr_panel_who_t)i;
    }
    copy_shown(tr_jv_get(root, "account"), "user", st->account_user);
    snprintf(st->suggested_user, sizeof(st->suggested_user), "%s", str(root, "suggestedUser"));
    /* A host that says nothing about it cannot be given one. */
    st->setup_done = tr_jv_bool(tr_jv_get(root, "setupDone"), true);

    const tr_jv_t *paired = tr_jv_get(root, "pairedDevices");
    st->nearby_paired_count = 0;
    for (size_t i = 0; i < tr_jv_len(paired) && i < TR_PANEL_PAIRED_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(paired, i);
        tr_panel_paired_t *d = &st->nearby_paired[st->nearby_paired_count++];
        snprintf(d->id, sizeof(d->id), "%s", str(v, "id"));
        snprintf(d->code, sizeof(d->code), "%s", str(v, "code"));
        copy_shown(v, "name", d->name);
        copy_shown(v, "user", d->user);
        d->is_phone = strcmp(str(v, "type"), "phone") == 0;
    }

    const tr_jv_t *v = tr_jv_get(root, "pairing");
    memset(&st->nearby_pairing, 0, sizeof(st->nearby_pairing));
    if (!tr_jv_is_obj(v)) return;
    snprintf(st->nearby_pairing.id, sizeof(st->nearby_pairing.id), "%s", str(v, "id"));
    snprintf(st->nearby_pairing.state, sizeof(st->nearby_pairing.state), "%s", str(v, "state"));
    snprintf(st->nearby_pairing.reason, sizeof(st->nearby_pairing.reason), "%s", str(v, "reason"));
}

bool tr_panel_account_busy(const tr_panel_state_t *st) { return st->pair_again[0] != '\0'; }

static bool may_interrupt(const tr_panel_state_t *st) {
    return st->acct.sheet == TR_PANEL_SHEET_NONE && !st->issue_sheet_open && !st->update_sheet_open &&
           !st->addr_dropdown_open && !st->port_editing;
}

void tr_panel_account_merge(tr_panel_state_t *dst, const tr_panel_state_t *src, int64_t now) {
    bool moved = dst->nearby_paired_count != src->nearby_paired_count ||
                 strcmp(dst->account_user, src->account_user) != 0;
    bool removing = strcmp(dst->acct.removing, TR_ACCOUNT_ITEM) == 0 && src->account_user[0];
    for (size_t i = 0; i < src->nearby_paired_count; ++i) {
        moved = moved || strcmp(dst->nearby_paired[i].id, src->nearby_paired[i].id) != 0;
        removing = removing || strcmp(dst->acct.removing, src->nearby_paired[i].id) == 0;
    }
    dst->nearby_who = src->nearby_who;
    memcpy(dst->account_user, src->account_user, sizeof(dst->account_user));
    memcpy(dst->suggested_user, src->suggested_user, sizeof(dst->suggested_user));
    dst->setup_done = src->setup_done;
    dst->nearby_paired_count = src->nearby_paired_count;
    memcpy(dst->nearby_paired, src->nearby_paired, sizeof(dst->nearby_paired));
    dst->nearby_pairing = src->nearby_pairing;
    if (!removing) dst->acct.removing[0] = '\0';
    if (moved && dst->acct.sheet == TR_PANEL_SHEET_SETTINGS) dst->acct.moved_ms = now;

    if (!src->nearby_available) return; /* an answer that did not arrive says nothing */
    const tr_panel_pairing_t *p = &dst->nearby_pairing;
    if (dst->pair_again[0]) {
        bool same = strcmp(p->id, dst->pair_again) == 0;
        if (same && strcmp(p->state, "failed") == 0) {
            snprintf(dst->toast_text, sizeof(dst->toast_text), "%s", tr_nearby_pair_failure_text(p->reason));
            dst->toast_until_ms = now + 6000;
        }
        if (!same || strcmp(p->state, "failed") == 0 || strcmp(p->state, "paired") == 0) dst->pair_again[0] = '\0';
    }
    if (!dst->setup_done && !dst->acct.offered && may_interrupt(dst)) {
        dst->acct.offered = true;
        dst->acct.sheet = TR_PANEL_SHEET_SETUP;
        dst->acct.changing = dst->acct.typing_ready = dst->acct.can_type = false;
        dst->acct.field = 0;
        dst->acct.typed = dst->acct.repeated = 0;
        dst->acct.error[0] = '\0';
        memcpy(dst->acct.user, dst->suggested_user, sizeof(dst->acct.user));
        dst->acct.moved_ms = now;
    }
}
