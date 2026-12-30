#include "gd_ways.h"

#include "nearby/tr_reach.h"
#include "net/gd_net.h"

#include <stdio.h>
#include <string.h>

#pragma weak gd_net_way
#pragma weak gd_net_way_relay
#pragma weak tr_nearby_ways
#pragma weak tr_nearby_code
#pragma weak tr_reach_is_wan

bool gd_ways_listed(const tr_nearby_device_t *list, size_t count, const char *id) {
    size_t i = 0;
    while (i < count && strcmp(list[i].id, id) != 0) ++i;
    return i < count;
}

bool gd_ways_there(const tr_nearby_device_t *list, size_t count, const tr_nearby_friend_t *f) {
    bool yes = gd_ways_listed(list, count, f->id);
    for (size_t i = 0; !yes && f->card && i < f->card->count; ++i) {
        yes = gd_ways_listed(list, count, f->card->devices[i]);
    }
    return yes;
}

const char *gd_ways_route_of(tr_nearby_t *n, const tr_nearby_device_t *d) {
    if (d->via_bluetooth) return "bluetooth";
    if (d->via_direct) return "direct";
    if (d->via_tailnet) return "tailnet";
    if (!d->via_reach) return "lan";
    if (d->through[0]) return "node";
    return tr_reach_is_wan && tr_reach_is_wan(n, d->id) ? "internet" : "router";
}

void gd_ways_json(tr_nearby_t *n, struct gd_net *net, const char *id, tr_jb_t *jb) {
    tr_nearby_way_t ways[TR_NEARBY_ROUTES];
    size_t count = (n && id && tr_nearby_ways) ? tr_nearby_ways(n, id, ways) : 0;
    tr_jb_kv_arr_begin(jb, "ways");
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_way_t *w = &ways[i];
        char addr[64] = "", code[TR_NEARBY_CODE_LEN + 1] = "", relay[16] = "";
        int64_t since = w->seen_ms;
        if (w->kind == TR_NEARBY_REACH && !w->via[0] && net && gd_net_way) {
            char net_addr[32] = "";
            int64_t net_since = 0;
            if (gd_net_way(net, id, net_addr, &net_since)) {
                snprintf(addr, sizeof(addr), "%s", net_addr);
                since = net_since;
            }
            if (gd_net_way_relay) gd_net_way_relay(net, id, relay);
        } else if (w->ip[0] && w->port) {
            snprintf(addr, sizeof(addr), "%s:%u", w->ip, (unsigned)w->port);
        }
        if (w->via[0] && tr_nearby_code) (void)tr_nearby_code(w->via, code);
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "kind", tr_nearby_route_name(w->kind));
        tr_jb_kv_str(jb, "addr", addr);
        tr_jb_kv_str(jb, "through", w->through);
        tr_jb_kv_str(jb, "code", code);
        tr_jb_kv_int(jb, "since", since);
        if (w->kind == TR_NEARBY_REACH) tr_jb_kv_str(jb, "relay", relay);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}
