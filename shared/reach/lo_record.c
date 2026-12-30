/* Endpoint record, knock and here (R6): build, seal, open, check. Also the small JSON and base64. */
#include "lo_reach.h"

#include <stdio.h>
#include <string.h>

/* ---- base64 ---- */
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t lo_b64(const uint8_t *in, size_t n, char *out, size_t cap) {
  size_t need = (n + 2) / 3 * 4, o = 0;
  if (!cap || need >= cap) return 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
    out[o++] = B64[v >> 18];
    out[o++] = B64[v >> 12 & 63];
    out[o++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
    out[o++] = i + 2 < n ? B64[v & 63] : '=';
  }
  out[o] = 0;
  return o;
}

size_t lo_unb64(const char *in, size_t n, uint8_t *out, size_t cap) {
  if (n % 4) return 0;
  size_t o = 0;
  while (n && in[n - 1] == '=' && n % 4 != 2) n--;
  uint32_t v = 0;
  int bits = 0;
  for (size_t i = 0; i < n; i++) {
    const char *at = in[i] ? strchr(B64, in[i]) : NULL;
    if (!at) return 0;
    v = (v << 6 | (uint32_t)(at - B64)) & 0xffffff;
    bits += 6;
    if (bits >= 8) {
      if (o >= cap) return 0;
      bits -= 8;
      out[o++] = (uint8_t)(v >> bits);
    }
  }
  return o;
}

/* ---- JSON ---- */
static const char *space(const char *p, const char *end) {
  while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
  return p;
}

static const char *skip(const char *p, const char *end, int depth) {
  if (p >= end) return NULL;
  if (*p == '"') {
    for (p++; p < end; p++) {
      if (*p == '"') return p + 1;
      if ((unsigned char)*p < 0x20) return NULL;
      if (*p == '\\' && ++p >= end) return NULL;
    }
    return NULL;
  }
  if (*p != '{' && *p != '[') {
    const char *start = p;
    while (p < end && *p && strchr("-+.0123456789eEtruefalsn", *p)) p++;
    return p > start ? p : NULL;
  }
  if (depth >= LO_JSON_DEPTH) return NULL;
  char close = *p == '{' ? '}' : ']';
  p = space(p + 1, end);
  if (p < end && *p == close) return p + 1;
  for (;;) {
    if (close == '}') {
      if (p >= end || *p != '"' || !(p = skip(p, end, depth + 1))) return NULL;
      p = space(p, end);
      if (p >= end || *p != ':') return NULL;
      p = space(p + 1, end);
    }
    if (!(p = skip(p, end, depth + 1))) return NULL;
    p = space(p, end);
    if (p < end && *p == close) return p + 1;
    if (p >= end || *p != ',') return NULL;
    p = space(p + 1, end);
  }
}

bool lo_json_parse(const char *text, size_t len, lo_json_t *out) {
  const char *end = text + len, *start = space(text, end), *stop = skip(start, end, 0);
  if (!stop || space(stop, end) != end) return false;
  out->p = start;
  out->len = (size_t)(stop - start);
  return true;
}

bool lo_json_next(lo_json_t a, size_t *pos, lo_json_t *item) {
  if (a.len < 2 || a.p[0] != '[') return false;
  const char *end = a.p + a.len - 1, *p = space(a.p + (*pos ? *pos : 1), end);
  if (p < end && *p == ',') p = space(p + 1, end);
  const char *stop = p < end ? skip(p, end, 1) : NULL;
  if (!stop) return false;
  item->p = p;
  item->len = (size_t)(stop - p);
  *pos = (size_t)(stop - a.p);
  return true;
}

bool lo_json_get(lo_json_t o, const char *key, lo_json_t *out) {
  if (o.len < 2 || o.p[0] != '{') return false;
  const char *end = o.p + o.len - 1, *p = space(o.p + 1, end);
  size_t want = strlen(key);
  while (p < end && *p == '"') {
    const char *k = p + 1, *after = skip(p, end, 1);
    if (!after) return false;
    p = space(after, end);
    if (p >= end || *p != ':') return false;
    p = space(p + 1, end);
    const char *stop = skip(p, end, 1);
    if (!stop) return false;
    if ((size_t)(after - 1 - k) == want && memcmp(k, key, want) == 0) {
      out->p = p;
      out->len = (size_t)(stop - p);
      return true;
    }
    p = space(stop, end);
    if (p < end && *p == ',') p = space(p + 1, end);
  }
  return false;
}

