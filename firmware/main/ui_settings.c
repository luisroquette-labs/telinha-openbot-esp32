/* Configurações, after the iPhone app's settings sheet: grouped #212121 blocks with inset
 * separators. Desk-only preferences (settings.c) and Wi-Fi (net_wifi_*). */
#include "ui_settings.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "diag.h"
#include "esp_app_desc.h"
#include "kb_ptbr.h"
#include "net.h"
#include "provision.h"
#include "settings.h"
#include "ui_tokens.h"

#define ROW 60
#define SIDE 32
#define GROUP_W (BOARD_W - 2 * SIDE)

static lv_obj_t *s_root, *s_body, *s_wifi_list, *s_pass, *s_kb, *s_wifi_note, *s_join_btn;
static char s_join_ssid[33];
static bool s_joining; /* a Wi-Fi join runs: its result must find the screen */

static lv_obj_t *plain(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_obj_t *group(lv_obj_t *p, const char *caption)
{
    if (caption) {
        lv_obj_t *c = label(p, &inter_17, T_SUPPORT, caption);
        lv_obj_set_style_margin_left(c, 16, 0);
        lv_obj_set_style_margin_top(c, 18, 0);
    }
    lv_obj_t *g = plain(p);
    lv_obj_set_size(g, GROUP_W, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(g, 16, 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(g, lv_color_hex(T_SURFACE), 0);
    lv_obj_set_style_clip_corner(g, true, 0);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
    return g;
}

static lv_obj_t *row(lv_obj_t *g, const char *title, const char *value, lv_event_cb_t cb, void *data)
{
    if (lv_obj_get_child_count(g)) { /* inset hairline between rows */
        lv_obj_t *sep = plain(g);
        lv_obj_set_size(sep, GROUP_W - 20, 1);
        lv_obj_set_style_margin_left(sep, 20, 0);
        lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(sep, lv_color_hex(T_SEPARATOR), 0);
    }
    lv_obj_t *r = plain(g);
    lv_obj_set_size(r, GROUP_W, ROW);
    lv_obj_t *t = label(r, &inter_20_medium, T_TEXT, title);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 20, 0);
    if (value) {
        lv_obj_t *v = label(r, &inter_17, T_SUPPORT, value);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, cb ? -44 : -20, 0);
    }
    if (cb) {
        lv_obj_t *chev = label(r, &inter_20_medium, T_DIM, LV_SYMBOL_RIGHT);
        lv_obj_align(chev, LV_ALIGN_RIGHT_MID, -20, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(r, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, data);
    }
    return r;
}

static void on_toggle(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    settings_set(lv_event_get_user_data(e), lv_obj_has_state(sw, LV_STATE_CHECKED));
}

static void toggle_row(lv_obj_t *g, const char *title, const char *key)
{
    lv_obj_t *r = row(g, title, NULL, NULL, NULL);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 64, 34);
    lv_obj_set_style_bg_color(sw, lv_color_hex(T_CONTROL_ACTIVE), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(T_SUCCESS), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -20, 0);
    if (settings_get(key, true)) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, on_toggle, LV_EVENT_VALUE_CHANGED, (void *)key);
}

static void header(const char *title, const char *button, lv_event_cb_t cb)
{
    lv_obj_t *t = label(s_root, &inter_34_bold, T_TEXT, title);
    lv_obj_set_pos(t, SIDE + 16, 22);
    lv_obj_t *b = plain(s_root);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(T_SURFACE), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(b, &inter_20_semibold, T_TEXT, button));
    lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -SIDE, 20);
}

static void fresh(const char *title, const char *button, lv_event_cb_t cb)
{
    if (s_kb) lv_obj_delete(s_kb);
    s_kb = s_pass = s_wifi_list = s_wifi_note = s_join_btn = NULL;
    lv_obj_clean(s_root);
    header(title, button, cb);
    s_body = plain(s_root);
    lv_obj_set_pos(s_body, SIDE, 84);
    lv_obj_set_size(s_body, GROUP_W, BOARD_H - 84);
    lv_obj_add_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_body, LV_DIR_VER);
    lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_body, 8, 0);
    lv_obj_set_style_pad_bottom(s_body, 24, 0);
}

static void on_done(lv_event_t *e)
{
    (void)e;
    ui_settings_close();
}

