#include "tr_panel_rows.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define NEARBY_MAX (sizeof(((tr_panel_state_t *)0)->nearby) / sizeof(((tr_panel_state_t *)0)->nearby[0]))
#define SESSIONS_MAX (sizeof(((tr_panel_state_t *)0)->connected_sessions) / sizeof(tr_panel_session_t))

/* What belongs to what, by index; -1 for nothing. */
typedef struct {
    int transfer_of[NEARBY_MAX]; /* of a device */
    int session_of[NEARBY_MAX];
    int peer_of[NEARBY_MAX];
    int session_device[SESSIONS_MAX];
    int session_peer[SESSIONS_MAX];
    bool peer_joined[TR_TS_MAX_PEERS];
    bool transfer_joined[NEARBY_MAX];
} links_t;

size_t tr_panel_row_count(const tr_panel_state_t *st) { return st->row_count; }

double tr_panel_rows_height(const tr_panel_state_t *st) {
    return st->row_count ? st->rows[st->row_count - 1].y + st->rows[st->row_count - 1].h : 0.0;
}

tr_rect_t tr_panel_row_rect(const tr_layout_t *l, const tr_panel_state_t *st, size_t index, double scroll_y) {
    if (index >= st->row_count) return (tr_rect_t){0.0, 0.0, 0.0, 0.0};
    return (tr_rect_t){l->peers_card.x + 1.0,
                       l->peers_card.y + (double)TR_PEERS_PAD_Y + st->rows[index].y - scroll_y,
                       l->peers_card.w - 2.0, st->rows[index].h};
}

/* As usernames are compared: ASCII letters without their case */
static int folded_compare(const char *a, const char *b) {
    for (;; ++a, ++b) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
        if (x != y || !x) return (int)x - (int)y;
    }
}

static int device_index(const tr_panel_state_t *st, const char *id) {
    for (size_t i = 0; id[0] && i < st->nearby_count; ++i) {
        if (st->nearby[i].kind == TR_PANEL_NEARBY_DEVICE && strcmp(st->nearby[i].id, id) == 0) return (int)i;
    }
    return -1;
}

static const tr_panel_paired_t *paired_entry(const tr_panel_state_t *st, const char *id) {
    for (size_t i = 0; id[0] && i < st->nearby_paired_count; ++i) {
        if (strcmp(st->nearby_paired[i].id, id) == 0) return &st->nearby_paired[i];
    }
    return NULL;
}

static bool from_peer(const tr_panel_session_t *s, const tr_panel_peer_t *peer) {
    return (peer->ipv4[0] && strcmp(peer->ipv4, s->client_ip) == 0) ||
           (peer->ipv6[0] && strcmp(peer->ipv6, s->client_ip) == 0);
}

/* The only device with this Tailscale address: two that share one are not told apart. */
static int device_at(const tr_panel_state_t *st, const char *address) {
    int found = -1;
    for (size_t i = 0; address[0] && i < st->nearby_count; ++i) {
        if (st->nearby[i].kind != TR_PANEL_NEARBY_DEVICE || strcmp(st->nearby[i].tailnet_address, address) != 0) {
            continue;
        }
        if (found >= 0) return -1;
        found = (int)i;
    }
    return found;
}

static void link_all(const tr_panel_state_t *st, links_t *k) {
    memset(k, 0, sizeof(*k));
    for (size_t i = 0; i < NEARBY_MAX; ++i) k->transfer_of[i] = k->session_of[i] = k->peer_of[i] = -1;
    for (size_t i = 0; i < st->peer_count; ++i) {
        int d = device_at(st, st->peers[i].ipv4);
        if (d < 0 || k->peer_of[d] >= 0) continue;
        k->peer_of[d] = (int)i;
        k->peer_joined[i] = true;
    }
    for (size_t i = 0; i < st->nearby_count; ++i) {
        if (st->nearby[i].kind != TR_PANEL_NEARBY_TRANSFER) continue;
        int d = device_index(st, st->nearby[i].id);
        if (d < 0 || k->transfer_of[d] >= 0) continue;
        k->transfer_of[d] = (int)i;
        k->transfer_joined[i] = true;
    }
    for (size_t i = 0; i < st->connected_session_count; ++i) {
        const tr_panel_session_t *s = &st->connected_sessions[i];
        int d = device_index(st, s->device_id);
        k->session_peer[i] = -1;
        /* Without a device, the Tailscale computer that the viewer comes from. */
        for (size_t j = 0; !s->device_id[0] && j < st->peer_count; ++j) {
            if (!from_peer(s, &st->peers[j])) continue;
            d = device_at(st, st->peers[j].ipv4);
            if (d < 0) k->session_peer[i] = (int)j;
            break;
        }
        k->session_device[i] = d;
        if (d >= 0 && k->session_of[d] < 0) k->session_of[d] = (int)i;
    }
}

