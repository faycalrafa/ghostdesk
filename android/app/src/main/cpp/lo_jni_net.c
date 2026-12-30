/* JNI of the network half of lo_reach.h, for reach/NetHub.kt: the object with its DHT, STUN, meetings and
 * streams, the records and the Nostr events. One Kotlin thread owns a handle; every callback happens inside
 * a call of that thread. */
#define LO_REACH_INTERNAL
#include "lo_jni_net.h"

_Thread_local JNIEnv *g_lo_env;
_Thread_local jobject g_lo_cb;
_Thread_local handle_t *g_lo_handle;
#define g_env g_lo_env
#define g_cb g_lo_cb
#define g_handle g_lo_handle

handle_t *lo_jni_enter(JNIEnv *env, jlong h, jobject cb) {
  g_lo_env = env;
  /* A global reference: a callback may call in again, and that call's local one would be gone after it. */
  if (cb && (!g_lo_cb || !(*env)->IsSameObject(env, g_lo_cb, cb))) {
    if (g_lo_cb) (*env)->DeleteGlobalRef(env, g_lo_cb);
    g_lo_cb = (*env)->NewGlobalRef(env, cb);
  }
  g_lo_handle = (handle_t *)(intptr_t)h;
  return g_lo_handle;
}

static inline handle_t *enter(JNIEnv *env, jlong h, jobject cb) { return lo_jni_enter(env, h, cb); }
void lo_jni_caught(void) { if ((*g_lo_env)->ExceptionCheck(g_lo_env)) (*g_lo_env)->ExceptionClear(g_lo_env); }
static inline void caught(void) { lo_jni_caught(); }

/* ---- callbacks ---- */

static void op_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
  (void)user;
  uint8_t where[6];
  addr_pack(to, where);
  jbyteArray a = give(g_env, where, 6), d = give(g_env, data, len);
  if (a && d) (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->send, a, d);
  caught();
  if (a) (*g_env)->DeleteLocalRef(g_env, a);
  if (d) (*g_env)->DeleteLocalRef(g_env, d);
}

static void op_random(void *user, uint8_t *out, size_t n) {
  (void)user;
  arc4random_buf(out, n);
}

static int64_t op_time(void *user) {
  (void)user;
  jlong t = (*g_env)->CallLongMethod(g_env, g_cb, g_handle->time);
  caught();
  return t;
}

static void op_outside(void *user, const lo_addr_t *addr) {
  (void)user, (void)addr;
  (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->outside);
  caught();
}

static void dht_done(void *user, const lo_dht_result_t *r) {
  jbyteArray v = r->value ? give(g_env, r->value, r->len) : NULL;
  (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->dht, (jlong)(intptr_t)user, v);
  caught();
  if (v) (*g_env)->DeleteLocalRef(g_env, v);
}

static void meet_done(void *user, const lo_addr_t *found) {
  uint8_t where[6];
  if (found) addr_pack(found, where);
  jbyteArray a = found ? give(g_env, where, 6) : NULL;
  jint slot = found ? (jint)found->via : 0;
  (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->met, (jlong)(intptr_t)user, a, slot);
  caught();
  if (a) (*g_env)->DeleteLocalRef(g_env, a);
}

static void op_relay(void *user, int slot, int event, int code) {
  (void)user;
  (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->relay, (jint)slot, (jint)event, (jint)code);
  caught();
}
static void op_tunnel(void *user, int slot, const uint8_t *data, size_t len) {
  (void)user;
  jbyteArray d = give(g_env, data, len);
  if (d) (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->tunnel, (jint)slot, d);
  caught();
  if (d) (*g_env)->DeleteLocalRef(g_env, d);
}
static void op_want_way(void *user, lo_stream_t *s) {
  (void)user;
  if (s) (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->want_way, (jlong)(intptr_t)s->user);
  caught();
}

static void stream_data(void *user, lo_stream_t *s) { (void)user, (void)s; } /* read after each input */

static void stream_ended(void *user, lo_stream_t *s) {
  (void)s;
  (*g_env)->CallVoidMethod(g_env, g_cb, g_handle->data_ended, (jlong)(intptr_t)user);
  caught();
}

