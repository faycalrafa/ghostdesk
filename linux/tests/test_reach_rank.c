/* Unit tests for lo_rank distance probes and ranking (R16). No sockets used. */
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                                                \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      fprintf(stderr, "test_reach_rank failed at line %d: %s\n", __LINE__, #cond);                 \
      exit(1);                                                                                     \
    }                                                                                              \
  } while (0)

static void init_rank(lo_rank_t *r, const char *id, uint8_t ip3, uint16_t port, uint32_t load) {
  memset(r, 0, sizeof(*r));
  snprintf(r->id, sizeof(r->id), "%s", id);
  r->addr.ip[0] = 198;
  r->addr.ip[1] = 51;
  r->addr.ip[2] = 100;
  r->addr.ip[3] = ip3;
  r->addr.port = port;
  r->load = load;
  for (int i = 0; i < LO_RANK_TRIES; i++) {
    r->rtt[i] = -1;
  }
  r->median = -1;
}

static void make_resp(uint8_t out[20], const uint8_t tid[12]) {
  out[0] = 0x01;
  out[1] = 0x01;
  out[2] = 0x00;
  out[3] = 0x00;
  out[4] = 0x21;
  out[5] = 0x12;
  out[6] = 0xa4;
  out[7] = 0x42;
  memcpy(out + 8, tid, 12);
}

static void make_tid(uint8_t tid[12], uint8_t seed) {
  for (int i = 0; i < 12; i++) {
    tid[i] = (uint8_t)(seed + i);
  }
}

static void test_request_and_answers(void) {
  lo_rank_t r;
  init_rank(&r, "node-a", 1, 3478, 0);

  uint8_t tid[12], req[20], resp[20];
  make_tid(tid, 10);
  size_t n = lo_rank_request(&r, 0, tid, 1000, req);
  CHECK(n == 20);
  CHECK(req[0] == 0x00 && req[1] == 0x01 && req[2] == 0x00 && req[3] == 0x00);
  CHECK(req[4] == 0x21 && req[5] == 0x12 && req[6] == 0xa4 && req[7] == 0x42);
  CHECK(memcmp(req + 8, tid, 12) == 0);
  CHECK(r.sent[0] == 1000 && r.rtt[0] == -1);

  make_resp(resp, tid);

  /* Answer cut off at each length from 0 to 19. */
  for (size_t cut = 0; cut < 20; cut++) {
    CHECK(!lo_rank_answer(&r, 1, resp, cut, &r.addr, 1050));
  }
  /* count == 0. */
  CHECK(!lo_rank_answer(&r, 0, resp, 20, &r.addr, 1050));

  /* Answer from another address (IP and port). */
  lo_addr_t wrong = r.addr;
  wrong.ip[3] = 2;
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &wrong, 1050));
  wrong = r.addr;
  wrong.port = 3479;
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &wrong, 1050));

  /* Answer with another transaction id. */
  uint8_t bad_tid[12], bad_resp[20];
  make_tid(bad_tid, 99);
  make_resp(bad_resp, bad_tid);
  CHECK(!lo_rank_answer(&r, 1, bad_resp, 20, &r.addr, 1050));

  /* Answer with wrong STUN message type (request instead of success). */
  CHECK(!lo_rank_answer(&r, 1, req, 20, &r.addr, 1050));

  /* Answer with wrong magic cookie. */
  uint8_t bad_cookie[20];
  memcpy(bad_cookie, resp, 20);
  bad_cookie[4] ^= 0xff;
  CHECK(!lo_rank_answer(&r, 1, bad_cookie, 20, &r.addr, 1050));

  /* Answer claiming attributes larger than packet. */
  uint8_t bad_len[20];
  memcpy(bad_len, resp, 20);
  bad_len[3] = 12;
  CHECK(!lo_rank_answer(&r, 1, bad_len, 20, &r.addr, 1050));

  /* Answer too late (1501 ms). */
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &r.addr, 1000 + LO_RANK_WAIT_MS + 1));

  /* Answer before send time. */
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &r.addr, 999));

  /* Valid answer accepted once; second duplicate refused. */
  CHECK(lo_rank_answer(&r, 1, resp, 20, &r.addr, 1042));
  CHECK(r.rtt[0] == 42);
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &r.addr, 1050));

  /* One answer of three gives median == that one answer. */
  lo_rank_sort(&r, 1);
  CHECK(r.median == 42);
}

