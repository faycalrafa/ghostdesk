/* Live in-memory traffic list for `node/traffic` (never stored or logged; R18). */
#include "gd_node_internal.h"
#include "nearby/tr_nearby_text.h"
#include "net/gd_dir.h"
#include "net/gd_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma weak gd_dir_source

#define TRAFFIC_RING 64
#define TRAFFIC_WAITING_MAX 32
#define TRAFFIC_ENDED_MS 60000
#define RATE_SAMPLES 16
#define RATE_WINDOW_MS 5000
#define KNOWN_MAX 192

typedef struct { int64_t ms; uint64_t in_total, out_total; } rate_sample_t;
typedef struct {
    bool used, ended;
    uint64_t id, in_bytes, out_bytes;
    int64_t flow_id, since_ms, last_seen_ms, until_ms;
    char user[17], client[64], peer[64];
} relay_flow_t;
struct gd_traffic_state {
    uint64_t next_id, last_edge_in, last_edge_out, total_in, total_out;
    bool have_edge_totals;
    gd_traffic_t ring[TRAFFIC_RING];
    size_t head, sample_head, sample_count;
    relay_flow_t flows[TRAFFIC_RING];
    rate_sample_t samples[RATE_SAMPLES];
};
typedef struct { char id[TR_NEARBY_ID_LEN + 1], name[64]; } known_entry_t;
typedef struct { known_entry_t entries[KNOWN_MAX]; size_t count; } known_list_t;

static struct gd_traffic_state *ensure_state(gd_node_t *n) {
    if (!n->traffic && (n->traffic = calloc(1, sizeof(*n->traffic)))) n->traffic->next_id = 1;
    return n->traffic;
}
void gd_node_traffic_free(gd_node_t *n) { if (n) { free(n->traffic); n->traffic = NULL; } }

static void record_rate(struct gd_traffic_state *st, int64_t now_mono, uint64_t add_in, uint64_t add_out) {
    st->total_in += add_in;
    st->total_out += add_out;
    if (st->sample_count > 0) {
        size_t last = (st->sample_head + st->sample_count - 1) % RATE_SAMPLES;
        if (now_mono - st->samples[last].ms < 200) {
            st->samples[last].in_total = st->total_in;
            st->samples[last].out_total = st->total_out;
            return;
        }
    }
    if (st->sample_count < RATE_SAMPLES) {
        size_t idx = (st->sample_head + st->sample_count++) % RATE_SAMPLES;
        st->samples[idx] = (rate_sample_t){now_mono, st->total_in, st->total_out};
    } else {
        st->samples[st->sample_head] = (rate_sample_t){now_mono, st->total_in, st->total_out};
        st->sample_head = (st->sample_head + 1) % RATE_SAMPLES;
    }
}

static void calc_rate(const struct gd_traffic_state *st, int64_t now_mono, uint64_t *in_rate, uint64_t *out_rate) {
    *in_rate = *out_rate = 0;
    if (!st || st->sample_count < 2) return;
    const rate_sample_t *base = NULL;
    for (size_t i = 0; i < st->sample_count; ++i) {
        const rate_sample_t *s = &st->samples[(st->sample_head + i) % RATE_SAMPLES];
        if (now_mono - s->ms <= RATE_WINDOW_MS) {
            base = s;
            break;
        }
    }
    if (!base) base = &st->samples[(st->sample_head + st->sample_count - 1) % RATE_SAMPLES];
    int64_t dt = now_mono - base->ms;
    if (dt < 500) dt = 500;
    if (dt > RATE_WINDOW_MS) dt = RATE_WINDOW_MS;
    if (st->total_in >= base->in_total) *in_rate = ((st->total_in - base->in_total) * 1000u) / (uint64_t)dt;
    if (st->total_out >= base->out_total) *out_rate = ((st->total_out - base->out_total) * 1000u) / (uint64_t)dt;
}

