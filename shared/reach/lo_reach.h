/* lo_reach: finding people over the Internet (icm/docs/reach.md). No function keeps global state. */
#ifndef LO_REACH_H
#define LO_REACH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LO_KEY_LEN 32
#define LO_NONCE_LEN 24
#define LO_TAG_LEN 16
/* Sealed bytes: 0x01, nonce, tag, ciphertext (R6). */
#define LO_SEAL_EXTRA (1 + LO_NONCE_LEN + LO_TAG_LEN)

typedef struct {
  uint8_t f[32];             /* find secret */
  uint8_t sign_seed[32];     /* ed25519 seed of the DHT item */
  uint8_t sign_public[32];
  uint8_t seal[32];          /* XChaCha20-Poly1305 key */
  uint8_t nostr_secret[32];  /* secp256k1 */
  uint8_t nostr_public[32];  /* x-only */
} lo_find_t;

/* Derives all keys from the folded username and the 16 lower-case hex digits of the device code. */
bool lo_find_keys(const char *user_folded, const char *code16, lo_find_t *out);

/* Returns the sealed length (len + LO_SEAL_EXTRA), or 0 on failure. len must not be 0. */
size_t lo_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *in, size_t len,
               uint8_t *out, size_t cap);

/* Returns the plain length, or 0 on failure. */
size_t lo_open(const uint8_t key[32], const uint8_t *in, size_t len, uint8_t *out, size_t cap);

void lo_wipe(void *p, size_t n);

/* Private router addresses that answer at TTL 2 and 3, in network byte order.
 * Returns their count (0 to 2), or -1 when the sockets are refused. Waits up to timeout_ms for each. */
int lo_trace_outer(uint32_t out[2], int timeout_ms);

void lo_sha256(const void *data, size_t n, uint8_t out[32]);

/* ---- buffer writer; `bad` is set when something did not fit ---- */
typedef struct {
  uint8_t *p;
  size_t cap, len;
  bool bad;
} lo_bw_t;
void lo_bw_raw(lo_bw_t *w, const void *data, size_t n);
void lo_bw_text(lo_bw_t *w, const char *text);

/* ---- bencode: a value is a checked slice of the input, nothing is allocated ---- */
#define LO_BEN_DEPTH 8
typedef struct {
  const uint8_t *p;
  size_t len;
} lo_ben_t;
bool lo_ben_parse(const uint8_t *data, size_t len, lo_ben_t *out); /* one whole value, nothing after it */
bool lo_ben_int(lo_ben_t v, int64_t *out);
bool lo_ben_str(lo_ben_t v, const uint8_t **p, size_t *n);
bool lo_ben_dict(lo_ben_t d, const char *key, lo_ben_t *out);
void lo_ben_put_str(lo_bw_t *w, const void *data, size_t n);
void lo_ben_put_key(lo_bw_t *w, const char *key);
void lo_ben_put_int(lo_bw_t *w, int64_t v);

/* ---- JSON, the same way ---- */
#define LO_JSON_DEPTH 8
typedef struct {
  const char *p;
  size_t len;
} lo_json_t;
bool lo_json_parse(const char *text, size_t len, lo_json_t *out);
bool lo_json_get(lo_json_t object, const char *key, lo_json_t *out);
bool lo_json_next(lo_json_t array, size_t *pos, lo_json_t *item); /* *pos starts at 0 */
/* Unescapes a string value into out (with a final 0). Returns its length, or -1. */
long lo_json_str(lo_json_t v, char *out, size_t cap);
bool lo_json_int(lo_json_t v, int64_t *out);
void lo_json_quote(lo_bw_t *w, const char *s); /* escaped as NIP-01 asks, with the quotes */
size_t lo_b64(const uint8_t *in, size_t n, char *out, size_t cap); /* length without the final 0, or 0 */
size_t lo_unb64(const char *in, size_t n, uint8_t *out, size_t cap);

/* ---- the object: one UDP socket of the caller, no threads, no clock of its own ---- */
typedef struct {
  uint8_t ip[4];
  uint16_t port; /* host order */
  uint8_t via;   /* 0 direct, 1 or 2 relay slot (never on a wire) */
} lo_addr_t;

typedef struct lo_stream lo_stream_t;

