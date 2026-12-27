/* Bencode: a checked reader over the input and a writer into a buffer. No allocation. */
#include "lo_reach.h"

#include <stdio.h>
#include <string.h>

void lo_bw_raw(lo_bw_t *w, const void *data, size_t n) {
  if (w->bad || n > w->cap - w->len) {
    w->bad = true;
    return;
  }
  if (n) memcpy(w->p + w->len, data, n);
  w->len += n;
}

void lo_bw_text(lo_bw_t *w, const char *text) { lo_bw_raw(w, text, strlen(text)); }

/* "<length>:" at p; returns the first byte of the string, or NULL. */
static const uint8_t *string_head(const uint8_t *p, const uint8_t *end, size_t *n) {
  size_t len = 0;
  int digits = 0;
  while (p < end && *p >= '0' && *p <= '9') {
    if (++digits > 7) return NULL;
    len = len * 10 + (size_t)(*p++ - '0');
  }
  if (!digits || p >= end || *p != ':') return NULL;
  p++;
  if (len > (size_t)(end - p)) return NULL;
  *n = len;
  return p;
}

static const uint8_t *number(const uint8_t *p, const uint8_t *end, int64_t *out) {
  if (p >= end || *p != 'i') return NULL;
  p++;
  bool neg = p < end && *p == '-';
  if (neg) p++;
  uint64_t v = 0;
  int digits = 0;
  while (p < end && *p >= '0' && *p <= '9') {
    if (++digits > 18) return NULL;
    v = v * 10 + (uint64_t)(*p++ - '0');
  }
  if (!digits || p >= end || *p != 'e') return NULL;
  if (out) *out = neg ? -(int64_t)v : (int64_t)v;
  return p + 1;
}

/* The end of the value that starts at p, or NULL when it is cut, wrong or too deep. */
static const uint8_t *skip(const uint8_t *p, const uint8_t *end, int depth) {
  size_t n;
  if (p >= end) return NULL;
  if (*p == 'i') return number(p, end, NULL);
  if (*p != 'l' && *p != 'd') {
    const uint8_t *s = string_head(p, end, &n);
    return s ? s + n : NULL;
  }
  if (depth >= LO_BEN_DEPTH) return NULL;
  bool dict = *p++ == 'd';
  while (p < end && *p != 'e') {
    if (dict) {
      const uint8_t *key = string_head(p, end, &n);
      if (!key) return NULL;
      p = key + n;
    }
    p = skip(p, end, depth + 1);
    if (!p) return NULL;
  }
  return p < end ? p + 1 : NULL;
}

bool lo_ben_parse(const uint8_t *data, size_t len, lo_ben_t *out) {
  if (!data || !len || skip(data, data + len, 0) != data + len) return false;
  out->p = data;
  out->len = len;
  return true;
}

bool lo_ben_int(lo_ben_t v, int64_t *out) { return v.len && number(v.p, v.p + v.len, out) != NULL; }

bool lo_ben_str(lo_ben_t v, const uint8_t **p, size_t *n) {
  const uint8_t *s = v.len ? string_head(v.p, v.p + v.len, n) : NULL;
  if (s) *p = s;
  return s != NULL;
}

bool lo_ben_dict(lo_ben_t d, const char *key, lo_ben_t *out) {
  if (!d.len || d.p[0] != 'd') return false;
  const uint8_t *p = d.p + 1, *end = d.p + d.len;
  size_t want = strlen(key), n;
  while (p < end && *p != 'e') {
    const uint8_t *k = string_head(p, end, &n);
    if (!k) return false;
    const uint8_t *value = k + n, *next = skip(value, end, 1);
    if (!next) return false;
    if (n == want && memcmp(k, key, n) == 0) {
      out->p = value;
      out->len = (size_t)(next - value);
      return true;
    }
    p = next;
  }
  return false;
}

void lo_ben_put_str(lo_bw_t *w, const void *data, size_t n) {
  char head[24];
  snprintf(head, sizeof(head), "%zu:", n);
  lo_bw_text(w, head);
  lo_bw_raw(w, data, n);
}

void lo_ben_put_key(lo_bw_t *w, const char *key) { lo_ben_put_str(w, key, strlen(key)); }

void lo_ben_put_int(lo_bw_t *w, int64_t v) {
  char text[32];
  snprintf(text, sizeof(text), "i%llde", (long long)v);
  lo_bw_text(w, text);
}
