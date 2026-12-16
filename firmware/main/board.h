#pragma once
#include <stdbool.h>

#include "esp_err.h"
#include "lvgl.h"

#define BOARD_W 1024
#define BOARD_H 600

/* Starts the RGB panel, GT911 touch and the LVGL task (DIRECT mode into the
 * panel frame buffer). LVGL calls from other tasks go between board_lock/unlock. */
esp_err_t board_start(lv_display_t **disp, lv_indev_t **touch);
bool board_lock(int timeout_ms);
void board_unlock(void);
uint32_t board_touch_idle_ms(void); /* since the last real touch (wake-ups do not count) */
void board_backlight(bool on);
void board_backlight_retry(void); /* re-send a switch the expander did not take */
/* Dev aid: write the frame on screen to the console as base64 RGB565 (">shot"). */
void board_screenshot(void);
