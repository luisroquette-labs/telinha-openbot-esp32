#include "panel_logic.h"

#include <string.h>

const desk_item_t *panel_item_for(const desk_model_t *m, const char *agent, panel_skip_fn skip)
{
    for (int i = 0; i < m->n_items; i++) {
        if (!strcmp(m->items[i].agent, agent) && !(skip && skip(m->items[i].id))) return &m->items[i];
    }
    return NULL;
}

panel_step_t panel_next(const desk_model_t *m, const char *agent, const char *item_id, panel_skip_fn skip)
{
    if (!desk_model_agent(m, agent)) return PANEL_CLOSE;
    const desk_item_t *it = panel_item_for(m, agent, skip);
    if (item_id[0]) {
        for (int i = 0; i < m->n_items; i++) /* the shown item stays while it exists, even answered ("Enviado.") */
            if (!strcmp(m->items[i].agent, agent) && !strcmp(m->items[i].id, item_id)) return PANEL_KEEP;
        return it ? PANEL_TO_ITEM : PANEL_TO_AGENT;
    }
    return it ? PANEL_TO_ITEM : PANEL_KEEP;
}
