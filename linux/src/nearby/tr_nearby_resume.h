/* Transfers that pause and go on (R27). Part of tr_nearby.h, which includes it twice: here what everybody may
 * call, and below what only the nearby engine does. */

#ifndef TR_NEARBY_RESUME_H
#define TR_NEARBY_RESUME_H

/* Transfers with a `tid`, in either direction (R27). False when it cannot be paused, or is over. */
bool tr_nearby_pause(tr_nearby_t *n, const char *transfer_id);
bool tr_nearby_resume(tr_nearby_t *n, const char *transfer_id);
/* Sends the files of one that failed or was cancelled anew; `out_transfer_id` and `err` as for tr_nearby_send(). */
bool tr_nearby_send_again(tr_nearby_t *n, const char *transfer_id, char out_transfer_id[17], char *err, size_t err_cap);
/* Can this device go on with a transfer? Called without a lock from the thread of a transfer, and may take a
 * few seconds. Without a hook, no transfer goes on. */
void tr_nearby_set_resume_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user);

#endif

#if defined(TR_NEARBY_RESUME_INTERNAL) && !defined(TR_NEARBY_RESUME_INTERNAL_H)
#define TR_NEARBY_RESUME_INTERNAL_H

/* Ends the work of an unfinished one. `replaced`: it goes on over another connection. */
bool tr_nearby_transfer_stop(tr_nearby_t *n, const char *transfer_id, bool replaced);
/* What is not NULL is noted for the next report. */
void tr_nearby_transfer_note(tr_nearby_t *n, tr_nearby_entry_t *e, const char *tid, const char *by, const char *where);
/* A new state of one that no thread works on. */
void tr_nearby_transfer_set(tr_nearby_t *n, const char *id, tr_nearby_state_t state, const char *by);
/* tr_nearby_resume.c: what was left from the last run, before any thread; and the clock of the outbox. */
void tr_nearby_transfers_restore(tr_nearby_t *n);
void *tr_nearby_outbox_main(void *arg);
bool tr_nearby_can_resume(tr_nearby_t *n, const char *device_id);
/* tr_nearby_send.c: another attempt. Takes `files`. */
void tr_nearby_send_go_on(tr_nearby_t *n, const tr_nearby_out_t *out, tr_nearby_source_t *files);

#endif
