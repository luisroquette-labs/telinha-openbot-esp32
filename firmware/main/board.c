/* Waveshare ESP32-S3-Touch-LCD-7B: CH32V003 expander (0x24), 1024x600 RGB panel,
 * GT911 touch. Board bring-up derived from the Muse Gadget SDK
 * family (Apache-2.0, see NOTICE) and changed for this panel. */
#include "board.h"

#include <stdlib.h>
#include <string.h>

#include "ch32v003_exio.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "esp_attr.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* Vendor runs 30 MHz; 21 MHz (~23 fps) leaves PSRAM bandwidth for Wi-Fi. Drop to 18 MHz if the image shifts under Wi-Fi load. */
#define LCD_PCLK_HZ (21 * 1000 * 1000)
#define UI_TASK_PRIO 4
#define UI_TASK_CORE 1

static const char *TAG = "board";
static i2c_master_bus_handle_t s_i2c;
static i2c_master_dev_handle_t s_exp;
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_touch_handle_t s_touch;
static lv_display_t *s_disp;
static lv_indev_t *s_indev;
static SemaphoreHandle_t s_lv_lock;
static SemaphoreHandle_t s_started;
static esp_err_t s_start_err;

static esp_err_t exp_transmit(void *ctx, uint8_t addr7, const uint8_t *buf, size_t len)
{
    (void)ctx;
    (void)addr7;
    return i2c_master_transmit(s_exp, buf, len, 50);
}

static esp_err_t expander_init(void)
{
    const i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_8,
        .scl_io_num = GPIO_NUM_9,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &s_i2c), TAG, "I2C bus");
    const i2c_device_config_t dev = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = EXIO_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c, &dev, &s_exp), TAG, "CH32V003");
    return exio_init(exp_transmit, NULL);
}

static esp_err_t panel_start(void)
{
    ESP_RETURN_ON_ERROR(exio_set(EXIO_LCD_RST, false), TAG, "LCD reset low");
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_RETURN_ON_ERROR(exio_set(EXIO_LCD_RST, true), TAG, "LCD reset high");
    vTaskDelay(pdMS_TO_TICKS(100));
    const esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = LCD_PCLK_HZ,
            .h_res = BOARD_W,
            .v_res = BOARD_H,
            .hsync_pulse_width = 162,
            .hsync_back_porch = 152,
            .hsync_front_porch = 48,
            .vsync_pulse_width = 45,
            .vsync_back_porch = 13,
            .vsync_front_porch = 3,
            .flags.pclk_active_neg = true,
        },
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2, /* draw into one, scan the other: no half-drawn frames on screen */
        .bounce_buffer_size_px = BOARD_W * 10,
        .dma_burst_size = 64,
        .hsync_gpio_num = GPIO_NUM_46,
        .vsync_gpio_num = GPIO_NUM_3,
        .de_gpio_num = GPIO_NUM_5,
        .pclk_gpio_num = GPIO_NUM_7,
        .disp_gpio_num = GPIO_NUM_NC,
        .data_gpio_nums = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40},
        .flags.fb_in_psram = true,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&cfg, &s_panel), TAG, "RGB panel");
    return esp_lcd_panel_init(s_panel);
}

