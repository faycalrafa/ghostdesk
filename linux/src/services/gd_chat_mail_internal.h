#pragma once

/* Shared between gd_chat_mail.c (outbound R8 clock, master/relay/node giving, kept/done) and
 * gd_chat_mail_in.c (receiving jobs and signed done replies). */

#include "gd_chat_internal.h"
#include "gd_mail.h"
#include "gd_node.h"
#include "net/gd_net.h"

#define WATCHED_MAX 256

typedef struct {
    char job[GD_MAIL_JOB_LEN + 1];
    int64_t since_ms, given_ms; /* given_ms 0: not yet */
    int64_t till_s;             /* Unix seconds of first give + KEEP_S; 0: not yet */
    int64_t relay_ms;           /* not before this through a relay; INT64_MAX: gone there */
    int64_t master_ms;          /* not before this through a master */
    bool by_master;             /* kept by a master node: still offered to Nostr for phones */
    bool here;
} watched_t;

typedef struct {
    gd_chat_t *chat;
    gd_node_t *node;
    _Atomic(gd_net_t *) net;
    watched_t watched[WATCHED_MAX];
    size_t count;
} mail_t;

/* gd_chat_mail.c */
gd_chat_msg_t *gd_chat_mail_message_of(gd_chat_t *c, const char *job, thread_t **thread, size_t *index);
void gd_chat_mail_changed(gd_chat_t *c, const char *job, bool done);

/* gd_chat_mail_in.c */
bool gd_chat_mail_on_receive(void *user, const char *from, const char *job, const uint8_t *data, size_t len);
bool gd_chat_mail_on_net_mail(void *user, const char *job, const uint8_t *data, size_t len,
                              char (*writers)[TR_NEARBY_ID_LEN + 1], size_t *count, tr_jb_t *done);
void gd_chat_mail_on_net_done(void *user, const tr_jv_t *v);
