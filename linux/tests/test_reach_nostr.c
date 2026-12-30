/* Nostr events against the fixture of .blocks/relay-check.py, records, knocks and hostile JSON. No network. */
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

static void unhex(const char *in, uint8_t *out, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned byte;
    CHECK(sscanf(in + 2 * i, "%2x", &byte) == 1);
    out[i] = (uint8_t)byte;
  }
}

static long field(lo_json_t o, const char *key, char *out, size_t cap) {
  lo_json_t v;
  CHECK(lo_json_get(o, key, &v));
  long n = lo_json_str(v, out, cap);
  CHECK(n >= 0);
  return n;
}

static int64_t number(lo_json_t o, const char *key) {
  lo_json_t v;
  int64_t n;
  CHECK(lo_json_get(o, key, &v) && lo_json_int(v, &n));
  return n;
}

/* ["EVENT",{...}] as a relay would send it: ["EVENT","lo",{...}]. */
static size_t incoming(const char *message, char *out, size_t cap) {
  int n = snprintf(out, cap, "[\"EVENT\",\"lo\",%s", message + strlen("[\"EVENT\","));
  CHECK(n > 0 && (size_t)n < cap);
  return (size_t)n;
}

static void fixture(void) {
  static char json[32768], message[8192], made[8192], in[8192], hex[4096];
  static uint8_t content[4096], got[4096];
  FILE *f = fopen(NOSTR_FIXTURE, "rb");
  CHECK(f);
  size_t n = fread(json, 1, sizeof(json), f);
  fclose(f);
  lo_json_t all, events, e;
  CHECK(lo_json_parse(json, n, &all) && lo_json_get(all, "events", &events));
  size_t pos = 0;
  int seen = 0;
  while (lo_json_next(events, &pos, &e)) {
    uint8_t rnd[64], to[32];
    char key[65];
    field(e, "secret", key, sizeof(key));
    unhex(key, rnd, 32);
    field(e, "aux", key, sizeof(key));
    unhex(key, rnd + 32, 32);
    field(e, "to", key, sizeof(key));
    unhex(key, to, 32);
    size_t len = (size_t)field(e, "content", hex, sizeof(hex)) / 2;
    unhex(hex, content, len);
    field(e, "message", message, sizeof(message));
    int kind = (int)number(e, "kind");
    size_t m = lo_nostr_event(rnd, kind, number(e, "created"), to, number(e, "expiration"), content, len, made,
                              sizeof(made));
    CHECK(m && m == strlen(message) && !strcmp(made, message));

    lo_nostr_msg_t msg;
    size_t in_len = incoming(message, in, sizeof(in));
    CHECK(lo_nostr_read(in, in_len, &msg, got, sizeof(got)) == LO_NOSTR_EVENT);
    CHECK(msg.kind == kind && msg.content_len == len && !memcmp(got, content, len) && !memcmp(msg.to, to, 32));
    CHECK(msg.created == number(e, "created") && !strcmp(msg.text, "lo"));
    /* A changed id, signature, content or time is refused. */
    static const char *const at[] = {"\"id\":\"", "\"sig\":\"", "\"content\":\"", "\"created_at\":"};
    for (int i = 0; i < 4; i++) {
      char *p = strstr(in, at[i]) + strlen(at[i]) + 2, old = *p;
      *p = old == '1' ? '2' : '1';
      CHECK(lo_nostr_read(in, in_len, &msg, got, sizeof(got)) == LO_NOSTR_BAD);
      *p = old;
    }
    CHECK(lo_nostr_read(in, in_len - 3, &msg, got, sizeof(got)) == LO_NOSTR_BAD);
    CHECK(lo_nostr_read(in, in_len, &msg, got, len - 1) == LO_NOSTR_BAD);
    seen++;
  }
  CHECK(seen == 3);
}