static void test_number_and_over(void) {
  lo_rank_t r;
  init_rank(&r, "cache-1", 10, 0, 2);
  uint8_t tid[12], req[20], resp[20];

  for (int i = 0; i < LO_RANK_TRIES; i++) {
    make_tid(tid, (uint8_t)(20 + i));
    CHECK(lo_rank_request(&r, i, tid, 2000 + i * 100, req) == 20);
  }
  /* Port 0 entries ignore STUN answers. */
  make_tid(tid, 20);
  make_resp(resp, tid);
  CHECK(!lo_rank_answer(&r, 1, resp, 20, &r.addr, 2050));

  CHECK(!lo_rank_over(&r, 1, 2050));
  /* Too late for try 0, accepted for try 1 at exact boundary, once. */
  CHECK(!lo_rank_number(&r, 0, 2000 + LO_RANK_WAIT_MS + 1));
  CHECK(!lo_rank_number(&r, 1, 2099));
  CHECK(lo_rank_number(&r, 1, 2100 + LO_RANK_WAIT_MS));
  CHECK(r.rtt[1] == LO_RANK_WAIT_MS);
  CHECK(!lo_rank_number(&r, 1, 2200));

  /* Still waiting for try 2 until 2200 + 1500. */
  CHECK(!lo_rank_over(&r, 1, 2200 + LO_RANK_WAIT_MS));
  CHECK(lo_rank_over(&r, 1, 2200 + LO_RANK_WAIT_MS + 1));

  /* count == 0 is safely over and sortable. */
  CHECK(lo_rank_over(NULL, 0, 1000));
  lo_rank_sort(NULL, 0);
}

static void test_sort_and_medians(void) {
  lo_rank_t list[6];
  /* Equal median (50), different loads and ids. */
  init_rank(&list[0], "z-id", 1, 3478, 5);
  list[0].rtt[0] = 90; list[0].rtt[1] = 50; list[0].rtt[2] = 10; /* median 50 */

  init_rank(&list[1], "b-id", 2, 3478, 2);
  list[1].rtt[0] = 50; list[1].rtt[1] = 20; list[1].rtt[2] = -1; /* two answers -> larger 50 */

  init_rank(&list[2], "a-id", 3, 3478, 2);
  list[2].rtt[0] = 50; list[2].rtt[1] = -1; list[2].rtt[2] = -1; /* one answer -> 50 */

  init_rank(&list[3], "fast", 4, 3478, 99);
  list[3].rtt[0] = 30; list[3].rtt[1] = 10; list[3].rtt[2] = 20; /* median 20 */

  init_rank(&list[4], "none-b", 5, 3478, 0); /* median -1 */
  init_rank(&list[5], "none-a", 6, 3478, 0); /* median -1 */

  lo_rank_sort(list, 6);

  CHECK(strcmp(list[0].id, "fast") == 0 && list[0].median == 20);
  CHECK(strcmp(list[1].id, "a-id") == 0 && list[1].median == 50);
  CHECK(strcmp(list[2].id, "b-id") == 0 && list[2].median == 50);
  CHECK(strcmp(list[3].id, "z-id") == 0 && list[3].median == 50);
  CHECK(strcmp(list[4].id, "none-a") == 0 && list[4].median == -1);
  CHECK(strcmp(list[5].id, "none-b") == 0 && list[5].median == -1);
}

int main(void) {
  test_request_and_answers();
  test_number_and_over();
  test_sort_and_medians();
  printf("test_reach_rank: ok\n");
  return 0;
}