typedef struct {
  void (*send)(void *user, const lo_addr_t *to, const uint8_t *data, size_t len);
  void (*random)(void *user, uint8_t *out, size_t n);
  int64_t (*unix_time)(void *user);
  void (*outside)(void *user, const lo_addr_t *addr); /* the outside address changed; may be NULL */
  void *user;
  bool local_ok; /* tests only: take private addresses that DHT answers name */
  void (*relay)(void *user, int slot, int event, int code); /* ready, lost, refused; may be NULL */
  void (*tunnel)(void *user, int slot, const uint8_t *data, size_t len); /* TURN WebSocket; may be NULL */
  void (*want_way)(void *user, lo_stream_t *s); /* no way left; host sends ways; may be NULL */
} lo_net_ops_t;

typedef struct lo_net lo_net_t;
lo_net_t *lo_net_new(const lo_net_ops_t *ops);
void lo_net_free(lo_net_t *net); /* calls no callbacks */
void lo_net_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from, int64_t now_ms);
/* Does what is due and returns when to call again. Also call it after starting something. */
int64_t lo_net_tick(lo_net_t *net, int64_t now_ms);

/* ---- STUN ---- */
void lo_net_stun_server(lo_net_t *net, const lo_addr_t *server); /* at most 4 */
void lo_net_stun_ask(lo_net_t *net);
bool lo_net_outside(const lo_net_t *net, lo_addr_t *out);
/* 0 unknown, 1 the same port for every server, 2 another port for each. */
int lo_net_nat(const lo_net_t *net);

/* ---- DHT (BEP 5 and BEP 44, client only) ---- */
#define LO_DHT_VALUE_MAX 996 /* 1000 bytes as bencoded */
#define LO_DHT_SAVE_MAX 64
typedef struct {
  const uint8_t *value; /* get: NULL when nothing was found; valid during the call */
  size_t len;
  int64_t seq;
  int copies; /* get: nodes that had the item; put: nodes that stored it */
} lo_dht_result_t;
typedef void (*lo_dht_done_t)(void *user, const lo_dht_result_t *result);

void lo_net_dht_add(lo_net_t *net, const lo_addr_t *node); /* a start or saved node */
void lo_net_dht_ping(lo_net_t *net, const lo_addr_t *node);
size_t lo_net_dht_good(const lo_net_t *net, lo_addr_t *out, size_t cap); /* nodes that answered, newest first */
bool lo_net_dht_get(lo_net_t *net, const uint8_t public_key[32], const char *salt, lo_dht_done_t done, void *user);
bool lo_net_dht_put(lo_net_t *net, const uint8_t sign_seed[32], const char *salt, const uint8_t *value,
                    size_t len, int64_t seq, lo_dht_done_t done, void *user);

/* ---- records (R6) ---- */
#define LO_ID_LEN 32
#define LO_EP_MAX 6
#define LO_SIG_MAX 80
typedef struct {
  char id[LO_ID_LEN + 1];
  lo_addr_t ep[2];
  int ep_count;
} lo_rec_node_t;

typedef struct {
  char t[6];    /* "" for an endpoint record, else "knock", "here" or "ways" */
  uint8_t n[8]; /* knock, here and ways */
  uint8_t l[8]; /* ways: the link's n */
  uint8_t w;    /* knock and here: 1 for multi-way (R24), else 0 */
  char id[LO_ID_LEN + 1];
  uint8_t key[65];
  int64_t at;
  lo_addr_t ep[LO_EP_MAX];
  int ep_count;
  lo_rec_node_t node[2]; /* endpoint record */
  int node_count;
  char name[64], user[128]; /* knock, here and ways */
} lo_record_t;

/* The device key lives in OpenSSL or Android. */
typedef struct {
  bool (*sign)(void *user, const uint8_t *msg, size_t len, uint8_t sig[LO_SIG_MAX], size_t *sig_len);
  /* True when `id` is the id of `key` and `sig` is its signature over msg. */
  bool (*check)(void *user, const char *id, const uint8_t key[65], const uint8_t *msg, size_t len,
                const uint8_t *sig, size_t sig_len);
  void *user;
} lo_signer_t;

/* `target` is the id of the device that a knock or here is for; NULL for an endpoint record.
 * Returns the sealed length, or 0. */
