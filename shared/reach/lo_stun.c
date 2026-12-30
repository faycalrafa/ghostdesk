/* The object itself (input and tick) and STUN on the same socket. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdlib.h>

#define STUN_TRIES 3

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xa4, 0x42};

lo_net_t *lo_net_new(const lo_net_ops_t *ops) {
  if (!ops || !ops->send || !ops->random || !ops->unix_time) return NULL;
  lo_net_t *net = calloc(1, sizeof(*net));
  if (!net) return NULL;
  net->ops = *ops;
  net->tokens_milli = 40 * 1000;
  for (int i = 0; i < 10; i++) net->looked[i] = -60000;
  net->ops.random(net->ops.user, net->id, sizeof(net->id));
  return net;
}

void lo_net_free(lo_net_t *net) {
  if (!net) return;
  lo_dht_free(net);
  lo_stream_free(net);
  lo_turn_free(net);
  free(net);
}

void lo_net_stun_server(lo_net_t *net, const lo_addr_t *server) {
  if (net->stun_count < LO_STUN_SERVERS) net->stun[net->stun_count++].server = *server;
}

static void stun_send(lo_net_t *net, lo_stun_t *s) {
  uint8_t packet[20] = {0x00, 0x01, 0x00, 0x00};
  memcpy(packet + 4, COOKIE, 4);
  memcpy(packet + 8, s->tid, 12);
  s->sent = -1;
  s->tries++;
  net->ops.send(net->ops.user, &s->server, packet, sizeof(packet));
}

void lo_net_stun_ask(lo_net_t *net) {
  for (int i = 0; i < net->stun_count; i++) {
    lo_stun_t *s = &net->stun[i];
    s->waiting = true;
    s->answered = false;
    s->tries = 0;
    net->ops.random(net->ops.user, s->tid, 12);
    stun_send(net, s);
  }
}

bool lo_net_outside(const lo_net_t *net, lo_addr_t *out) {
  if (net->has_outside) *out = net->outside;
  return net->has_outside;
}

int lo_net_nat(const lo_net_t *net) {
  int answers = 0;
  uint16_t port = 0;
  for (int i = 0; i < net->stun_count; i++) {
    if (!net->stun[i].answered) continue;
    if (answers && net->stun[i].mapped.port != port) return 2;
    port = net->stun[i].mapped.port;
    answers++;
  }
  return answers > 1 ? 1 : 0;
}

/* The mapped address of a binding answer, XOR-MAPPED-ADDRESS first. */
static bool mapped_of(const uint8_t *p, size_t len, lo_addr_t *out) {
  bool found = false;
  size_t at = 20;
  while (at + 4 <= len) {
    unsigned type = (unsigned)(p[at] << 8 | p[at + 1]), size = (unsigned)(p[at + 2] << 8 | p[at + 3]);
    at += 4;
    if (size > len - at) return found;
    if ((type == 0x0020 || (type == 0x0001 && !found)) && size >= 8 && p[at + 1] == 0x01) {
      bool masked = type == 0x0020;
      out->port = (uint16_t)((p[at + 2] ^ (masked ? COOKIE[0] : 0)) << 8 | (p[at + 3] ^ (masked ? COOKIE[1] : 0)));
      for (int i = 0; i < 4; i++) out->ip[i] = p[at + 4 + i] ^ (masked ? COOKIE[i] : 0);
      out->via = 0;
      found = true;
      if (masked) return true;
    }
    at += (size + 3) & ~(size_t)3;
  }
  return found;
}

static bool stun_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (len < 20 || data[0] != 0x01 || data[1] != 0x01 || memcmp(data + 4, COOKIE, 4)) return false;
  size_t body = (size_t)(data[2] << 8 | data[3]);
  if (body > len - 20) return true;
  for (int i = 0; i < net->stun_count; i++) {
    lo_stun_t *s = &net->stun[i];
    lo_addr_t mapped;
    if (!s->waiting || !lo_addr_same(&s->server, from) || memcmp(s->tid, data + 8, 12)) continue;
    if (!mapped_of(data, 20 + body, &mapped) || !mapped.port) return true;
    s->waiting = false;
    s->answered = true;
    s->mapped = mapped;
    bool changed = !net->has_outside || !lo_addr_same(&mapped, &net->outside);
    /* With another port for each server the first answer stays; a change of address still counts. */
    if (net->outside_from_stun && changed && memcmp(mapped.ip, net->outside.ip, 4) == 0 && lo_net_nat(net) == 2)
      changed = false;
    net->outside_from_stun = true;
    if (changed) {
      net->outside = mapped;
      net->has_outside = true;
      if (net->ops.outside) net->ops.outside(net->ops.user, &mapped);
    }
    return true;
  }
  return true;
}

static int64_t stun_tick(lo_net_t *net) {
  int64_t next = INT64_MAX;
  for (int i = 0; i < net->stun_count; i++) {
    lo_stun_t *s = &net->stun[i];
    if (!s->waiting) continue;
    if (s->sent < 0) s->sent = net->now;
    int64_t due = s->sent + (500 << (s->tries - 1));
    if (net->now >= due) {
      if (s->tries >= STUN_TRIES) {
        s->waiting = false;
        continue;
      }
      stun_send(net, s);
      s->sent = net->now;
      due = net->now + (500 << (s->tries - 1));
    }
    if (due < next) next = due;
  }
  return next;
}

void lo_net_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from, int64_t now_ms) {
  if (!net || !data || !len || !from) return;
  net->now = now_ms;
  if (from->via == 0 && lo_turn_input(net, 0, data, len, from)) return;
  if (lo_stream_input(net, data, len, from) || lo_meet_input(net, data, len, from)) return;
  if (from->via != 0) return;
  if (stun_input(net, data, len, from)) return;
  if (data[0] == 'd') lo_dht_input(net, data, len, from);
}

int64_t lo_net_tick(lo_net_t *net, int64_t now_ms) {
  net->now = now_ms;
  int64_t next = now_ms + 1000, due[5];
  due[0] = lo_meet_tick(net);
  due[1] = lo_dht_tick(net);
  due[2] = stun_tick(net);
  due[3] = lo_stream_tick(net);
  due[4] = lo_turn_tick(net);
  for (int i = 0; i < 5; i++)
    if (due[i] < next) next = due[i];
  return next > now_ms ? next : now_ms + 1;
}
