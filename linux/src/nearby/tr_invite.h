#pragma once

/* The code that finds a person (contract R13 in icm/docs/reach.md): "lightsout://me/…". It holds no
 * secret and gives nothing; it leads to an ordinary friend request. Bytes only, no engine. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_INVITE_TEXT_MAX 271
#define TR_INVITE_PREFIX "lightsout://me/"
#define TR_INVITE_EP_MAX 6
#define TR_INVITE_NODE_MAX 2

typedef struct {
    uint8_t ip[4];
    uint16_t port; /* host order; 0.0.0.0:0: not known */
} tr_invite_ep_t;

typedef struct {
    char id[33];
    int64_t at; /* Unix seconds */
    char user[65], name[64];
    tr_invite_ep_t ep[TR_INVITE_EP_MAX];
    size_t ep_count;
    struct {
        char id[33];
        tr_invite_ep_t ep;
    } node[TR_INVITE_NODE_MAX];
    size_t node_count;
} tr_invite_t;

/* The text without white space, which chats put into long lines. False when it does not fit. */
bool tr_invite_compact(const char *text, char *out, size_t cap);
/* Writes the code, shortening `v` as R13 says until it fits. */
bool tr_invite_text(tr_invite_t *v, char out[TR_INVITE_TEXT_MAX + 1]);
/* False for anything but a whole, right code. */
bool tr_invite_parse(const char *text, tr_invite_t *out);
