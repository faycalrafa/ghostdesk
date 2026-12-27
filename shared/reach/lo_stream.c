/* A byte stream over UDP (R6): KCP with congestion control, a keep-alive and an end after silence. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdlib.h>

#include "../third_party/kcp/ikcp.h"

#define MTU 1200
#define WINDOW 256
#define WAITING_MAX 512 /* segments that may wait to be sent or confirmed */
#define KEEP_MS 15000
#define RETRY_MS 2000
#define SILENT_MS 30000
#define CHUNK 8192

struct lo_stream {
  lo_net_t *net;
  lo_stream_t *next;
  lo_addr_t peer;
  uint32_t conv;
  ikcpcb *kcp;
  lo_stream_cb_t cb;
  void *user;
  int64_t heard, kept; /* -1 until the first tick */
  bool closed, ended;
  char left[MTU]; /* the rest of a segment that did not fit into recv */
  size_t left_at, left_len;
};

static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); /* little endian, as KCP writes conv */
}

/* Our own packets beside KCP start with the inverted conv: a datagram, or nothing (keep-alive). */
static void send_extra(lo_stream_t *s, const uint8_t *data, size_t len) {
  uint8_t packet[4 + 1401];
  put32(packet, ~s->conv);
  if (len) memcpy(packet + 4, data, len);
  s->net->ops.send(s->net->ops.user, &s->peer, packet, 4 + len);
}

static int output(const char *buf, int len, ikcpcb *kcp, void *user) {
  (void)kcp;
  lo_stream_t *s = user;
  s->net->ops.send(s->net->ops.user, &s->peer, (const uint8_t *)buf, (size_t)len);
  return 0;
}

lo_stream_t *lo_net_stream(lo_net_t *net, const lo_addr_t *peer, const uint8_t n[8], const lo_stream_cb_t *cb,
                           void *user) {
  lo_stream_t *s = calloc(1, sizeof(*s));
  if (!s) return NULL;
  s->net = net;
  s->peer = *peer;
  s->conv = (uint32_t)n[0] << 24 | (uint32_t)n[1] << 16 | (uint32_t)n[2] << 8 | n[3];
  s->kcp = ikcp_create(s->conv, s);
  if (!s->kcp) {
    free(s);
    return NULL;
  }
  ikcp_setoutput(s->kcp, output);
  ikcp_nodelay(s->kcp, 1, 20, 2, 0);
  ikcp_setmtu(s->kcp, MTU);
  ikcp_wndsize(s->kcp, WINDOW, WINDOW);
  s->kcp->stream = 1;
  if (cb) s->cb = *cb;
  s->user = user;
  s->heard = s->kept = -1;
  s->next = net->streams;
  net->streams = s;
  return s;
}

bool lo_stream_want_write(const lo_stream_t *s) {
  return !s->closed && !s->ended && ikcp_waitsnd(s->kcp) < WAITING_MAX;
}

size_t lo_stream_send(lo_stream_t *s, const uint8_t *data, size_t len) {
  size_t taken = 0;
  while (taken < len && lo_stream_want_write(s)) {
    size_t n = len - taken < CHUNK ? len - taken : CHUNK;
    if (ikcp_send(s->kcp, (const char *)data + taken, (int)n) < 0) break;
    taken += n;
  }
  if (taken) {
    ikcp_update(s->kcp, (uint32_t)s->net->now);
    ikcp_flush(s->kcp);
  }
  return taken;
}

size_t lo_stream_recv(lo_stream_t *s, uint8_t *out, size_t cap) {
  size_t got = 0;
  while (got < cap) {
    if (!s->left_len) {
      int n = ikcp_recv(s->kcp, s->left, sizeof(s->left));
      if (n <= 0) break;
      s->left_at = 0;
      s->left_len = (size_t)n;
    }
    size_t take = cap - got < s->left_len ? cap - got : s->left_len;
    memcpy(out + got, s->left + s->left_at, take);
    got += take;
    s->left_at += take;
    s->left_len -= take;
  }
  return got;
}

bool lo_stream_datagram(lo_stream_t *s, const uint8_t *data, size_t len) {
  if (s->closed || s->ended || !len || len > 1401) return false;
  send_extra(s, data, len);
  return true;
}

void lo_stream_close(lo_stream_t *s) {
  if (s) s->closed = true; /* freed at the next tick */
}

bool lo_stream_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (len < 4) return false;
  uint32_t conv = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
  for (lo_stream_t *s = net->streams; s; s = s->next) {
    bool extra = conv == ~s->conv;
    if (s->closed || !lo_addr_same(&s->peer, from) || !(extra || (conv == s->conv && len >= 24))) continue;
    if (s->ended) return true;
    s->heard = net->now;
    if (extra) {
      if (len > 4) {
        if (s->cb.datagram) s->cb.datagram(s->user, s, data + 4, len - 4);
      } else if (net->now - s->kept >= RETRY_MS) { /* a keep-alive is answered, but never an answer */
        s->kept = net->now;
        send_extra(s, NULL, 0);
      }
      return true;
    }
    if (ikcp_input(s->kcp, (const char *)data, (long)len) < 0) return true;
    ikcp_update(s->kcp, (uint32_t)net->now);
    ikcp_flush(s->kcp); /* confirm at once and fill the window again */
    if ((s->left_len || ikcp_peeksize(s->kcp) > 0) && s->cb.data) s->cb.data(s->user, s);
    return true;
  }
  return false;
}

int64_t lo_stream_tick(lo_net_t *net) {
  int64_t next = INT64_MAX, now = net->now;
  for (lo_stream_t *s = net->streams; s; s = s->next) {
    if (s->closed || s->ended) continue;
    if (s->heard < 0) s->heard = s->kept = now;
    if (now - s->heard >= SILENT_MS || s->kcp->state == (IUINT32)-1) {
      s->ended = true;
      if (s->cb.ended) s->cb.ended(s->user, s);
      continue;
    }
    /* Every 15 s; more often once the other side has been silent for longer than that. */
    int64_t every = now - s->heard > KEEP_MS + RETRY_MS ? RETRY_MS : KEEP_MS;
    if (now - s->kept >= every) {
      s->kept = now;
      send_extra(s, NULL, 0);
    }
    ikcp_update(s->kcp, (uint32_t)now);
    int64_t due = now + (int32_t)(ikcp_check(s->kcp, (uint32_t)now) - (uint32_t)now);
    if (s->kept + every < due) due = s->kept + every;
    if (due < next) next = due;
  }
  for (lo_stream_t **at = &net->streams; *at;) {
    lo_stream_t *s = *at;
    if (!s->closed) {
      at = &s->next;
      continue;
    }
    *at = s->next;
    ikcp_release(s->kcp);
    free(s);
  }
  return next;
}

void lo_stream_free(lo_net_t *net) {
  while (net->streams) {
    lo_stream_t *s = net->streams;
    net->streams = s->next;
    ikcp_release(s->kcp);
    free(s);
  }
}
