#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backoff.h"
#include "timeutil.h"
#include "settings.h"
#include "wifi_switch.h"
#include "ws_frame.h"
#include "board.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_crt_bundle.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_websocket_client.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "provision.h"

#define BRIDGE_PORT 8765
#define MAX_FRAME (200 * 1024) /* one gfx-2 strip (16 x 64x64 RGB565A8) is 192 KB */
#define BIT_WIFI BIT0
#define BIT_DOWN BIT1

extern const char ca_pem_start[] asm("_binary_ca_pem_start");

static const char *TAG = "net";
static net_handlers_t s_h;
static EventGroupHandle_t s_ev;
static esp_websocket_client_handle_t s_ws;
static ws_asm_t s_asm; /* buf has MAX_FRAME + 1 bytes: room for the text NUL */
static volatile bool s_scan_pending;
static volatile int64_t s_up_since;
static esp_timer_handle_t s_reconnect;
static char s_auth[300];
static char s_uri[160];
static volatile bool s_was_up;
static volatile bool s_wifi_busy; /* a settings scan runs: no reconnect may abort it */
static QueueHandle_t s_out;  /* avatar/strip requests */
static QueueHandle_t s_taps; /* the owner's actions: sent first, in order */

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        if (id == WIFI_EVENT_STA_DISCONNECTED) {
            /* 201 no AP found (wrong SSID or 5 GHz only), 15/202/204 bad password */
            uint8_t reason = ((wifi_event_sta_disconnected_t *)data)->reason;
            ESP_LOGW(TAG, "wifi disconnected, reason %d", reason);
            static bool scanned;
            if (reason == WIFI_REASON_NO_AP_FOUND && !scanned) {
                scanned = true;
                s_scan_pending = true; /* the net task lists visible networks once */
            }
            xEventGroupClearBits(s_ev, BIT_WIFI);
            if (!s_wifi_busy) esp_timer_start_once(s_reconnect, 1000 * 1000); /* no blocking in the event task */
            return;
        }
        xEventGroupClearBits(s_ev, BIT_WIFI);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ESP_LOGI(TAG, "wifi up");
        xEventGroupSetBits(s_ev, BIT_WIFI);
    }
}

static void ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "bridge connected");
        s_was_up = true;
        s_up_since = esp_timer_get_time();
        char hello[256]; /* the real version (OTA offers) and memory: the bridge logs it for sizing */
        int hn = snprintf(hello, sizeof hello,
                          "{\"t\":\"hello\",\"fw\":\"%s\",\"w\":1024,\"h\":600,\"gfx\":2,\"rst\":%d,"
                          "\"psram_free\":%u,\"psram_big\":%u,\"int_free\":%u}",
                          esp_app_get_description()->version, (int)esp_reset_reason(),
                          (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        esp_websocket_client_send_text(s_ws, hello, hn, pdMS_TO_TICKS(2000));
        if (s_h.on_link) s_h.on_link(true);
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_ERROR:
    case WEBSOCKET_EVENT_CLOSED: /* a close from the bridge (restart) ends here, not in DISCONNECTED */
        if (s_h.on_link) s_h.on_link(false);
        xEventGroupSetBits(s_ev, BIT_DOWN);
        break;
    case WEBSOCKET_EVENT_DATA: {
        /* One frame larger than the client buffer arrives in several events with the
         * same opcode: a message starts only at offset 0 and ends at fin + last chunk. */
        bool start = (d->op_code == 0x1 || d->op_code == 0x2) && d->payload_offset == 0;
        bool last = d->fin && d->payload_offset + d->data_len >= d->payload_len;
        if (!start && d->op_code != 0x0 && d->op_code != 0x1 && d->op_code != 0x2) break;
        int r = ws_asm_feed(&s_asm, start ? d->op_code : 0, last, (const uint8_t *)d->data_ptr, d->data_len);
        if (r == WS_DROPPED) {
            ESP_LOGW(TAG, "message over %d bytes dropped", MAX_FRAME);
            static const char dropped[] = "{\"t\":\"dropped\"}";
            if (s_h.on_text) s_h.on_text(dropped, sizeof dropped - 1);
        } else if (r == WS_MSG_BINARY) {
            if (s_h.on_binary) s_h.on_binary(s_asm.buf, s_asm.len);
        } else if (r == WS_MSG_TEXT) {
            s_asm.buf[s_asm.len] = 0;
            if (s_h.on_text) s_h.on_text((const char *)s_asm.buf, s_asm.len);
        }
        break;
    }
    default:
        break;
    }
}

