/* JNI of com.ghostdesk.android.reach.ReachNative: lo_reach.h with byte arrays. Failures return null. */
#include <jni.h>
#include <stdlib.h>
#include <string.h>

#include "lo_reach.h"

#define LO_FN(name) Java_com_ghostdesk_android_reach_ReachNative_##name
#define LO_MAX (1 << 20)

/* A copy of the array with a closing zero byte, or NULL. The caller wipes and frees it. */
static uint8_t *take(JNIEnv *env, jbyteArray a, size_t *len) {
  if (!a) return NULL;
  jsize n = (*env)->GetArrayLength(env, a);
  if (n < 0 || n > LO_MAX) return NULL;
  uint8_t *p = calloc(1, (size_t)n + 1);
  if (!p) return NULL;
  (*env)->GetByteArrayRegion(env, a, 0, n, (jbyte *)p);
  *len = (size_t)n;
  return p;
}

static void drop(uint8_t *p, size_t len) {
  if (p) lo_wipe(p, len);
  free(p);
}

static jbyteArray give(JNIEnv *env, const void *p, size_t len) {
  jbyteArray a = (*env)->NewByteArray(env, (jsize)len);
  if (a) (*env)->SetByteArrayRegion(env, a, 0, (jsize)len, (const jbyte *)p);
  return a;
}

/* The six fields of lo_find_t, 32 bytes each, in the order of the struct. */
JNIEXPORT jbyteArray JNICALL LO_FN(nativeFindKeys)(JNIEnv *env, jobject self, jbyteArray user, jbyteArray code) {
  (void)self;
  size_t user_len = 0, code_len = 0;
  uint8_t *u = take(env, user, &user_len), *c = take(env, code, &code_len);
  jbyteArray result = NULL;
  lo_find_t keys;
  if (u && c && strlen((char *)u) == user_len && strlen((char *)c) == code_len &&
      lo_find_keys((char *)u, (char *)c, &keys)) {
    result = give(env, &keys, sizeof(keys));
    lo_wipe(&keys, sizeof(keys));
  }
  drop(u, user_len);
  drop(c, code_len);
  return result;
}

JNIEXPORT jbyteArray JNICALL LO_FN(nativeSeal)(JNIEnv *env, jobject self, jbyteArray key, jbyteArray nonce,
                                               jbyteArray data) {
  (void)self;
  size_t key_len = 0, nonce_len = 0, len = 0;
  uint8_t *k = take(env, key, &key_len), *n = take(env, nonce, &nonce_len), *in = take(env, data, &len);
  jbyteArray result = NULL;
  if (k && n && in && key_len == LO_KEY_LEN && nonce_len == LO_NONCE_LEN) {
    uint8_t *out = malloc(len + LO_SEAL_EXTRA);
    if (out) {
      size_t made = lo_seal(k, n, in, len, out, len + LO_SEAL_EXTRA);
      if (made) result = give(env, out, made);
      free(out);
    }
  }
  drop(k, key_len);
  drop(n, nonce_len);
  drop(in, len);
  return result;
}

JNIEXPORT jbyteArray JNICALL LO_FN(nativeOpen)(JNIEnv *env, jobject self, jbyteArray key, jbyteArray sealed) {
  (void)self;
  size_t key_len = 0, len = 0;
  uint8_t *k = take(env, key, &key_len), *in = take(env, sealed, &len);
  jbyteArray result = NULL;
  if (k && in && key_len == LO_KEY_LEN && len > LO_SEAL_EXTRA) {
    uint8_t *out = malloc(len);
    if (out) {
      size_t made = lo_open(k, in, len, out, len);
      if (made) result = give(env, out, made);
      drop(out, len);
    }
  }
  drop(k, key_len);
  drop(in, len);
  return result;
}

/* Four bytes for each router, or null when the sockets are refused. */
JNIEXPORT jbyteArray JNICALL LO_FN(nativeTraceOuter)(JNIEnv *env, jobject self, jint timeout_ms) {
  (void)self;
  uint32_t out[2];
  int n = lo_trace_outer(out, timeout_ms);
  return n < 0 ? NULL : give(env, out, (size_t)n * sizeof(out[0]));
}
