/* lo_rank: distance probes and ranking for relays and caching nodes (R16); no sockets. */
#include "lo_reach.h"

#include <string.h>

static const uint8_t k_stun_cookie[4] = {0x21, 0x12, 0xa4, 0x42};

static bool same_addr(const lo_addr_t *a, const lo_addr_t *b) {
  return a->port == b->port && memcmp(a->ip, b->ip, 4) == 0;
}

size_t lo_rank_request(lo_rank_t *r, int which, const uint8_t rnd[12], int64_t now_ms, uint8_t out[20]) {
  if (!r || !rnd || !out || which < 0 || which >= LO_RANK_TRIES) {
    return 0;
  }
  out[0] = 0x00;
  out[1] = 0x01;
  out[2] = 0x00;
  out[3] = 0x00;
  memcpy(out + 4, k_stun_cookie, 4);
  memcpy(out + 8, rnd, 12);
  memcpy(r->tid[which], rnd, 12);
  r->sent[which] = now_ms;
  r->rtt[which] = -1;
  return 20;
}

bool lo_rank_answer(lo_rank_t *list, size_t count, const uint8_t *data, size_t len,
                    const lo_addr_t *from, int64_t now_ms) {
  if (!list || count == 0 || !data || !from || len < 20) {
    return false;
  }
  if (data[0] != 0x01 || data[1] != 0x01) {
    return false;
  }
  if (memcmp(data + 4, k_stun_cookie, 4) != 0) {
    return false;
  }
  size_t mlen = ((size_t)data[2] << 8) | data[3];
  if (mlen > len - 20) {
    return false;
  }
  for (size_t i = 0; i < count; i++) {
    lo_rank_t *r = &list[i];
    if (r->addr.port == 0 || !same_addr(&r->addr, from)) {
      continue;
    }
    for (int j = 0; j < LO_RANK_TRIES; j++) {
      if (r->sent[j] == 0 || r->rtt[j] != -1) {
        continue;
      }
      if (memcmp(r->tid[j], data + 8, 12) != 0) {
        continue;
      }
      int64_t dt = now_ms - r->sent[j];
      if (dt < 0 || dt > LO_RANK_WAIT_MS) {
        return false;
      }
      r->rtt[j] = (int32_t)dt;
      return true;
    }
  }
  return false;
}

bool lo_rank_number(lo_rank_t *r, int which, int64_t now_ms) {
  if (!r || which < 0 || which >= LO_RANK_TRIES) {
    return false;
  }
  if (r->sent[which] == 0 || r->rtt[which] != -1) {
    return false;
  }
  int64_t dt = now_ms - r->sent[which];
  if (dt < 0 || dt > LO_RANK_WAIT_MS) {
    return false;
  }
  r->rtt[which] = (int32_t)dt;
  return true;
}

bool lo_rank_over(const lo_rank_t *list, size_t count, int64_t now_ms) {
  if (!list || count == 0) {
    return true;
  }
  for (size_t i = 0; i < count; i++) {
    const lo_rank_t *r = &list[i];
    for (int j = 0; j < LO_RANK_TRIES; j++) {
      if (r->sent[j] == 0) {
        return false;
      }
      if (r->rtt[j] == -1 && now_ms - r->sent[j] <= LO_RANK_WAIT_MS) {
        return false;
      }
    }
  }
  return true;
}

static int32_t compute_median(const lo_rank_t *r) {
  int32_t v[LO_RANK_TRIES];
  int n = 0;
  for (int j = 0; j < LO_RANK_TRIES; j++) {
    if (r->rtt[j] >= 0) {
      int k = n++;
      while (k > 0 && v[k - 1] > r->rtt[j]) {
        v[k] = v[k - 1];
        k--;
      }
      v[k] = r->rtt[j];
    }
  }
  if (n == 0) {
    return -1;
  }
  /* n=1 -> v[0], n=2 -> v[1] (larger), n=3 -> v[1] (middle). */
  return v[n / 2];
}

static bool rank_less(const lo_rank_t *a, const lo_rank_t *b) {
  if ((a->median < 0) != (b->median < 0)) {
    return a->median >= 0;
  }
  if (a->median != b->median) {
    return a->median < b->median;
  }
  if (a->load != b->load) {
    return a->load < b->load;
  }
  return strncmp(a->id, b->id, sizeof(a->id)) < 0;
}

void lo_rank_sort(lo_rank_t *list, size_t count) {
  if (!list || count == 0) {
    return;
  }
  for (size_t i = 0; i < count; i++) {
    list[i].median = compute_median(&list[i]);
  }
  for (size_t i = 1; i < count; i++) {
    lo_rank_t key = list[i];
    size_t j = i;
    while (j > 0 && rank_less(&key, &list[j - 1])) {
      list[j] = list[j - 1];
      j--;
    }
    list[j] = key;
  }
}