static bool sig_sign(void *user, const uint8_t *msg, size_t len, uint8_t sig[LO_SIG_MAX], size_t *sig_len) {
  (void)user;
  jbyteArray m = give(g_env, msg, len);
  jbyteArray out = m ? (*g_env)->CallObjectMethod(g_env, g_cb, g_handle->sign, m) : NULL;
  caught();
  jsize n = out ? (*g_env)->GetArrayLength(g_env, out) : 0;
  bool ok = n > 0 && n <= LO_SIG_MAX;
  if (ok) {
    (*g_env)->GetByteArrayRegion(g_env, out, 0, n, (jbyte *)sig);
    *sig_len = (size_t)n;
  }
  return ok;
}

static bool sig_check(void *user, const char *id, const uint8_t key[65], const uint8_t *msg, size_t len,
                      const uint8_t *sig, size_t sig_len) {
  (void)user;
  jbyteArray i = give(g_env, id, strlen(id)), k = give(g_env, key, 65), m = give(g_env, msg, len),
             s = give(g_env, sig, sig_len);
  bool ok = i && k && m && s && (*g_env)->CallBooleanMethod(g_env, g_cb, g_handle->check, i, k, m, s);
  if ((*g_env)->ExceptionCheck(g_env)) ok = false;
  caught();
  return ok;
}

static const lo_signer_t k_signer = {.sign = sig_sign, .check = sig_check};

/* ---- the object ---- */

JNIEXPORT jlong JNICALL LO_FN(netNew)(JNIEnv *env, jobject self, jboolean local_ok) {
  (void)self;
  jclass c = (*env)->FindClass(env, "com/ghostdesk/android/reach/NetCallbacks");
  handle_t *h = c ? calloc(1, sizeof(*h)) : NULL;
  if (!h) return 0;
  h->send = (*env)->GetMethodID(env, c, "send", "([B[B)V");
  h->time = (*env)->GetMethodID(env, c, "unixTime", "()J");
  h->outside = (*env)->GetMethodID(env, c, "outside", "()V");
  h->dht = (*env)->GetMethodID(env, c, "dhtDone", "(J[B)V");
  h->met = (*env)->GetMethodID(env, c, "met", "(J[BI)V");
  h->data_ended = (*env)->GetMethodID(env, c, "ended", "(J)V");
  h->sign = (*env)->GetMethodID(env, c, "sign", "([B)[B");
  h->check = (*env)->GetMethodID(env, c, "check", "([B[B[B[B)Z");
  h->relay = (*env)->GetMethodID(env, c, "relay", "(III)V");
  h->tunnel = (*env)->GetMethodID(env, c, "tunnel", "(I[B)V");
  h->want_way = (*env)->GetMethodID(env, c, "wantWay", "(J)V");
  const lo_net_ops_t ops = {.send = op_send, .random = op_random, .unix_time = op_time, .outside = op_outside,
                            .local_ok = local_ok, .relay = op_relay, .tunnel = op_tunnel, .want_way = op_want_way};
  if (!h->send || !h->time || !h->outside || !h->dht || !h->met || !h->data_ended || !h->sign || !h->check ||
      !h->relay || !h->tunnel || !h->want_way || !(h->net = lo_net_new(&ops))) {
    free(h);
    return 0;
  }
  return (jlong)(intptr_t)h;
}

JNIEXPORT void JNICALL LO_FN(netFree)(JNIEnv *env, jobject self, jlong handle) {
  (void)self;
  handle_t *h = enter(env, handle, NULL);
  lo_net_free(h->net);
  free(h);
}

JNIEXPORT void JNICALL LO_FN(netInput)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray from,
                                       jbyteArray data, jlong now) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t where[6];
  size_t len = 0;
  uint8_t *p = take(env, data, &len);
  if (p && fixed(env, from, where, 6)) {
    lo_addr_t a = addr_unpack(where);
    lo_net_input(h->net, p, len, &a, now);
  }
  free(p);
}

JNIEXPORT jlong JNICALL LO_FN(netTick)(JNIEnv *env, jobject self, jlong handle, jobject cb, jlong now) {
  (void)self;
  return lo_net_tick(enter(env, handle, cb)->net, now);
}

JNIEXPORT void JNICALL LO_FN(netStunServer)(JNIEnv *env, jobject self, jlong handle, jbyteArray at) {
  (void)self;
  uint8_t where[6];
  if (!fixed(env, at, where, 6)) return;
  lo_addr_t a = addr_unpack(where);
  lo_net_stun_server(((handle_t *)(intptr_t)handle)->net, &a);
}

JNIEXPORT void JNICALL LO_FN(netStunAsk)(JNIEnv *env, jobject self, jlong handle, jobject cb) {
  (void)self;
  lo_net_stun_ask(enter(env, handle, cb)->net);
}

