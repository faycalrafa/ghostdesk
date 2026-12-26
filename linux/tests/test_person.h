#pragma once

/* Shared by test_person.c (vectors, the stored person) and test_person_sync.c. */
#include "nearby/tr_person.h"

#include <assert.h>

#define PHONE "0123456789abcdeffedcba9876543210"
#define DESK "7a150ce4b296d83f00112233445566ff"
#define OTHER "00000000000000000000000000000001"
#define THIRD "00000000000000000000000000000002"

void roundtrip(const tr_card_t *c); /* written and read again, it is the same card */
tr_card_t card_of(tr_person_t *p);
void merged(const char *one_dir, const char *two_dir); /* between two own devices */