static long hex4(const char *p) {
  long v = 0;
  for (int i = 0; i < 4; i++) {
    char c = p[i];
    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0) return -1;
    v = v * 16 + d;
  }
  return v;
}

long lo_json_str(lo_json_t v, char *out, size_t cap) {
  if (v.len < 2 || v.p[0] != '"' || !cap) return -1;
  const char *p = v.p + 1, *end = v.p + v.len - 1;
  size_t o = 0;
  while (p < end) {
    long c = (unsigned char)*p++;
    bool code = false;
    if (c == '\\') {
      if (p >= end) return -1;
      char e = *p++;
      if (e == 'u') {
        if (end - p < 4 || (c = hex4(p)) <= 0) return -1;
        p += 4;
        if (c >= 0xd800 && c < 0xdc00) {
          long low = end - p >= 6 && p[0] == '\\' && p[1] == 'u' ? hex4(p + 2) : -1;
          if (low < 0xdc00 || low > 0xdfff) return -1;
          p += 6;
          c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        } else if (c >= 0xdc00 && c <= 0xdfff) {
          return -1;
        }
        code = true;
      } else {
        const char *from = "\"\\/bfnrt", *to = "\"\\/\b\f\n\r\t", *at = e ? strchr(from, e) : NULL;
        if (!at) return -1;
        c = to[at - from];
      }
    }
    uint8_t u[4];
    int n = 1;
    if (!code || c < 0x80) {
      u[0] = (uint8_t)c;
    } else {
      n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
      for (int i = n - 1; i > 0; i--, c >>= 6) u[i] = (uint8_t)(0x80 | (c & 0x3f));
      u[0] = (uint8_t)((0xf00 >> n) | c);
    }
    if (o + (size_t)n >= cap) return -1;
    memcpy(out + o, u, (size_t)n);
    o += (size_t)n;
  }
  out[o] = 0;
  return (long)o;
}

bool lo_json_int(lo_json_t v, int64_t *out) {
  size_t i = v.len && v.p[0] == '-' ? 1 : 0;
  if (i >= v.len || v.len - i > 18) return false;
  int64_t n = 0;
  for (size_t k = i; k < v.len; k++) {
    if (v.p[k] < '0' || v.p[k] > '9') return false;
    n = n * 10 + (v.p[k] - '0');
  }
  *out = i ? -n : n;
  return true;
}

void lo_json_quote(lo_bw_t *w, const char *s) {
  lo_bw_text(w, "\"");
  for (; *s; s++) {
    const char *at = strchr("\"\\\b\f\n\r\t", *s);
    char two[2] = {'\\', at ? "\"\\bfnrt"[at - "\"\\\b\f\n\r\t"] : 0}, u[8];
    if (at) {
      lo_bw_raw(w, two, 2);
    } else if ((unsigned char)*s < 0x20) {
      snprintf(u, sizeof(u), "\\u%04x", (unsigned char)*s);
      lo_bw_text(w, u);
    } else {
      lo_bw_raw(w, s, 1);
    }
  }
  lo_bw_text(w, "\"");
}

/* ---- records ---- */
static bool is_id(const char *id) { return strlen(id) == LO_ID_LEN && strspn(id, "0123456789abcdef") == LO_ID_LEN; }

static void ep_text(const lo_addr_t *a, char out[24]) {
  snprintf(out, 24, "%u.%u.%u.%u:%u", a->ip[0], a->ip[1], a->ip[2], a->ip[3], a->port);
}

static bool ep_read(const char *s, lo_addr_t *a) {
  unsigned v[5];
  int used = 0;
  if (sscanf(s, "%3u.%3u.%3u.%3u:%5u%n", &v[0], &v[1], &v[2], &v[3], &v[4], &used) != 5 || s[used]) return false;
  if (v[0] > 255 || v[1] > 255 || v[2] > 255 || v[3] > 255 || !v[4] || v[4] > 65535) return false;
  for (int i = 0; i < 4; i++) a->ip[i] = (uint8_t)v[i];
  a->port = (uint16_t)v[4];
  return true;
}

/* The bytes that the device key signs. */
static void put_hex8(lo_bw_t *w, const uint8_t v[8]) {
  char num[4];
  for (int i = 0; i < 8; i++) {
    snprintf(num, sizeof(num), "%02x", v[i]);
    lo_bw_text(w, num);
  }
}