/* The outside address, or null. */
JNIEXPORT jbyteArray JNICALL LO_FN(netOutside)(JNIEnv *env, jobject self, jlong handle) {
  (void)self;
  lo_addr_t a;
  uint8_t where[6];
  if (!lo_net_outside(((handle_t *)(intptr_t)handle)->net, &a)) return NULL;
  addr_pack(&a, where);
  return give(env, where, 6);
}

JNIEXPORT jint JNICALL LO_FN(netNat)(JNIEnv *env, jobject self, jlong handle) {
  (void)env, (void)self;
  return lo_net_nat(((handle_t *)(intptr_t)handle)->net);
}

/* A start node: added and pinged. */
JNIEXPORT void JNICALL LO_FN(netDhtAdd)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray at) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t where[6];
  if (!fixed(env, at, where, 6)) return;
  lo_addr_t a = addr_unpack(where);
  lo_net_dht_add(h->net, &a);
  lo_net_dht_ping(h->net, &a);
}

JNIEXPORT jbyteArray JNICALL LO_FN(netDhtGood)(JNIEnv *env, jobject self, jlong handle) {
  (void)self;
  lo_addr_t good[LO_DHT_SAVE_MAX];
  uint8_t out[LO_DHT_SAVE_MAX * 6];
  size_t n = lo_net_dht_good(((handle_t *)(intptr_t)handle)->net, good, LO_DHT_SAVE_MAX);
  for (size_t i = 0; i < n; ++i) addr_pack(&good[i], out + 6 * i);
  return give(env, out, n * 6);
}

JNIEXPORT jboolean JNICALL LO_FN(netDhtGet)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray key,
                                            jbyteArray salt, jlong token) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t public_key[32];
  uint8_t *s = take(env, salt, NULL);
  bool ok = s && fixed(env, key, public_key, 32) &&
            lo_net_dht_get(h->net, public_key, (char *)s, dht_done, (void *)(intptr_t)token);
  free(s);
  return ok;
}

JNIEXPORT jboolean JNICALL LO_FN(netDhtPut)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray seed,
                                            jbyteArray salt, jbyteArray value, jlong seq) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t sign_seed[32];
  size_t len = 0;
  uint8_t *s = take(env, salt, NULL), *v = take(env, value, &len);
  bool ok = s && v && fixed(env, seed, sign_seed, 32) &&
            lo_net_dht_put(h->net, sign_seed, (char *)s, v, len, seq, NULL, NULL);
  lo_wipe(sign_seed, sizeof(sign_seed));
  free(s);
  free(v);
  return ok;
}

/* ---- records ---- */

JNIEXPORT jbyteArray JNICALL LO_FN(netRecordSeal)(JNIEnv *env, jobject self, jlong handle, jobject cb,
                                                  jbyteArray record, jbyteArray target, jbyteArray key,
                                                  jbyteArray nonce) {
  (void)self;
  enter(env, handle, cb);
  uint8_t packed[PACK_LEN], seal[LO_KEY_LEN], n[LO_NONCE_LEN], out[LO_DHT_VALUE_MAX];
  if (!fixed(env, record, packed, PACK_LEN) || !fixed(env, key, seal, LO_KEY_LEN) ||
      !fixed(env, nonce, n, LO_NONCE_LEN)) {
    return NULL;
  }
  lo_record_t r;
  lo_jni_unpack(packed, &r);
  uint8_t *to = take(env, target, NULL);
  size_t made = lo_record_seal(&r, (char *)to, &k_signer, seal, n, out, sizeof(out));
  free(to);
  lo_wipe(seal, sizeof(seal));
  return made ? give(env, out, made) : NULL;
}

/* With `knock`, once for each nonce and at most 10 in a minute. */
JNIEXPORT jbyteArray JNICALL LO_FN(netRecordOpen)(JNIEnv *env, jobject self, jlong handle, jobject cb,
                                                  jbyteArray sealed, jbyteArray key, jbyteArray own, jboolean knock,
                                                  jlong now) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t seal[LO_KEY_LEN], packed[PACK_LEN];
  size_t len = 0;
  uint8_t *in = take(env, sealed, &len), *id = take(env, own, NULL);
  lo_record_t r;
  bool ok = in && fixed(env, key, seal, LO_KEY_LEN) &&
            (knock ? lo_net_knock_open(h->net, now, in, len, seal, (char *)id, &k_signer, &r)
                   : lo_record_open(in, len, seal, (char *)id, now / 1000, &k_signer, &r));
  if (ok) lo_jni_pack(&r, packed);
  lo_wipe(seal, sizeof(seal));
  free(in);
  free(id);
  return ok ? give(env, packed, PACK_LEN) : NULL;
}

