#pragma once

#include "MiniQr.h"
#include "tr_panel.h"
#include "tr_settings.h"
#include "tr_tailscale.h"
#include "wol/tr_wol.h"

#ifndef GHOSTDESK_VERSION
#define GHOSTDESK_VERSION "2.0.0"
#endif

typedef enum {
    TR_TAB_TAILSCALE = 0,
    TR_TAB_DIRECT = 1,
} tr_share_tab_t;

typedef struct {
    char id[128];
    char hostname[128];
    char dns[256];
    char ipv4[64];
    char ipv6[64];
    char url[300];
    char relay[64];
    tr_lan_iface_t wol_lans[TR_WOL_MAX_PEER_LANS];
    size_t wol_lan_count;
    bool online;
    bool viewing;
    bool incoming;
    bool is_relayed;
    bool can_wake;
    bool is_desktop;
    int latency_ms; /* < 0 if unknown */
    int probe_misses;
    int64_t last_seen_epoch;

    /* Transient UI states matching macOS / Windows Hub */
    int64_t connecting_until_ms;
    int64_t waking_until_ms;
    int64_t copied_until_ms;
    char pending_wake_feedback[96];
    bool pending_wake_is_err;
    char wake_feedback[96];
    bool wake_feedback_is_err;
    int64_t wake_feedback_until_ms;
} tr_panel_peer_t;

typedef struct {
    char id[40];
    char client_ip[64];
    char connection_state[24];
    char encoder[48];
    char capture[16];
    uint32_t width;
    uint32_t height;
    int fps;
    bool direct;
    char device_id[33]; /* the nearby device, when the host knows it */
} tr_panel_session_t;

typedef enum {
    TR_PANEL_NEARBY_CONTROL, /* a request to control this computer */
    TR_PANEL_NEARBY_REQUEST, /* a request to send files */
    TR_PANEL_NEARBY_TRANSFER,
    TR_PANEL_NEARBY_DEVICE,
    TR_PANEL_NEARBY_NONE, /* says that no device was found */
} tr_panel_nearby_kind_t;

/* Names from other devices are cleaned for display; they prove nothing. */
typedef struct {
    tr_panel_nearby_kind_t kind;
    bool is_phone;
    char id[33];       /* of the device */
    char transfer[17]; /* or, for a request to control, its id */
    char name[64];
    char user[64];
    char file[256]; /* first file */
    char more[32];  /* " and 3 more", or empty */
    char detail[96];
    char code[20];  /* of a device */
    bool tailscale; /* a device reached over Tailscale only */
    bool paired;    /* of a device */
    bool mismatch;  /* of a device: our username, another passkey */
    bool removed;   /* of a device */
    char tailnet_address[46];
    char heading[64]; /* of a request: what is asked, without any name */
    char size[24];    /* of a request */
    int percent; /* of a transfer that is moving, otherwise -1 */
} tr_panel_nearby_row_t;

/* One line of the device list. tr_panel_rows.c alone decides what is one device. */
typedef enum {
    TR_PANEL_ROW_HEADING,
    TR_PANEL_ROW_REQUEST, /* for control or for files: `nearby` */
    TR_PANEL_ROW_DEVICE,  /* `nearby`, with whatever else belongs to it */
    TR_PANEL_ROW_SESSION, /* `session` alone */
    TR_PANEL_ROW_TRANSFER,
    TR_PANEL_ROW_PEER, /* a Tailscale computer that is not listed nearby */
    TR_PANEL_ROW_NONE,
} tr_panel_row_kind_t;

/* Indexes are -1 where there is none. */
typedef struct {
    tr_panel_row_kind_t kind;
    char label[80]; /* of a heading, or of a session's row */
    int nearby;     /* a device or a request */
    int transfer;   /* into `nearby` */
    int session;
    int peer;
    double y; /* from the top of the list */
    double h;
} tr_panel_row_t;

#define TR_PANEL_ROWS_MAX 128
#define TR_PANEL_HEADING_H 26

/* A request to control, in either direction */
#define TR_PANEL_ACCESS_MAX 8
typedef struct {
    char id[17];
    char peer_id[33];
    char state[12]; /* "waiting", "granted", "refused" or "failed" */
    char reason[16];
    char url[300];
    bool incoming;
} tr_panel_access_t;

#define TR_PANEL_NEARBY_ENDED_MAX 16
typedef struct {
    char transfer[17];
    bool ok;
    char text[192]; /* "Pixel 5: The other device refused." */
} tr_panel_nearby_ended_t;

typedef enum {
    TR_PANEL_WHO_EVERYONE,
    TR_PANEL_WHO_PAIRED,
    TR_PANEL_WHO_NOBODY,
} tr_panel_who_t;

#define TR_PANEL_PAIRED_MAX 64
typedef struct {
    char id[33];
    char code[20];
    char name[64];
    char user[64];
    bool is_phone;
} tr_panel_paired_t;

/* The host's latest pairing */
typedef struct {
    char id[17];
    char state[12]; /* a tr_nearby_pair_state_name() */
    char reason[16];
} tr_panel_pairing_t;

typedef enum {
    TR_PANEL_SHEET_NONE,
    TR_PANEL_SHEET_SETUP, /* username and passkey */
    TR_PANEL_SHEET_SETTINGS,
} tr_panel_sheet_t;

