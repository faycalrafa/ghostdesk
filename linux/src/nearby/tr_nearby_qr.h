#pragma once

#include "tr_nearby_tls.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The codes that this device shows as a QR picture (contract R5 in icm/docs/reach.md): one for
 * each kind, held in memory only, good once. Safe from any thread. */

typedef struct tr_nearby tr_nearby_t;

typedef enum {
    TR_NEARBY_QR_FRIEND, /* k=f: become friends */
    TR_NEARBY_QR_DEVICE  /* k=d: join this account */
} tr_nearby_qr_kind_t;

#define TR_NEARBY_QR_KINDS 2
#define TR_NEARBY_QR_TOKEN_LEN 32
#define TR_NEARBY_QR_LIFE_MS (5 * 60 * 1000)
#define TR_NEARBY_QR_WRONG_MAX 5
#define TR_NEARBY_QR_WRONG_MS (10 * 60 * 1000)
#define TR_NEARBY_QR_TEXT_MAX 271 /* what shared/MiniQr can hold */

/* Zeroed: nothing is shown. */
typedef struct {
    char token[TR_NEARBY_QR_KINDS][TR_NEARBY_QR_TOKEN_LEN + 1];
    int64_t until_ms[TR_NEARBY_QR_KINDS];
    int64_t wrong_ms[TR_NEARBY_QR_WRONG_MAX]; /* a ring of the latest wrong tokens */
    size_t wrong;
} tr_nearby_qr_t;

/* A new token, which replaces the one of this kind. `now_ms`: a tr_nearby_now_ms() time. */
bool tr_nearby_qr_show(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind, int64_t now_ms,
                       char token[TR_NEARBY_QR_TOKEN_LEN + 1]);
void tr_nearby_qr_hide(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind);
/* True once for the shown token; it is wiped then. The fifth wrong one within 10 min ends all. */
bool tr_nearby_qr_take(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind, const char *token, int64_t now_ms);

/* Shows a new code of this device and writes its text. NULL, or why not as a sentence to show. */
const char *tr_nearby_qr_new(tr_nearby_t *n, tr_nearby_qr_kind_t kind, char text[TR_NEARBY_QR_TEXT_MAX + 1]);
void tr_nearby_qr_end(tr_nearby_t *n, tr_nearby_qr_kind_t kind);

/* The message `join`: the account for the right token, else a refusal. Closes `t`.
 * `refusal`: a reason that applies to any message. */
void tr_nearby_qr_join(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr, const char *json,
                       size_t len, const char *refusal);
