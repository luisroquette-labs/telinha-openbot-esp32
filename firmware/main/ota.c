#include "ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fw_version.h"
#include "provision.h"
#include "psa/crypto.h"

/* Long enough to ride out a router reboot or bridge restart right after an update. */
#define OTA_ATTEMPTS 6 /* resumed with Range after a dropped link */
#define VERIFY_WINDOW_US (300LL * 1000 * 1000)

static const char *TAG = "ota";
extern const char ca_pem_start[] asm("_binary_ca_pem_start");
static esp_timer_handle_t s_verify;
static bool s_busy;
static int64_t s_failed_at; /* esp_timer us; a failed update waits 10 min before retrying */
static char s_sha[65], s_version[32];
static bool s_skip; /* the offered version already failed on this Desk */
static volatile bool s_quiet; /* ota_can_restart(), refreshed by the LVGL task */

void ota_set_quiet(bool quiet) { s_quiet = quiet; }

/* Quiet, and still quiet a full quiet_tick later: a touch in between is never missed. */
static void ota_wait_quiet(void)
{
    for (;;) {
        while (!s_quiet) vTaskDelay(pdMS_TO_TICKS(1000));
        vTaskDelay(pdMS_TO_TICKS(1500));
        if (s_quiet) return;
    }
}

static void verify_timeout(void *arg)
{
    (void)arg;
    ESP_LOGE(TAG, "no snapshot within 5 min on the new image: rolling back");
    esp_ota_mark_app_invalid_rollback_and_reboot();
}

void ota_boot_check(void)
{
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) != ESP_OK ||
        st != ESP_OTA_IMG_PENDING_VERIFY)
        return;
    const esp_timer_create_args_t args = {.callback = verify_timeout, .name = "ota_verify"};
    if (esp_timer_create(&args, &s_verify) == ESP_OK) esp_timer_start_once(s_verify, VERIFY_WINDOW_US);
    ESP_LOGW(TAG, "new image %s: waiting for a snapshot", esp_app_get_description()->version);
}

/* Writes otadata (flash): runs on the esp_timer task, whose stack is internal RAM. */
static void confirm_cb(void *arg)
{
    (void)arg;
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "image %s confirmed", esp_app_get_description()->version);
}

void ota_mark_good(void) /* called from the LVGL task: its stack is in PSRAM, no flash writes here */
{
    if (!s_verify) return;
    esp_timer_stop(s_verify);
    esp_timer_delete(s_verify);
    s_verify = NULL;
    static esp_timer_handle_t confirm;
    const esp_timer_create_args_t args = {.callback = confirm_cb, .name = "ota_ok"};
    if (confirm || esp_timer_create(&args, &confirm) == ESP_OK) esp_timer_start_once(confirm, 0);
}

/* Streamed into the update partition as it arrives, hashed on the way: no image-sized buffer,
 * so a full mascot cache (fragmented PSRAM) never blocks an update. The firmware port keeps a
 * slow response open; a dropped link resumes with Range. */
