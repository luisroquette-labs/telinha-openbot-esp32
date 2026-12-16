#include <stdio.h>
#include <string.h>

#include "anim_cache.h"
#include "avatar_cache.h"
#include "board.h"
#include "cJSON.h"
#include "desk_model.h"
#include "diag.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "fw_version.h"
#include "inbox.h"
#include "net.h"
#include "nvs_flash.h"
#include "ota.h"
#include "provision.h"
#include "settings.h"
#include "ui_settings.h"
#include "ui.h"

static const char *TAG = "desk";
static desk_model_t s_next EXT_RAM_BSS_ATTR;
static bool s_have_model;
static int64_t s_clock_base, s_clock_mono; /* bridge epoch at a local monotonic instant (s) */

static bool s_clock_live; /* a tick arrived: the clock is the bridge's current time */

bool desk_clock_live(void) { return s_clock_live; }

static void set_clock(int64_t bridge_now);

/* A snapshot's "now" is when its content last changed: a resent one (hello) can be hours
 * old. It may start the clock, but never turn a live clock back (night would read as day). */
static void snapshot_clock(int64_t bridge_now)
{
    if (!s_clock_live || bridge_now > desk_now()) set_clock(bridge_now);
}

static void set_clock(int64_t bridge_now)
{
    if (!bridge_now) return;
    s_clock_base = bridge_now;
    s_clock_mono = esp_timer_get_time() / 1000000;
}

int64_t desk_now(void)
{
    return s_clock_base ? s_clock_base + esp_timer_get_time() / 1000000 - s_clock_mono : 0;
}

/* The binary frame that follows an {"t":"avatar"} or {"t":"anim"} header. */
static struct {
    char sha[9], state[12];
    bool anim;
} s_expect;

static bool send_obj_as(cJSON *o, bool background)
{
    char *s = cJSON_PrintUnformatted(o);
    bool ok = s && (background ? net_enqueue_background(s) : net_enqueue_json(s));
    cJSON_free(s);
    cJSON_Delete(o);
    return ok;
}

static bool send_obj(cJSON *o) { return send_obj_as(o, false); }

bool desk_send_decision(const char *item_id, bool accept)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "respond");
    cJSON_AddStringToObject(o, "pending", item_id);
    cJSON_AddStringToObject(o, "decision", accept ? "accept" : "decline");
    return send_obj(o);
}

bool desk_send_answer(const char *item_id, const desk_item_t *item, const bool chosen[][4])
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "answer");
    cJSON_AddStringToObject(o, "item", item_id);
    cJSON *answers = cJSON_AddObjectToObject(o, "answers");
    for (int q = 0; q < item->n_questions; q++) {
        cJSON *list = cJSON_AddArrayToObject(answers, item->questions[q].id);
        for (int k = 0; k < item->questions[q].n_options; k++) {
            if (chosen[q][k]) cJSON_AddItemToArray(list, cJSON_CreateNumber(k)); /* v3: option index */
        }
    }
    return send_obj(o);
}

bool desk_send_reply(const char *agent_id, const char *text)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "reply");
    cJSON_AddStringToObject(o, "agent", agent_id);
    cJSON_AddStringToObject(o, "text", text);
    return send_obj(o);
}

bool desk_request_chat(const char *agent_id)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "open");
    cJSON_AddStringToObject(o, "agent", agent_id);
    return send_obj(o);
}

bool desk_request_avatar(const char *sha)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "need");
    cJSON_AddStringToObject(o, "sha", sha);
    return send_obj_as(o, true);
}

bool desk_request_anim(const char *sha, const char *state)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "t", "need_anim");
    cJSON_AddStringToObject(o, "sha", sha);
    cJSON_AddStringToObject(o, "state", state);
    return send_obj_as(o, true);
}