static tr_panel_row_t *add(tr_panel_state_t *st, tr_panel_row_kind_t kind) {
    /* There is room for every device, session and computer; the last row would give way. */
    if (st->row_count == TR_PANEL_ROWS_MAX) st->row_count--;
    tr_panel_row_t *r = &st->rows[st->row_count++];
    memset(r, 0, sizeof(*r));
    r->kind = kind;
    r->nearby = r->transfer = r->session = r->peer = -1;
    return r;
}

/* Both lie in the state, which snprintf() may not be given twice. */
static void set_label(tr_panel_row_t *r, const char *label) {
    size_t n = strnlen(label, sizeof(r->label) - 1);
    memcpy(r->label, label, n);
    r->label[n] = '\0';
}

typedef enum { GROUP_OWN, GROUP_USER, GROUP_OTHER } group_t;

bool tr_panel_rows_lookalike(const tr_panel_state_t *st, const char *id, const char *user) {
    return user[0] && st->account_user[0] && folded_compare(user, st->account_user) == 0 && !paired_entry(st, id);
}

static group_t group_of(const tr_panel_state_t *st, const tr_panel_nearby_row_t *d) {
    if (d->paired || (d->user[0] && st->account_user[0] && folded_compare(d->user, st->account_user) == 0)) {
        return GROUP_OWN;
    }
    return d->user[0] ? GROUP_USER : GROUP_OTHER;
}

/* A device, then whatever of it did not fit its one row */
static void add_device(tr_panel_state_t *st, const links_t *k, int d) {
    tr_panel_row_t *r = add(st, TR_PANEL_ROW_DEVICE);
    r->nearby = d;
    r->transfer = k->transfer_of[d];
    r->session = k->session_of[d];
    r->peer = k->peer_of[d];
    for (size_t i = 0; i < st->connected_session_count; ++i) {
        if (k->session_device[i] != d || (int)i == k->session_of[d]) continue;
        r = add(st, TR_PANEL_ROW_SESSION);
        r->session = (int)i;
        set_label(r, st->nearby[d].name);
    }
    for (size_t i = 0; i < st->nearby_count; ++i) {
        if (st->nearby[i].kind != TR_PANEL_NEARBY_TRANSFER || k->transfer_joined[i] ||
            device_index(st, st->nearby[i].id) != d) {
            continue;
        }
        add(st, TR_PANEL_ROW_TRANSFER)->transfer = (int)i;
    }
}

/* What is of a device that is not listed: of a paired one with `own`, else of anyone else. */
static void add_unlisted(tr_panel_state_t *st, const links_t *k, bool own) {
    for (size_t i = 0; i < st->nearby_count; ++i) {
        const tr_panel_nearby_row_t *t = &st->nearby[i];
        if (t->kind != TR_PANEL_NEARBY_TRANSFER || device_index(st, t->id) >= 0 ||
            (paired_entry(st, t->id) != NULL) != own) {
            continue;
        }
        add(st, TR_PANEL_ROW_TRANSFER)->transfer = (int)i;
    }
    for (size_t i = 0; i < st->connected_session_count; ++i) {
        const tr_panel_session_t *s = &st->connected_sessions[i];
        const tr_panel_paired_t *d = paired_entry(st, s->device_id);
        if (k->session_device[i] >= 0 || (d != NULL) != own || k->session_peer[i] >= 0) continue;
        tr_panel_row_t *r = add(st, TR_PANEL_ROW_SESSION);
        r->session = (int)i;
        set_label(r, d ? d->name : s->client_ip[0] ? s->client_ip : "Viewer");
    }
}

static void add_peers(tr_panel_state_t *st, const links_t *k) {
    for (size_t i = 0; i < st->peer_count; ++i) {
        if (k->peer_joined[i]) continue;
        tr_panel_row_t *r = add(st, TR_PANEL_ROW_PEER);
        r->peer = (int)i;
        for (size_t s = 0; s < st->connected_session_count; ++s) {
            if (k->session_device[s] >= 0 || k->session_peer[s] != (int)i) continue;
            if (r->session < 0) {
                r->session = (int)s;
                continue;
            }
            tr_panel_row_t *more = add(st, TR_PANEL_ROW_SESSION);
            more->session = (int)s;
            set_label(more, st->peers[i].hostname);
            r = &st->rows[st->row_count - 1];
        }
    }
}

static void add_heading(tr_panel_state_t *st, bool shown, const char *label) {
    if (shown) set_label(add(st, TR_PANEL_ROW_HEADING), label);
}

