#pragma once

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Resolve the viewer link from a parsed /api/status JSON object.
 * When preferred_ip is NULL, picks a VPN-first local IPv4 via
 * tr_tailscale_local_ipv4s() and falls back to status_root.lan[0].ip.
 * When preferred_ip is non-NULL and empty, skips interface probing and only
 * uses status_root.lan[0].ip (useful for deterministic unit tests).
 *
 * In direct mode a compact uppercase code gives "http://<ip>:<port>/T/<code>",
 * any other token "http://<ip>:<port>/?token=<token>".
 */
bool gd_cli_resolve_link(const tr_jv_t *status_root,
                         const char *preferred_ip,
                         char *out,
                         size_t cap);

/*
 * Print the link and, in direct mode, the session code from /api/status JSON.
 * Returns false if no viewer URL is available.
 */
bool gd_cli_print_link(const tr_jv_t *status_root);

#ifdef __cplusplus
}
#endif