static void handle_text(const char *json)
{
    cJSON *msg = cJSON_Parse(json);
    const cJSON *t = cJSON_GetObjectItem(msg, "t");
    const char *kind = cJSON_IsString(t) ? t->valuestring : "";
#ifdef DESK_TEST_NO_SNAPSHOT /* rollback test: an image that never confirms itself */
    if (!strcmp(kind, "snapshot")) kind = "";
#endif
    if (!strcmp(kind, "snapshot")) {
        if (desk_model_from_json(msg, &s_next)) {
            snapshot_clock(s_next.now);
            ESP_LOGI(TAG, "snapshot rev %lu: %d agents, %d need you", (unsigned long)s_next.rev, s_next.n_agents,
                     s_next.n_items);
            s_have_model = true;
            ui_render(&s_next);
            ota_mark_good();
            const cJSON *fw = cJSON_GetObjectItem(msg, "fw");
            const cJSON *ver = cJSON_GetObjectItem(fw, "version"), *sha = cJSON_GetObjectItem(fw, "sha256");
            if (cJSON_IsString(ver) && cJSON_IsString(sha)) ota_offer(ver->valuestring, sha->valuestring);
        }
    } else if (!strcmp(kind, "avatar") || !strcmp(kind, "anim")) {
        const cJSON *sha = cJSON_GetObjectItem(msg, "sha"), *state = cJSON_GetObjectItem(msg, "state");
        if (cJSON_IsString(sha)) {
            snprintf(s_expect.sha, sizeof s_expect.sha, "%s", sha->valuestring);
            snprintf(s_expect.state, sizeof s_expect.state, "%s", cJSON_IsString(state) ? state->valuestring : "");
            s_expect.anim = !strcmp(kind, "anim");
        }
    } else if (!strcmp(kind, "ack")) {
        const cJSON *id = cJSON_GetObjectItem(msg, "item");
        if (!cJSON_IsString(id)) id = cJSON_GetObjectItem(msg, "pending");
        if (cJSON_IsString(id)) ui_ack(id->valuestring, cJSON_IsTrue(cJSON_GetObjectItem(msg, "ok")));
    } else if (!strcmp(kind, "_link")) {
        bool up = cJSON_IsTrue(cJSON_GetObjectItem(msg, "up"));
        ui_link(up);
        if (!s_have_model) ui_status(up ? "Conectando…" : "Sem conexão"); /* waiting for the first snapshot */
    } else if (!strcmp(kind, "chat")) {
        static desk_chat_t chat EXT_RAM_BSS_ATTR;
        if (desk_chat_parse(json, &chat)) ui_sheet_chat(&chat);
    } else if (!strcmp(kind, "_scan")) {
        ui_settings_scan(msg);
    } else if (!strcmp(kind, "_wifi")) {
        const cJSON *ssid = cJSON_GetObjectItem(msg, "ssid");
        ESP_LOGI(TAG, "wifi join %s ok=%d", cJSON_IsString(ssid) ? ssid->valuestring : "", cJSON_IsTrue(cJSON_GetObjectItem(msg, "ok")));
        ui_settings_wifi(cJSON_IsTrue(cJSON_GetObjectItem(msg, "ok")), cJSON_IsString(ssid) ? ssid->valuestring : "");
    } else if (!strcmp(kind, "render_failed")) {
        const cJSON *sha = cJSON_GetObjectItem(msg, "sha"), *state = cJSON_GetObjectItem(msg, "state");
        if (cJSON_IsString(sha)) ui_render_failed(sha->valuestring, cJSON_IsString(state) ? state->valuestring : "");
    } else if (!strcmp(kind, "tick")) {
        const cJSON *now = cJSON_GetObjectItem(msg, "now");
        if (cJSON_IsNumber(now)) {
            set_clock((int64_t)now->valuedouble);
            s_clock_live = true;
        }
        ui_bridge_alive();
    } else if (!strcmp(kind, "status")) {
        const cJSON *st = cJSON_GetObjectItem(msg, "state"), *detail = cJSON_GetObjectItem(msg, "detail");
        ui_status_banner(cJSON_IsString(st) && !strcmp(st->valuestring, "degraded"),
                         cJSON_IsString(detail) ? detail->valuestring : "");
    } else if (!strcmp(kind, "dropped")) {
        s_expect.sha[0] = 0;
    }
    cJSON_Delete(msg);
}

static void handle_binary(const uint8_t *data, size_t len)
{
    if (s_expect.sha[0]) {
        if (s_expect.anim) {
            if (anim_cache_put(s_expect.sha, s_expect.state, data, len) == 0) ui_anim_ready(s_expect.sha, s_expect.state);
            else ui_render_failed(s_expect.sha, s_expect.state); /* every slot pinned: ask again later */
        } else if (avatar_cache_put(s_expect.sha, data, len) == 0) {
            ui_avatar_ready(s_expect.sha);
        } else {
            ui_render_failed(s_expect.sha, "");
        }
    }
    s_expect.sha[0] = 0;
}

/* Updates download and reboot only while nobody uses the Desk. */
static void quiet_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t idle = board_touch_idle_ms(); /* a new item wakes the screen but is not someone using it */
    bool draft = ui_sheet_has_draft() && idle < 30u * 60 * 1000; /* a fresh draft would die with the reboot */
    ota_set_quiet(ota_can_restart(idle, ui_sheet_busy() || ui_settings_visible() || draft, ui_screen_off()));
}

/* Runs on the LVGL task: the only place that touches the model and the UI. */
static void drain_inbox(lv_timer_t *t)
{
    (void)t;
    inbox_msg_t m;
    for (int i = 0; i < 4 && inbox_next(&m); i++) {
        if (m.after_drop) s_expect.sha[0] = 0; /* the header this binary would pair with may be gone */
        if (m.kind == INBOX_BINARY) handle_binary(m.data, m.len);
        else handle_text((const char *)m.data);
        inbox_free(&m);
    }
}

/* Websocket task callbacks: copy and hand off, never block on the UI. */
static void on_text(const char *json, size_t len) { inbox_post_text(json, len); }
static void on_binary(const uint8_t *data, size_t len) { inbox_post_binary(data, len); }
static void on_link(bool up)
{
    const char *j = up ? "{\"t\":\"_link\",\"up\":true}" : "{\"t\":\"_link\",\"up\":false}";
    inbox_post_text(j, strlen(j));
}

static void *psram_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    diag_boot();
    inbox_init();
    ota_boot_check();
    settings_load();
    cJSON_Hooks hooks = {.malloc_fn = psram_malloc, .free_fn = heap_caps_free};
    cJSON_InitHooks(&hooks);
    lv_display_t *disp;
    lv_indev_t *touch;
    ESP_ERROR_CHECK(board_start(&disp, &touch));
    bool ready = provision_ready();
    board_lock(-1);
    ui_init();
    /* any reboot but a power-on (OTA, crash, brownout) may happen at night: start dark */
    bool dark = esp_reset_reason() != ESP_RST_POWERON && settings_get("ui.sleep", true);
    if (dark) ui_boot_dark();
    ui_status(ready ? "Conectando…" : "Configurar Wi-Fi");
    lv_timer_create(drain_inbox, 20, NULL);
    lv_timer_create(quiet_tick, 1000, NULL);
    board_unlock();
    if (!dark) board_backlight(true);
    provision_console_start();
    net_start(&(net_handlers_t){.on_text = on_text, .on_binary = on_binary, .on_link = on_link});
}
