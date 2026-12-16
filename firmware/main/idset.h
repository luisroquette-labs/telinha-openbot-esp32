#pragma once
#include <stdbool.h>

#define IDSET_MAX 16

/* Small set of item ids ("Mais tarde"): keeps the last IDSET_MAX, the oldest goes when full. */
typedef struct {
    char ids[IDSET_MAX][128];
    int n;
} idset_t;

bool idset_has(const idset_t *s, const char *id);
void idset_add(idset_t *s, const char *id);