static void build_groups(tr_panel_state_t *st, const links_t *k) {
    /* Which usernames there are, and what else */
    int users[NEARBY_MAX];
    size_t user_count = 0;
    bool own = false, other = false;
    for (size_t i = 0; i < st->nearby_count; ++i) {
        const tr_panel_nearby_row_t *d = &st->nearby[i];
        if (d->kind == TR_PANEL_NEARBY_TRANSFER && device_index(st, d->id) < 0) {
            if (paired_entry(st, d->id)) own = true;
            else other = true;
        }
        if (d->kind != TR_PANEL_NEARBY_DEVICE) continue;
        group_t g = group_of(st, d);
        own = own || g == GROUP_OWN;
        other = other || g == GROUP_OTHER;
        if (g != GROUP_USER) continue;
        size_t at = 0;
        while (at < user_count && folded_compare(st->nearby[users[at]].user, d->user) < 0) at++;
        if (at < user_count && folded_compare(st->nearby[users[at]].user, d->user) == 0) continue;
        memmove(&users[at + 1], &users[at], (user_count - at) * sizeof(users[0]));
        users[at] = (int)i;
        user_count++;
    }
    for (size_t i = 0; i < st->connected_session_count; ++i) {
        if (k->session_device[i] >= 0 || k->session_peer[i] >= 0) continue;
        if (paired_entry(st, st->connected_sessions[i].device_id)) own = true;
        else other = true;
    }
    for (size_t i = 0; i < st->peer_count; ++i) other = other || !k->peer_joined[i];
    bool headings = st->account_user[0] || (size_t)own + user_count + (size_t)other >= 2;

    if (own) {
        add_heading(st, headings, "My devices");
        for (size_t i = 0; i < st->nearby_count; ++i) {
            if (st->nearby[i].kind == TR_PANEL_NEARBY_DEVICE && group_of(st, &st->nearby[i]) == GROUP_OWN) {
                add_device(st, k, (int)i);
            }
        }
        add_unlisted(st, k, true);
    }
    for (size_t u = 0; u < user_count; ++u) {
        const char *user = st->nearby[users[u]].user;
        add_heading(st, headings, user);
        for (size_t i = 0; i < st->nearby_count; ++i) {
            const tr_panel_nearby_row_t *d = &st->nearby[i];
            if (d->kind == TR_PANEL_NEARBY_DEVICE && group_of(st, d) == GROUP_USER && folded_compare(d->user, user) == 0) {
                add_device(st, k, (int)i);
            }
        }
    }
    if (other) {
        add_heading(st, headings, "Other devices");
        for (size_t i = 0; i < st->nearby_count; ++i) {
            if (st->nearby[i].kind == TR_PANEL_NEARBY_DEVICE && group_of(st, &st->nearby[i]) == GROUP_OTHER) {
                add_device(st, k, (int)i);
            }
        }
        add_unlisted(st, k, false);
        add_peers(st, k);
    }
}

static void mix(uint64_t *h, const char *text) {
    for (const char *c = text; *c; ++c) *h = (*h ^ (unsigned char)*c) * 0x100000001B3ULL;
    *h = (*h ^ 0xFF) * 0x100000001B3ULL;
}

/* Changes when a row, or what its button does, changes. */
static uint64_t signature(const tr_panel_state_t *st) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < st->row_count; ++i) {
        const tr_panel_row_t *r = &st->rows[i];
        const tr_panel_nearby_row_t *d = r->nearby >= 0 ? &st->nearby[r->nearby] : NULL;
        const tr_panel_nearby_row_t *t = r->transfer >= 0 ? &st->nearby[r->transfer] : NULL;
        char kind[8];
        snprintf(kind, sizeof(kind), "%d%d%d", (int)r->kind, d && d->paired, d && d->removed);
        mix(&h, kind);
        mix(&h, r->label);
        mix(&h, d ? d->id : "");
        mix(&h, d ? d->transfer : "");
        mix(&h, t ? t->transfer : "");
        mix(&h, r->session >= 0 ? st->connected_sessions[r->session].id : "");
        mix(&h, r->peer >= 0 ? st->peers[r->peer].dns : "");
    }
    return h;
}

void tr_panel_rows_build(tr_panel_state_t *st) {
    links_t k;
    link_all(st, &k);
    st->row_count = 0;
    for (size_t i = 0; i < st->nearby_count; ++i) { /* requests to control come first */
        if (st->nearby[i].kind == TR_PANEL_NEARBY_CONTROL) add(st, TR_PANEL_ROW_REQUEST)->nearby = (int)i;
    }
    for (size_t i = 0; i < st->nearby_count; ++i) {
        if (st->nearby[i].kind == TR_PANEL_NEARBY_REQUEST) add(st, TR_PANEL_ROW_REQUEST)->nearby = (int)i;
    }
    build_groups(st, &k);
    if (st->row_count == 0 && st->nearby_count == 1 && st->nearby[0].kind == TR_PANEL_NEARBY_NONE) {
        add(st, TR_PANEL_ROW_NONE)->nearby = 0;
    }
    double y = 0.0;
    for (size_t i = 0; i < st->row_count; ++i) {
        st->rows[i].y = y;
        st->rows[i].h = st->rows[i].kind == TR_PANEL_ROW_HEADING ? TR_PANEL_HEADING_H : TR_PEER_ROW_H;
        y += st->rows[i].h;
    }
    uint64_t now = signature(st);
    if (now != st->rows_signature) st->nearby_moved_ms = tr_panel_monotonic_ms();
    st->rows_signature = now;
}