static void show_main(void);

static void on_clear_crash(lv_event_t *e) /* the owner read it: forget it */
{
    (void)e;
    diag_clear();
    show_main();
}

static void show_main(void);
static void on_back(lv_event_t *e)
{
    (void)e;
    show_main();
}

static void on_wifi(lv_event_t *e);

static void show_main(void)
{
    fresh("Configurações", "Concluído", on_done);
    lv_obj_t *g = group(s_body, "Tela");
    toggle_row(g, "Modo noturno das 22h às 7h", "ui.night");
    toggle_row(g, "Apagar quando nada espera você", "ui.sleep");
    g = group(s_body, "Conexão");
    row(g, "Wi-Fi", settings_text("wifi.ssid"), on_wifi, NULL);
    row(g, "Servidor", settings_text("bridge.host"), NULL, NULL);
    g = group(s_body, "Sobre");
    row(g, "Versão", esp_app_get_description()->version, NULL, NULL);
    if (diag_last()[0]) { /* the backtrace is long: wrapped under its row */
        row(g, "Última queda", "Limpar", on_clear_crash, NULL);
        lv_obj_t *d = label(g, &inter_17, T_SUPPORT, diag_last());
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(d, GROUP_W - 40);
        lv_obj_set_style_margin_left(d, 20, 0);
        lv_obj_set_style_margin_bottom(d, 16, 0);
    }
}

static void on_join(lv_event_t *e)
{
    (void)e;
    if (!s_pass || !s_join_ssid[0] || s_joining) return;
    lv_label_set_text(s_wifi_note, "Conectando…");
    s_joining = true;
    lv_obj_add_state(s_join_btn, LV_STATE_DISABLED);
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    net_wifi_join(s_join_ssid, lv_textarea_get_text(s_pass));
}

