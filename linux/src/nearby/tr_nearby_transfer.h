#ifndef TR_NEARBY_TRANSFER_H
#define TR_NEARBY_TRANSFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One transfer as tr_nearby.h reports it; included from there. */

typedef enum {
    TR_NEARBY_WAITING, /* for an answer */
    TR_NEARBY_ACTIVE,
    TR_NEARBY_DONE,
    TR_NEARBY_REFUSED,
    TR_NEARBY_FAILED,
    TR_NEARBY_CANCELLED,
    TR_NEARBY_PAUSED, /* it goes on later: by itself, or when `by` says so (R27) */
} tr_nearby_state_t;

typedef struct {
    char id[17];
    bool incoming;
    char peer_name[64]; /* chosen by the peer: proves nothing, show as plain text */
    char peer_id[33];   /* from its key, or the announced one when sending */
    char peer_type[8];  /* "desktop" or "phone" */
    char user[64];      /* its username, or empty; stored when paired, else claimed */
    bool via_direct, via_tailnet, via_bluetooth; /* when sending, known once connected */
    char file[256];     /* first file */
    size_t count;
    uint64_t total;
    uint64_t done;
    tr_nearby_state_t state;
    /* A contract reason, or "unreachable", "identity" (the device is not the
     * announced one), "connection" (lost); empty when there is none. */
    char reason[16];
    char tid[17];       /* when it can go on after a cut, else empty */
    char by[8];         /* who paused it: "me", "them" or nobody */
    double speed;       /* bytes a second while active */
    char where[1024];   /* incoming: the first file that was saved */
} tr_nearby_transfer_t;

#endif
