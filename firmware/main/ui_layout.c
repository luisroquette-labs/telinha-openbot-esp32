#include "ui_layout.h"

ui_layout_t ui_layout_for(int n_items)
{
    if (n_items <= 0) return UI_CALM;
    return n_items <= UI_ONE_COL_MAX ? UI_ONE_COL : UI_TWO_COL;
}

int ui_cards_per_col(int n_items)
{
    switch (ui_layout_for(n_items)) {
    case UI_CALM: return 0;
    case UI_ONE_COL: return n_items;
    default: return (n_items + 1) / 2;
    }
}

#define SCREEN_W 1024
#define CHAT_MIN 224
#define CHAT_MAX 512

int ui_panel_x_for(int drag_x)
{
    int x = (drag_x + 4) / 8 * 8;
    if (x < SCREEN_W - CHAT_MAX) x = SCREEN_W - CHAT_MAX;
    if (x > SCREEN_W - CHAT_MIN) x = SCREEN_W - CHAT_MIN;
    return x;
}

int ui_panel_x_from_units(int units)
{
    return units ? ui_panel_x_for(SCREEN_W - units * 8) : UI_PANEL_X_DEFAULT;
}

int ui_panel_units(int panel_x) { return (SCREEN_W - panel_x) / 8; }
