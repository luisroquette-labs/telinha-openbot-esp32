#pragma once
/* Dark theme: colors and corner radii. */
#include "lvgl.h"

#define T_CANVAS 0x1a1a1a
#define T_FRAME 0x0d0d0d
#define T_SURFACE 0x212121
#define T_RAISED 0x242424
#define T_CONTROL_ACTIVE 0x2a2a2a
#define T_TEXT 0xffffff
#define T_TEXT_2 0xdcdcdc
#define T_MUTED 0x979797
#define T_DIM 0x6a6a6a
#define T_READABLE 0x8d8d8d /* rgba(255,255,255,.52) over #1a1a1a */
#define T_NOTCH 0x000000
#define T_LILAC 0xd6adf2
#define T_SUCCESS 0x31cf76
#define T_WARNING 0xff9412
#define T_DANGER 0xfd2f3b
#define T_PRIMARY_BTN 0xf0f0f0
#define T_PRIMARY_BTN_TEXT 0x141414
#define T_PLUM_TOP 0x705083
#define T_PLUM_BOTTOM 0x4a285c
#define T_AMBER_TOP 0xff9511
#define T_AMBER_BOTTOM 0xcb680c
#define T_CREAM 0xf6efe2
#define T_DOT_LILAC 0xd6adf2
#define T_DOT_MINT 0x7ee0b5
#define T_DOT_PINK 0xf27ba5

/* Home screen */
#define T_SHEET 0x141414
#define T_SEPARATOR 0x333335
#define T_SUPPORT 0x96969b

#define R_ROW 8
#define R_CARD 14
#define R_ISLAND 24
#define R_BLOCK 12

extern const lv_font_t inter_17;
extern const lv_font_t inter_18;
extern const lv_font_t inter_20_medium;
extern const lv_font_t inter_20_semibold;
extern const lv_font_t inter_31_semibold;
extern const lv_font_t inter_24_semibold;
extern const lv_font_t inter_44_semibold;
extern const lv_font_t inter_34_bold;