void gd_node_traffic_job(gd_node_t *n, const char *kind, const char *peer, const char *other, const char *via,
                         const char *link, uint64_t in_bytes, uint64_t out_bytes, const char *status) {
    if (!n || !kind || !status) return;
    struct gd_traffic_state *st = ensure_state(n);
    if (!st) return;
    int64_t now_mono = tr_nearby_now_ms(), wall = gd_node_wall_ms();
    bool ended = strcmp(status, "active") != 0 && strcmp(status, "waiting") != 0;
    gd_traffic_t *slot = &st->ring[st->head];
    st->head = (st->head + 1) % TRAFFIC_RING;
    *slot = (gd_traffic_t){
        .id = st->next_id++,
        .in_bytes = in_bytes,
        .out_bytes = out_bytes,
        .since_ms = wall,
        .until_ms = ended ? now_mono + TRAFFIC_ENDED_MS : 0,
    };
    snprintf(slot->kind, sizeof(slot->kind), "%s", kind);
    snprintf(slot->peer, sizeof(slot->peer), "%s", peer ? peer : "");
    snprintf(slot->other, sizeof(slot->other), "%s", other ? other : "");
    snprintf(slot->via, sizeof(slot->via), "%s", via && via[0] ? via : "lan");
    snprintf(slot->link, sizeof(slot->link), "%s", link ? link : "");
    snprintf(slot->status, sizeof(slot->status), "%s", status);
    if (in_bytes || out_bytes) record_rate(st, now_mono, in_bytes, out_bytes);
}

void gd_node_traffic_stats(gd_node_t *n, const tr_jv_t *msg) {
    if (!n || !msg) return;
    struct gd_traffic_state *st = ensure_state(n);
    if (!st) return;
    int64_t now_mono = tr_nearby_now_ms(), wall = gd_node_wall_ms();
    uint64_t cur_in = (uint64_t)tr_jv_i64(tr_jv_get(msg, "in"), 0), cur_out = (uint64_t)tr_jv_i64(tr_jv_get(msg, "out"), 0);
    uint64_t din = st->have_edge_totals && cur_in >= st->last_edge_in ? cur_in - st->last_edge_in : 0;
    uint64_t dout = st->have_edge_totals && cur_out >= st->last_edge_out ? cur_out - st->last_edge_out : 0;
    st->have_edge_totals = true; st->last_edge_in = cur_in; st->last_edge_out = cur_out;
    record_rate(st, now_mono, din, dout);
    const tr_jv_t *flows = tr_jv_get(msg, "flows");
    for (size_t i = 0; i < tr_jv_len(flows) && i < TRAFFIC_RING; ++i) {
        const tr_jv_t *f = tr_jv_at(flows, i);
        int64_t fid = tr_jv_i64(tr_jv_get(f, "id"), -1);
        if (fid < 0) continue;
        relay_flow_t *slot = NULL, *spare = NULL;
        for (size_t k = 0; k < TRAFFIC_RING; ++k) {
            if (st->flows[k].used && !st->flows[k].ended && st->flows[k].flow_id == fid) { slot = &st->flows[k]; break; }
            if (!spare && (!st->flows[k].used || (st->flows[k].ended && now_mono >= st->flows[k].until_ms))) spare = &st->flows[k];
        }
        if (!slot && (slot = spare))
            *slot = (relay_flow_t){.used = true, .id = st->next_id++, .flow_id = fid, .since_ms = wall - tr_jv_i64(tr_jv_get(f, "age"), 0) * 1000};
        if (!slot) continue;
        snprintf(slot->user, sizeof(slot->user), "%s", tr_jv_str(tr_jv_get(f, "user"), ""));
        snprintf(slot->client, sizeof(slot->client), "%s", tr_jv_str(tr_jv_get(f, "client"), ""));
        snprintf(slot->peer, sizeof(slot->peer), "%s", tr_jv_str(tr_jv_get(f, "peer"), ""));
        slot->in_bytes = (uint64_t)tr_jv_i64(tr_jv_get(f, "in"), 0); slot->out_bytes = (uint64_t)tr_jv_i64(tr_jv_get(f, "out"), 0);
        slot->last_seen_ms = now_mono; slot->ended = false; slot->until_ms = 0;
    }
    for (size_t k = 0; k < TRAFFIC_RING; ++k)
        if (st->flows[k].used && !st->flows[k].ended && st->flows[k].last_seen_ms != now_mono)
            st->flows[k].ended = true, st->flows[k].until_ms = now_mono + TRAFFIC_ENDED_MS;
}

static void add_known(known_list_t *kl, const char *id, const char *name) {
    if (!id || !id[0] || !name || !name[0] || kl->count >= KNOWN_MAX) return;
    for (size_t i = 0; i < kl->count; ++i) {
        if (strcmp(kl->entries[i].id, id) == 0) return;
    }
    snprintf(kl->entries[kl->count].id, sizeof(kl->entries[0].id), "%s", id);
    snprintf(kl->entries[kl->count].name, sizeof(kl->entries[0].name), "%s", name);
    ++kl->count;
}

