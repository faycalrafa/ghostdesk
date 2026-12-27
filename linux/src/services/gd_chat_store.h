#pragma once

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The history of the chat with one contact: <dir>/<contact id>.jsonl, one message a line, in the
 * order of (sort, id). The message itself is in gd_chat_msg.c, the file in gd_chat_store.c. Not
 * safe from several threads at once. */

#define GD_CHAT_ID_LEN 32
#define GD_CHAT_TEXT_MAX 4000     /* code points */
#define GD_CHAT_CAPTION_MAX 1000  /* code points, with a file */
#define GD_CHAT_KEEP 1000         /* messages left after a trim */
#define GD_CHAT_LINES_MAX 1200    /* more, and the file is trimmed */
#define GD_CHAT_SMALL (1u << 20)  /* a larger file is only offered */
#define GD_CHAT_THUMB_MAX 16384   /* base64 of 12288 bytes */

/* Own messages wait, are delivered or seen; received ones are new or read. A state only rises. */
typedef enum { GD_CHAT_WAITING, GD_CHAT_DELIVERED, GD_CHAT_SEEN, GD_CHAT_NEW, GD_CHAT_READ } gd_chat_state_t;

typedef enum { GD_KIND_TEXT, GD_KIND_FILE, GD_KIND_VOICE, GD_KIND_REACT, GD_KIND_ASK, GD_KIND_CALL } gd_chat_kind_t;

typedef struct {
    char *name; /* as sent: clean it before showing or saving */
    char mime[101];
    uint64_t size;
    char sha[65];                    /* small files only */
    int w, h;                        /* 0: not said */
    int64_t ms;                      /* 0: not said */
    char *thumb;                     /* base64 JPEG, or NULL */
    char holder[GD_CHAT_ID_LEN + 1]; /* large files only */
} gd_chat_file_t;

typedef struct {
    char id[GD_CHAT_ID_LEN + 1]; /* made by whoever wrote it */
    bool out;
    gd_chat_state_t state;
    int64_t at; /* ms since 1970, by the writer's clock */
    char *text; /* never NULL in a log */
    gd_chat_kind_t kind;
    char reply[GD_CHAT_ID_LEN + 1]; /* "" for none */
    gd_chat_file_t *file;
    int64_t sort; /* 0 when not placed yet */
    uint64_t c;   /* the store's number of the last change */
    bool told, gone, lost, held;
    int64_t ms;   /* of a call: 0 when it never opened */
    char why[16]; /* of a call: why it ended */
} gd_chat_msg_t;

typedef struct {
    char device[GD_CHAT_ID_LEN + 1]; /* the contact id */
    gd_chat_msg_t *msg;
    size_t count, cap;
    size_t lines;    /* in the file, broken ones too */
    bool ragged;     /* the file does not end with a line break */
    bool unnumbered; /* the load gave numbers that are not on disk yet */
    uint64_t *clock; /* the store's last number; outlives the log */
} gd_chat_log_t;

/* 32 lower case hex digits: the only thing that may become a file name. */
bool gd_chat_id_ok(const char *id);
/* Copies `len` bytes of text to `out` (room for len + 1), control characters other than newline
 * and tab as spaces. Returns the code points, or 0 when it is empty, not UTF-8 or too long. */
size_t gd_chat_text_clean(const char *in, size_t len, char *out);
/* Bytes of the first `points` code points of valid UTF-8. */
size_t gd_chat_text_cut(const char *text, size_t points);

/* A line of a file, or a record of another own device. False, with `m` empty, unless every field
 * that is there has its form; else the caller frees it with gd_chat_msg_free(). */
bool gd_chat_msg_parse(const tr_jv_t *v, gd_chat_msg_t *m);
/* Frees what the message owns. */
void gd_chat_msg_free(gd_chat_msg_t *m);
/* A deep copy; false with nothing to free. */
bool gd_chat_msg_copy(gd_chat_msg_t *to, const gd_chat_msg_t *from);
/* What the page gets of a message beyond the message itself. */
typedef struct {
    const char *mine, *theirs; /* the reactions, "" for none */
    bool here, saved;          /* of its file */
} gd_chat_view_t;
/* The message as the page gets it: without c, told and sort, the text cut after `max_points`, with
 * `view` unless that is NULL. */
void gd_chat_msg_json(tr_jb_t *jb, const gd_chat_msg_t *m, size_t max_points, const gd_chat_view_t *view);
/* The message as its line holds it: everything. */
void gd_chat_msg_line(tr_jb_t *jb, const gd_chat_msg_t *m);

/* Reads what is there; broken lines are skipped. Lines without a number get one from `*clock`,
 * which is first raised to the largest one seen. False for a bad id, a file that cannot be read
 * or no memory. */
bool gd_chat_log_load(const char *dir, const char *device, uint64_t *clock, gd_chat_log_t *log);
/* Raises `*clock` to the largest number in the file; writes nothing. */
bool gd_chat_log_peek(const char *dir, const char *device, uint64_t *clock);
/* A new message: placed by (sort, id), numbered, on disk, trimming when due. `m` stays the
 * caller's; its c is ignored, and so is a sort of 0. False when it is not on disk. */
bool gd_chat_log_add(const char *dir, gd_chat_log_t *log, const gd_chat_msg_t *m);
/* A message as another device or log has it. `changed`: added, or a known one moved forward. */
bool gd_chat_log_merge(const char *dir, gd_chat_log_t *log, const gd_chat_msg_t *m, bool *changed);
/* All of `from` with a sort after `cleared` into `into`, written once. */
bool gd_chat_log_take(const char *dir, gd_chat_log_t *into, const gd_chat_log_t *from, int64_t cleared);
/* msg[index] was changed: a new number and the whole file again. */
bool gd_chat_log_set(const char *dir, gd_chat_log_t *log, size_t index);
/* Removes the messages with sort <= until. */
bool gd_chat_log_cut(const char *dir, gd_chat_log_t *log, int64_t until);
/* Writes the whole list again, by way of a new file. */
bool gd_chat_log_save(const char *dir, gd_chat_log_t *log);
/* Removes the file and empties the list. */
bool gd_chat_log_delete(const char *dir, gd_chat_log_t *log);
void gd_chat_log_free(gd_chat_log_t *log);

/* ---- every history of a folder ---- */

typedef struct {
    char (*id)[GD_CHAT_ID_LEN + 1];
    size_t count;
} gd_chat_names_t;

/* The contacts that have a history in `dir`, sorted; a folder that is not there has none. The
 * caller frees `id`. */
bool gd_chat_log_list(const char *dir, gd_chat_names_t *out);
/* Gives every line its number and writes the files that had lines without one. */
bool gd_chat_log_number(const char *dir, uint64_t *clock);
/* The history of `device` goes from `dir` to the folder `to`, made when there is none. Nothing
 * there is written over: two histories become one. True as well when there is nothing to move. */
bool gd_chat_log_move(const char *dir, const char *to, const char *device, uint64_t *clock);

#ifdef GD_CHAT_TEST_HOOKS
/* Called after every change the move from version 1 makes on disk. */
extern void (*gd_chat_test_step)(void);
#endif
void gd_chat_store_step(void); /* calls it */
