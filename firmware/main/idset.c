#include "idset.h"

#include <stdio.h>
#include <string.h>

bool idset_has(const idset_t *s, const char *id)
{
    for (int i = 0; i < s->n; i++) {
        if (!strcmp(s->ids[i], id)) return true;
    }
    return false;
}

void idset_add(idset_t *s, const char *id)
{
    if (idset_has(s, id)) return;
    if (s->n == IDSET_MAX) {
        memmove(s->ids[0], s->ids[1], sizeof s->ids[0] * (IDSET_MAX - 1));
        s->n--;
    }
    snprintf(s->ids[s->n++], sizeof s->ids[0], "%s", id);
}
