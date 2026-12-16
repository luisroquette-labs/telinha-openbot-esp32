#include "reqset.h"

#include <stdio.h>
#include <string.h>

bool reqset_once(reqset_t *r, const char *sha, const char *state)
{
    char key[24];
    snprintf(key, sizeof key, "%s/%s", sha, state);
    char *free_slot = NULL;
    for (int i = 0; i < REQSET_MAX; i++) {
        if (!strcmp(r->keys[i], key)) return false;
        if (!free_slot && !r->keys[i][0]) free_slot = r->keys[i];
    }
    if (free_slot) strcpy(free_slot, key); /* full: ask anyway, unrecorded */
    return true;
}

void reqset_forget(reqset_t *r, const char *sha, const char *state)
{
    char key[24];
    snprintf(key, sizeof key, "%s/%s", sha, state);
    for (int i = 0; i < REQSET_MAX; i++) {
        if (!strcmp(r->keys[i], key)) r->keys[i][0] = 0;
    }
}

void reqset_clear(reqset_t *r) { memset(r, 0, sizeof *r); }