static size_t signed_text(const lo_record_t *r, const char *target, char *out, size_t cap) {
  lo_bw_t w = {(uint8_t *)out, cap, 0, false};
  char num[24], ep[24];
  if (!r->t[0]) {
    lo_bw_text(&w, "lightsout-find-v1\n");
    lo_bw_text(&w, r->id);
  } else if (strcmp(r->t, "ways") == 0) {
    lo_bw_text(&w, "lightsout-ways-v1\n");
    put_hex8(&w, r->n);
    lo_bw_text(&w, "\n");
    put_hex8(&w, r->l);
    lo_bw_text(&w, "\n");
    lo_bw_text(&w, target);
  } else {
    lo_bw_text(&w, "lightsout-knock-v1\n");
    put_hex8(&w, r->n);
    lo_bw_text(&w, "\n");
    lo_bw_text(&w, target);
  }
  snprintf(num, sizeof(num), "\n%lld\n", (long long)r->at);
  lo_bw_text(&w, num);
  for (int i = 0; i < r->ep_count; i++) {
    ep_text(&r->ep[i], ep);
    if (i) lo_bw_text(&w, ",");
    lo_bw_text(&w, ep);
  }
  return w.bad ? 0 : w.len;
}

static void put_eps(lo_bw_t *w, const lo_addr_t *ep, int count) {
  char text[24];
  lo_bw_text(w, "\"ep\":[");
  for (int i = 0; i < count; i++) {
    ep_text(&ep[i], text);
    if (i) lo_bw_text(w, ",");
    lo_json_quote(w, text);
  }
  lo_bw_text(w, "]");
}

size_t lo_record_seal(const lo_record_t *r, const char *target, const lo_signer_t *signer,
                      const uint8_t seal_key[32], const uint8_t nonce[24], uint8_t *out, size_t cap) {
  bool knock = r->t[0] != 0, ways = strcmp(r->t, "ways") == 0;
  if ((knock && (!target || (strcmp(r->t, "knock") && strcmp(r->t, "here") && !ways))) || !is_id(r->id) ||
      r->ep_count < 0 || r->ep_count > LO_EP_MAX || r->node_count < 0 || r->node_count > 2) return 0;
  char msg[320], json[2048], b64[128], num[64];
  uint8_t sig[LO_SIG_MAX];
  size_t sig_len = 0, n = signed_text(r, target, msg, sizeof(msg));
  if (!n || !signer->sign(signer->user, (const uint8_t *)msg, n, sig, &sig_len) || sig_len > LO_SIG_MAX) return 0;

  lo_bw_t w = {(uint8_t *)json, sizeof(json), 0, false};
  lo_bw_text(&w, "{\"v\":1,");
  if (knock) {
    lo_bw_text(&w, "\"t\":");
    lo_json_quote(&w, r->t);
    lo_bw_text(&w, ",\"n\":\"");
    put_hex8(&w, r->n);
    lo_bw_text(&w, "\",");
    if (ways) {
      lo_bw_text(&w, "\"l\":\"");
      put_hex8(&w, r->l);
      lo_bw_text(&w, "\",");
    }
    if (r->w) lo_bw_text(&w, "\"w\":1,");
  }
  lo_bw_text(&w, "\"id\":");
  lo_json_quote(&w, r->id);
  lo_b64(r->key, sizeof(r->key), b64, sizeof(b64));
  lo_bw_text(&w, ",\"key\":");
  lo_json_quote(&w, b64);
  snprintf(num, sizeof(num), ",\"at\":%lld,", (long long)r->at);
  lo_bw_text(&w, num);
  put_eps(&w, r->ep, r->ep_count);
  if (!knock) {
    lo_bw_text(&w, ",\"node\":[");
    for (int i = 0; i < r->node_count; i++) {
      lo_bw_text(&w, i ? ",{\"id\":" : "{\"id\":");
      lo_json_quote(&w, r->node[i].id);
      lo_bw_text(&w, ",");
      put_eps(&w, r->node[i].ep, r->node[i].ep_count);
      lo_bw_text(&w, "}");
    }
    lo_bw_text(&w, "]");
  }
  lo_b64(sig, sig_len, b64, sizeof(b64));
  lo_bw_text(&w, ",\"sig\":");
  lo_json_quote(&w, b64);
  if (knock) {
    lo_bw_text(&w, ",\"name\":");
    lo_json_quote(&w, r->name);
    lo_bw_text(&w, ",\"user\":");
    lo_json_quote(&w, r->user);
  }
  lo_bw_text(&w, "}");
  return w.bad ? 0 : lo_seal(seal_key, nonce, w.p, w.len, out, cap);
}