size_t lo_record_seal(const lo_record_t *r, const char *target, const lo_signer_t *signer,
                      const uint8_t seal_key[32], const uint8_t nonce[24], uint8_t *out, size_t cap);
/* Opens and checks: form, age, id and signature. `own_id` is NULL for an endpoint record. */
bool lo_record_open(const uint8_t *sealed, size_t len, const uint8_t seal_key[32], const char *own_id,
                    int64_t now_s, const lo_signer_t *signer, lo_record_t *out);
/* lo_record_open for a knock or here, once for each nonce and at most 10 in a minute. */
bool lo_net_knock_open(lo_net_t *net, int64_t now_ms, const uint8_t *sealed, size_t len,
                       const uint8_t seal_key[32], const char *own_id, const lo_signer_t *signer, lo_record_t *out);

/* ---- meeting ---- */
#define LO_MEET_PEERS 8
typedef void (*lo_meet_done_t)(void *user, const lo_addr_t *found); /* NULL after 12 s */
bool lo_net_meet(lo_net_t *net, const uint8_t n[8], const lo_addr_t *peers, size_t count,
                 lo_meet_done_t done, void *user);

/* ---- stream: KCP, a plain byte stream in order, TLS goes into it ---- */
typedef struct {
  void (*data)(void *user, lo_stream_t *s); /* there is something to receive */
  void (*datagram)(void *user, lo_stream_t *s, const uint8_t *data, size_t len); /* may be NULL */
  void (*ended)(void *user, lo_stream_t *s); /* no packet for 30 s; the stream still has to be closed */
} lo_stream_cb_t;
lo_stream_t *lo_net_stream(lo_net_t *net, const lo_addr_t *peer, const uint8_t n[8], const lo_stream_cb_t *cb,
                           void *user);
void lo_stream_ways(lo_stream_t *s, const lo_addr_t *peers, size_t count); /* enable R24; NULL/0 = network changed */
size_t lo_stream_way(const lo_stream_t *s, lo_addr_t *at); /* 1 and *at if active, else 0 */
size_t lo_stream_send(lo_stream_t *s, const uint8_t *data, size_t len); /* returns what was taken */
size_t lo_stream_recv(lo_stream_t *s, uint8_t *out, size_t cap);
bool lo_stream_want_write(const lo_stream_t *s); /* true when send would take more */
bool lo_stream_datagram(lo_stream_t *s, const uint8_t *data, size_t len); /* droppable, at most 1401 bytes */
void lo_stream_close(lo_stream_t *s); /* safe inside a callback */

/* ---- Nostr events (NIP-01); no sockets ---- */
#define LO_NOSTR_KNOCK 20445
#define LO_NOSTR_MAIL 4455
#define LO_NOSTR_MAIL_MAX (45 * 1024) /* larger events are refused by common relays */
#define LO_NOSTR_MSG_MAX (128 * 1024)

/* Writes ["EVENT",{...}]. rnd: 32 bytes of a new secret key, 32 of signing randomness.
 * `to` is the x-only key of the receiver; expiration 0 for none. Returns the length, or 0. */
size_t lo_nostr_event(const uint8_t rnd[64], int kind, int64_t created, const uint8_t to[32], int64_t expiration,
                      const uint8_t *content, size_t len, char *out, size_t cap);
size_t lo_nostr_req(const char *sub, const uint8_t own[32], int64_t now, int64_t mail_since, char *out, size_t cap);
size_t lo_nostr_close(const char *sub, char *out, size_t cap);

typedef enum { LO_NOSTR_BAD, LO_NOSTR_EVENT, LO_NOSTR_OK, LO_NOSTR_EOSE, LO_NOSTR_NOTICE } lo_nostr_type_t;
typedef struct {
  lo_nostr_type_t type;
  char id[65];      /* EVENT and OK */
  bool accepted;    /* OK */
  char text[160];   /* reason of OK, NOTICE, subscription of EOSE and EVENT; cut when longer */
  int kind;         /* EVENT */
  int64_t created;  /* EVENT */
  uint8_t to[32];   /* EVENT: the "p" tag */
  size_t content_len;
} lo_nostr_msg_t;
/* An EVENT is given only when its id, signature and size are right; its content is decoded. */
lo_nostr_type_t lo_nostr_read(const char *msg, size_t len, lo_nostr_msg_t *out, uint8_t *content, size_t cap);

