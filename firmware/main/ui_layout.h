#pragma once

/* Home layout by how many items need the owner: calm (none), one column of
 * big cards (up to 4), two columns beyond that. */
typedef enum { UI_CALM, UI_ONE_COL, UI_TWO_COL } ui_layout_t;

#define UI_ONE_COL_MAX 4

ui_layout_t ui_layout_for(int n_items);
int ui_cards_per_col(int n_items);

/* Chat panel width, dragged by the owner: x of its left edge on the 1024 px screen. */
#define UI_PANEL_X_DEFAULT 768
int ui_panel_x_for(int drag_x);          /* clamp (chat 224..512 px) and snap to 8 px */
int ui_panel_x_from_units(int units);    /* saved: chat width in 8 px units; out of range -> default/clamped */
int ui_panel_units(int panel_x);