static void wifi_start(void)
{
    char ssid[33] = {0}, pass[65] = {0};
    provision_get("wifi.ssid", ssid, sizeof ssid);
    provision_get("wifi.pass", pass, sizeof pass);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    wifi_config_t wc = {0};
    memcpy(wc.sta.ssid, ssid, strlen(ssid));
    memcpy(wc.sta.password, pass, strlen(pass));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void log_scan(void)
{
    static wifi_ap_record_t aps[12];
    s_scan_pending = false;
    if (esp_wifi_scan_start(NULL, true) != ESP_OK) return;
    uint16_t n = sizeof aps / sizeof aps[0];
    esp_wifi_scan_get_ap_records(&n, aps);
    for (int i = 0; i < n; i++) ESP_LOGW(TAG, "seen: \"%s\" ch %d rssi %d", aps[i].ssid, aps[i].primary, aps[i].rssi);
}

static void wait_wifi(void)
{
    while (!(xEventGroupWaitBits(s_ev, BIT_WIFI, pdFALSE, pdTRUE, pdMS_TO_TICKS(2000)) & BIT_WIFI)) {
        if (s_scan_pending) log_scan();
    }
}

static void reconnect_cb(void *arg)
{
    (void)arg;
    if (!s_wifi_busy) esp_wifi_connect();
}

static void drain_out(void)
{
    char *out;
    while (xQueueReceive(s_taps, &out, 0) == pdTRUE) heap_caps_free(out);
    while (xQueueReceive(s_out, &out, 0) == pdTRUE) heap_caps_free(out);
}

static void net_task(void *arg)
{
    (void)arg;
    wait_wifi();
    char host[128] = {0}, token[256] = {0}, tls[8] = {0}, port[6] = {0};
    provision_get("bridge.host", host, sizeof host);
    provision_get("bridge.token", token, sizeof token);
    provision_get("bridge.tls", tls, sizeof tls);
    provision_get("bridge.port", port, sizeof port);
    if (!host[0] || !token[0]) { /* Wi-Fi still works (Configurações); the bridge comes by USB */
        ESP_LOGW(TAG, "bridge not provisioned: Wi-Fi only");
        vTaskDelete(NULL);
    }
    bool public_ca = !strcmp(tls, "public"); /* behind a tunnel: public certificate, hostname checked */
    int p = port[0] ? atoi(port) : public_ca ? 443 : BRIDGE_PORT;
    snprintf(s_uri, sizeof s_uri, "wss://%s:%d/", host, p);
    snprintf(s_auth, sizeof s_auth, "Authorization: Bearer %s\r\n", token);
    const esp_websocket_client_config_t cfg = {
        .uri = s_uri,
        .cert_pem = public_ca ? NULL : ca_pem_start,
        .crt_bundle_attach = public_ca ? esp_crt_bundle_attach : NULL,
        .headers = s_auth,
        .disable_auto_reconnect = true,
        .buffer_size = 4096,
        .network_timeout_ms = 10000,
        .ping_interval_sec = 20,
        .task_stack = 6144,
        .pingpong_timeout_sec = 30,
        .keep_alive_enable = true,
    };
    s_ws = esp_websocket_client_init(&cfg);
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event, NULL);
    uint32_t delay = 0;
    for (;;) {
        xEventGroupClearBits(s_ev, BIT_DOWN);
        ESP_LOGI(TAG, "connecting %s (internal free %u, largest %u)", s_uri,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        if (esp_websocket_client_start(s_ws) != ESP_OK) xEventGroupSetBits(s_ev, BIT_DOWN); /* straight to backoff */
        while (!(xEventGroupGetBits(s_ev) & BIT_DOWN)) {
            char *out = NULL; /* sends happen only here, never from the LVGL task */
            if (xQueueReceive(s_taps, &out, 0) == pdTRUE || xQueueReceive(s_out, &out, pdMS_TO_TICKS(100)) == pdTRUE) {
                /* The client holds its lock for a whole incoming frame (a 160 KB strip
                 * over software AES takes seconds): retry, but never past FRAME_TTL_MS. */
                uint32_t queued;
                memcpy(&queued, out, sizeof queued);
                const char *json = out + sizeof queued;
                while (esp_websocket_client_is_connected(s_ws) &&
                       !frame_stale(queued, (uint32_t)(esp_timer_get_time() / 1000)) &&
                       esp_websocket_client_send_text(s_ws, json, strlen(json), pdMS_TO_TICKS(1000)) < 0) {
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
                heap_caps_free(out);
            }
        }
        drain_out(); /* actions queued for a dead link are not replayed after reconnect */
        xEventGroupClearBits(s_ev, BIT_DOWN);
        esp_websocket_client_stop(s_ws);
        /* Reset the backoff only after a link that stayed up 30 s: a bridge that
         * accepts and then closes must not cause a TLS handshake every second. */
        if (s_was_up && esp_timer_get_time() - s_up_since >= 30 * 1000 * 1000) delay = 0;
        s_was_up = false;
        delay = backoff_next_ms(delay);
        ESP_LOGW(TAG, "bridge down; retry in %lu ms", (unsigned long)delay);
        vTaskDelay(pdMS_TO_TICKS(delay)); /* >= 1 s: after a CLOSED event the old client task is
                                           * still closing its transport; start() must not race it */
        wait_wifi();
    }
}

typedef struct {
    bool join;
    wifi_creds_t creds;
} wifi_req_t;
static QueueHandle_t s_wifi_req;

static void post_text(cJSON *o)
{
    char *j = cJSON_PrintUnformatted(o);
    if (j && s_h.on_text) s_h.on_text(j, strlen(j));
    cJSON_free(j);
    cJSON_Delete(o);
}

static bool wifi_connect_with(const wifi_creds_t *c)
{
    wifi_config_t wc = {0};
    memcpy(wc.sta.ssid, c->ssid, strlen(c->ssid));
    memcpy(wc.sta.password, c->pass, strlen(c->pass));
    /* set_config is refused while a connection attempt runs: stop it first, then apply and
     * connect. (Applying first left the wrong password in place and stranded the Desk.) */
    esp_timer_stop(s_reconnect);
    xEventGroupClearBits(s_ev, BIT_WIFI);
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) { /* connecting now would rejoin the old network and report success */
        ESP_LOGW(TAG, "wifi set_config: %s", esp_err_to_name(err));
        return false;
    }
    esp_wifi_connect();
    if (!(xEventGroupWaitBits(s_ev, BIT_WIFI, pdFALSE, pdTRUE, pdMS_TO_TICKS(15000)) & BIT_WIFI)) return false;
    wifi_ap_record_t ap; /* a late DHCP from the old network also sets BIT_WIFI */
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK && !strcmp((const char *)ap.ssid, c->ssid);
}

static void wifi_save(const wifi_creds_t *c)
{
    provision_set("wifi.ssid", c->ssid);
    provision_set("wifi.pass", c->pass);
    settings_set_text("wifi.ssid", c->ssid);
}

static void wifi_scan_post(void)
{
    static wifi_ap_record_t aps[20];
    uint16_t n = 0;
    bool offline = !(xEventGroupGetBits(s_ev) & BIT_WIFI);
    s_wifi_busy = true;
    if (offline) { /* a connect attempt every second refuses scans: pause it */
        esp_timer_stop(s_reconnect);
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (esp_wifi_scan_start(NULL, true) == ESP_OK) {
        n = sizeof aps / sizeof aps[0];
        esp_wifi_scan_get_ap_records(&n, aps);
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "_scan");
    cJSON *list = cJSON_AddArrayToObject(o, "aps");
    for (int i = 0; i < n; i++) { /* records come strongest first; keep the first of each name */
        if (!aps[i].ssid[0]) continue;
        bool dup = false;
        for (int k = 0; k < i && !dup; k++) dup = !strcmp((char *)aps[k].ssid, (char *)aps[i].ssid);
        if (dup) continue;
        cJSON *ap = cJSON_CreateObject();
        cJSON_AddStringToObject(ap, "ssid", (char *)aps[i].ssid);
        cJSON_AddNumberToObject(ap, "rssi", aps[i].rssi);
        cJSON_AddBoolToObject(ap, "lock", aps[i].authmode != WIFI_AUTH_OPEN);
        cJSON_AddItemToArray(list, ap);
    }
    s_wifi_busy = false; /* fresh check: the link may have dropped during the scan */
    if (!(xEventGroupGetBits(s_ev) & BIT_WIFI)) esp_wifi_connect();
    post_text(o);
}

static void wifi_ops_task(void *arg)
{
    (void)arg;
    wifi_req_t req;
    for (;;) {
        if (xQueueReceive(s_wifi_req, &req, portMAX_DELAY) != pdTRUE) continue;
        if (!req.join) {
            wifi_scan_post();
            continue;
        }
        wifi_creds_t old = {0};
        provision_get("wifi.ssid", old.ssid, sizeof old.ssid);
        provision_get("wifi.pass", old.pass, sizeof old.pass);
        bool ok = wifi_switch(&req.creds, &old, wifi_connect_with, wifi_save);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "t", "_wifi");
        cJSON_AddBoolToObject(o, "ok", ok);
        cJSON_AddStringToObject(o, "ssid", req.creds.ssid);
        post_text(o);
    }
}

void net_wifi_scan(void)
{
    wifi_req_t r = {.join = false};
    if (s_wifi_req) xQueueSend(s_wifi_req, &r, 0);
}

void net_wifi_join(const char *ssid, const char *pass)
{
    wifi_req_t r = {.join = true};
    snprintf(r.creds.ssid, sizeof r.creds.ssid, "%s", ssid);
    snprintf(r.creds.pass, sizeof r.creds.pass, "%s", pass);
    /* only pairs NVS will keep: joining with one it refuses strands the Desk at the next boot */
    bool valid = !provision_validate("wifi.ssid", ssid) && !provision_validate("wifi.pass", pass);
    if (valid && s_wifi_req && xQueueSend(s_wifi_req, &r, 0) == pdTRUE) return;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "_wifi");
    cJSON_AddBoolToObject(o, "ok", false);
    cJSON_AddStringToObject(o, "ssid", ssid);
    post_text(o);
}