/* ---- meeting and streams ---- */

JNIEXPORT jboolean JNICALL LO_FN(netMeet)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray nonce,
                                          jbyteArray peers, jlong token) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  uint8_t n[8];
  size_t len = 0;
  uint8_t *p = take(env, peers, &len);
  lo_addr_t list[LO_MEET_PEERS];
  size_t count = 0;
  for (; p && count < LO_MEET_PEERS && 6 * count + 6 <= len; ++count) list[count] = addr_unpack(p + 6 * count);
  free(p);
  return count && fixed(env, nonce, n, 8) && lo_net_meet(h->net, n, list, count, meet_done, (void *)(intptr_t)token);
}

JNIEXPORT jlong JNICALL LO_FN(netStream)(JNIEnv *env, jobject self, jlong handle, jobject cb, jbyteArray at,
                                         jint slot, jbyteArray nonce, jlong token) {
  (void)self;
  handle_t *h = enter(env, handle, cb);
  static const lo_stream_cb_t calls = {.data = stream_data, .ended = stream_ended};
  uint8_t where[6], n[8];
  if (!fixed(env, at, where, 6) || !fixed(env, nonce, n, 8)) return 0;
  lo_addr_t a = addr_unpack(where);
  a.via = (slot == 1 || slot == 2) ? (uint8_t)slot : 0;
  return (jlong)(intptr_t)lo_net_stream(h->net, &a, n, &calls, (void *)(intptr_t)token);
}

/* Returns what was taken of data[from ..]. */
JNIEXPORT jint JNICALL LO_FN(netStreamSend)(JNIEnv *env, jobject self, jlong handle, jobject cb, jlong stream,
                                            jbyteArray data, jint from) {
  (void)self;
  enter(env, handle, cb);
  lo_stream_t *s = (lo_stream_t *)(intptr_t)stream;
  size_t len = 0;
  uint8_t *p = lo_stream_want_write(s) ? take(env, data, &len) : NULL;
  size_t sent = p && from >= 0 && (size_t)from < len ? lo_stream_send(s, p + from, len - (size_t)from) : 0;
  free(p);
  return (jint)sent;
}

JNIEXPORT jbyteArray JNICALL LO_FN(netStreamRecv)(JNIEnv *env, jobject self, jlong handle, jobject cb, jlong stream) {
  (void)self;
  enter(env, handle, cb);
  uint8_t buf[16384];
  size_t n = lo_stream_recv((lo_stream_t *)(intptr_t)stream, buf, sizeof(buf));
  return n ? give(env, buf, n) : NULL;
}

JNIEXPORT void JNICALL LO_FN(netStreamClose)(JNIEnv *env, jobject self, jlong handle, jobject cb, jlong stream) {
  (void)self;
  enter(env, handle, cb);
  lo_stream_close((lo_stream_t *)(intptr_t)stream);
}

/* ---- distance probing and ranking (lo_rank, R16) ---- */

typedef struct {
  lo_rank_t list[LO_RANK_MAX];
  size_t count;
} rank_handle_t;

JNIEXPORT jlong JNICALL LO_FN(rankNew)(JNIEnv *env, jobject self, jobjectArray ids, jbyteArray addrs, jintArray loads) {
  (void)self;
  if (!ids || !loads) return 0;
  jsize n = (*env)->GetArrayLength(env, ids);
  if (n < 0 || n > LO_RANK_MAX) return 0;
  if ((*env)->GetArrayLength(env, loads) < n) return 0;
  if (addrs && (*env)->GetArrayLength(env, addrs) < n * 6) return 0;
  rank_handle_t *r = calloc(1, sizeof(*r));
  if (!r) return 0;
  r->count = (size_t)n;
  jint load_buf[LO_RANK_MAX] = {0};
  if (n > 0) (*env)->GetIntArrayRegion(env, loads, 0, n, load_buf);
  for (jsize i = 0; i < n; ++i) {
    lo_rank_t *item = &r->list[i];
    jstring jid = (jstring)(*env)->GetObjectArrayElement(env, ids, i);
    const char *cid = jid ? (*env)->GetStringUTFChars(env, jid, NULL) : NULL;
    if (cid) {
      size_t len = strlen(cid);
      if (len >= sizeof(item->id)) len = sizeof(item->id) - 1;
      memcpy(item->id, cid, len);
      (*env)->ReleaseStringUTFChars(env, jid, cid);
    }
    if (jid) (*env)->DeleteLocalRef(env, jid);
    if (addrs) {
      uint8_t raw[6];
      (*env)->GetByteArrayRegion(env, addrs, i * 6, 6, (jbyte *)raw);
      item->addr = addr_unpack(raw);
    }
    item->load = load_buf[i] > 0 ? (uint32_t)load_buf[i] : 0;
    item->median = -1;
    for (int j = 0; j < LO_RANK_TRIES; ++j) item->rtt[j] = -1;
  }
  return (jlong)(intptr_t)r;
}

