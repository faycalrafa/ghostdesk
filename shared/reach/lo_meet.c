/* Meeting (R6): both send "LO1" and the nonce to every address of the other. Also the knock gate. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#define EVERY_MS 200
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
  net->ops.send(net->ops.user, to, packet, sizeof(packet));
}

bool lo_meet_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (len != 11 || memcmp(data, "LO1", 3)) return false;
  for (int i = 0; i < LO_MEETS; i++) {
    lo_meet_t *m = &net->meets[i];
    if (!m->used || memcmp(m->n, data + 3, 8) || m->found) continue;
    m->found = true;
    m->at = *from;
    m->found_at = net->now;
    hello(net, m, from);
    if (m->done) m->done(m->user, from);
  }
  return true;
}

int64_t lo_meet_tick(lo_net_t *net) {
  int64_t next = INT64_MAX;
  for (int i = 0; i < LO_MEETS; i++) {
    lo_meet_t *m = &net->meets[i];
    if (!m->used) continue;
    if (m->started < 0) {
      m->started = net->now;
      m->sent = net->now - EVERY_MS;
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
      else
        for (size_t p = 0; p < m->count; p++) hello(net, m, &m->peers[p]);
    }
    if (m->sent + EVERY_MS < next) next = m->sent + EVERY_MS;
  }
  return next;
}

/* Once for each nonce, and at most 10 knocks a minute are looked at. */
bool lo_net_knock_open(lo_net_t *net, int64_t now_ms, const uint8_t *sealed, size_t len,
                       const uint8_t seal_key[32], const char *own_id, const lo_signer_t *signer, lo_record_t *out) {
  uint8_t plain[2048], mark[9];
  lo_json_t o, v;
  char hex[24], type[8];
  size_t n = lo_open(seal_key, sealed, len, plain, sizeof(plain));
  if (!own_id || !n || !lo_json_parse((char *)plain, n, &o) || !lo_json_get(o, "n", &v) ||
      lo_json_str(v, hex, sizeof(hex)) != 16 || !lo_json_get(o, "t", &v) || lo_json_str(v, type, sizeof(type)) < 1)
    return false;
  mark[0] = (uint8_t)type[0];
  uint8_t digest[32];
  lo_sha256(hex, 16, digest);
  memcpy(mark + 1, digest, 8);
  for (int i = 0; i < LO_SEEN; i++)
    if (memcmp(net->seen[i], mark, sizeof(mark)) == 0) return false;
  if (now_ms - net->looked[net->looked_next] < 60000) return false;
  net->looked[net->looked_next] = now_ms;
  net->looked_next = (net->looked_next + 1) % 10;
  if (!lo_record_open(sealed, len, seal_key, own_id, net->ops.unix_time(net->ops.user), signer, out)) return false;
  memcpy(net->seen[net->seen_next++ % LO_SEEN], mark, sizeof(mark));
  return true;
}
