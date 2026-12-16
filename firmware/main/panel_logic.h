#pragma once
#include "desk_model.h"

/* What the chat panel does after a snapshot, given the agent it shows and the item it
 * shows ("" = the agent's conversation without an item). */
typedef enum { PANEL_KEEP, PANEL_TO_ITEM, PANEL_TO_AGENT, PANEL_CLOSE } panel_step_t;

#include <stdbool.h>

/* skip (may be NULL): items the user set aside, never the agent's item */
typedef bool (*panel_skip_fn)(const char *item_id);
panel_step_t panel_next(const desk_model_t *m, const char *agent, const char *item_id, panel_skip_fn skip);
const desk_item_t *panel_item_for(const desk_model_t *m, const char *agent, panel_skip_fn skip);
