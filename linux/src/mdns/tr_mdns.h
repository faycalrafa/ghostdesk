#ifndef TR_MDNS_H
#define TR_MDNS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_MDNS_TXT_MAX 5

typedef struct {
    char display_name[128];
    char host_ip[64];
    uint16_t port;
    char scheme[16];
    char url[256];
    char service[64];  /* empty: "_ghostdesk._tcp.local" */
    char instance[64]; /* empty: display_name */
    char txt[TR_MDNS_TXT_MAX][96]; /* "key=value", used instead of the default entries */
    size_t txt_count;  /* 0: default entries */
} tr_mdns_config_t;

typedef struct tr_mdns tr_mdns_t;

tr_mdns_t *tr_mdns_start(const tr_mdns_config_t *cfg);
void tr_mdns_stop(tr_mdns_t *mdns);
bool tr_mdns_matches(const tr_mdns_t *mdns, const tr_mdns_config_t *cfg);

size_t tr_mdns_build_announce(const tr_mdns_config_t *cfg, uint32_t ttl,
                              uint8_t *out, size_t out_cap);

size_t tr_mdns_handle_query(const tr_mdns_config_t *cfg,
                            const uint8_t *query, size_t query_len,
                            uint16_t src_port,
                            uint8_t *resp, size_t resp_cap,
                            bool *out_unicast);

/* UDP socket on the shared mDNS port, joined to the group. `if_ip`, when given,
 * is the IPv4 address of the interface to send through. -1 on failure. */
int tr_mdns_open_socket(const char *if_ip);

/* Reads the name at *offset as lowercase dotted text, following compression
 * pointers, and moves *offset past it. False on a malformed or too long name. */
bool tr_mdns_read_name(const uint8_t *pkt, size_t pkt_len, size_t *offset,
                       char *out, size_t out_cap);

#endif
