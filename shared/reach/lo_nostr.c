/* Nostr events (NIP-01, Schnorr with libsecp256k1) and the relay messages. No sockets. */
#include "lo_reach.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../third_party/secp256k1/include/secp256k1_extrakeys.h"
#include "../third_party/secp256k1/include/secp256k1_schnorrsig.h"

#define TAGS_MAX 1024
#define CONTENT_TEXT_MAX (96 * 1024)

static void hex_of(const uint8_t *in, size_t n, char *out) {
  for (size_t i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02x", in[i]);
}

static bool unhex(const char *in, uint8_t *out, size_t n) {
  if (strlen(in) != 2 * n || strspn(in, "0123456789abcdef") != 2 * n) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned byte;
    sscanf(in + 2 * i, "%2x", &byte);
    out[i] = (uint8_t)byte;
  }
  return true;
}

/* SHA-256 of [0,pubkey,created_at,kind,tags,content]; tags and content as they are serialised. */
static bool event_id(const char *pubkey, int64_t created, int kind, const char *tags, const char *content,
                     uint8_t id[32]) {
  size_t cap = strlen(tags) + strlen(content) + 160;
  uint8_t *text = malloc(cap);
  if (!text) return false;
  lo_bw_t w = {text, cap, 0, false};
  char head[128];
  snprintf(head, sizeof(head), "[0,\"%s\",%lld,%d,", pubkey, (long long)created, kind);
  lo_bw_text(&w, head);
  lo_bw_text(&w, tags);
  lo_bw_text(&w, ",");
  lo_bw_text(&w, content);
  lo_bw_text(&w, "]");
  if (!w.bad) lo_sha256(text, w.len, id);
  free(text);
  return !w.bad;
}

size_t lo_nostr_event(const uint8_t rnd[64], int kind, int64_t created, const uint8_t to[32], int64_t expiration,
                      const uint8_t *content, size_t len, char *out, size_t cap) {
  if (!len || len > LO_NOSTR_MAIL_MAX) return 0;
  size_t text_cap = (len + 2) / 3 * 4 + 3;
  char *text = malloc(text_cap);
  secp256k1_context *ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
  secp256k1_keypair pair;
  secp256k1_xonly_pubkey pub;
  uint8_t pk[32], id[32], sig[64];
  size_t made = 0;
  if (text && ctx && secp256k1_keypair_create(ctx, &pair, rnd) &&
      secp256k1_keypair_xonly_pub(ctx, &pub, NULL, &pair) && secp256k1_xonly_pubkey_serialize(ctx, pk, &pub)) {
    size_t b64 = lo_b64(content, len, text + 1, text_cap - 2);
    text[0] = '"';
    text[b64 + 1] = '"';
    text[b64 + 2] = 0;
    char pk_hex[65], to_hex[65], id_hex[65], sig_hex[129], tags[200], head[320];
    hex_of(pk, 32, pk_hex);
    hex_of(to, 32, to_hex);
    if (expiration)
      snprintf(tags, sizeof(tags), "[[\"p\",\"%s\"],[\"expiration\",\"%lld\"]]", to_hex, (long long)expiration);
    else
      snprintf(tags, sizeof(tags), "[[\"p\",\"%s\"]]", to_hex);
    if (b64 && event_id(pk_hex, created, kind, tags, text, id) &&
        secp256k1_schnorrsig_sign32(ctx, sig, id, &pair, rnd + 32)) {
      hex_of(id, 32, id_hex);
      hex_of(sig, 64, sig_hex);
      lo_bw_t w = {(uint8_t *)out, cap, 0, false};
      snprintf(head, sizeof(head), "[\"EVENT\",{\"id\":\"%s\",\"pubkey\":\"%s\",\"created_at\":%lld,\"kind\":%d,",
               id_hex, pk_hex, (long long)created, kind);
      lo_bw_text(&w, head);
      lo_bw_text(&w, "\"tags\":");
      lo_bw_text(&w, tags);
      lo_bw_text(&w, ",\"content\":");
      lo_bw_text(&w, text);
      lo_bw_text(&w, ",\"sig\":\"");
      lo_bw_text(&w, sig_hex);
      lo_bw_text(&w, "\"}]");
      lo_bw_raw(&w, "", 1);
      if (!w.bad) made = w.len - 1;
    }
  }
  lo_wipe(&pair, sizeof(pair));
  if (ctx) secp256k1_context_destroy(ctx);
  free(text);
  return made;
}

