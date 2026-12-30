#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Print the link and session code of the active viewer (great over SSH). */
int gd_cmd_link(int argc, char **argv);

/* Print the current session code (direct auth token) and URLs (great over SSH). */
int gd_cmd_code(int argc, char **argv);

/* Stop running GhostDesk host / systemd user service. */
int gd_cmd_stop(int argc, char **argv);

/* Trigger one-time Wayland RemoteDesktop/ScreenCast portal consent bound to ghostdesk. */
int gd_cmd_authorize(int argc, char **argv);

/* Check and install GitHub Releases OTA updates from the CLI. */
int gd_cmd_update(int argc, char **argv);

/* Control physical monitor DPMS power: on | off | status. */
int gd_cmd_screen(int argc, char **argv);

/* Control session mode: open | virtual | new | stop-isolated | status. */
int gd_cmd_session(int argc, char **argv);

/* Devices on this network and waiting requests: list | accept | refuse | on | off. */
int gd_cmd_nearby(int argc, char **argv);

/* This computer as a node: on | off | status | log. */
int gd_cmd_node(int argc, char **argv);
int gd_cmd_internet(int argc, char **argv);
int gd_cmd_server(int argc, char **argv);
/* `ghostdesk nearby find <username> <code>` */
int gd_cmd_find(uint16_t port, const char *user, const char *code);
/* The code that finds this person (R13): printed, or opened. */
int gd_cmd_person_code(uint16_t port);
int gd_cmd_add(uint16_t port, const char *code);

/* Username and passkey of the owner's devices: show | set | remove. */
int gd_cmd_account(int argc, char **argv);

/* Ask to control a nearby computer and open it. */
int gd_cmd_connect(int argc, char **argv);

/* Send files to a nearby device and wait for the result. */
int gd_cmd_send(int argc, char **argv);

/* Cast a file or an address to a nearby device: <device> <what> | stop. */
int gd_cmd_cast(int argc, char **argv);

/* Shared helper to send a local authenticated HTTP request to GhostDesk. */
char *gd_local_http_req(uint16_t port, const char *method, const char *path, const char *json_body);

/* The same, waiting `seconds` for the answer. */
char *gd_local_http_req_wait(uint16_t port, const char *method, const char *path,
                             const char *json_body, int seconds);

/* Return ~/.config/ghostdesk/host.pid path. */
bool gd_pid_file_path(char *out, size_t cap);

/* Return ~/.config/ghostdesk/host.log path. */
bool gd_log_file_path(char *out, size_t cap);

#ifdef __cplusplus
}
#endif
