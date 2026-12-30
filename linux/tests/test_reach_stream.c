/* Meeting and the KCP stream between two objects on a simulated link that loses packets. No socket. */
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      fprintf(stderr, "failed at line %d: %s\n", __LINE__, #cond); \
      exit(1);                                                     \
    }                                                              \
  } while (0)

#define TOTAL (8u * 1024 * 1024)
#define DELAY_MS 5
#define QUEUE 4096

typedef struct {
  uint8_t data[1500];
  size_t len;
  int to;
  int64_t at;
} packet_t;

typedef struct {
  lo_net_t *net;
  lo_stream_t *stream;
  lo_addr_t addr, found;
  int meets, ends, datagrams;
  size_t got;
  int64_t next;
} side_t;

static packet_t queue[2][QUEUE]; /* one FIFO ring per direction so ACKs never wait behind data */
static unsigned head[2], tail[2];
static side_t sides[2];
static int64_t now;
static int loss; /* percent */
static int delay_ms = DELAY_MS;
static int64_t rate_bps; /* 0 = unlimited */
static int64_t tx_free_us[2];
static uint32_t lcg = 3;

static uint32_t rnd(void) { return (lcg = lcg * 1103515245 + 12345) >> 16; }

static void sim_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
  side_t *from = user;
  int other = from == &sides[0];
  CHECK(len <= sizeof(queue[0][0].data));
  if (to->port != sides[other].addr.port) return;
  int64_t depart_us = now * 1000;
  if (rate_bps > 0) {
    if (tx_free_us[other] > depart_us) depart_us = tx_free_us[other];
    tx_free_us[other] = depart_us + (int64_t)len * 1000000 / rate_bps;
    depart_us = tx_free_us[other];
  }
  if ((int)(rnd() % 100) < loss) return;
  CHECK(tail[other] - head[other] < QUEUE);
  packet_t *p = &queue[other][tail[other]++ % QUEUE];
  memcpy(p->data, data, len);
  p->len = len;
  p->to = other;
  p->at = depart_us / 1000 + delay_ms;
}
static void sim_random(void *user, uint8_t *out, size_t n) { (void)user, memset(out, 1, n); }
static int64_t sim_wall(void *user) { return (void)user, 1800000000; }

static uint8_t byte_at(size_t i) { return (uint8_t)(i * 7 + (i >> 11)); }

static void on_data(void *user, lo_stream_t *s) {
  side_t *side = user;
  uint8_t buf[5000];
  size_t n;
  while ((n = lo_stream_recv(s, buf, sizeof(buf))) > 0) {
    for (size_t i = 0; i < n; i++) CHECK(buf[i] == byte_at(side->got + i));
    side->got += n;
  }
}
static void on_datagram(void *user, lo_stream_t *s, const uint8_t *data, size_t len) {
  (void)s;
  CHECK(len == 3 && !memcmp(data, "rtp", 3));
  ((side_t *)user)->datagrams++;
}
static void on_ended(void *user, lo_stream_t *s) {
  side_t *side = user;
  side->ends++;
  lo_stream_close(s); /* inside a callback */
  side->stream = NULL;
}
static void on_meet(void *user, const lo_addr_t *found) {
  side_t *side = user;
  side->meets++;
  if (found) side->found = *found;
  else side->found.port = 0;
}

/* One step: the next packet or the next tick, whichever is first. */
static void step(void) {
  int64_t due = sides[0].next < sides[1].next ? sides[0].next : sides[1].next;
  int pick = -1;
  for (int i = 0; i < 2; i++) {
    if (head[i] != tail[i] && queue[i][head[i] % QUEUE].at <= due) {
      if (pick < 0 || queue[i][head[i] % QUEUE].at < queue[pick][head[pick] % QUEUE].at) pick = i;
    }
  }
  if (pick >= 0) {
    packet_t p = queue[pick][head[pick]++ % QUEUE];
    now = p.at;
    lo_net_input(sides[p.to].net, p.data, p.len, &sides[!p.to].addr, now);
    sides[p.to].next = lo_net_tick(sides[p.to].net, now);
  } else {
    now = due;
    for (int i = 0; i < 2; i++)
      if (sides[i].next <= now) sides[i].next = lo_net_tick(sides[i].net, now);
  }
}

static void run(int64_t ms) {
  int64_t end = now + ms;
  for (int i = 0; i < 2; i++) sides[i].next = lo_net_tick(sides[i].net, now);
  while (now < end) step();
}

