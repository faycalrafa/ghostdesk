#ifndef TR_MDNS_BROWSE_H
#define TR_MDNS_BROWSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One announced device. Everything here was sent by a stranger and proves
 * nothing: the key seen on connecting does. */
typedef struct {
    char id[33];   /* 32 hex digits, lowercase */
    char name[64]; /* UTF-8 without control characters; the id when unusable */
    char type[8];  /* "desktop" or "phone" */
    char user[64]; /* as `name`, but empty when absent or unusable */
    char form[3];  /* "tv" or empty */
    char ip[46];   /* where the packet came from */
    uint16_t port;
    bool gone;     /* the device said goodbye; only `id` is sure to be meaningful */
} tr_mdns_found_t;

typedef struct tr_mdns_browse tr_mdns_browse_t;

/* Fills `out` with the instances of `service` (such as "_x._tcp.local") described
 * by one packet, all at `src_ip`: an announced address could be somebody else's.
 * Returns how many; 0 for a malformed packet, or without `src_ip`. */
size_t tr_mdns_parse_response(const uint8_t *pkt, size_t len, const char *service,
                              const char *src_ip, tr_mdns_found_t *out, size_t cap);

/* Calls `on_found` from the browsing thread for every answer heard, so the same
 * device is reported repeatedly, and this computer's own announcement too.
 * `if_ip` is the IPv4 address of the interface to use; NULL or empty lets the
 * system choose. `on_found` must not call tr_mdns_browse_stop(). */
tr_mdns_browse_t *tr_mdns_browse_start(const char *service, const char *if_ip,
                                       void (*on_found)(void *, const tr_mdns_found_t *),
                                       void *user);

/* Returns once no further call to `on_found` can happen. */
void tr_mdns_browse_stop(tr_mdns_browse_t *browse);

#endif