static esp_err_t touch_start(void)
{
    /* GT911 samples INT during reset to choose 0x5d; Waveshare drives it low. */
    const gpio_config_t int_cfg = {.pin_bit_mask = BIT64(4), .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&int_cfg), TAG, "touch INT output");
    ESP_RETURN_ON_ERROR(gpio_set_level(GPIO_NUM_4, 0), TAG, "touch address select");
    ESP_RETURN_ON_ERROR(exio_set(EXIO_TP_RST, false), TAG, "touch reset low");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(exio_set(EXIO_TP_RST, true), TAG, "touch reset high");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_RETURN_ON_ERROR(gpio_reset_pin(GPIO_NUM_4), TAG, "touch INT input");

    uint8_t addr = 0x5d;
    if (i2c_master_probe(s_i2c, addr, 50) != ESP_OK) {
        addr = 0x14;
        ESP_RETURN_ON_ERROR(i2c_master_probe(s_i2c, addr, 50), TAG, "GT911 address");
    }
    ESP_LOGI(TAG, "GT911 at 0x%02x", addr);
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_cfg.dev_addr = addr;
    io_cfg.scl_speed_hz = 400000;
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c, &io_cfg, &io), TAG, "touch I2C IO");
    esp_lcd_touch_io_gt911_config_t gt_cfg = {.dev_addr = addr};
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_W,
        .y_max = BOARD_H,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .driver_data = &gt_cfg,
    };
    return esp_lcd_touch_new_i2c_gt911(io, &tp_cfg, &s_touch);
}

static uint32_t tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static SemaphoreHandle_t s_vsync;
static const uint8_t *s_front; /* frame buffer being scanned */

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *e, void *ctx)
{
    (void)panel;
    (void)e;
    (void)ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_vsync, &woken);
    return woken == pdTRUE;
}

/* Direct mode, two frame buffers: when LVGL finishes a frame, show that buffer from the
 * next vsync and wait for it, so LVGL never draws into the buffer being scanned. */
static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    (void)area;
    if (lv_display_flush_is_last(disp)) {
        xSemaphoreTake(s_vsync, 0);
        esp_lcd_panel_draw_bitmap(s_panel, 0, 0, BOARD_W, BOARD_H, px);
        s_front = px;
        xSemaphoreTake(s_vsync, pdMS_TO_TICKS(100));
    }
    lv_display_flush_ready(disp);
}

static volatile uint32_t s_last_touch; /* a real finger, unlike lv_display_trigger_activity() */

uint32_t board_touch_idle_ms(void) { return lv_tick_elaps(s_last_touch); }

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static lv_indev_data_t last = {.state = LV_INDEV_STATE_RELEASED};
    static int s_touch_fails;
    if (esp_lcd_touch_read_data(s_touch) != ESP_OK) { /* an I2C hiccup: keep the press, never a fake release */
        data->point = last.point;
        data->state = ++s_touch_fails <= 3 ? last.state : LV_INDEV_STATE_RELEASED; /* ~30 ms, then let go */
        return;
    }
    s_touch_fails = 0;
    esp_lcd_touch_point_data_t point;
    uint8_t count = 0;
    data->state = LV_INDEV_STATE_RELEASED;
    if (esp_lcd_touch_get_data(s_touch, &point, &count, 1) == ESP_OK && count) {
        data->point.x = point.x < BOARD_W ? point.x : BOARD_W - 1;
        data->point.y = point.y < BOARD_H ? point.y : BOARD_H - 1;
        data->state = LV_INDEV_STATE_PRESSED;
        s_last_touch = lv_tick_get();
    } else {
        data->point = last.point; /* a release lands where the finger was */
    }
    last.point = data->point;
    last.state = data->state;
}


static esp_err_t display_init(void)
{
    ESP_RETURN_ON_ERROR(expander_init(), TAG, "expander");
    ESP_RETURN_ON_ERROR(panel_start(), TAG, "panel");
    ESP_RETURN_ON_ERROR(touch_start(), TAG, "touch");
    void *fb = NULL, *fb2 = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_get_frame_buffer(s_panel, 2, &fb, &fb2), TAG, "frame buffers");
    ESP_RETURN_ON_FALSE(fb && fb2, ESP_ERR_NO_MEM, TAG, "no frame buffer");
    memset(fb, 0, BOARD_W * BOARD_H * 2);
    memset(fb2, 0, BOARD_W * BOARD_H * 2);
    s_vsync = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_vsync, ESP_ERR_NO_MEM, TAG, "vsync semaphore");
    const esp_lcd_rgb_panel_event_callbacks_t cbs = {.on_vsync = on_vsync};
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_register_event_callbacks(s_panel, &cbs, NULL), TAG, "vsync cb");
    lv_init();
    lv_tick_set_cb(tick_ms);
    s_disp = lv_display_create(BOARD_W, BOARD_H);
    ESP_RETURN_ON_FALSE(s_disp, ESP_ERR_NO_MEM, TAG, "LVGL display");
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, fb, fb2, BOARD_W * BOARD_H * 2, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_disp, flush);
    s_indev = lv_indev_create();
    ESP_RETURN_ON_FALSE(s_indev, ESP_ERR_NO_MEM, TAG, "LVGL touch");
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, touch_read);
    lv_indev_set_display(s_indev, s_disp);
    return ESP_OK;
}

