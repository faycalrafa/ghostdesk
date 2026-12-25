#pragma once

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The history of the chat with one device: <dir>/<device id>.jsonl, one message a line, oldest
 * first. Not safe from several threads at once. */

#define GD_CHAT_ID_LEN 32
#define GD_CHAT_TEXT_MAX 4000     /* code points */
#define GD_CHAT_KEEP 1000         /* messages left after a trim */
#define GD_CHAT_LINES_MAX 1200    /* more, and the file is trimmed */

/* Own messages wait or are delivered; received ones are new or read. */
typedef enum { GD_CHAT_WAITING, GD_CHAT_DELIVERED, GD_CHAT_NEW, GD_CHAT_READ } gd_chat_state_t;

typedef struct {
    char id[GD_CHAT_ID_LEN + 1]; /* made by whoever wrote it */
    bool out;
    gd_chat_state_t state;
    int64_t at; /* ms since 1970, by the writer's clock */
    char *text;
} gd_chat_msg_t;

typedef struct {
    char device[GD_CHAT_ID_LEN + 1];
    gd_chat_msg_t *msg;
    size_t count, cap;
    size_t lines; /* in the file, broken ones too */
    bool ragged;  /* the file does not end with a line break */
} gd_chat_log_t;

/* 32 lower case hex digits: the only thing that may become a file name. */
bool gd_chat_id_ok(const char *id);
/* Copies `len` bytes of text to `out` (room for len + 1), control characters other than newline
 * and tab as spaces. Returns the code points, or 0 when it is empty, not UTF-8 or too long. */
size_t gd_chat_text_clean(const char *in, size_t len, char *out);

/* Reads what is there; broken lines are skipped. False for a bad device id or no memory. */
bool gd_chat_log_load(const char *dir, const char *device, gd_chat_log_t *log);
/* Appends to the file and to the list, trimming when due. False when it is not on disk. */
bool gd_chat_log_add(const char *dir, gd_chat_log_t *log, const char *id, bool out, gd_chat_state_t state,
                     int64_t at, const char *text);
/* Writes the whole list again, by way of a new file. */
bool gd_chat_log_save(const char *dir, gd_chat_log_t *log);
/* Removes the file and empties the list. */
bool gd_chat_log_delete(const char *dir, gd_chat_log_t *log);
void gd_chat_log_free(gd_chat_log_t *log);

/* The message as an object; its text cut after `max_points` code points. */
void gd_chat_msg_json(tr_jb_t *jb, const gd_chat_msg_t *m, size_t max_points);
/* Bytes of the first `points` code points of valid UTF-8. */
size_t gd_chat_text_cut(const char *text, size_t points);
