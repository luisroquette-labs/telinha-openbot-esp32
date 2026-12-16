/* CH32V003 IO expander of the Waveshare ESP32-S3-Touch-LCD-7B: one I2C slave
 * (0x24) with a mode register (0x02) and an output register (0x03, bit n = EXIOn). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define EXIO_ADDR 0x24

enum {
    EXIO_TP_RST = 1,
    EXIO_BL = 2,
    EXIO_LCD_RST = 3,
    EXIO_SD_CS = 4,
    EXIO_USB_CAN_SEL = 5,
    EXIO_LCD_VDD = 6,
};

typedef esp_err_t (*exio_write_fn)(void *ctx, uint8_t addr7, const uint8_t *buf, size_t len);

esp_err_t exio_init(exio_write_fn w, void *ctx);
esp_err_t exio_set(uint8_t bit, bool on);
uint8_t exio_state(void);
