#pragma once

#include "nearby/tr_nearby.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>

struct gd_net;

bool gd_ways_listed(const tr_nearby_device_t *list, size_t count, const char *id);
bool gd_ways_there(const tr_nearby_device_t *list, size_t count, const tr_nearby_friend_t *f);
const char *gd_ways_route_of(tr_nearby_t *n, const tr_nearby_device_t *d);
void gd_ways_json(tr_nearby_t *n, struct gd_net *net, const char *id, tr_jb_t *jb);