static void reset_sim(int64_t bps, int delay, int loss_pct) {
  head[0] = head[1] = tail[0] = tail[1] = 0;
  now = 0;
  rate_bps = bps;
  delay_ms = delay;
  loss = loss_pct;
  tx_free_us[0] = tx_free_us[1] = 0;
  lo_net_ops_t ops = {sim_send, sim_random, sim_wall, NULL, NULL, false, NULL, NULL, NULL};
  for (int i = 0; i < 2; i++) {
    memset(&sides[i], 0, sizeof(sides[i]));
    ops.user = &sides[i];
    sides[i].net = lo_net_new(&ops);
    sides[i].addr = (lo_addr_t){{198, 51, 100, (uint8_t)(i + 1)}, (uint16_t)(5000 + i), 0};
    CHECK(sides[i].net);
  }
}

static void free_sim(void) {
  for (int i = 0; i < 2; i++) lo_net_free(sides[i].net);
}

static void pump_one(lo_stream_t *s, size_t *sent, size_t goal) {
  uint8_t buf[16384];
  while (*sent < goal && lo_stream_want_write(s)) {
    size_t len = goal - *sent < sizeof(buf) ? goal - *sent : sizeof(buf);
    for (size_t i = 0; i < len; i++) buf[i] = byte_at(*sent + i);
    size_t took = lo_stream_send(s, buf, len);
    *sent += took;
    if (took < len) break;
  }
}

static void test_paced_link(int64_t bps, int delay, int loss_pct, size_t goal, int64_t limit_ms, bool check_wait) {
  reset_sim(bps, delay, loss_pct);
  uint8_t n[8] = {10, 20, 30, 40, 50, 60, 70, 80};
  static const lo_stream_cb_t cb = {on_data, on_datagram, on_ended};
  for (int i = 0; i < 2; i++) {
    sides[i].stream = lo_net_stream(sides[i].net, &sides[!i].addr, n, &cb, &sides[i]);
    CHECK(sides[i].stream);
    sides[i].next = lo_net_tick(sides[i].net, now);
  }
  size_t sent = 0, max_wait_segs = 0;
  while (sides[1].got < goal && now < limit_ms) {
    pump_one(sides[0].stream, &sent, goal);
    if (check_wait && now > 2500) {
      size_t segs = (sent - sides[1].got + 1175) / 1176;
      if (segs > max_wait_segs) max_wait_segs = segs;
    }
    step();
  }
  printf("link %lld B/s %d ms %d%% loss: %zu B in %lld ms (max_wait=%zu)\n",
         (long long)bps, delay, loss_pct, sides[1].got, (long long)now, max_wait_segs);
  CHECK(sides[1].got == goal && !sides[0].ends && !sides[1].ends);
  if (check_wait) CHECK(max_wait_segs <= 96);
  free_sim();
}

static size_t two_got[2];
static void on_two_data(void *user, lo_stream_t *s) {
  size_t *g = user;
  uint8_t buf[5000];
  size_t n;
  while ((n = lo_stream_recv(s, buf, sizeof(buf))) > 0) *g += n;
}

static void test_two_streams(void) {
  reset_sim(256 * 1024, 20, 0);
  uint8_t n1[8] = {1, 2, 3, 4, 5, 6, 7, 8}, n2[8] = {8, 7, 6, 5, 4, 3, 2, 1};
  two_got[0] = two_got[1] = 0;
  lo_stream_cb_t cb0 = {on_two_data, NULL, on_ended}, cb1 = {on_two_data, NULL, on_ended};
  lo_stream_t *tx[2], *rx[2];
  tx[0] = lo_net_stream(sides[0].net, &sides[1].addr, n1, &cb0, &two_got[0]);
  rx[0] = lo_net_stream(sides[1].net, &sides[0].addr, n1, &cb0, &two_got[0]);
  tx[1] = lo_net_stream(sides[0].net, &sides[1].addr, n2, &cb1, &two_got[1]);
  rx[1] = lo_net_stream(sides[1].net, &sides[0].addr, n2, &cb1, &two_got[1]);
  CHECK(tx[0] && rx[0] && tx[1] && rx[1]);
  sides[0].next = lo_net_tick(sides[0].net, now);
  sides[1].next = lo_net_tick(sides[1].net, now);
  size_t sent[2] = {0, 0}, goal = 8u * 1024 * 1024;
  while (now < 12000) {
    pump_one(tx[0], &sent[0], goal);
    pump_one(tx[1], &sent[1], goal);
    step();
  }
  size_t total = two_got[0] + two_got[1];
  printf("two streams 256 KB/s: s0=%zu s1=%zu total=%zu\n", two_got[0], two_got[1], total);
  CHECK(total > 0 && two_got[0] * 3 >= total && two_got[1] * 3 >= total);
  free_sim();
}