typedef struct {
    char hostname[128];
    char url[300];
    char version[64];
    char network_error[192];
    bool host_running;
    uint16_t host_port;
    int active_sessions;
    int display_count;
    bool launch_at_login;
    bool server_decorations;
    int shadow_pad;

    /* Share tab & Direct Network (LAN / VPN) */
    tr_share_tab_t share_tab;
    bool direct_enabled;
    uint16_t direct_port;
    char direct_token[64];
    char direct_addrs[8][64];
    size_t direct_addr_count;
    size_t direct_addr_index;
    char direct_url[300];
    uint8_t direct_qr_buf[MINIQR_BUF_LEN];
    bool direct_qr_valid;
    char direct_qr_url[300];
    int64_t direct_copied_until_ms;
    char direct_error[128];
    bool port_editing;
    char port_buf[8];
    bool port_err;
    bool token_revealed;
    bool addr_dropdown_open;
    bool issue_sheet_open;
    char issue_text[768];

    tr_panel_session_t connected_sessions[8];
    size_t connected_session_count;

    /* Cached AI CLI detection for One-Click Fix with AI */
    bool has_ai_cli;
    char ai_cli_name[32];

    tr_panel_peer_t peers[TR_TS_MAX_PEERS];
    size_t peer_count;
    bool peers_scanning;
    char incoming_ips[16][64];
    size_t incoming_ip_count;

    /* Nearby sharing: requests first, then transfers, then devices */
    bool nearby_available;
    tr_panel_who_t nearby_who;
    char nearby_code[20]; /* this computer's own, to compare with the other screen */
    tr_panel_nearby_row_t nearby[24];
    size_t nearby_count;
    tr_panel_nearby_ended_t nearby_ended[TR_PANEL_NEARBY_ENDED_MAX];
    size_t nearby_ended_count;
    char nearby_followed[TR_PANEL_NEARBY_ENDED_MAX][17]; /* transfers whose end is still to be shown */
    int64_t nearby_moved_ms;                             /* when rows last changed place */
    char nearby_drop_id[33];                             /* device under dragged files */
    tr_panel_paired_t nearby_paired[TR_PANEL_PAIRED_MAX];
    size_t nearby_paired_count;
    tr_panel_pairing_t nearby_pairing; /* without `id` when there was none */
    char account_user[64];             /* empty without an account */
    char suggested_user[64];
    bool setup_done;
    tr_panel_access_t access[TR_PANEL_ACCESS_MAX];
    size_t access_count;
    /* Requests to control that this panel made: their page is opened once */
    struct {
        char id[17];
        char peer_id[33];
    } asking[4];
    char pair_again[17]; /* a pairing this panel asked for, until its end is known */

    /* The device list, built by tr_panel_rows_build() */
    tr_panel_row_t rows[TR_PANEL_ROWS_MAX];
    size_t row_count;
    uint64_t rows_signature;

    /* What the open sheet shows (tr_panel_account.c). A typed passkey is never here. */
    struct {
        tr_panel_sheet_t sheet;
        int64_t moved_ms;  /* when the sheet last changed by itself */
        size_t top;        /* first paired device in view */
        char removing[33]; /* what is asked about: a device, or "account" */
        bool offered;      /* the setup has opened by itself */
        bool changing;     /* the setup replaces an account */
        bool typing_ready; /* the keyboard was asked for */
        bool can_type;
        int field;          /* 0 username, 1 passkey, 2 repeat */
        char user[64];      /* as typed: drawn */
        size_t typed, repeated; /* characters of the passkey fields */
        char error[320];
    } acct;

    uint8_t qr_buf[MINIQR_BUF_LEN];
    bool qr_valid;
    char qr_url[300];

    /* In-app update notification */
    bool update_available;
    bool update_sheet_open;
    char update_latest[64];
    char update_notes[512];
    char update_release_url[320];
    char update_pkg_url[320];
    char update_sha256[65];
    char update_state[24];
    char update_error[192];

    int64_t copied_until_ms;
    char toast_text[320];
    int64_t toast_until_ms;
} tr_panel_state_t;

int64_t tr_panel_monotonic_ms(void);
void tr_panel_update_direct_url_and_qr(tr_panel_state_t *st);
bool tr_panel_autostart_is_enabled(void);
bool tr_panel_autostart_set_enabled(bool enable);
void tr_panel_sync_peer_incoming_flags(tr_panel_state_t *st);
bool tr_panel_local_http_request(uint16_t port, const char *method, const char *path,
                                 const char *json_body, int timeout_ms,
                                 char *resp_buf, size_t resp_cap,
                                 const char **body_out, size_t *body_len_out,
                                 int *http_status_out);
bool tr_panel_post_local_direct(uint16_t port, const char *json_body, tr_panel_state_t *st,
                                char *err_out, size_t err_cap);
void tr_panel_init_state_defaults(tr_panel_state_t *st);
void tr_panel_refresh_live_state(tr_panel_state_t *st, uint16_t host_port, bool fuzz_mode);
void tr_panel_merge_live_state(tr_panel_state_t *dst, const tr_panel_state_t *src);
void tr_panel_populate_preview_state(tr_panel_state_t *st);
void tr_panel_apply_preview_update_sheet(tr_panel_state_t *st, bool force_open);
