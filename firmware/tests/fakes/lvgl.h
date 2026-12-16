#pragma once
#include <stdint.h>
#define LV_IMAGE_HEADER_MAGIC 0x19
#define LV_COLOR_FORMAT_ARGB8888 0x10
#define LV_COLOR_FORMAT_RGB565A8 0x14
typedef struct { uint32_t magic, cf, flags, w, h, stride; } lv_image_header_t;
typedef struct { lv_image_header_t header; uint32_t data_size; const uint8_t *data; } lv_image_dsc_t;
typedef uint32_t lv_buttonmatrix_ctrl_t;
#define LV_BUTTONMATRIX_CTRL_NO_REPEAT 0x100
#define LV_BUTTONMATRIX_CTRL_CLICK_TRIG 0x200
#define LV_BUTTONMATRIX_CTRL_CHECKED 0x400
#define LV_KEYBOARD_CTRL_BUTTON_FLAGS (LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG | LV_BUTTONMATRIX_CTRL_CHECKED)
#define LV_SYMBOL_BACKSPACE "\xEF\x95\x9A"
#define LV_SYMBOL_OK "\xEF\x80\x8C"
#define LV_SYMBOL_CLOSE "\xEF\x80\x8D"
