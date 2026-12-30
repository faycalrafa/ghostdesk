/* Multiple ways for one stream (R24): LO2 probe, direct upgrade, and relay failover. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include "../third_party/kcp/ikcp.h"

#define LO2_HDR 16
#define LO2_ASK 1
#define LO2_BACK 2
#define LO2_USE 3
#define LO2_AT 4

#define ASK_EVERY_MS 200
#define PROBE_MS 3000
#define STALE_MS 4000
#define PROBE_1_MS 10000
#define PROBE_2_MS 30000
#define PROBE_MAX_MS 120000
#define NET_CHANGE_MS 1000
#define AT_EVERY_MS 2000
#define STALE_WAIT_MS 1000 /* for another way to answer, before a new relay is asked for */
#define WANT_EVERY_MS 3000
#define NEED_GOOD 3
#define MAX_BAD 3

static uint32_t get32be(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put32be(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

static uint32_t next_num(lo_stream_t *s) {
  if (++s->next_ask == 0) s->next_ask = 1;
  return s->next_ask;
}

static void send_lo2(lo_net_t *net, const lo_stream_t *s, const lo_addr_t *to, uint8_t kind, uint32_t num,
                     const lo_addr_t *addrs, size_t count) {
  uint8_t pkt[LO2_HDR + LO_EP_MAX * 6];
  if (count > LO_EP_MAX) count = LO_EP_MAX;
  memcpy(pkt, "LO2", 3);
  memcpy(pkt + 3, s->n, 8);
  pkt[11] = kind;
  put32be(pkt + 12, num);
  for (size_t i = 0; i < count; i++) {
    uint8_t *p = pkt + LO2_HDR + i * 6;
    memcpy(p, addrs[i].ip, 4);
    p[4] = (uint8_t)(addrs[i].port >> 8);
    p[5] = (uint8_t)addrs[i].port;
  }
  lo_send(net, to, pkt, LO2_HDR + count * 6);
}

static void send_at(lo_net_t *net, lo_stream_t *s) {
  lo_addr_t list[LO_EP_MAX];
  size_t count = 0;
  s->at_ms = net->now;
  if (net->has_outside && net->outside.port) list[count++] = net->outside;
  send_lo2(net, s, &s->way[s->on].at, LO2_AT, next_num(s), list, count);
}

static void schedule_probe(lo_stream_t *s, int64_t now) {
  int64_t delay = s->probe_step == 0 ? PROBE_1_MS : (s->probe_step == 1 ? PROBE_2_MS : PROBE_MAX_MS);
  if (s->probe_step < 2) s->probe_step++;
  s->probe_at = now + delay;
}

static int way_find(const lo_stream_t *s, const lo_addr_t *addr) {
  for (int i = 0; i < LO_WAYS_MAX; i++)
    if (s->way[i].at.port && lo_addr_same(&s->way[i].at, addr)) return i;
  return -1;
}

static int way_add(lo_stream_t *s, const lo_addr_t *addr, bool ok) {
  if (!addr || !addr->port) return -1;
  int idx = way_find(s, addr);
  if (idx >= 0) return idx;
  /* Pick an empty slot first, then a non-on unverified slot, then oldest non-on slot. */
  int pick = -1;
  for (int i = 0; i < LO_WAYS_MAX; i++) {
    if (i == s->on) continue;
    if (!s->way[i].at.port) {
      pick = i;
      break;
    }
  }
  if (pick < 0) {
    for (int i = 0; i < LO_WAYS_MAX; i++) {
      if (i == s->on || s->way[i].ok) continue;
      if (pick < 0 || s->way[i].asked < s->way[pick].asked) pick = i;
    }
  }
  if (pick < 0) {
    for (int i = 0; i < LO_WAYS_MAX; i++) {
      if (i == s->on) continue;
      if (pick < 0 || s->way[i].heard < s->way[pick].heard) pick = i;
    }
  }
  if (pick < 0) return -1;
  memset(&s->way[pick], 0, sizeof(s->way[pick]));
  s->way[pick].at = *addr;
  s->way[pick].ok = ok;
  s->ask_num[pick] = 0;
  s->last_back[pick] = 0;
  return pick;
}

static bool way_is_stale(const lo_stream_t *s, int64_t now) {
  const lo_way_t *cur = &s->way[s->on];
  if (cur->bad >= MAX_BAD) return true;
  return ikcp_waitsnd(s->kcp) > 0 && cur->heard >= 0 && now - cur->heard >= STALE_MS;
}

static bool all_ways_bad(const lo_stream_t *s) {
  for (int i = 0; i < LO_WAYS_MAX; i++)
    if (s->way[i].at.port && s->way[i].bad < MAX_BAD) return false;
  return true;
}

/* Asks for a new relay; again after a while, since the word about it may get lost. */
static void want_way(lo_net_t *net, lo_stream_t *s) {
  if (!net->ops.want_way || (s->want_sent && net->now < s->want_ms)) return;
  s->want_sent = true;
  s->want_ms = net->now + WANT_EVERY_MS;
  net->ops.want_way(net->ops.user, s);
}

static int best_other_ok(const lo_stream_t *s) {
  int best = -1;
  for (int i = 0; i < LO_WAYS_MAX; i++) {
    if (i == s->on || !s->way[i].at.port || !s->way[i].ok) continue;
    if (best < 0) {
      best = i;
      continue;
    }
    bool idir = s->way[i].at.via == 0, bdir = s->way[best].at.via == 0;
    if ((idir && !bdir) || (idir == bdir && s->way[i].heard > s->way[best].heard)) best = i;
  }
  return best;
}

static void switch_way(lo_net_t *net, lo_stream_t *s, int idx, bool send_use_pkt) {
  if (idx < 0 || idx >= LO_WAYS_MAX || !s->way[idx].ok) return;
  if (s->on == (uint8_t)idx) return;
  s->on = (uint8_t)idx;
  s->way[idx].use = false;
  s->way[idx].bad = 0;
  s->way[idx].heard = net->now;
  s->heard = net->now;
  s->want_sent = s->moved = false;
  s->probing = false;
  s->probe_step = 0;
  s->probe_at = s->way[idx].at.via != 0 ? net->now + PROBE_1_MS : 0;
  lo_stream_reset_pace(s);
  if (send_use_pkt) send_lo2(net, s, &s->way[idx].at, LO2_USE, next_num(s), NULL, 0);
}

static void start_probe(lo_net_t *net, lo_stream_t *s, int64_t now, bool with_at) {
  if (with_at) send_at(net, s);
  s->probing = true;
  s->probe_end = now + PROBE_MS;
  s->probe_sent = now - ASK_EVERY_MS;
}

static void send_asks(lo_net_t *net, lo_stream_t *s, int64_t now, bool ask_cur) {
  for (int i = 0; i < LO_WAYS_MAX; i++) {
    lo_way_t *w = &s->way[i];
    if (!w->at.port) continue;
    if (i == s->on && !ask_cur) continue;
    if (w->asked > 0 && s->ask_num[i] != 0 && (int32_t)(s->ask_num[i] - s->last_back[i]) > 0 &&
        now - w->asked >= ASK_EVERY_MS) {
      w->good = 0;
      if (w->bad < 255) w->bad++;
    }
    uint32_t num = next_num(s);
    s->ask_num[i] = num;
    w->asked = now;
    send_lo2(net, s, &w->at, LO2_ASK, num, NULL, 0);
  }
}

void lo_stream_ways(lo_stream_t *s, const lo_addr_t *peers, size_t count) {
  if (!s || s->closed || s->ended) return;
  lo_net_t *net = s->net;
  int64_t now = net->now;
  bool first = !s->many;
  s->many = true;
  if (!peers || !count) {
    s->moved = true;
    s->probe_at = now + NET_CHANGE_MS;
    return;
  }
  for (size_t i = 0; i < count; i++) way_add(s, &peers[i], false);
  if (first && s->way[s->on].at.via != 0) {
    s->probe_step = 0;
    s->probe_at = now + PROBE_1_MS;
  }
  start_probe(net, s, now, true);
}

bool lo_ways_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (len < 3 || memcmp(data, "LO2", 3) != 0) return false;
  if (len < LO2_HDR) return true;
  lo_stream_t *s = NULL;
  for (lo_stream_t *it = net->streams; it; it = it->next) {
    if (!it->closed && !it->ended && it->many && memcmp(it->n, data + 3, 8) == 0) {
      s = it;
      break;
    }
  }
  if (!s) return true; /* unknown n or non-many peer: ignore */
  uint8_t kind = data[11];
  uint32_t num = get32be(data + 12);
  int64_t now = net->now;

  if (kind == LO2_ASK) {
    if (len != LO2_HDR) return true;
    int wi = way_add(s, from, false);
    send_lo2(net, s, from, LO2_BACK, num, NULL, 0);
    if (wi >= 0 && wi != s->on && !s->way[wi].ok && !s->probing) start_probe(net, s, now, false);
    return true;
  }
  if (kind == LO2_BACK) {
    if (len != LO2_HDR) return true;
    int wi = way_find(s, from);
    if (wi < 0) return true;
    lo_way_t *w = &s->way[wi];
    if (!w->asked || !num || !s->ask_num[wi] || (uint32_t)(s->ask_num[wi] - num) >= 32) return true;
    if (s->last_back[wi] && (int32_t)(num - s->last_back[wi]) <= 0) return true;
    s->last_back[wi] = num;
    w->ok = true;
    w->heard = now;
    w->bad = 0;
    if (w->good < 255) w->good++;
    if (wi == s->on) s->heard = now;
    if (wi == s->on && s->moved) { /* it hears us from the new address: that is where to send now */
      s->moved = false;
      send_lo2(net, s, from, LO2_USE, next_num(s), NULL, 0);
    }
    /* Upgrade from relay to direct after 3 backs in a row, or failover immediately when current is stale. */
    if (wi != s->on) {
      if (w->use) {
        switch_way(net, s, wi, false);
      } else if (way_is_stale(s, now)) {
        switch_way(net, s, wi, true);
      } else if (s->way[s->on].at.via != 0 && w->at.via == 0 && w->good >= NEED_GOOD) {
        switch_way(net, s, wi, true);
      }
    }
    return true;
  }
  if (kind == LO2_USE) {
    if (len != LO2_HDR) return true;
    int wi = way_find(s, from);
    if (wi < 0) return true;
    if (!s->way[wi].ok) {
      s->way[wi].use = true;
      if (!s->probing) start_probe(net, s, now, false);
      return true; /* ignore use for a way that never answered LO2_ASK */
    }
    s->way[wi].use = false;
    s->way[wi].heard = now;
    s->way[wi].bad = 0;
    s->heard = now;
    if (wi != s->on) switch_way(net, s, wi, false);
    return true;
  }
  if (kind == LO2_AT) {
    size_t extra = len - LO2_HDR;
    if (extra % 6 != 0 || extra > LO_EP_MAX * 6) return true;
    int wi = way_find(s, from);
    if (wi >= 0 && s->way[wi].ok) {
      s->way[wi].heard = now;
      s->way[wi].bad = 0;
      s->heard = now;
    }
    size_t count = extra / 6;
    for (size_t i = 0; i < count; i++) {
      const uint8_t *p = data + LO2_HDR + i * 6;
      lo_addr_t a = {{p[0], p[1], p[2], p[3]}, (uint16_t)((uint16_t)p[4] << 8 | p[5]), 0};
      way_add(s, &a, false);
    }
    /* A router lets the other side in only once we sent there too: it needs our address as well. */
    start_probe(net, s, now, now - s->at_ms >= AT_EVERY_MS);
    return true;
  }
  return true;
}

int64_t lo_ways_tick(lo_net_t *net, lo_stream_t *s) {
  if (!s->many) return INT64_MAX;
  int64_t now = net->now, next = INT64_MAX;
  bool stale = way_is_stale(s, now);

  if (stale) {
    int alt = best_other_ok(s);
    if (alt < 0 || all_ways_bad(s) || (s->probing && now >= s->probe_end - PROBE_MS + STALE_WAIT_MS)) want_way(net, s);
    if (!s->probing && !all_ways_bad(s)) start_probe(net, s, now, false);
  }

  const bool look = s->way[s->on].at.via != 0 || s->moved;
  if (look && !s->probing) {
    if (s->probe_at <= 0) {
      s->probe_at = now + PROBE_1_MS;
    } else if (now >= s->probe_at) {
      start_probe(net, s, now, true);
      schedule_probe(s, now);
    }
  }

  if (s->probing) {
    if (now >= s->probe_end) {
      s->probing = false;
      /* Check trailing unanswered asks. */
      for (int i = 0; i < LO_WAYS_MAX; i++) {
        lo_way_t *w = &s->way[i];
        if (!w->at.port || !w->asked || !s->ask_num[i]) continue;
        if ((int32_t)(s->ask_num[i] - s->last_back[i]) > 0 && now - w->asked >= ASK_EVERY_MS) {
          w->good = 0;
          if (w->bad < 255) w->bad++;
        }
      }
      if (way_is_stale(s, now)) {
        int alt = best_other_ok(s);
        if (alt >= 0 && (s->way[alt].heard >= now - PROBE_MS)) {
          switch_way(net, s, alt, true);
        } else {
          want_way(net, s);
        }
      }
    } else {
      if (now - s->probe_sent >= ASK_EVERY_MS) {
        s->probe_sent = now;
        send_asks(net, s, now, stale || s->moved || s->way[s->on].bad > 0);
      }
      int64_t due = s->probe_sent + ASK_EVERY_MS;
      if (s->probe_end < due) due = s->probe_end;
      if (due < next) next = due;
    }
  }

  if (look && s->probe_at > now && s->probe_at < next) next = s->probe_at;
  if (ikcp_waitsnd(s->kcp) > 0 && s->way[s->on].heard >= 0) {
    int64_t sdue = s->way[s->on].heard + STALE_MS;
    if (sdue > now && sdue < next) next = sdue;
  }
  return next;
}