size_t lo_nostr_req(const char *sub, const uint8_t own[32], int64_t now, int64_t mail_since, char *out, size_t cap) {
  char hex[65];
  hex_of(own, 32, hex);
  int n = snprintf(out, cap,
                   "[\"REQ\",\"%s\",{\"kinds\":[%d],\"#p\":[\"%s\"],\"since\":%lld},"
                   "{\"kinds\":[%d],\"#p\":[\"%s\"],\"since\":%lld}]",
                   sub, LO_NOSTR_KNOCK, hex, (long long)(now - 90), LO_NOSTR_MAIL, hex, (long long)mail_since);
  return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

size_t lo_nostr_close(const char *sub, char *out, size_t cap) {
  int n = snprintf(out, cap, "[\"CLOSE\",\"%s\"]", sub);
  return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* Writes the tags again as they were signed, and reads the "p" tag. */
static bool read_tags(lo_json_t tags, char *out, size_t cap, uint8_t to[32]) {
  lo_bw_t w = {(uint8_t *)out, cap, 0, false};
  lo_json_t tag, item;
  size_t pos = 0;
  bool first = true, have_to = false;
  if (tags.len < 2 || tags.p[0] != '[') return false;
  lo_bw_text(&w, "[");
  while (lo_json_next(tags, &pos, &tag)) {
    size_t at = 0;
    int i = 0;
    char value[200];
    bool p = false;
    if (tag.p[0] != '[') return false;
    lo_bw_text(&w, first ? "[" : ",[");
    first = false;
    while (lo_json_next(tag, &at, &item)) {
      if (lo_json_str(item, value, sizeof(value)) < 0) return false;
      if (i == 0) p = strcmp(value, "p") == 0;
      if (i == 1 && p && !have_to) have_to = unhex(value, to, 32);
      if (i++) lo_bw_text(&w, ",");
      lo_json_quote(&w, value);
    }
    lo_bw_text(&w, "]");
  }
  lo_bw_text(&w, "]");
  lo_bw_raw(&w, "", 1);
  return !w.bad && have_to;
}

static void short_text(lo_json_t v, char out[160]) {
  char full[1024];
  if (lo_json_str(v, full, sizeof(full)) < 0) full[0] = 0;
  snprintf(out, 160, "%.159s", full);
}

static bool read_event(lo_json_t o, lo_nostr_msg_t *out, uint8_t *content, size_t cap) {
  lo_json_t v, tags, body;
  int64_t kind;
  char pk_hex[65], sig_hex[129], tag_text[TAGS_MAX];
  uint8_t pk[32], sig[64], id[32], want[32];
  if (!lo_json_get(o, "id", &v) || lo_json_str(v, out->id, sizeof(out->id)) < 0 || !unhex(out->id, want, 32)) return false;
  if (!lo_json_get(o, "pubkey", &v) || lo_json_str(v, pk_hex, sizeof(pk_hex)) < 0 || !unhex(pk_hex, pk, 32)) return false;
  if (!lo_json_get(o, "sig", &v) || lo_json_str(v, sig_hex, sizeof(sig_hex)) < 0 || !unhex(sig_hex, sig, 64)) return false;
  if (!lo_json_get(o, "created_at", &v) || !lo_json_int(v, &out->created)) return false;
  if (!lo_json_get(o, "kind", &v) || !lo_json_int(v, &kind) || kind < 0 || kind > 65535) return false;
  if (!lo_json_get(o, "tags", &tags) || !read_tags(tags, tag_text, sizeof(tag_text), out->to)) return false;
  if (!lo_json_get(o, "content", &body) || body.len > CONTENT_TEXT_MAX) return false;
  out->kind = (int)kind;

  /* The content is base64: unescaping and escaping again gives what was signed. */
  char *plain = malloc(body.len + 1), *again = malloc(body.len * 2 + 3);
  bool ok = false;
  long n = plain && again ? lo_json_str(body, plain, body.len + 1) : -1;
  if (n > 0) {
    lo_bw_t w = {(uint8_t *)again, body.len * 2 + 3, 0, false};
    lo_json_quote(&w, plain);
    lo_bw_raw(&w, "", 1);
    out->content_len = lo_unb64(plain, (size_t)n, content, cap);
    ok = !w.bad && out->content_len && event_id(pk_hex, out->created, out->kind, tag_text, again, id) &&
         memcmp(id, want, 32) == 0;
  }
  free(plain);
  free(again);
  if (!ok || (kind == LO_NOSTR_MAIL && out->content_len > LO_NOSTR_MAIL_MAX)) return false;

  secp256k1_context *ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
  secp256k1_xonly_pubkey pub;
  ok = ctx && secp256k1_xonly_pubkey_parse(ctx, &pub, pk) && secp256k1_schnorrsig_verify(ctx, sig, id, 32, &pub);
  if (ctx) secp256k1_context_destroy(ctx);
  return ok;
}

lo_nostr_type_t lo_nostr_read(const char *msg, size_t len, lo_nostr_msg_t *out, uint8_t *content, size_t cap) {
  lo_json_t all, item[4];
  size_t pos = 0;
  int count = 0;
  char type[12];
  memset(out, 0, sizeof(*out));
  if (len > LO_NOSTR_MSG_MAX || !lo_json_parse(msg, len, &all)) return LO_NOSTR_BAD;
  while (count < 4 && lo_json_next(all, &pos, &item[count])) count++;
  if (count < 2 || lo_json_str(item[0], type, sizeof(type)) < 0) return LO_NOSTR_BAD;
  if (!strcmp(type, "EVENT") && count >= 3 && read_event(item[2], out, content, cap)) {
    short_text(item[1], out->text);
    out->type = LO_NOSTR_EVENT;
  } else if (!strcmp(type, "OK") && count >= 3 && lo_json_str(item[1], out->id, sizeof(out->id)) >= 0) {
    out->accepted = item[2].len == 4 && memcmp(item[2].p, "true", 4) == 0;
    if (count > 3) short_text(item[3], out->text);
    out->type = LO_NOSTR_OK;
  } else if (!strcmp(type, "EOSE") || !strcmp(type, "NOTICE")) {
    short_text(item[1], out->text);
    out->type = type[0] == 'E' ? LO_NOSTR_EOSE : LO_NOSTR_NOTICE;
  }
  return out->type;
}
