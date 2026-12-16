#include "diag.h"

#include <stdbool.h>
#include <stdio.h>

#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs.h"

static const char *TAG = "diag";
static char s_last[200];

void diag_boot(void)
{
    esp_reset_reason_t why = esp_reset_reason();
    ESP_LOGI(TAG, "reset reason %d", (int)why);
    char line[sizeof s_last] = {0};
    bool dumped = false;
    if (why == ESP_RST_BROWNOUT) {
        snprintf(line, sizeof line, "queda de energia");
    } else if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT) {
        esp_core_dump_summary_t sum;
        if (esp_core_dump_get_summary(&sum) == ESP_OK) {
            dumped = true;
            int n = snprintf(line, sizeof line, "falha %s 0x%08lx", sum.exc_task, (unsigned long)sum.exc_pc);
            for (uint32_t i = 0; i < sum.exc_bt_info.depth && i < 16 && n > 0 && n < (int)sizeof line; i++)
                n += snprintf(line + n, sizeof line - n, " %08lx", (unsigned long)sum.exc_bt_info.bt[i]);
            if (sum.exc_bt_info.corrupted && n > 0 && n < (int)sizeof line)
                snprintf(line + n, sizeof line - n, " (corrompido)");
        } else {
            snprintf(line, sizeof line, "falha %d sem registro", (int)why);
        }
    }
    if (line[0]) ESP_LOGW(TAG, "last crash: %s", line);
    nvs_handle_t h;
    if (nvs_open("diag", NVS_READWRITE, &h) != ESP_OK) return;
    if (line[0]) {
        /* reported once: a later reset must not show it again, but only once it is kept */
        if (nvs_set_str(h, "last", line) == ESP_OK && nvs_commit(h) == ESP_OK && dumped) esp_core_dump_image_erase();
    }
    size_t len = sizeof s_last;
    if (nvs_get_str(h, "last", s_last, &len) != ESP_OK) s_last[0] = 0;
    nvs_close(h);
}

const char *diag_last(void) { return s_last; }

static void erase_cb(void *arg) /* esp_timer task: internal stack, safe for flash */
{
    (void)arg;
    nvs_handle_t h;
    if (nvs_open("diag", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_key(h, "last");
    nvs_commit(h);
    nvs_close(h);
}

void diag_clear(void)
{
    static esp_timer_handle_t t;
    s_last[0] = 0;
    const esp_timer_create_args_t args = {.callback = erase_cb, .name = "diag_clear"};
    if (t || esp_timer_create(&args, &t) == ESP_OK) esp_timer_start_once(t, 0);
}