static void messages(void) {
  static uint8_t job[LO_NOSTR_MAIL_MAX + 1], got[LO_NOSTR_MAIL_MAX];
  static char out[LO_NOSTR_MSG_MAX], in[LO_NOSTR_MSG_MAX];
  uint8_t rnd[64], to[32];
  memset(rnd, 5, sizeof(rnd));
  memset(to, 6, sizeof(to));
  for (size_t i = 0; i < sizeof(job); i++) job[i] = (uint8_t)(i * 31);
  CHECK(!lo_nostr_event(rnd, LO_NOSTR_MAIL, 100, to, 200, job, sizeof(job), out, sizeof(out)));
  CHECK(lo_nostr_event(rnd, LO_NOSTR_MAIL, 100, to, 200, job, LO_NOSTR_MAIL_MAX, out, sizeof(out)));
  CHECK(strlen(out) < 65536); /* what common relays take */
  lo_nostr_msg_t msg;
  size_t n = incoming(out, in, sizeof(in));
  CHECK(lo_nostr_read(in, n, &msg, got, sizeof(got)) == LO_NOSTR_EVENT && msg.content_len == LO_NOSTR_MAIL_MAX);
  CHECK(!memcmp(got, job, LO_NOSTR_MAIL_MAX));

  CHECK(lo_nostr_req("lo", to, 1000, 400, out, sizeof(out)));
  lo_json_t all;
  CHECK(lo_json_parse(out, strlen(out), &all) && strstr(out, "\"since\":910") && strstr(out, "\"since\":400"));
  CHECK(lo_nostr_close("lo", out, sizeof(out)) && !strcmp(out, "[\"CLOSE\",\"lo\"]"));
  CHECK(!lo_nostr_req("lo", to, 1000, 400, out, 20));

  const char *ok = "[\"OK\",\"ab\",false,\"blocked: no\"]";
  CHECK(lo_nostr_read(ok, strlen(ok), &msg, got, sizeof(got)) == LO_NOSTR_OK);
  CHECK(!msg.accepted && !strcmp(msg.id, "ab") && !strcmp(msg.text, "blocked: no"));
  ok = "[\"OK\",\"cd\",true,\"\"]";
  CHECK(lo_nostr_read(ok, strlen(ok), &msg, got, sizeof(got)) == LO_NOSTR_OK && msg.accepted);
  ok = "[\"EOSE\",\"lo\"]";
  CHECK(lo_nostr_read(ok, strlen(ok), &msg, got, sizeof(got)) == LO_NOSTR_EOSE && !strcmp(msg.text, "lo"));
  ok = "[\"NOTICE\",\"slow \\u00e9 down\"]";
  CHECK(lo_nostr_read(ok, strlen(ok), &msg, got, sizeof(got)) == LO_NOSTR_NOTICE && !strcmp(msg.text, "slow \xc3\xa9 down"));
  static const char *const bad[] = {"", "[", "{}", "[\"EVENT\"]", "[\"OK\",5,true]", "[[[[[[[[[[1]]]]]]]]]]",
                                    "[\"EVENT\",\"lo\",{}]", "[\"EOSE\",\"lo\"] x", "[\"NOTICE\",\"\\"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
    CHECK(lo_nostr_read(bad[i], strlen(bad[i]), &msg, got, sizeof(got)) == LO_NOSTR_BAD);
}

/* A stand-in for the device key: the id is the start of the hash of the key, the signature a hash over both. */
static void id_of(const uint8_t key[65], char id[33]) {
  uint8_t h[32];
  lo_sha256(key, 65, h);
  for (int i = 0; i < 16; i++) snprintf(id + 2 * i, 3, "%02x", h[i]);
}

static void mac(const uint8_t key[65], const uint8_t *msg, size_t len, uint8_t out[32]) {
  uint8_t text[512];
  CHECK(65 + len <= sizeof(text));
  memcpy(text, key, 65);
  memcpy(text + 65, msg, len);
  lo_sha256(text, 65 + len, out);
}

static uint8_t device[65];

static bool sign(void *user, const uint8_t *msg, size_t len, uint8_t sig[LO_SIG_MAX], size_t *sig_len) {
  (void)user;
  mac(device, msg, len, sig);
  *sig_len = 32;
  return true;
}

static bool check(void *user, const char *id, const uint8_t key[65], const uint8_t *msg, size_t len,
                  const uint8_t *sig, size_t sig_len) {
  (void)user;
  char want[33];
  uint8_t expect[32];
  id_of(key, want);
  mac(key, msg, len, expect);
  return !strcmp(id, want) && sig_len == 32 && !memcmp(sig, expect, 32);
}

static const lo_signer_t signer = {sign, check, NULL};
static void nothing(void *u, const lo_addr_t *to, const uint8_t *d, size_t n) { (void)u, (void)to, (void)d, (void)n; }
static void seven(void *u, uint8_t *out, size_t n) { (void)u, memset(out, 7, n); }
static int64_t wall(void *u) { return (void)u, 1800000000; }

static size_t knock(const char *t, uint8_t first, const char *target, int64_t at, uint8_t *out, const uint8_t *seal) {
  lo_record_t r;
  memset(&r, 0, sizeof(r));
  snprintf(r.t, sizeof(r.t), "%s", t);
  r.n[0] = first;
  memcpy(r.key, device, 65);
  id_of(device, r.id);
  r.at = at;
  r.ep[0] = (lo_addr_t){{203, 0, 113, 9}, 7445, 0};
  r.ep_count = 1;
  snprintf(r.name, sizeof(r.name), "A \"name\"\n");
  snprintf(r.user, sizeof(r.user), "\xc3\xbc\\user");
  uint8_t nonce[24] = {first};
  return lo_record_seal(&r, target, &signer, seal, nonce, out, 1000);
}

static void records(void) {
  uint8_t seal[32], out[1200], nonce[24] = {1};
  memset(seal, 3, sizeof(seal));
  memset(device, 4, sizeof(device));
  lo_record_t r, got;
  memset(&r, 0, sizeof(r));
  memcpy(r.key, device, 65);
  id_of(device, r.id);
  r.at = 1800000000;
  for (int i = 0; i < LO_EP_MAX; i++) r.ep[i] = (lo_addr_t){{255, 255, 255, (uint8_t)(200 + i)}, 65535, 0};
  r.ep_count = LO_EP_MAX;
  for (int i = 0; i < 2; i++) {
    memcpy(r.node[i].id, r.id, sizeof(r.id));
    r.node[i].ep[0] = r.node[i].ep[1] = r.ep[0];
    r.node[i].ep_count = 2;
  }
  r.node_count = 2;
  size_t n = lo_record_seal(&r, NULL, &signer, seal, nonce, out, sizeof(out));
  CHECK(n && n <= LO_DHT_VALUE_MAX); /* the largest endpoint record fits a DHT item */
  CHECK(lo_record_open(out, n, seal, NULL, r.at + 3600, &signer, &got));
  CHECK(got.ep_count == LO_EP_MAX && got.node_count == 2 && !strcmp(got.id, r.id) && !memcmp(got.ep, r.ep, sizeof(r.ep)));
  CHECK(!lo_record_open(out, n, seal, NULL, r.at + 3 * 3600 + 1, &signer, &got)); /* too old */
  CHECK(!lo_record_open(out, n, seal, r.id, r.at, &signer, &got));                /* not a knock */
  r.id[0] = r.id[0] == 'a' ? 'b' : 'a'; /* an id that is not the key's */
  n = lo_record_seal(&r, NULL, &signer, seal, nonce, out, sizeof(out));
  CHECK(n && !lo_record_open(out, n, seal, NULL, r.at, &signer, &got));

  const char *me = "00112233445566778899aabbccddeeff", *other = "ffeeddccbbaa99887766554433221100";
  lo_net_ops_t ops = {nothing, seven, wall, NULL, NULL, false, NULL, NULL, NULL};
  lo_net_t *net = lo_net_new(&ops);
  CHECK(net);
  n = knock("knock", 1, me, 1800000000, out, seal);
  CHECK(n && lo_record_open(out, n, seal, me, 1800000090, &signer, &got));
  CHECK(!strcmp(got.t, "knock") && !strcmp(got.name, "A \"name\"\n") && !strcmp(got.user, "\xc3\xbc\\user"));
  CHECK(!lo_record_open(out, n, seal, me, 1800000091, &signer, &got));
  CHECK(!lo_record_open(out, n, seal, other, 1800000000, &signer, &got)); /* for somebody else: wrong signature */
  CHECK(lo_net_knock_open(net, 0, out, n, seal, me, &signer, &got));
  CHECK(!lo_net_knock_open(net, 1, out, n, seal, me, &signer, &got)); /* replayed */
  n = knock("here", 1, me, 1800000000, out, seal);
  CHECK(lo_net_knock_open(net, 2, out, n, seal, me, &signer, &got)); /* the answer has the same nonce */
  int taken = 0;
  for (uint8_t i = 10; i < 30; i++) {
    n = knock("knock", i, me, 1800000000, out, seal);
    taken += lo_net_knock_open(net, 3, out, n, seal, me, &signer, &got);
  }
  CHECK(taken == 8); /* 10 in a minute, two were used above */
  n = knock("knock", 40, me, 1800000000, out, seal);
  CHECK(lo_net_knock_open(net, 61000, out, n, seal, me, &signer, &got));
  lo_net_free(net);
}

static void base64(void) {
  uint8_t in[40], back[40];
  char text[64];
  for (size_t i = 0; i < sizeof(in); i++) in[i] = (uint8_t)(200 + i * 7);
  for (size_t n = 1; n < sizeof(in); n++) {
    size_t t = lo_b64(in, n, text, sizeof(text));
    CHECK(t == (n + 2) / 3 * 4 && lo_unb64(text, t, back, sizeof(back)) == n && !memcmp(in, back, n));
  }
  CHECK(!lo_unb64("abc", 3, back, sizeof(back)) && !lo_unb64("a=bc", 4, back, sizeof(back)));
  CHECK(!lo_unb64("ab!=", 4, back, sizeof(back)) && !lo_b64(in, 30, text, 40));
}

int main(void) {
  base64();
  fixture();
  messages();
  records();
  puts("ok");
  return 0;
}
