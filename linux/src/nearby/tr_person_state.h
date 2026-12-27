#pragma once

/* What tr_person.c and tr_person_file.c share: the person as person.json holds it. */

#include "tr_person.h"

#include <limits.h>
#include <pthread.h>

#define TR_PERSON_OLD_MAX 4
#define TR_PERSON_OLD_S (14 * 24 * 3600) /* how long an earlier key still opens what was sealed for it */

/* An earlier key of this device's person, kept after it took another device's key. */
typedef struct {
    char key[131];
    uint8_t secret[32];
    int64_t at; /* Unix seconds of the move */
} person_old_t;

/* What person.json holds. */
typedef struct {
    uint8_t secret[32];
    int64_t since;
    uint32_t gen;
    tr_card_t card; /* its `was` is the person's */
    tr_person_drop_t dropped[TR_PERSON_DROPPED_MAX]; /* the longest unchanged first */
    size_t dropped_count;
    person_old_t old[TR_PERSON_OLD_MAX]; /* the oldest first */
    size_t old_count;
} person_state_t;

struct tr_person {
    pthread_mutex_t mu;
    char path[PATH_MAX];
    char own[TR_NEARBY_ID_LEN + 1];
    person_state_t now;
};

typedef enum { LOAD_OK, LOAD_MISSING, LOAD_DAMAGED, LOAD_FAILED } load_t;

/* tr_person_file.c */
bool tr_person_write_state(const char *path, const person_state_t *s);
load_t tr_person_load(const char *path, person_state_t *s);

/* tr_person.c: the list of dropped devices */
uint32_t tr_person_noted(const person_state_t *s, const char *id);
void tr_person_note(person_state_t *s, const char *id, uint32_t n);