static void gather_known_unlocked(gd_node_t *n, known_list_t *kl) {
    if (n->n->trust) {
        tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
        size_t pn = tr_nearby_trust_list(n->n->trust, paired);
        for (size_t i = 0; i < pn; ++i) add_known(kl, paired[i].id, paired[i].name);
    }
    tr_nearby_friends_t *fr = tr_nearby_friends_of(n->n);
    if (fr) {
        tr_nearby_friend_t friends[TR_NEARBY_FRIENDS_MAX];
        size_t fn = tr_nearby_friends_list(fr, friends);
        for (size_t i = 0; i < fn; ++i) {
            add_known(kl, friends[i].id, friends[i].name);
            add_known(kl, friends[i].person, friends[i].name);
            if (friends[i].card) {
                for (size_t d = 0; d < friends[i].card->count; ++d)
                    add_known(kl, friends[i].card->devices[d], friends[i].name);
            }
        }
        tr_nearby_friends_list_free(friends, fn);
    }
    tr_nearby_device_t devs[TR_NEARBY_DEVICES_MAX];
    size_t dn = tr_nearby_devices(n->n, devs, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < dn; ++i) add_known(kl, devs[i].id, devs[i].name);
}

static const char *lookup_name(const known_list_t *kl, const char *id, bool prefix16) {
    if (!id || !id[0]) return "";
    for (size_t i = 0; i < kl->count; ++i) {
        if (prefix16 ? strncmp(kl->entries[i].id, id, 16) == 0 : strcmp(kl->entries[i].id, id) == 0)
            return kl->entries[i].name;
    }
    return "";
}

static void write_party(tr_jb_t *jb, const char *key, const char *raw_id, const known_list_t *kl, bool prefix16) {
    tr_jb_key(jb, key);
    if (!raw_id || !raw_id[0]) { tr_jb_null(jb); return; }
    char code[TR_NEARBY_CODE_LEN + 1];
    const char *shown = tr_nearby_code(raw_id, code) ? code : raw_id;
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "name", lookup_name(kl, raw_id, prefix16));
    tr_jb_kv_str(jb, "code", shown);
    tr_jb_obj_end(jb);
}

static int cmp_rows(const void *a, const void *b) {
    const gd_traffic_t *ra = a, *rb = b;
    int aa = strcmp(ra->status, "active") == 0 ? 0 : 1;
    int ab = strcmp(rb->status, "active") == 0 ? 0 : 1;
    if (aa != ab) return aa - ab;
    if (ra->since_ms != rb->since_ms) return ra->since_ms > rb->since_ms ? -1 : 1;
    return ra->id > rb->id ? -1 : ra->id < rb->id ? 1 : 0;
}

