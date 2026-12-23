#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Print terminal Unicode QR code for the active viewer URL (great over SSH). */
int gd_cmd_qr(int argc, char **argv);

/* Print the current session code (direct auth token) and URLs (great over SSH). */
int gd_cmd_code(int argc, char **argv);

/* Stop running GhostDesk host / systemd user service. */
int gd_cmd_stop(int argc, char **argv);

/* Control physical monitor DPMS power: on | off | status. */
int gd_cmd_screen(int argc, char **argv);

/* Control session mode: open | virtual | new | stop-isolated | status. */
int gd_cmd_session(int argc, char **argv);

#ifdef __cplusplus
}
#endif
