/* Meeting (R6): both send "LO1" and the nonce to every address of the other. Also the knock gate. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdio.h>

#define EVERY_MS 200
#define RELAY_WAIT_MS 3000
#define MEET_MS 12000
#define AFTER_MS 2000 /* how long at least we still send after we heard the other */

bool lo_net_meet(lo_net_t *net, const uint8_t n[8], const lo_addr_t *peers, size_t count, lo_meet_done_t done,
                 void *user) {
  for (int i = 0; i < LO_MEETS; i++) {
    lo_meet_t *m = &net->meets[i];
    if (m->used) continue;
    memset(m, 0, sizeof(*m));
    m->used = true;
    memcpy(m->n, n, 8);
    m->count = count < LO_MEET_PEERS ? count : LO_MEET_PEERS;
    if (m->count) memcpy(m->peers, peers, m->count * sizeof(*peers));
    m->started = -1;
    m->done = done;
    m->user = user;
    return true;
  }
  return false;
}

static void hello(lo_net_t *net, const lo_meet_t *m, const lo_addr_t *to) {
  uint8_t packet[11] = {'L', 'O', '1'};
  memcpy(packet + 3, m->n, 8);
  lo_send(net, to, packet, sizeof(packet));
}

bool lo_meet_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (len != 11 || memcmp(data, "LO1", 3)) return false;
  for (int i = 0; i < LO_MEETS; i++) {
    lo_meet_t *m = &net->meets[i];
    if (!m->used || memcmp(m->n, data + 3, 8)) continue;
    if (m->found) {
      /* The first direct one wins at any time before the stream stands. */
      if (m->at.via != 0 && from->via == 0) {
        m->at = *from;
        m->found_at = net->now;
        hello(net, m, from);
        if (m->done) m->done(m->user, from);
      }
      continue;
    }
    bool after = m->started >= 0 && net->now - m->started >= RELAY_WAIT_MS;
    if (from->via != 0 && !after) {
      if (!m->has_relay) {
        m->has_relay = true;
        m->relay_at = *from;
      }
      continue;
    }
    m->found = true;
    m->at = *from;
    m->found_at = net->now;
    m->has_relay = false;
    hello(net, m, from);
    if (m->done) m->done(m->user, from);
  }
  return true;
}

static int ready_relay_slot(const lo_net_t *net) {
  for (int s = 1; s <= LO_RELAY_SLOTS; s++)
    if (lo_net_relay_at(net, s, NULL)) return s;
  return 0;
}

int64_t lo_meet_tick(lo_net_t *net) {
  int64_t next = INT64_MAX;
  int rel = ready_relay_slot(net);
  for (int i = 0; i < LO_MEETS; i++) {
    lo_meet_t *m = &net->meets[i];
    if (!m->used) continue;
    if (m->started < 0) {
      m->started = net->now;
      m->sent = net->now - EVERY_MS;
    }
    bool after = net->now - m->started >= RELAY_WAIT_MS;
    if (!m->found && m->has_relay && after) {
      m->found = true;
      m->at = m->relay_at;
      m->found_at = net->now;
      m->has_relay = false;
      hello(net, m, &m->at);
      if (m->done) m->done(m->user, &m->at);
    }
    bool over = net->now - m->started >= MEET_MS && (!m->found || net->now - m->found_at >= AFTER_MS);
    if (over) {
      m->used = false;
      if (!m->found && m->done) m->done(m->user, NULL);
      continue;
    }
    if (net->now - m->sent >= EVERY_MS) {
      m->sent = net->now;
      if (m->found) hello(net, m, &m->at);
      else {
        for (size_t p = 0; p < m->count; p++) {
          if (m->peers[p].via == 0) {
            hello(net, m, &m->peers[p]);
            if (after && rel && lo_addr_public(&m->peers[p])) {
              lo_addr_t via_rel = m->peers[p];
              via_rel.via = (uint8_t)rel;
              hello(net, m, &via_rel);
            }
          } else if (after) {
            hello(net, m, &m->peers[p]);
          }
        }
      }
    }
    if (!m->found && !after && m->started + RELAY_WAIT_MS < next) next = m->started + RELAY_WAIT_MS;
    if (m->sent + EVERY_MS < next) next = m->sent + EVERY_MS;
  }
  return next;
}

/* Once for each nonce, and at most 10 knocks a minute (and 10 ways a minute beside it). */
bool lo_net_knock_open(lo_net_t *net, int64_t now_ms, const uint8_t *sealed, size_t len,
                       const uint8_t seal_key[32], const char *own_id, const lo_signer_t *signer, lo_record_t *out) {
  uint8_t plain[2048], mark[9];
  lo_json_t o, v;
  char hex[24], lhex[24], type[8];
  size_t n = lo_open(seal_key, sealed, len, plain, sizeof(plain));
  if (!own_id || !n || !lo_json_parse((char *)plain, n, &o) || !lo_json_get(o, "n", &v) ||
      lo_json_str(v, hex, sizeof(hex)) != 16 || !lo_json_get(o, "t", &v) || lo_json_str(v, type, sizeof(type)) < 1)
    return false;
  bool is_ways = strcmp(type, "ways") == 0;
  if (is_ways) {
    uint8_t l[8];
    if (!lo_json_get(o, "l", &v) || lo_json_str(v, lhex, sizeof(lhex)) != 16 ||
        strspn(lhex, "0123456789abcdef") != 16)
      return false;
    for (int i = 0; i < 8; i++) {
      unsigned byte;
      sscanf(lhex + 2 * i, "%2x", &byte);
      l[i] = (uint8_t)byte;
    }
    if (!lo_stream_has_n(net, l)) return false;
    if (!net->looked_ways_init) {
      for (int i = 0; i < 10; i++) net->looked_ways[i] = -60000;
      net->looked_ways_init = true;
    }
  }
  mark[0] = (uint8_t)type[0];
  uint8_t digest[32];
  lo_sha256(hex, 16, digest);
  memcpy(mark + 1, digest, 8);
  for (int i = 0; i < LO_SEEN; i++)
    if (memcmp(net->seen[i], mark, sizeof(mark)) == 0) return false;
  int64_t *ring = is_ways ? net->looked_ways : net->looked;
  unsigned *next = is_ways ? &net->looked_ways_next : &net->looked_next;
  if (now_ms - ring[*next] < 60000) return false;
  ring[*next] = now_ms;
  *next = (*next + 1) % 10;
  if (!lo_record_open(sealed, len, seal_key, own_id, net->ops.unix_time(net->ops.user), signer, out)) return false;
  memcpy(net->seen[net->seen_next++ % LO_SEEN], mark, sizeof(mark));
  return true;
}
