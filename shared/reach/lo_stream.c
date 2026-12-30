/* A byte stream over UDP (R6): KCP with congestion control, a keep-alive and an end after silence. */
#define LO_REACH_INTERNAL
#include "lo_reach.h"

#include <stdlib.h>

#include "../third_party/kcp/ikcp.h"

#define MTU 1200
#define WND_MIN 32
#define WND_START 64
#define WND_MAX 1024
#define PACE_MS 100
#define LOSS_MS 1000
#define LOW_MS 10000
#define KEEP_MS 15000
#define RETRY_MS 2000
#define SILENT_MS 30000
#define CHUNK 8192

static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); /* little endian, as KCP writes conv */
}

/* Our own packets beside KCP start with the inverted conv: a datagram, or nothing (keep-alive). */
static void send_extra(lo_stream_t *s, const uint8_t *data, size_t len) {
  uint8_t packet[4 + 1401];
  put32(packet, ~s->conv);
  if (len) memcpy(packet + 4, data, len);
  lo_send(s->net, &s->way[s->on].at, packet, 4 + len);
}

static int output(const char *buf, int len, ikcpcb *kcp, void *user) {
  (void)kcp;
  lo_stream_t *s = user;
  lo_send(s->net, &s->way[s->on].at, (const uint8_t *)buf, (size_t)len);
  return 0;
}

lo_stream_t *lo_net_stream(lo_net_t *net, const lo_addr_t *peer, const uint8_t n[8], const lo_stream_cb_t *cb,
                           void *user) {
  lo_stream_t *s = calloc(1, sizeof(*s));
  if (!s) return NULL;
  s->net = net;
  memcpy(s->n, n, 8);
  s->way[0].at = *peer;
  s->way[0].heard = -1;
  s->way[0].ok = true;
  s->conv = (uint32_t)n[0] << 24 | (uint32_t)n[1] << 16 | (uint32_t)n[2] << 8 | n[3];
  s->kcp = ikcp_create(s->conv, s);
  if (!s->kcp) {
    free(s);
    return NULL;
  }
  ikcp_setoutput(s->kcp, output);
  ikcp_nodelay(s->kcp, 1, 20, 2, 1);
  s->kcp->rx_minrto = 300; /* keep queued bursts from triggering spurious RTO storms */
  ikcp_setmtu(s->kcp, MTU);
  ikcp_wndsize(s->kcp, WND_START, WND_MAX);
  s->kcp->stream = 1;
  if (cb) s->cb = *cb;
  s->user = user;
  s->heard = s->kept = s->pace_ms = -1;
  s->window = WND_START;
  s->next = net->streams;
  net->streams = s;
  return s;
}

static void pace(lo_stream_t *s, int64_t now) {
  ikcpcb *k = s->kcp;
  if (s->pace_ms < 0) {
    s->pace_ms = s->loss_ms = s->low_at = now;
    s->una_before = k->snd_una;
    s->nxt_before = k->snd_nxt;
    s->xmit_before = k->xmit;
    s->window = WND_START;
    return;
  }
  int64_t dt = now - s->pace_ms;
  if (dt < PACE_MS) return;
  uint32_t una = k->snd_una, segs = una - s->una_before;
  bool waited = segs > 0 || s->una_before != k->snd_nxt || ikcp_waitsnd(k) > 0;
  if (k->rx_srtt > 0 && (s->low_ms <= 0 || k->rx_srtt < s->low_ms || (!waited && now - s->low_at >= LOW_MS))) {
    s->low_ms = k->rx_srtt;
    s->low_at = now;
  }
  s->una_before = una;
  s->pace_ms = now;
  if (waited) {
    double x = (double)segs * 1000.0 / (double)dt;
    s->rate = s->rate > 0 ? 0.7 * s->rate + 0.3 * x : x;
  }
  if (s->rate > 0) {
    int want = (int)(s->rate * (double)(s->low_ms + 100) / 1000.0) + 8;
    if (want < WND_MIN) want = WND_MIN;
    if (want > WND_MAX) want = WND_MAX;
    if (want < s->window || now >= s->hold_ms) s->window = want;
  }
  if (now - s->loss_ms >= LOSS_MS) {
    uint32_t sent = k->snd_nxt - s->nxt_before, repeats = k->xmit - s->xmit_before;
    s->loss_ms = now;
    s->nxt_before = k->snd_nxt;
    s->xmit_before = k->xmit;
    if (sent > 0 && repeats * 10 > sent) {
      s->window = s->window * 7 / 10;
      if (s->window < WND_MIN) s->window = WND_MIN;
      s->hold_ms = now + LOSS_MS;
    }
  }
  k->snd_wnd = (IUINT32)s->window;
}

