#pragma once
#include <stdbool.h>

#define REQSET_MAX 176

/* What the Desk already asked the bridge for ("sha/state"), so each render is asked once.
 * Forgotten keys free their slot for reuse; cleared on reconnect. */
typedef struct {
    char keys[REQSET_MAX][24];
} reqset_t;

bool reqset_once(reqset_t *r, const char *sha, const char *state); /* true: ask now */
void reqset_forget(reqset_t *r, const char *sha, const char *state);
void reqset_clear(reqset_t *r);