int main(void) {
  lo_net_ops_t ops = {sim_send, sim_random, sim_wall, NULL, NULL, false, NULL, NULL, NULL};
  for (int i = 0; i < 2; i++) {
    ops.user = &sides[i];
    sides[i].net = lo_net_new(&ops);
    sides[i].addr = (lo_addr_t){{198, 51, 100, (uint8_t)(i + 1)}, (uint16_t)(5000 + i), 0};
    CHECK(sides[i].net);
  }
  uint8_t n[8] = {9, 8, 7, 6, 5, 4, 3, 2}, other[8] = {1};

  /* Meeting: each side has a wrong address first; a lost packet does not matter. */
  loss = 30;
  for (int i = 0; i < 2; i++) {
    lo_addr_t peers[2] = {{{10, 1, 1, 1}, 9, 0}, sides[!i].addr};
    CHECK(lo_net_meet(sides[i].net, n, peers, 2, on_meet, &sides[i]));
  }
  run(3000);
  for (int i = 0; i < 2; i++) CHECK(sides[i].meets == 1 && sides[i].found.port == sides[!i].addr.port);
  run(12000);
  CHECK(lo_net_meet(sides[0].net, other, &sides[1].addr, 1, on_meet, &sides[0]));
  run(11000);
  CHECK(sides[0].meets == 1);
  run(2000);
  CHECK(sides[0].meets == 2 && !sides[0].found.port); /* nobody answers: NULL after 12 s */

  /* 8 MiB with 5 % loss arrives whole within 60 s. */
  loss = 5;
  static const lo_stream_cb_t cb = {on_data, on_datagram, on_ended};
  for (int i = 0; i < 2; i++) {
    sides[i].stream = lo_net_stream(sides[i].net, &sides[!i].addr, n, &cb, &sides[i]);
    CHECK(sides[i].stream);
  }
  int64_t start = now;
  size_t sent = 0;
  run(1);
  while (sides[1].got < TOTAL && now - start < 60000) {
    uint8_t buf[16384];
    while (sent < TOTAL && lo_stream_want_write(sides[0].stream)) {
      size_t len = TOTAL - sent < sizeof(buf) ? TOTAL - sent : sizeof(buf);
      for (size_t i = 0; i < len; i++) buf[i] = byte_at(sent + i);
      size_t took = lo_stream_send(sides[0].stream, buf, len);
      sent += took;
      if (took < len) break;
    }
    step();
  }
  printf("8 MiB in %lld ms simulated, %zu bytes\n", (long long)(now - start), sides[1].got);
  CHECK(sides[1].got == TOTAL && !sides[0].ends && !sides[1].ends);

  /* Datagrams, and a quiet stream stays for minutes. */
  loss = 0;
  CHECK(lo_stream_datagram(sides[0].stream, (const uint8_t *)"rtp", 3));
  run(100);
  CHECK(sides[1].datagrams == 1);
  loss = 10;
  run(600000);
  CHECK(!sides[0].ends && !sides[1].ends);

  /* Nothing arrives any more: both end after 30 s. */
  loss = 100;
  run(14000);
  CHECK(!sides[0].ends && !sides[1].ends);
  run(17000);
  CHECK(sides[0].ends == 1 && sides[1].ends == 1);

  lo_stream_t *left = lo_net_stream(sides[0].net, &sides[1].addr, other, NULL, NULL);
  CHECK(left); /* freed with the object */
  lo_net_free(sides[0].net);
  lo_net_free(sides[1].net);
  test_paced_link(1024 * 1024, 20, 1, 4u * 1024 * 1024, 6700, false);
  test_paced_link(1024 * 1024, 20, 10, 4u * 1024 * 1024, 60000, false);
  test_two_streams();
  test_paced_link(32 * 1024, 20, 0, 512u * 1024, 40000, true);
  puts("ok");
  return 0;
}