/* ---- distance to relays and caching nodes (R16); no sockets ---- */
#define LO_RANK_MAX 8
#define LO_RANK_TRIES 3
#define LO_RANK_WAIT_MS 1500
typedef struct {
  char id[33];
  lo_addr_t addr;   /* port 0: asked through the master, by number */
  uint32_t load;
  int64_t sent[LO_RANK_TRIES]; /* 0: not yet */
  int32_t rtt[LO_RANK_TRIES];  /* -1: none */
  uint8_t tid[LO_RANK_TRIES][12];
  int32_t median;              /* -1: no answer */
} lo_rank_t;
size_t lo_rank_request(lo_rank_t *r, int which, const uint8_t rnd[12], int64_t now_ms, uint8_t out[20]);
bool lo_rank_answer(lo_rank_t *list, size_t count, const uint8_t *data, size_t len, const lo_addr_t *from, int64_t now_ms);
bool lo_rank_number(lo_rank_t *r, int which, int64_t now_ms);
bool lo_rank_over(const lo_rank_t *list, size_t count, int64_t now_ms);
void lo_rank_sort(lo_rank_t *list, size_t count);

/* ---- TURN relays (R24, R25); no sockets ---- */
#define LO_RELAY_SLOTS 2
#define LO_RELAY_READY 0
#define LO_RELAY_LOST 1
#define LO_RELAY_REFUSED 2
typedef struct {
  lo_addr_t server;
  bool tunnel;
  char user[96], pass[128];
} lo_relay_t;
bool lo_net_relay_set(lo_net_t *net, int slot, const lo_relay_t *cfg);
void lo_net_relay_drop(lo_net_t *net, int slot);
bool lo_net_relay_at(const lo_net_t *net, int slot, lo_addr_t *out);
void lo_net_relay_allow(lo_net_t *net, const lo_addr_t *peer);
void lo_net_tunnel_input(lo_net_t *net, int slot, const uint8_t *data, size_t len, int64_t now_ms);

/* ---- inside the library ---- */
#ifdef LO_REACH_INTERNAL
#include <string.h>

#define LO_GOOD_MAX 128
#define LO_BOOT_MAX 72
#define LO_CAND_MAX 64
#define LO_LOOKUPS 8
#define LO_PINGS 8
#define LO_STUN_SERVERS 4
#define LO_MEETS 4
#define LO_SEEN 256

enum { LO_C_NEW, LO_C_SENT, LO_C_DONE, LO_C_FAILED };
typedef struct {
  uint8_t id[20], tid[4], token[64];
  lo_addr_t addr;
  uint8_t has_id, state, token_len, put; /* put: 0 none, 1 sent, 2 stored, 3 refused */
  int64_t sent;
} lo_cand_t;

typedef struct {
  uint8_t target[20], public_key[32], secret[64];
  char salt[24];
  bool is_put, putting;
  uint8_t value[LO_DHT_VALUE_MAX];
  size_t len;
  int64_t seq, started, put_at; /* started -1 until the first tick */
  int copies;
  lo_cand_t cand[LO_CAND_MAX];
  size_t count;
  lo_dht_done_t done;
  void *user;
} lo_lookup_t;

typedef struct {
  lo_addr_t addr;
  uint8_t id[20];
} lo_node_t;

typedef struct {
  lo_addr_t server, mapped;
  uint8_t tid[12];
  int tries;
  bool waiting, answered;
  int64_t sent;
} lo_stun_t;

#define LO_WAYS_MAX 4
typedef struct {
  lo_addr_t at;
  int64_t heard, asked;
  uint8_t good, bad;
  bool ok, use; /* use: the peer sends here, but it did not answer us yet */
} lo_way_t;

