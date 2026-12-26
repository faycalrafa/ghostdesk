#pragma once

#include <stdatomic.h>
#include <stdbool.h>

/* The temporary direct Wi-Fi network (icm/docs/nearby-services.md, B4), made with nmcli, or with
 * the program named by GHOSTDESK_NMCLI. The password goes in by a 0600 file, never as an argument
 * and never into a log. What must be undone is written to link-restore.json first. */

#define GD_HOTSPOT_HOST "GhostDesk-Direct"
#define GD_HOTSPOT_JOIN "GhostDesk-Join"
#define GD_HOTSPOT_SSID_CAP 33
#define GD_HOTSPOT_PASS_CAP 64

typedef struct {
    char device[32]; /* of the Wi-Fi card; empty: there is none */
    char prior[64];  /* the connection it runs now, or empty */
    bool can_host;   /* the card can open a network */
    bool wired;      /* a cable connection runs too */
} gd_wifi_t;

/* False without a Wi-Fi card, or without NetworkManager. */
bool gd_hotspot_probe(gd_wifi_t *out);
/* Printable ASCII of a usable length. */
bool gd_hotspot_valid(const char *ssid, const char *pass);

/* Open a network (5 GHz, else 2.4 GHz), or join one (two tries). `ip` receives our address, or the
 * other side's one. `cancel` ends a running nmcli. On false, call gd_hotspot_close(). */
bool gd_hotspot_open(const char *ssid, const char *pass, const atomic_bool *cancel, char ip[46]);
bool gd_hotspot_join(const char *ssid, const char *pass, const atomic_bool *cancel, char ip[46]);

/* Removes our profile and brings back the connection that ran before. Does nothing when there is
 * nothing to undo, so the next start calls it too. */
void gd_hotspot_close(void);