void gd_node_traffic_json(gd_node_t *n, tr_jb_t *out) {
    known_list_t *kl = calloc(1, sizeof(*kl));
    tr_reach_pass_t passes[16];
    size_t pass_n = tr_reach_passing(n->n, passes, 16);
    if (kl) gather_known_unlocked(n, kl);
    char master_id[33] = "", master_reg[33] = "";
    gd_net_t *net = gd_services_net(n->services);
    gd_dir_t *dir = net ? gd_net_dir(net) : NULL;
    if (dir && gd_dir_source) (void)gd_dir_source(dir, master_id, master_reg);

    gd_traffic_t rows[TRAFFIC_RING * 2 + TRAFFIC_WAITING_MAX];
    size_t rcount = 0;
    uint64_t in_rate = 0, out_rate = 0;
    int64_t now_mono = tr_nearby_now_ms(), wall = gd_node_wall_ms();
    bool any_on = false;
    pthread_mutex_lock(&n->mu);
    any_on = n->on || n->relay;
    if (any_on && kl) {
        for (size_t i = 0; i < NODE_PEERS; ++i) add_known(kl, n->peers[i].id, n->peers[i].name);
        for (size_t i = 0; i < NODE_SEEN_MAX; ++i) add_known(kl, n->seen[i].peer.id, n->seen[i].peer.name);
        if (n->reg) {
            for (size_t i = 0; i < NODE_REG_MAX; ++i) add_known(kl, n->reg[i].peer.id, n->reg[i].peer.name);
        }
    }
    if (any_on) {
        const struct gd_traffic_state *st = n->traffic;
        if (st) calc_rate(st, now_mono, &in_rate, &out_rate);
        for (size_t i = 0; st && i < TRAFFIC_RING; ++i) {
            const gd_traffic_t *r = &st->ring[i];
            if (!r->id || (r->until_ms && now_mono >= r->until_ms)) continue;
            if (strcmp(r->status, "waiting") == 0) continue; /* store lists current waiting jobs below */
            rows[rcount++] = *r;
        }
        gd_node_job_t **jobs = NULL;
        size_t jn = gd_node_store_list(n->store, &jobs);
        size_t start = jn > TRAFFIC_WAITING_MAX ? jn - TRAFFIC_WAITING_MAX : 0;
        for (size_t i = start; i < jn; ++i) {
            const gd_node_job_t *j = jobs[i];
            gd_traffic_t *w = &rows[rcount++];
            *w = (gd_traffic_t){.id = 0x100000000ULL + i, .in_bytes = j->size, .since_ms = j->at};
            snprintf(w->kind, sizeof(w->kind), "keep");
            snprintf(w->peer, sizeof(w->peer), "%s", j->from[0] ? j->from : j->giver);
            snprintf(w->other, sizeof(w->other), "%s", j->to_count ? j->to[0] : "");
            snprintf(w->via, sizeof(w->via), "%s", !j->from[0] && master_id[0] ? "master" : "lan");
            snprintf(w->link, sizeof(w->link), "%s", !j->from[0] && master_id[0] ? master_id : "");
            snprintf(w->status, sizeof(w->status), "waiting");
        }
        for (size_t i = 0; st && i < TRAFFIC_RING; ++i) {
            const relay_flow_t *f = &st->flows[i];
            if (!f->used || (f->ended && now_mono >= f->until_ms)) continue;
            gd_traffic_t *r = &rows[rcount++];
            *r = (gd_traffic_t){.id = f->id, .in_bytes = f->in_bytes, .out_bytes = f->out_bytes, .since_ms = f->since_ms};
            snprintf(r->kind, sizeof(r->kind), "relay");
            snprintf(r->peer, sizeof(r->peer), "%s", f->user);
            snprintf(r->via, sizeof(r->via), "relay");
            snprintf(r->link, sizeof(r->link), "%s", f->client);
            snprintf(r->status, sizeof(r->status), "%s", f->ended ? "ended" : "active");
        }
        for (size_t i = 0; i < pass_n && rcount < sizeof(rows) / sizeof(rows[0]); ++i) {
            gd_traffic_t *r = &rows[rcount++];
            *r = (gd_traffic_t){.id = 0x200000000ULL + i, .in_bytes = passes[i].bytes, .out_bytes = passes[i].bytes, .since_ms = wall};
            snprintf(r->kind, sizeof(r->kind), "pass");
            snprintf(r->peer, sizeof(r->peer), "%s", passes[i].from);
            snprintf(r->other, sizeof(r->other), "%s", passes[i].to);
            snprintf(r->via, sizeof(r->via), "internet");
            snprintf(r->status, sizeof(r->status), "active");
        }
    }
    pthread_mutex_unlock(&n->mu);
    if (rcount > 1) qsort(rows, rcount, sizeof(rows[0]), cmp_rows);
    tr_jb_obj_begin(out);
    tr_jb_kv_arr_begin(out, "rows");
    for (size_t i = 0; i < rcount; ++i) {
        const gd_traffic_t *r = &rows[i];
        bool is_relay = strcmp(r->kind, "relay") == 0;
        bool is_stream = is_relay || strcmp(r->kind, "pass") == 0;
        tr_jb_obj_begin(out);
        tr_jb_kv_uint(out, "id", r->id); tr_jb_kv_str(out, "kind", r->kind);
        write_party(out, "peer", r->peer, kl, is_relay);
        write_party(out, "other", r->other, kl, false);
        tr_jb_kv_str(out, "content", is_stream ? "stream" : "message");
        tr_jb_kv_str(out, "via", r->via); tr_jb_kv_str(out, "link", r->link);
        tr_jb_kv_uint(out, "in", r->in_bytes); tr_jb_kv_uint(out, "out", r->out_bytes);
        tr_jb_kv_str(out, "status", r->status); tr_jb_kv_int(out, "since", r->since_ms);
        tr_jb_obj_end(out);
    }
    tr_jb_arr_end(out);
    tr_jb_kv_obj_begin(out, "rate"); tr_jb_kv_uint(out, "in", in_rate); tr_jb_kv_uint(out, "out", out_rate); tr_jb_obj_end(out);
    tr_jb_obj_end(out);
    free(kl);
}