struct lo_stream {
  lo_net_t *net;
  lo_stream_t *next;
  lo_way_t way[LO_WAYS_MAX];
  uint8_t n[8];
  uint8_t on;
  bool many;
  uint32_t conv;
  struct IKCPCB *kcp;
  lo_stream_cb_t cb;
  void *user;
  int64_t heard, kept; /* -1 until the first tick */
  int64_t pace_ms, loss_ms, hold_ms, low_at; /* -1 until the first pace */
  uint32_t una_before, nxt_before, xmit_before;
  double rate;
  int low_ms, window;
  bool closed, ended;
  uint32_t ask_num[LO_WAYS_MAX], last_back[LO_WAYS_MAX], next_ask;
  uint8_t probe_step;
  bool probing, want_sent, moved; /* moved: our own address changed, the peer still sends to the old one */
  int64_t probe_at, probe_end, probe_sent, at_ms, want_ms; /* at_ms: our last LO2_AT; want_ms: want_way again */
  char left[1200]; /* the rest of a segment that did not fit into recv */
  size_t left_at, left_len;
};

typedef struct {
  bool used, found, has_relay;
  uint8_t n[8];
  lo_addr_t peers[LO_MEET_PEERS], at, relay_at;
  size_t count;
  int64_t started, sent, found_at; /* started -1 until the first tick */
  lo_meet_done_t done;
  void *user;
} lo_meet_t;

struct lo_net {
  lo_net_ops_t ops;
  int64_t now;
  uint8_t id[20]; /* our DHT node id, random */
  lo_addr_t boot[LO_BOOT_MAX];
  size_t boot_count;
  lo_node_t good[LO_GOOD_MAX];
  size_t good_count;
  lo_lookup_t *lookups[LO_LOOKUPS];
  struct {
    lo_addr_t addr;
    uint8_t tid[4];
    bool used;
  } pings[LO_PINGS];
  unsigned ping_next;
  int64_t tokens_milli, tokens_at; /* token bucket of the DHT */
  lo_stun_t stun[LO_STUN_SERVERS];
  int stun_count;
  lo_addr_t outside;
  bool has_outside, outside_from_stun;
  lo_meet_t meets[LO_MEETS];
  lo_stream_t *streams;
  struct lo_turn *turn;
  uint8_t seen[LO_SEEN][9]; /* kind and nonce of knocks looked at */
  unsigned seen_next;
  int64_t looked[10]; /* when the last 10 knocks were looked at */
  unsigned looked_next;
  int64_t looked_ways[10]; /* separate 10/min for ways records (R24) */
  unsigned looked_ways_next;
  bool looked_ways_init;
};

void lo_dht_sha1(const uint8_t *data, size_t n, uint8_t out[20]);
void lo_md5(const void *data, size_t n, uint8_t out[16]);
void lo_hmac_sha1(const void *key, size_t key_len, const void *data, size_t n, uint8_t out[20]);
bool lo_addr_same(const lo_addr_t *a, const lo_addr_t *b);
bool lo_addr_public(const lo_addr_t *a);
void lo_dht_good_add(lo_net_t *net, const uint8_t id[20], const lo_addr_t *addr);
void lo_dht_good_drop(lo_net_t *net, const lo_addr_t *addr);
void lo_dht_cand_add(lo_lookup_t *l, const uint8_t *id, const lo_addr_t *addr);
void lo_dht_cand_named(lo_lookup_t *l, size_t i, const uint8_t id[20]);
void lo_dht_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from);
int64_t lo_dht_tick(lo_net_t *net); /* the next time, or INT64_MAX */
void lo_dht_free(lo_net_t *net);
bool lo_meet_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from);
int64_t lo_meet_tick(lo_net_t *net);
bool lo_stream_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from);
int64_t lo_stream_tick(lo_net_t *net);
void lo_stream_free(lo_net_t *net);
void lo_stream_reset_pace(lo_stream_t *s);
bool lo_stream_has_n(const lo_net_t *net, const uint8_t n[8]);
bool lo_ways_input(lo_net_t *net, const uint8_t *data, size_t len, const lo_addr_t *from);
int64_t lo_ways_tick(lo_net_t *net, lo_stream_t *s);
void lo_send(lo_net_t *net, const lo_addr_t *to, const uint8_t *data, size_t len);
bool lo_turn_input(lo_net_t *net, int slot, const uint8_t *data, size_t len, const lo_addr_t *from);
int64_t lo_turn_tick(lo_net_t *net);
void lo_turn_free(lo_net_t *net);
#endif /* LO_REACH_INTERNAL */

#endif
