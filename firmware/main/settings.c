#include "settings.h"

#include <string.h>

#include "esp_timer.h"
#include "nvs.h"
#include "provision.h"
#include <stdio.h>

/* Flash (NVS) is touched only from stacks in internal RAM: settings_load() runs in app_main and
 * writes run in an esp_timer callback. The LVGL task, whose stack is in PSRAM, only sees RAM. */
static const char *const KEYS[] = {"ui.night", "ui.sleep", "ui.panel"}; /* ui.panel: chat width / 8 px */
#define N_KEYS (sizeof KEYS / sizeof KEYS[0])
static uint8_t s_value[N_KEYS] = {1, 1, 32};
static bool s_dirty[N_KEYS];
static esp_timer_handle_t s_flush;
static char s_ssid[33], s_host[128];

static int index_of(const char *key)
{
    for (size_t i = 0; i < N_KEYS; i++) {
        if (!strcmp(KEYS[i], key)) return (int)i;
    }
    return -1;
}

static void flush_cb(void *arg)
{
    (void)arg;
    nvs_handle_t h;
    if (nvs_open("desk", NVS_READWRITE, &h) != ESP_OK) return;
    for (size_t i = 0; i < N_KEYS; i++) {
        if (s_dirty[i]) nvs_set_u8(h, KEYS[i], s_value[i]);
        s_dirty[i] = false;
    }
    nvs_commit(h);
    nvs_close(h);
}

void settings_load(void)
{
    provision_get("wifi.ssid", s_ssid, sizeof s_ssid);
    provision_get("bridge.host", s_host, sizeof s_host);
    nvs_handle_t h;
    if (nvs_open("desk", NVS_READONLY, &h) == ESP_OK) {
        for (size_t i = 0; i < N_KEYS; i++) {
            uint8_t v;
            if (nvs_get_u8(h, KEYS[i], &v) == ESP_OK) s_value[i] = v;
        }
        nvs_close(h);
    }
    const esp_timer_create_args_t args = {.callback = flush_cb, .name = "settings"};
    esp_timer_create(&args, &s_flush);
}

bool settings_get(const char *key, bool dflt)
{
    int i = index_of(key);
    return i < 0 ? dflt : s_value[i] != 0;
}

uint8_t settings_get_u8(const char *key, uint8_t dflt)
{
    int i = index_of(key);
    return i < 0 ? dflt : s_value[i];
}

void settings_set(const char *key, bool value) { settings_set_u8(key, value); }

void settings_set_u8(const char *key, uint8_t value)
{
    int i = index_of(key);
    if (i < 0) return;
    s_value[i] = value;
    s_dirty[i] = true;
    if (s_flush) esp_timer_start_once(s_flush, 0);
}

const char *settings_text(const char *key)
{
    return !strcmp(key, "wifi.ssid") ? s_ssid : !strcmp(key, "bridge.host") ? s_host : "";
}

void settings_set_text(const char *key, const char *value)
{
    if (!strcmp(key, "wifi.ssid")) snprintf(s_ssid, sizeof s_ssid, "%s", value);
    else if (!strcmp(key, "bridge.host")) snprintf(s_host, sizeof s_host, "%s", value);
}