static void lvgl_task(void *arg)
{
    (void)arg;
    s_start_err = display_init();
    xSemaphoreGive(s_started);
    if (s_start_err != ESP_OK) vTaskDelete(NULL);
    for (;;) {
        xSemaphoreTakeRecursive(s_lv_lock, portMAX_DELAY);
        int64_t t0 = esp_timer_get_time();
        uint32_t ms = lv_timer_handler();
        int64_t took = (esp_timer_get_time() - t0) / 1000;
        xSemaphoreGiveRecursive(s_lv_lock);
        if (took > 300) ESP_LOGW(TAG, "lvgl cycle took %lld ms (stack free %u)", took, (unsigned)uxTaskGetStackHighWaterMark(NULL));
        ms = ms < 5 ? 5 : ms > 50 ? 50 : ms;
        vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1);
    }
}

esp_err_t board_start(lv_display_t **disp, lv_indev_t **touch)
{
    s_lv_lock = xSemaphoreCreateRecursiveMutex();
    s_started = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_lv_lock && s_started, ESP_ERR_NO_MEM, TAG, "locks");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCoreWithCaps(lvgl_task, "lvgl", 16384, NULL, UI_TASK_PRIO, NULL,
                                                        UI_TASK_CORE, MALLOC_CAP_SPIRAM) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "lvgl task");
    xSemaphoreTake(s_started, portMAX_DELAY);
    ESP_RETURN_ON_ERROR(s_start_err, TAG, "display");
    *disp = s_disp;
    *touch = s_indev;
    return ESP_OK;
}

bool board_lock(int timeout_ms)
{
    return xSemaphoreTakeRecursive(s_lv_lock, timeout_ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void board_unlock(void)
{
    xSemaphoreGiveRecursive(s_lv_lock);
}

static bool s_bl_want, s_bl_dirty;

void board_backlight(bool on)
{
    s_bl_want = on;
    s_bl_dirty = exio_set(EXIO_BL, on) != ESP_OK;
    if (s_bl_dirty) ESP_LOGW(TAG, "backlight switch failed: retrying");
}

void board_backlight_retry(void)
{
    if (s_bl_dirty) board_backlight(s_bl_want);
}

void board_screenshot(void)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    board_lock(-1);
    const uint8_t *fb = s_front;
    if (!fb) {
        board_unlock();
        return;
    }
    size_t n = BOARD_W * BOARD_H * 2;
    char line[97];
    printf("\n=SHOT %d %d=\n", BOARD_W, BOARD_H);
    for (size_t i = 0; i < n;) {
        int k = 0;
        for (int g = 0; g < 24 && i < n; g++, i += 3) { /* 72 bytes per line, n is a multiple of 3 */
            uint32_t v = fb[i] << 16 | fb[i + 1] << 8 | fb[i + 2];
            line[k++] = b64[v >> 18 & 63];
            line[k++] = b64[v >> 12 & 63];
            line[k++] = b64[v >> 6 & 63];
            line[k++] = b64[v & 63];
        }
        line[k] = 0;
        puts(line);
    }
    puts("=END=");
    fflush(stdout);
    board_unlock();
}