static bool download(const char *url, const char *auth, bool public_ca)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    esp_http_client_config_t cfg = {
        .url = url,
        .cert_pem = public_ca ? NULL : ca_pem_start,
        .crt_bundle_attach = public_ca ? esp_crt_bundle_attach : NULL,
        .timeout_ms = 20000,
        .buffer_size = 4096,
    };
    enum { CHUNK = 16384 };
    uint8_t *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    esp_ota_handle_t ota = 0;
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    bool begun = false, broken = false;
    int64_t len = 0, got = 0;
    int status = 0;
    const char *step = "connect";
    for (int attempt = 0; buf && part && !broken && attempt < OTA_ATTEMPTS && (!begun || got < len); attempt++) {
        if (attempt) {
            ESP_LOGW(TAG, "link dropped at %lld of %lld bytes: resuming", got, len);
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        esp_http_client_set_header(c, "Authorization", auth);
        char range[32];
        if (got) {
            snprintf(range, sizeof range, "bytes=%lld-", got);
            esp_http_client_set_header(c, "Range", range);
        }
        int64_t n = 0;
        if (esp_http_client_open(c, 0) == ESP_OK && (n = esp_http_client_fetch_headers(c)) > 0) {
            status = esp_http_client_get_status_code(c);
            if (!begun && status == 200 && n <= (int64_t)part->size) {
                len = n;
                step = "begin"; /* sectors are erased as they are written: no long stall up front */
                begun = psa_crypto_init() == PSA_SUCCESS && psa_hash_setup(&hash, PSA_ALG_SHA_256) == PSA_SUCCESS &&
                        esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) == ESP_OK;
                broken = !begun;
            } else if (!(begun && status == 206 && got + n == len)) {
                broken = true; /* not the image we were fetching */
            }
            if (!broken) step = "transfer";
            while (!broken && got < len) {
                int r = esp_http_client_read(c, (char *)buf, len - got > CHUNK ? CHUNK : (int)(len - got));
                if (r <= 0) break;
                broken = esp_ota_write(ota, buf, r) != ESP_OK || psa_hash_update(&hash, buf, r) != PSA_SUCCESS;
                if (!broken) got += r;
            }
        }
        esp_http_client_cleanup(c);
    }
    bool ok = begun && !broken && got == len;

    uint8_t digest[32];
    size_t dlen = 0;
    char hex[65] = {0};
    if (ok) {
        step = "sha256";
        ok = psa_hash_finish(&hash, digest, sizeof digest, &dlen) == PSA_SUCCESS;
        for (int i = 0; ok && i < 32; i++) sprintf(hex + 2 * i, "%02x", digest[i]);
        ok = ok && !strcmp(hex, s_sha);
    }
    if (ok) {
        step = "flash";
        ok = esp_ota_end(ota) == ESP_OK && esp_ota_set_boot_partition(part) == ESP_OK;
    } else if (begun) {
        esp_ota_abort(ota); /* a partial or wrong image never becomes bootable */
    }
    psa_hash_abort(&hash);
    if (!ok) ESP_LOGE(TAG, "failed at %s (%lld of %lld bytes, http %d)", step, got, len, status);
    heap_caps_free(buf);
    return ok;
}

static void ota_task(void *arg)
{
    (void)arg;
    char host[128] = {0}, token[256] = {0}, tls[8] = {0}, port[6] = {0};
    provision_get("bridge.host", host, sizeof host);
    provision_get("bridge.token", token, sizeof token);
    provision_get("bridge.tls", tls, sizeof tls);
    provision_get("bridge.port", port, sizeof port);
    bool public_ca = !strcmp(tls, "public");
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition(); /* flash read: internal stack */
    esp_app_desc_t desc = {0};
    esp_err_t derr = bad ? esp_ota_get_partition_description(bad, &desc) : ESP_ERR_NOT_FOUND;
    ESP_LOGI(TAG, "last invalid: %s %s (%s)", bad ? bad->label : "none", desc.version, esp_err_to_name(derr));
    if (derr == ESP_OK && !strcmp(desc.version, s_version)) {
        ESP_LOGW(TAG, "%s was rolled back here; not installing it again", s_version);
        s_skip = true;
        s_busy = false;
        vTaskDelete(NULL);
    }
    static char url[256], auth[270];
    /* Local: the bridge's firmware port 8767. Public: the tunnel's 443, routed by path. */
    snprintf(url, sizeof url, "https://%s:%s/fw/%s.bin", host, public_ca ? (port[0] ? port : "443") : "8767", s_sha);
    snprintf(auth, sizeof auth, "Bearer %s", token);
    while (!s_quiet) vTaskDelay(pdMS_TO_TICKS(1000)); /* the download (flash erase, Wi-Fi) waits until nobody uses the Desk */
    ESP_LOGI(TAG, "downloading %s", url);
    if (download(url, auth, public_ca)) {
        ESP_LOGI(TAG, "update installed: rebooting once the Desk is not in use");
        ota_wait_quiet(); /* never under the user's finger */
        esp_restart();
    }
    ESP_LOGE(TAG, "update failed; retrying in 10 min");
    s_failed_at = esp_timer_get_time();
    s_busy = false;
    vTaskDelete(NULL);
}

void ota_offer(const char *version, const char *sha256)
{
    if (s_busy || s_verify || strlen(sha256) != 64) return; /* never update an unconfirmed image */
    if (s_failed_at && esp_timer_get_time() - s_failed_at < 600LL * 1000 * 1000) return;
    if (!fw_version_newer(esp_app_get_description()->version, version)) return;
    if (s_skip && !strcmp(s_version, version)) return;
    s_skip = false;
    snprintf(s_sha, sizeof s_sha, "%s", sha256);
    snprintf(s_version, sizeof s_version, "%s", version);
    s_busy = true;
    ESP_LOGI(TAG, "firmware %s available (running %s)", version, esp_app_get_description()->version);
    if (xTaskCreate(ota_task, "ota", 8192, NULL, 4, NULL) != pdPASS) s_busy = false; /* flash writes: internal stack */
}
