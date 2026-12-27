#pragma once

#include "tr_json.h"
#include "nearby/tr_person.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A message sealed for one person, as a node carries it (contract R7): the job's id, and
 * 0x01, an ephemeral P-256 point, a nonce, AES-256-GCM over [length][JSON][media], and the tag.
 * The bound of the sealed bytes is GD_NODE_DATA_MAX. */

#define GD_MAIL_JOB_LEN 64 /* lower-case hex */
#define GD_MAIL_MEDIA_MAX (1u << 20)

bool gd_mail_job_id(const char *writer, const char *receiver, const char *msg, char out[GD_MAIL_JOB_LEN + 1]);

/* Seals `msg`, the JSON of a chat message with the id `msg_id`, for the person of `to`, signed with
 * the key of `writer`. NULL on failure; the caller frees it. `job` gets the job's id. */
uint8_t *gd_mail_seal(tr_person_t *writer, const tr_card_t *to, const char *msg_id, const char *msg,
                      const uint8_t *media, size_t media_len, char job[GD_MAIL_JOB_LEN + 1], size_t *len);

typedef struct {
    tr_card_t card; /* the writer's, verified */
    const tr_jv_t *msg;
    const uint8_t *media;
    size_t media_len;
    tr_jv_t *root; /* what `msg` points into */
    uint8_t *plain;
    size_t plain_len;
} gd_mail_t;

/* False, with `out` empty, unless the job opens with the present key or an earlier one, the card is
 * valid, its key signed the job, and `job` is the one of this writer, receiver and message. */
bool gd_mail_open(tr_person_t *receiver, const uint8_t *data, size_t len, const char *job, gd_mail_t *out);
void gd_mail_close(gd_mail_t *m);