static bool get_str(lo_json_t o, const char *key, char *out, size_t cap) {
  lo_json_t v;
  return lo_json_get(o, key, &v) && lo_json_str(v, out, cap) >= 0;
}

static bool get_eps(lo_json_t o, lo_addr_t *ep, int *count, int max) {
  lo_json_t list, item;
  size_t pos = 0;
  char text[24];
  if (!lo_json_get(o, "ep", &list)) return false;
  *count = 0;
  while (lo_json_next(list, &pos, &item)) {
    if (*count >= max || lo_json_str(item, text, sizeof(text)) < 0 || !ep_read(text, &ep[*count])) return false;
    ++*count;
  }
  return true;
}

static bool get_hex8(lo_json_t o, const char *key, uint8_t out[8], bool required) {
  lo_json_t v;
  char hex[24];
  if (!lo_json_get(o, key, &v)) return !required;
  if (lo_json_str(v, hex, sizeof(hex)) != 16 || strspn(hex, "0123456789abcdef") != 16) return false;
  for (int i = 0; i < 8; i++) {
    unsigned byte;
    sscanf(hex + 2 * i, "%2x", &byte);
    out[i] = (uint8_t)byte;
  }
  return true;
}

static bool parse(const char *json, size_t len, bool knock, lo_record_t *r, uint8_t *sig, size_t *sig_len) {
  lo_json_t o, v, list;
  int64_t version, wval = 0;
  char text[128];
  if (!lo_json_parse(json, len, &o) || !lo_json_get(o, "v", &v) || !lo_json_int(v, &version) || version != 1) return false;
  if (knock) {
    if (!get_str(o, "t", r->t, sizeof(r->t)) ||
        (strcmp(r->t, "knock") && strcmp(r->t, "here") && strcmp(r->t, "ways")))
      return false;
    if (!get_hex8(o, "n", r->n, true) || !get_hex8(o, "l", r->l, false)) return false;
    if (lo_json_get(o, "w", &v)) {
      if (!lo_json_int(v, &wval) || (wval != 0 && wval != 1)) return false;
      r->w = (uint8_t)wval;
    }
    if (!get_str(o, "name", r->name, sizeof(r->name)) || !get_str(o, "user", r->user, sizeof(r->user))) return false;
  } else if (lo_json_get(o, "t", &v)) {
    return false;
  }
  if (!get_str(o, "id", r->id, sizeof(r->id)) || !is_id(r->id)) return false;
  if (!get_str(o, "key", text, sizeof(text)) || lo_unb64(text, strlen(text), r->key, sizeof(r->key)) != 65) return false;
  if (!lo_json_get(o, "at", &v) || !lo_json_int(v, &r->at) || r->at < 0) return false;
  if (!get_eps(o, r->ep, &r->ep_count, LO_EP_MAX)) return false;
  if (!knock && lo_json_get(o, "node", &list)) {
    size_t pos = 0;
    while (lo_json_next(list, &pos, &v)) {
      if (r->node_count >= 2) return false;
      lo_rec_node_t *node = &r->node[r->node_count++];
      if (!get_str(v, "id", node->id, sizeof(node->id)) || !is_id(node->id) ||
          !get_eps(v, node->ep, &node->ep_count, 2)) return false;
    }
  }
  if (!get_str(o, "sig", text, sizeof(text))) return false;
  *sig_len = lo_unb64(text, strlen(text), sig, LO_SIG_MAX);
  return *sig_len > 0;
}

bool lo_record_open(const uint8_t *sealed, size_t len, const uint8_t seal_key[32], const char *own_id,
                    int64_t now_s, const lo_signer_t *signer, lo_record_t *out) {
  char json[2048], msg[320];
  uint8_t sig[LO_SIG_MAX];
  size_t sig_len = 0, n = lo_open(seal_key, sealed, len, (uint8_t *)json, sizeof(json));
  memset(out, 0, sizeof(*out));
  if (!n || !parse(json, n, own_id != NULL, out, sig, &sig_len)) return false;
  int64_t age = now_s - out->at;
  if (own_id ? age > 90 || age < -90 : age > 3 * 3600) return false;
  n = signed_text(out, own_id, msg, sizeof(msg));
  return n && signer->check(signer->user, out->id, out->key, (const uint8_t *)msg, n, sig, sig_len);
}
