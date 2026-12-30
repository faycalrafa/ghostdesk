/* The parts of the network JNI that need no handle: the layout of a record, and the Nostr events. */
#include "lo_jni_net.h"

#define ID_PACK (LO_ID_LEN + 1)

void lo_jni_unpack(const uint8_t *p, lo_record_t *r) {
  memset(r, 0, sizeof(*r));
  memcpy(r->t, p, 5), p += 6;
  memcpy(r->n, p, 8), p += 8;
  memcpy(r->id, p, LO_ID_LEN), p += ID_PACK;
  memcpy(r->key, p, 65), p += 65;
  for (int i = 0; i < 8; ++i) r->at = r->at << 8 | *p++;
  r->ep_count = *p++ % (LO_EP_MAX + 1);
  for (int i = 0; i < LO_EP_MAX; ++i, p += 6) r->ep[i] = addr_unpack(p);
  r->node_count = *p++ % 3;
  for (int i = 0; i < 2; ++i) {
    memcpy(r->node[i].id, p, LO_ID_LEN), p += ID_PACK;
    r->node[i].ep_count = *p++ % 3;
    for (int k = 0; k < 2; ++k, p += 6) r->node[i].ep[k] = addr_unpack(p);
  }
  memcpy(r->name, p, sizeof(r->name) - 1), p += sizeof(r->name);
  memcpy(r->user, p, sizeof(r->user) - 1), p += sizeof(r->user);
  r->w = *p++ ? 1 : 0;
  memcpy(r->l, p, 8);
}

void lo_jni_pack(const lo_record_t *r, uint8_t *p) {
  memset(p, 0, PACK_LEN);
  memcpy(p, r->t, 5), p += 6;
  memcpy(p, r->n, 8), p += 8;
  memcpy(p, r->id, LO_ID_LEN), p += ID_PACK;
  memcpy(p, r->key, 65), p += 65;
  for (int i = 7; i >= 0; --i) *p++ = (uint8_t)((uint64_t)r->at >> (8 * i));
  *p++ = (uint8_t)r->ep_count;
  for (int i = 0; i < LO_EP_MAX; ++i, p += 6) addr_pack(&r->ep[i], p);
  *p++ = (uint8_t)r->node_count;
  for (int i = 0; i < 2; ++i) {
    memcpy(p, r->node[i].id, LO_ID_LEN), p += ID_PACK;
    *p++ = (uint8_t)r->node[i].ep_count;
    for (int k = 0; k < 2; ++k, p += 6) addr_pack(&r->node[i].ep[k], p);
  }
  memcpy(p, r->name, strnlen(r->name, sizeof(r->name) - 1)), p += sizeof(r->name);
  memcpy(p, r->user, strnlen(r->user, sizeof(r->user) - 1)), p += sizeof(r->user);
  *p++ = r->w ? 1 : 0;
  memcpy(p, r->l, 8);
}

/* ---- Nostr events ---- */

/* The ["EVENT",{...}] text, or null. random: 64 bytes. */
JNIEXPORT jbyteArray JNICALL LO_FN(nostrEvent)(JNIEnv *env, jobject self, jbyteArray random, jint kind, jlong created,
                                               jbyteArray to, jlong expiration, jbyteArray content) {
  (void)self;
  uint8_t rnd[64], key[32];
  size_t len = 0;
  uint8_t *p = take(env, content, &len);
  size_t cap = len * 2 + 1024;
  char *out = p ? malloc(cap) : NULL;
  size_t made = out && fixed(env, random, rnd, 64) && fixed(env, to, key, 32)
                    ? lo_nostr_event(rnd, kind, created, key, expiration, p, len, out, cap)
                    : 0;
  jbyteArray result = made ? give(env, out, made) : NULL;
  lo_wipe(rnd, sizeof(rnd));
  free(out);
  free(p);
  return result;
}

JNIEXPORT jbyteArray JNICALL LO_FN(nostrReq)(JNIEnv *env, jobject self, jbyteArray own, jlong now, jlong since) {
  (void)self;
  uint8_t key[32];
  char out[400];
  size_t made = fixed(env, own, key, 32) ? lo_nostr_req("lo", key, now, since, out, sizeof(out)) : 0;
  return made ? give(env, out, made) : NULL;
}

/* A good EVENT as [kind 4][created 8][to 32][id 64][content], else null. */
JNIEXPORT jbyteArray JNICALL LO_FN(nostrRead)(JNIEnv *env, jobject self, jbyteArray message) {
  (void)self;
  size_t len = 0;
  uint8_t *p = take(env, message, &len);
  uint8_t *out = p ? malloc(108 + LO_NOSTR_MAIL_MAX) : NULL;
  lo_nostr_msg_t m;
  jbyteArray result = NULL;
  if (out && lo_nostr_read((char *)p, len, &m, out + 108, LO_NOSTR_MAIL_MAX) == LO_NOSTR_EVENT) {
    for (int i = 0; i < 4; ++i) out[i] = (uint8_t)((uint32_t)m.kind >> (24 - 8 * i));
    for (int i = 0; i < 8; ++i) out[4 + i] = (uint8_t)((uint64_t)m.created >> (56 - 8 * i));
    memcpy(out + 12, m.to, 32);
    memcpy(out + 44, m.id, 64);
    result = give(env, out, 108 + m.content_len);
  }
  free(out);
  free(p);
  return result;
}
