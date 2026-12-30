/* JNI for TURN relays, tunnels, and multi-way stream switching (R24, R25). */
#include "lo_jni_net.h"

JNIEXPORT jboolean JNICALL LO_FN(relaySet)(JNIEnv *env, jobject self, jlong handle, jobject cb, jint slot,
                                           jbyteArray server, jboolean tunnel, jbyteArray user, jbyteArray pass) {
  (void)self;
  handle_t *h = lo_jni_enter(env, handle, cb);
  uint8_t where[6];
  size_t ulen = 0, plen = 0;
  if (!h || !fixed(env, server, where, 6)) return JNI_FALSE;
  uint8_t *u = take(env, user, &ulen);
  uint8_t *p = take(env, pass, &plen);
  lo_relay_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.server = addr_unpack(where);
  cfg.tunnel = tunnel == JNI_TRUE;
  if (u && ulen < sizeof(cfg.user)) memcpy(cfg.user, u, ulen);
  if (p && plen < sizeof(cfg.pass)) memcpy(cfg.pass, p, plen);
  bool ok = u && p && ulen > 0 && ulen < sizeof(cfg.user) && plen > 0 && plen < sizeof(cfg.pass) &&
            lo_net_relay_set(h->net, (int)slot, &cfg);
  lo_wipe(&cfg, sizeof(cfg));
  if (u) {
    lo_wipe(u, ulen);
    free(u);
  }
  if (p) {
    lo_wipe(p, plen);
    free(p);
  }
  return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL LO_FN(relayDrop)(JNIEnv *env, jobject self, jlong handle, jobject cb, jint slot) {
  (void)self;
  handle_t *h = lo_jni_enter(env, handle, cb);
  if (h) lo_net_relay_drop(h->net, (int)slot);
}

JNIEXPORT jbyteArray JNICALL LO_FN(relayAt)(JNIEnv *env, jobject self, jlong handle, jint slot) {
  (void)self;
  handle_t *h = (handle_t *)(intptr_t)handle;
  lo_addr_t at;
  uint8_t where[6];
  if (!h || !lo_net_relay_at(h->net, (int)slot, &at)) return NULL;
  addr_pack(&at, where);
  return give(env, where, 6);
}

JNIEXPORT void JNICALL LO_FN(relayAllow)(JNIEnv *env, jobject self, jlong handle, jbyteArray peer) {
  (void)self;
  handle_t *h = (handle_t *)(intptr_t)handle;
  uint8_t where[6];
  if (!h || !fixed(env, peer, where, 6)) return;
  lo_addr_t a = addr_unpack(where);
  lo_net_relay_allow(h->net, &a);
}

JNIEXPORT void JNICALL LO_FN(tunnelInput)(JNIEnv *env, jobject self, jlong handle, jobject cb, jint slot,
                                          jbyteArray data, jlong now_ms) {
  (void)self;
  handle_t *h = lo_jni_enter(env, handle, cb);
  size_t len = 0;
  uint8_t *p = h ? take(env, data, &len) : NULL;
  if (p && len > 0) lo_net_tunnel_input(h->net, (int)slot, p, len, now_ms);
  free(p);
}

JNIEXPORT void JNICALL LO_FN(streamWays)(JNIEnv *env, jobject self, jlong handle, jobject cb, jlong stream,
                                         jbyteArray peers, jbyteArray slots) {
  (void)self;
  lo_jni_enter(env, handle, cb);
  lo_stream_t *s = (lo_stream_t *)(intptr_t)stream;
  if (!s) return;
  if (!peers) {
    lo_stream_ways(s, NULL, 0);
    return;
  }
  size_t len = 0, slen = 0;
  uint8_t *p = take(env, peers, &len);
  uint8_t *sb = slots ? take(env, slots, &slen) : NULL;
  lo_addr_t list[LO_MEET_PEERS];
  size_t count = 0;
  for (; p && count < LO_MEET_PEERS && 6 * count + 6 <= len; ++count) {
    list[count] = addr_unpack(p + 6 * count);
    if (sb && count < slen && (sb[count] == 1 || sb[count] == 2)) list[count].via = sb[count];
  }
  free(p);
  free(sb);
  lo_stream_ways(s, count ? list : NULL, count);
}

JNIEXPORT jbyteArray JNICALL LO_FN(streamWay)(JNIEnv *env, jobject self, jlong handle, jlong stream) {
  (void)self, (void)handle;
  lo_stream_t *s = (lo_stream_t *)(intptr_t)stream;
  lo_addr_t at;
  uint8_t where[6];
  if (!s || !lo_stream_way(s, &at)) return NULL;
  addr_pack(&at, where);
  return give(env, where, 6);
}

JNIEXPORT jint JNICALL LO_FN(streamWaySlot)(JNIEnv *env, jobject self, jlong handle, jlong stream) {
  (void)env, (void)self, (void)handle;
  lo_stream_t *s = (lo_stream_t *)(intptr_t)stream;
  lo_addr_t at;
  if (!s || !lo_stream_way(s, &at)) return -1;
  return (jint)at.via;
}
