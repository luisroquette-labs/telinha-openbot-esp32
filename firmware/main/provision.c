#include "provision.h"

#include "board.h"
#include "net.h"
#include "ui_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "provision";
static const char *const KEYS[] = {"wifi.ssid", "wifi.pass", "bridge.host", "bridge.token", "bridge.tls", "bridge.port"};

bool provision_get(const char *key, char *out, size_t n)
{
    nvs_handle_t h;
    if (nvs_open("desk", NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = n;
    esp_err_t err = nvs_get_str(h, key, out, &len);
    nvs_close(h);
    return err == ESP_OK && out[0];
}

bool provision_ready(void)
{
    char v[256];
    return provision_get("wifi.ssid", v, sizeof v) && provision_get("bridge.host", v, sizeof v) &&
           provision_get("bridge.token", v, sizeof v);
}

static void apply(char *line)
{
    if (line[0] != '>') return;
    if (!strcmp(line, ">reboot")) esp_restart();
    if (!strcmp(line, ">crash")) abort(); /* dev aid: proves a crash reaches "Última queda" */
    if (!strcmp(line, ">ui settings") || !strcmp(line, ">ui wifi") || !strcmp(line, ">ui close")) {
        board_lock(-1); /* dev aid: open screens for >shot without a finger */
        if (!strcmp(line, ">ui settings")) ui_settings_open();
        else if (!strcmp(line, ">ui wifi")) ui_settings_open_wifi();
        else ui_settings_close();
        board_unlock();
        return;
    }
    if (!strncmp(line, ">wifi-try ", 10)) { /* dev aid: join the current network with another password */
        char ssid[33] = {0};
        provision_get("wifi.ssid", ssid, sizeof ssid);
        net_wifi_join(ssid, line + 10);
        return;
    }
    if (!strcmp(line, ">shot")) {
        board_screenshot();
        return;
    }
    char *eq = strchr(line, '=');
    if (!eq) return;
    *eq = 0;
    const char *key = line + 1, *value = eq + 1;
    for (size_t i = 0; i < sizeof KEYS / sizeof KEYS[0]; i++) {
        if (strcmp(key, KEYS[i])) continue;
        if (provision_validate(key, value)) {
            printf("error: invalid %s\n", key);
            return;
        }
        nvs_handle_t h;
        if (nvs_open("desk", NVS_READWRITE, &h) == ESP_OK) {
            esp_err_t err = nvs_set_str(h, key, value);
            if (err == ESP_OK) err = nvs_commit(h);
            nvs_close(h);
            bool secret = !strcmp(key, "wifi.pass") || !strcmp(key, "bridge.token");
            printf("%s %s%s\n", err == ESP_OK ? "ok" : "error", key, secret ? " (hidden)" : "");
        }
        return;
    }
    printf("error: unknown key %s\n", key);
}

static void console_task(void *arg)
{
    (void)arg;
    char line[300];
    for (;;) {
        if (!fgets(line, sizeof line, stdin)) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        line[strcspn(line, "\r\n")] = 0;
        apply(line);
    }
}

void provision_console_start(void)
{
    if (uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0) != ESP_OK) {
        ESP_LOGE(TAG, "uart driver");
        return;
    }
    uart_vfs_dev_use_driver(UART_NUM_0);
    xTaskCreateWithCaps(console_task, "console", 4096, NULL, 2, NULL, MALLOC_CAP_SPIRAM);
}

bool provision_set(const char *key, const char *value)
{
    if (provision_validate(key, value)) return false;
    nvs_handle_t h;
    if (nvs_open("desk", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_str(h, key, value);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}
