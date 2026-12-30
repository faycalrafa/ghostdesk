/* What the two JNI files of the network half share. */
#ifndef LO_JNI_NET_H
#define LO_JNI_NET_H

#include <jni.h>
#include <stdlib.h>
#include <string.h>

#include "lo_reach.h"

#define LO_FN(name) Java_com_ghostdesk_android_reach_ReachNative_##name
#define LO_MAX (1 << 20)
#define PACK_LEN 451 /* a record, as NetPeople.kt packs it (442 + w[1] + l[8]) */

typedef struct {
  lo_net_t *net;
  jmethodID send, time, outside, dht, met, data_ended, sign, check, relay, tunnel, want_way;
} handle_t;

/* lo_jni_net.c shared thread-local JNI call context */
extern _Thread_local JNIEnv *g_lo_env;
extern _Thread_local jobject g_lo_cb;
extern _Thread_local handle_t *g_lo_handle;
handle_t *lo_jni_enter(JNIEnv *env, jlong h, jobject cb);
void lo_jni_caught(void);

/* lo_jni_wire.c */
void lo_jni_unpack(const uint8_t *p, lo_record_t *r);
void lo_jni_pack(const lo_record_t *r, uint8_t *p);

/* A copy with a closing zero byte, or NULL. The caller frees it. */
static inline uint8_t *take(JNIEnv *env, jbyteArray a, size_t *len) {
  if (!a) return NULL;
  jsize n = (*env)->GetArrayLength(env, a);
  if (n < 0 || n > LO_MAX) return NULL;
  uint8_t *p = calloc(1, (size_t)n + 1);
  if (!p) return NULL;
  (*env)->GetByteArrayRegion(env, a, 0, n, (jbyte *)p);
  if (len) *len = (size_t)n;
  return p;
}

/* Exactly n bytes into out. */
static inline bool fixed(JNIEnv *env, jbyteArray a, void *out, size_t n) {
  if (!a || (size_t)(*env)->GetArrayLength(env, a) != n) return false;
  (*env)->GetByteArrayRegion(env, a, 0, (jsize)n, (jbyte *)out);
  return true;
}

static inline jbyteArray give(JNIEnv *env, const void *p, size_t len) {
  jbyteArray a = (*env)->NewByteArray(env, (jsize)len);
  if (a) (*env)->SetByteArrayRegion(env, a, 0, (jsize)len, (const jbyte *)p);
  return a;
}

static inline void addr_pack(const lo_addr_t *a, uint8_t out[6]) {
  memcpy(out, a->ip, 4);
  out[4] = (uint8_t)(a->port >> 8);
  out[5] = (uint8_t)a->port;
}

static inline lo_addr_t addr_unpack(const uint8_t in[6]) {
  lo_addr_t a = {.port = (uint16_t)(in[4] << 8 | in[5])};
  memcpy(a.ip, in, 4);
  return a;
}

#endif