void net_start(const net_handlers_t *h)
{
    s_h = *h;
    s_ev = xEventGroupCreate();
    s_asm = (ws_asm_t){.buf = heap_caps_malloc(MAX_FRAME + 1, MALLOC_CAP_SPIRAM), .cap = MAX_FRAME};
    s_out = xQueueCreate(16, sizeof(char *));
    s_taps = xQueueCreate(8, sizeof(char *));
    const esp_timer_create_args_t rt = {.callback = reconnect_cb, .name = "wifi_rc"};
    if (!s_asm.buf || !s_out || !s_taps || esp_timer_create(&rt, &s_reconnect) != ESP_OK) {
        ESP_LOGE(TAG, "net buffers");
        return;
    }
    wifi_start();
    /* Above the websocket task (5): when it releases the client lock between reads,
     * the sender gets it instead of being starved during avatar/strip bursts. */
    xTaskCreateWithCaps(net_task, "net", 6144, NULL, 6, NULL, MALLOC_CAP_SPIRAM);
    s_wifi_req = xQueueCreate(2, sizeof(wifi_req_t));
    xTaskCreate(wifi_ops_task, "wifi_ops", 4096, NULL, 4, NULL); /* internal stack: it writes NVS */
}

static bool enqueue(const char *json, bool tap)
{
    QueueHandle_t q = tap ? s_taps : s_out; /* taps never wait behind avatar/strip requests */
    if (!q || !s_ws || !esp_websocket_client_is_connected(s_ws)) return false;
    size_t n = strlen(json) + 1;
    char *copy = heap_caps_malloc(sizeof(uint32_t) + n, MALLOC_CAP_SPIRAM); /* [queued ms][json] */
    if (!copy) return false;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    memcpy(copy, &now, sizeof now);
    memcpy(copy + sizeof now, json, n);
    if (xQueueSend(q, &copy, 0) != pdTRUE) {
        heap_caps_free(copy);
        return false;
    }
    return true;
}

bool net_enqueue_json(const char *json) { return enqueue(json, true); }
bool net_enqueue_background(const char *json) { return enqueue(json, false); }
