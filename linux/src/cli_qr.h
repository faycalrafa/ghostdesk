#pragma once

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Resolve the best scannable viewer URL from a parsed /api/status JSON object.
 * When preferred_ip is NULL, picks a VPN-first local IPv4 via
 * tr_tailscale_local_ipv4s() and falls back to status_root.lan[0].ip.
 * When preferred_ip is non-NULL and empty, skips interface probing and only
 * uses status_root.lan[0].ip (useful for deterministic unit tests).
 *
 * For direct mode with a compact uppercase alphanumeric token, qr_out uses
 * "HTTP://<ip>:<port>/T/<token>" (QR Alphanumeric mode) while display_out
 * keeps lowercase "http://<ip>:<port>/T/<token>".
 */
bool gd_cli_resolve_qr_url(const tr_jv_t *status_root,
                           const char *preferred_ip,
                           char *qr_out,
                           size_t qr_cap,
                           char *display_out,
                           size_t disp_cap);

/*
 * Print a scannable Unicode half-block QR code to stdout. Uses crisp
 * black-on-white ANSI colors when stdout is a TTY; emits plain UTF-8 when
 * piped or redirected.
 */
void gd_cli_print_terminal_qr(const char *qr_payload,
                              const char *display_url,
                              const char *code);

/*
 * Convenience wrapper: resolve URL & session code from /api/status JSON and
 * print the terminal QR code. Returns false if no viewer URL is available.
 */
bool gd_cli_print_qr_from_status(const tr_jv_t *status_root);

#ifdef __cplusplus
}
#endif