bool lo_stream_want_write(const lo_stream_t *s) {
  return !s->closed && !s->ended && ikcp_waitsnd(s->kcp) < 2 * (int)s->kcp->snd_wnd;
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

void lo_stream_reset_pace(lo_stream_t *s) {
  s->kcp->rx_srtt = 0;
  s->kcp->rx_rttval = 0;
  s->kcp->rx_rto = s->kcp->rx_minrto;
  s->low_ms = 0;
  s->rate = 0;
  s->window = WND_START;
  s->kcp->snd_wnd = WND_START;
  s->pace_ms = -1;
  s->hold_ms = 0;
  struct IKCPSEG *seg;
  iqueue_foreach(seg, &s->kcp->snd_buf, struct IKCPSEG, node) {
    seg->rto = s->kcp->rx_minrto;
    seg->resendts = (IUINT32)s->net->now;
  }
  ikcp_flush(s->kcp);
}

bool lo_stream_has_n(const lo_net_t *net, const uint8_t n[8]) {
  for (const lo_stream_t *s = net->streams; s; s = s->next)
    if (!s->closed && !s->ended && memcmp(s->n, n, 8) == 0) return true;
  return false;
}

size_t lo_stream_way(const lo_stream_t *s, lo_addr_t *at) {
  if (!s || s->closed || s->ended || !s->way[s->on].at.port) return 0;
  if (at) *at = s->way[s->on].at;
  return 1;
}

bool lo_stream_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from) {
  if (lo_ways_input(net, data, len, from)) return true;
  if (len < 4) return false;
  uint32_t conv = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
  for (lo_stream_t *s = net->streams; s; s = s->next) {
    bool extra = conv == ~s->conv;
    if (s->closed || !(extra || (conv == s->conv && len >= 24))) continue;
    int wi = -1;
    for (int i = 0; i < LO_WAYS_MAX; i++)
      if (s->way[i].ok && s->way[i].at.port && lo_addr_same(&s->way[i].at, from)) {
        wi = i;
        break;
      }
    if (wi < 0) continue;
    if (s->ended) return true;
    if (extra) {
      s->heard = s->way[wi].heard = net->now;
      s->way[wi].bad = 0;
      if (len > 4) {
        if (s->cb.datagram) s->cb.datagram(s->user, s, data + 4, len - 4);
      } else if (net->now - s->kept >= RETRY_MS) { /* a keep-alive is answered, but never an answer */
        s->kept = net->now;
        send_extra(s, NULL, 0);
      }
      return true;
    }
    if (ikcp_input(s->kcp, (const char *)data, (long)len) < 0) return true;
    s->heard = s->way[wi].heard = net->now;
    s->way[wi].bad = 0;
    pace(s, net->now);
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
    if (s->way[s->on].heard < 0) s->way[s->on].heard = now;
    if (now - s->heard >= SILENT_MS || s->kcp->state == (IUINT32)-1) {
      s->ended = true;
      if (s->cb.ended) s->cb.ended(s->user, s);
      continue;
    }
    int64_t wdue = lo_ways_tick(net, s);
    if (wdue < next) next = wdue;
    /* Every 15 s; more often once the other side has been silent for longer than that. */
    int64_t every = now - s->heard > KEEP_MS + RETRY_MS ? RETRY_MS : KEEP_MS;
    if (now - s->kept >= every) {
      s->kept = now;
      send_extra(s, NULL, 0);
    }
    pace(s, now);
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
