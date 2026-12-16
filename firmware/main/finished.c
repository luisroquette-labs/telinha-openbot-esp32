#include "finished.h"

#include <stdio.h>
#include <string.h>

int finished_notice(const desk_model_t *prev, const desk_model_t *next, char *text, size_t n)
{
    int count = 0;
    const char *first = NULL;
    for (int i = 0; i < next->n_agents; i++) {
        const desk_agent_t *now = &next->agents[i];
        const desk_agent_t *was = desk_model_agent(prev, now->id);
        if (!was || was->state != DESK_WORKING || now->state == DESK_WORKING || now->state == DESK_FAILED) continue;
        if (!count++) first = now->name;
    }
    if (count == 1) snprintf(text, n, "%s terminou", first);
    else if (count > 1) snprintf(text, n, "%s e mais %d terminaram", first, count - 1);
    return count;
}

int failed_notice(const desk_model_t *prev, const desk_model_t *next, char *text, size_t n)
{
    int count = 0;
    const char *first = NULL;
    for (int i = 0; i < next->n_agents; i++) {
        const desk_agent_t *now = &next->agents[i];
        const desk_agent_t *was = desk_model_agent(prev, now->id);
        if (!was || was->state == DESK_FAILED || now->state != DESK_FAILED) continue;
        if (!count++) first = now->name;
    }
    if (count == 1) snprintf(text, n, "%s falhou", first);
    else if (count > 1) snprintf(text, n, "%s e mais %d falharam", first, count - 1);
    return count;
}
