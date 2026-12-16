#pragma once
#include "lvgl.h"

#define KB_ACCENT_KEY "áç"

/* One keyboard layer for lv_keyboard_set_map (map ends with ""). */
typedef struct {
    const char *const *map;
    const lv_buttonmatrix_ctrl_t *ctrl;
    int n_ctrl;
} kb_layer_t;

extern const kb_layer_t kb_ptbr_lower, kb_ptbr_upper, kb_ptbr_accent;
