#pragma once

#include "tr_nearby_identity.h"
#include "tr_nearby_route.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <openssl/ssl.h>

/* Encrypted connection between two devices, with time limits. Sockets never
 * block: each wait also watches two stop descriptors, so cancelling a transfer
 * and shutting down take effect at once. Deadlines are tr_nearby_now_ms() times. */

typedef enum {
    TR_NEARBY_IO_OK,
    TR_NEARBY_IO_CLOSED,  /* the peer said goodbye properly */
    TR_NEARBY_IO_CUT,     /* the peer closed without a goodbye */
    TR_NEARBY_IO_LOST,    /* the connection broke */
    TR_NEARBY_IO_TIMEOUT,
    TR_NEARBY_IO_STOPPED, /* a stop descriptor became readable */
    TR_NEARBY_IO_WOKEN,   /* the extra descriptor of tr_nearby_tls_wait did */
    TR_NEARBY_IO_BAD,     /* the peer sent a frame of a forbidden length */
} tr_nearby_io_t;

typedef struct {
    int fd;
    int stop_fd[2]; /* -1 when unused; never read here */
    SSL *ssl;
    bool broken;    /* a fatal error: only closing is allowed */
    int barren;     /* records and pieces of records in a row that held no data */
} tr_nearby_tls_t;

int64_t tr_nearby_now_ms(void);

/* One context serves both directions. It demands a certificate from the peer
 * and accepts any: callers compare tr_nearby_tls_peer_id(). */
SSL_CTX *tr_nearby_tls_context(const tr_nearby_identity_t *identity);

/* Connects over TCP. On success `out->fd` is open; `out->stop_fd` must be set before. */
tr_nearby_io_t tr_nearby_tcp_connect(tr_nearby_tls_t *out, const char *ip, uint16_t port,
                                     int64_t deadline);

/* Weak hook implemented by Bluetooth transport (Slice N3). */
tr_nearby_io_t tr_ble_connect(tr_nearby_tls_t *out, const tr_nearby_bt_addr_t *bt,
                              int64_t deadline);

/* Connects over any route kind. Bluetooth routes dispatch to tr_ble_connect(). */
tr_nearby_io_t tr_nearby_dial(tr_nearby_tls_t *out, int kind, const tr_nearby_route_t *route,
                              int64_t deadline);

/* `t->fd` must be a connected non-blocking socket. */
tr_nearby_io_t tr_nearby_tls_handshake(tr_nearby_tls_t *t, SSL_CTX *ctx, bool server,
                                       int64_t deadline);
/* False when the peer has a key that no device of ours would have. */
bool tr_nearby_tls_peer_id(const tr_nearby_tls_t *t, char out[TR_NEARBY_ID_LEN + 1]);

/* Waits for socket events, a stop, or `extra_fd` (-1: none) to be readable. */
tr_nearby_io_t tr_nearby_tls_wait(tr_nearby_tls_t *t, short events, int extra_fd,
                                  int64_t deadline);

/* Reads 1 to `cap` bytes. */
tr_nearby_io_t tr_nearby_tls_read(tr_nearby_tls_t *t, void *buf, size_t cap, size_t *got,
                                  int64_t deadline);
/* Writes everything; fails after `idle_ms` without progress. */
tr_nearby_io_t tr_nearby_tls_write(tr_nearby_tls_t *t, const void *buf, size_t len, int idle_ms);
/* OK when a byte is ready to read, TIMEOUT when none is. Never waits. */
tr_nearby_io_t tr_nearby_tls_peek(tr_nearby_tls_t *t);

/* Caller frees *out, which ends with an extra NUL. */
tr_nearby_io_t tr_nearby_frame_read(tr_nearby_tls_t *t, char **out, size_t *len,
                                    int64_t deadline);
/* Sends and frees `json`; NULL counts as a failure. */
tr_nearby_io_t tr_nearby_frame_write(tr_nearby_tls_t *t, char *json, int idle_ms);

/* `linger`: first lets the peer read our last message, for 2 s at most. Closing
 * with unread incoming data would otherwise discard it on the peer's side. */
void tr_nearby_tls_close(tr_nearby_tls_t *t, bool linger);