static void on_kb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        const char *k = lv_buttonmatrix_get_button_text(s_kb, lv_buttonmatrix_get_selected_button(s_kb));
        if (k && !strcmp(k, KB_ACCENT_KEY)) lv_keyboard_set_mode(s_kb, LV_KEYBOARD_MODE_USER_1);
        else lv_keyboard_def_event_cb(e);
    } else if (code == LV_EVENT_READY) {
        on_join(e);
    } else if (code == LV_EVENT_CANCEL) {
        lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_pass_tap(lv_event_t *e)
{
    (void)e;
    if (s_kb && !s_joining) lv_obj_remove_flag(s_kb, LV_OBJ_FLAG_HIDDEN); /* no second join while one runs */
}

static void on_pick(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_current_target(e);
    snprintf(s_join_ssid, sizeof s_join_ssid, "%s", lv_label_get_text(lv_obj_get_child(r, 0)));
    fresh("Wi-Fi", "Voltar", on_back);
    lv_obj_t *g = group(s_body, s_join_ssid);
    lv_obj_t *box = plain(g);
    lv_obj_set_size(box, GROUP_W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(box, 16, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(box, 12, 0);
    s_pass = lv_textarea_create(box);
    lv_textarea_set_one_line(s_pass, true);
    lv_textarea_set_password_mode(s_pass, true);
    lv_textarea_set_max_length(s_pass, 64); /* a passphrase (8-63) or the 64-hex key */
    lv_textarea_set_placeholder_text(s_pass, "Senha");
    lv_obj_set_flex_grow(s_pass, 1);
    lv_obj_set_style_text_font(s_pass, &inter_20_medium, 0);
    lv_obj_set_style_bg_color(s_pass, lv_color_hex(T_SHEET), 0);
    lv_obj_set_style_text_color(s_pass, lv_color_hex(T_TEXT), 0);
    lv_obj_set_style_border_color(s_pass, lv_color_hex(T_SEPARATOR), 0);
    lv_obj_add_event_cb(s_pass, on_pass_tap, LV_EVENT_CLICKED, NULL); /* retype after a wrong password */
    s_join_btn = plain(box);
    lv_obj_set_size(s_join_btn, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_pad_hor(s_join_btn, 20, 0);
    lv_obj_set_style_radius(s_join_btn, 12, 0);
    lv_obj_set_style_bg_opa(s_join_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_join_btn, lv_color_hex(T_PRIMARY_BTN), 0);
    lv_obj_set_style_opa(s_join_btn, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_add_flag(s_join_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_join_btn, on_join, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(s_join_btn, &inter_20_semibold, T_PRIMARY_BTN_TEXT, "Conectar"));
    s_wifi_note = label(s_body, &inter_17, T_SUPPORT, "A rede atual continua até a nova conectar.");
    s_kb = lv_keyboard_create(lv_layer_top());
    lv_obj_set_size(s_kb, BOARD_W, 260);
    lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(s_kb, &inter_20_medium, 0);
    lv_obj_set_style_bg_color(s_kb, lv_color_hex(T_FRAME), 0);
    lv_obj_set_style_bg_color(s_kb, lv_color_hex(T_CONTROL_ACTIVE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_kb, lv_color_hex(T_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_radius(s_kb, 8, LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_kb, 0, LV_PART_ITEMS);
    lv_keyboard_set_map(s_kb, LV_KEYBOARD_MODE_TEXT_LOWER, kb_ptbr_lower.map, kb_ptbr_lower.ctrl);
    lv_keyboard_set_map(s_kb, LV_KEYBOARD_MODE_TEXT_UPPER, kb_ptbr_upper.map, kb_ptbr_upper.ctrl);
    lv_keyboard_set_map(s_kb, LV_KEYBOARD_MODE_USER_1, kb_ptbr_accent.map, kb_ptbr_accent.ctrl);
    lv_obj_remove_event_cb(s_kb, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(s_kb, on_kb, LV_EVENT_ALL, NULL);
    lv_keyboard_set_textarea(s_kb, s_pass);
}

static void on_wifi(lv_event_t *e)
{
    (void)e;
    fresh("Wi-Fi", "Voltar", on_back);
    s_wifi_list = group(s_body, "Redes por perto");
    row(s_wifi_list, "Procurando redes…", NULL, NULL, NULL);
    net_wifi_scan();
}

void ui_settings_scan(const cJSON *msg)
{
    if (!s_wifi_list) return;
    lv_obj_clean(s_wifi_list);
    const cJSON *ap;
    cJSON_ArrayForEach(ap, cJSON_GetObjectItem(msg, "aps"))
    {
        const cJSON *ssid = cJSON_GetObjectItem(ap, "ssid"), *rssi = cJSON_GetObjectItem(ap, "rssi");
        if (!cJSON_IsString(ssid) || provision_validate("wifi.ssid", ssid->valuestring)) continue;
        int r = cJSON_IsNumber(rssi) ? rssi->valueint : -90;
        const char *bars = r > -55 ? "Sinal forte" : r > -70 ? "Sinal bom" : "Sinal fraco";
        row(s_wifi_list, ssid->valuestring, bars, on_pick, NULL);
    }
    if (!lv_obj_get_child_count(s_wifi_list)) row(s_wifi_list, "Nenhuma rede encontrada", NULL, NULL, NULL);
}

void ui_settings_wifi(bool ok, const char *ssid)
{
    s_joining = false;
    if (!s_wifi_note) return;
    char t[96];
    if (ok) snprintf(t, sizeof t, "Conectado a %s.", ssid);
    else snprintf(t, sizeof t, "Não conectou a %s. Confira a senha; a rede anterior foi mantida.", ssid);
    lv_label_set_text(s_wifi_note, t);
    lv_obj_set_style_text_color(s_wifi_note, lv_color_hex(ok ? T_SUCCESS : T_WARNING), 0);
    if (s_join_btn) lv_obj_remove_state(s_join_btn, LV_STATE_DISABLED);
}

void ui_settings_open(void)
{
    if (s_root) return;
    s_root = plain(lv_layer_top());
    lv_obj_set_size(s_root, BOARD_W, BOARD_H);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(T_SHEET), 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    show_main();
}

bool ui_settings_visible(void) { return s_root != NULL; }

void ui_settings_idle(void)
{
    if (s_root && !s_joining) ui_settings_close(); /* left open, it would hold updates forever */
}

void ui_settings_close(void)
{
    if (s_kb) lv_obj_delete(s_kb);
    if (s_root) lv_obj_delete(s_root);
    s_root = s_body = s_wifi_list = s_pass = s_kb = s_wifi_note = s_join_btn = NULL;
}

void ui_settings_open_wifi(void)
{
    ui_settings_open();
    on_wifi(NULL);
}