JNIEXPORT void JNICALL LO_FN(rankFree)(JNIEnv *env, jobject self, jlong handle) {
  (void)env, (void)self;
  free((rank_handle_t *)(intptr_t)handle);
}

JNIEXPORT jbyteArray JNICALL LO_FN(rankRequest)(JNIEnv *env, jobject self, jlong handle, jint idx, jint which,
                                                jbyteArray rnd, jlong now_ms) {
  (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  uint8_t rb[12], out[20];
  if (!r || idx < 0 || (size_t)idx >= r->count || !fixed(env, rnd, rb, 12)) return NULL;
  size_t n = lo_rank_request(&r->list[idx], which, rb, now_ms, out);
  return n ? give(env, out, n) : NULL;
}

JNIEXPORT jboolean JNICALL LO_FN(rankAnswer)(JNIEnv *env, jobject self, jlong handle, jbyteArray data,
                                             jbyteArray from, jlong now_ms) {
  (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  uint8_t where[6];
  size_t len = 0;
  uint8_t *p = r ? take(env, data, &len) : NULL;
  bool ok = false;
  if (p && fixed(env, from, where, 6)) {
    lo_addr_t a = addr_unpack(where);
    ok = lo_rank_answer(r->list, r->count, p, len, &a, now_ms);
  }
  free(p);
  return ok;
}

JNIEXPORT jboolean JNICALL LO_FN(rankNumber)(JNIEnv *env, jobject self, jlong handle, jint idx, jint which,
                                             jlong now_ms) {
  (void)env, (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  if (!r || idx < 0 || (size_t)idx >= r->count) return JNI_FALSE;
  if (r->list[idx].sent[which] == 0) r->list[idx].sent[which] = now_ms;
  return lo_rank_number(&r->list[idx], which, now_ms);
}

JNIEXPORT void JNICALL LO_FN(rankMarkSent)(JNIEnv *env, jobject self, jlong handle, jint idx, jint which,
                                           jlong now_ms) {
  (void)env, (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  if (!r || idx < 0 || (size_t)idx >= r->count || which < 0 || which >= LO_RANK_TRIES) return;
  r->list[idx].sent[which] = now_ms;
  r->list[idx].rtt[which] = -1;
}

JNIEXPORT jboolean JNICALL LO_FN(rankOver)(JNIEnv *env, jobject self, jlong handle, jlong now_ms) {
  (void)env, (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  return r ? lo_rank_over(r->list, r->count, now_ms) : JNI_TRUE;
}

/* Sorts in place and returns medians aligned to the sorted order; ids are rewritten in outIds. */
JNIEXPORT jintArray JNICALL LO_FN(rankSort)(JNIEnv *env, jobject self, jlong handle, jobjectArray out_ids) {
  (void)self;
  rank_handle_t *r = (rank_handle_t *)(intptr_t)handle;
  if (!r) return NULL;
  lo_rank_sort(r->list, r->count);
  jintArray med = (*env)->NewIntArray(env, (jsize)r->count);
  if (!med) return NULL;
  jint buf[LO_RANK_MAX];
  for (size_t i = 0; i < r->count; ++i) {
    buf[i] = r->list[i].median;
    if (out_ids && (jsize)i < (*env)->GetArrayLength(env, out_ids)) {
      jstring jid = (*env)->NewStringUTF(env, r->list[i].id);
      if (jid) {
        (*env)->SetObjectArrayElement(env, out_ids, (jsize)i, jid);
        (*env)->DeleteLocalRef(env, jid);
      }
    }
  }
  if (r->count > 0) (*env)->SetIntArrayRegion(env, med, 0, (jsize)r->count, buf);
  return med;
}
