#include "ch32v003_exio.h"

#ifndef ESP_ERR_INVALID_ARG
#define ESP_ERR_INVALID_ARG 0x102
#endif

#define REG_MODE 0x02
#define REG_OUTPUT 0x03

/* USB stays on the UART bridge: EXIO5 (USB/CAN select) is never driven high. */
#define IDLE ((1u << EXIO_TP_RST) | (1u << EXIO_LCD_RST) | (1u << EXIO_SD_CS) | (1u << EXIO_LCD_VDD))

static exio_write_fn s_write;
static void *s_ctx;
static uint8_t s_out = IDLE;

static esp_err_t write_reg(uint8_t reg, uint8_t value)
{
    const uint8_t buf[2] = {reg, value};
    return s_write(s_ctx, EXIO_ADDR, buf, sizeof buf);
}

esp_err_t exio_init(exio_write_fn w, void *ctx)
{
    s_write = w;
    s_ctx = ctx;
    s_out = IDLE;
    esp_err_t err = write_reg(REG_MODE, 0xFF);
    return err == ESP_OK ? write_reg(REG_OUTPUT, s_out) : err;
}

esp_err_t exio_set(uint8_t bit, bool on)
{
    if (bit > 7 || bit == EXIO_USB_CAN_SEL) return ESP_ERR_INVALID_ARG;
    uint8_t next = on ? (uint8_t)(s_out | (1u << bit)) : (uint8_t)(s_out & ~(1u << bit));
    esp_err_t err = write_reg(REG_OUTPUT, next);
    if (err == ESP_OK) s_out = next;
    return err;
}

uint8_t exio_state(void)
{
    return s_out;
}
