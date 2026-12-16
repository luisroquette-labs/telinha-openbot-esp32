/* The chat panel (right quarter of the screen, iPhone-style): the selected agent's last
 * messages, and below them what it waits on, in OpenBot's approval-card language
 * (ConversationPrompts.tsx, pt/prompt.ts): approval -> [Negar] [Permitir]; question ->
 * options (+ [Enviar] for multi-select); otherwise quick replies and [Escrever…]. */
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "drafts.h"
#include "esp_attr.h"
#include "idset.h"
#include "kb_ptbr.h"
#include "ui_strings.h"
#include "timeutil.h"
#include "panel_logic.h"
#include "settings.h"
#include "ui.h"
#include "ui_layout.h"
#include "ui_tokens.h"

#define PANEL_X s_panel_x /* the owner drags the divider (ui.panel) */
#define PANEL_W (BOARD_W - PANEL_X)
static int s_panel_x; /* 0 until read from settings (loaded in app_main, before the UI) */
static lv_obj_t *s_grip, *s_hint;

int ui_panel_x(void)
{
    if (!s_panel_x) s_panel_x = ui_panel_x_from_units(settings_get_u8("ui.panel", 0));
    return s_panel_x;
}
#define BTN_H 56
#define KB_H 260

static lv_obj_t *s_panel, *s_dim, *s_note, *s_send, *s_actions, *s_kb, *s_ta, *s_card, *s_msgs;
static bool s_has_item; /* false: the agent's conversation without a pending item */
static uint32_t s_own_color;
static char s_id[128], s_agent[64];
static desk_item_t s_item;
static bool s_chosen[DESK_MAX_QUESTIONS][DESK_MAX_OPTIONS];
static lv_obj_t *s_opt_btn[DESK_MAX_QUESTIONS][DESK_MAX_OPTIONS];
static idset_t s_dismissed; /* "Mais tarde": hidden until the item is gone or replaced */

static bool s_waiting;
static uint32_t s_sent_ms;
static drafts_t s_drafts EXT_RAM_BSS_ATTR; /* half-typed replies and typed replies on their way */
static bool s_sent_typed;                   /* the send awaiting its ack is the typed text */
static bool s_sent_quick;                   /* ... or a quick reply */
static bool s_reflow_pending;               /* resized while a send waited: rebuild after its ack */
#define REPLIED_MAX 4
static struct { /* the reply item a sent reply answers, by agent: dismissed on its ok even after a switch */
    char agent[64], item[128];
} s_replied[REPLIED_MAX];
static int s_replied_next;

static void replied_track(void)
{
    if (!s_has_item || s_item.kind != DESK_REPLY) return;
    int k = -1;
    for (int i = 0; i < REPLIED_MAX && k < 0; i++)
        if (!strcmp(s_replied[i].agent, s_agent)) k = i;
    if (k < 0) k = s_replied_next++ % REPLIED_MAX;
    snprintf(s_replied[k].agent, sizeof s_replied[k].agent, "%s", s_agent);
    snprintf(s_replied[k].item, sizeof s_replied[k].item, "%s", s_id);
}

static void replied_ack(const char *agent, bool ok)
{
    for (int i = 0; i < REPLIED_MAX; i++) {
        if (!s_replied[i].agent[0] || strcmp(s_replied[i].agent, agent)) continue;
        if (ok) ui_dismiss(s_replied[i].item); /* returns if the agent answers again */
        s_replied[i].agent[0] = 0;
    }
}

#define DECISIONS_MAX 4
static struct {                             /* decisions/answers on their way, told even after a switch */
    char id[128], agent[64];
    uint32_t ms;
    bool on;
} s_decisions[DECISIONS_MAX];
static void drafts_watch(lv_timer_t *t);
static bool s_chat_in;          /* the conversation arrived for this panel */
static uint32_t s_chat_ask_ms;  /* last {"t":"open"} */
static lv_timer_t *s_ack_timer;

static const char *QUICK[] = {"Pode seguir", "Explique melhor", "Vejo no computador"};

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, uint32_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT); /* grows for an option that wraps */
    lv_obj_set_style_min_height(b, BTN_H, 0);
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_set_style_pad_ver(b, 10, 0);
    lv_obj_set_style_radius(b, R_BLOCK, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? T_PRIMARY_BTN : T_CONTROL_ACTIVE), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(T_LILAC), LV_STATE_CHECKED);
    lv_obj_set_style_opa(b, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? T_TEXT_2 : T_RAISED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = label(b, &inter_20_semibold, primary ? T_PRIMARY_BTN_TEXT : T_TEXT, text);
    lv_obj_set_style_text_color(l, lv_color_hex(T_PRIMARY_BTN_TEXT), LV_STATE_CHECKED);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); /* the panel is 256 px: long options wrap */
    lv_obj_set_style_max_width(l, LV_PCT(100), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return b;
}

bool ui_dismissed(const char *id)
{
    return idset_has(&s_dismissed, id);
}

void ui_dismiss(const char *id)
{
    idset_add(&s_dismissed, id);
    ui_invalidate();
}

bool ui_sheet_open(const char *id)
{
    return s_dim && (!id || (s_has_item && !strcmp(id, s_id)));
}

const char *ui_sheet_agent(void)
{
    return s_dim ? s_agent : NULL;
}

const char *ui_sheet_item(void)
{
    return s_dim && s_has_item ? s_id : "";
}

void ui_panel_dim(bool dim)
{
    if (s_panel) lv_obj_set_style_opa(s_panel, dim ? LV_OPA_50 : LV_OPA_COVER, 0);
}

static void place_panel(void) /* panel, grip and hint at s_panel_x */
{
    lv_obj_set_pos(s_panel, PANEL_X, 0);
    lv_obj_set_size(s_panel, PANEL_W, BOARD_H);
    lv_obj_set_pos(s_grip, PANEL_X - 18, 0);
    if (s_hint) lv_obj_set_width(s_hint, PANEL_W - 48);
}

/* The divider: press, hold and drag sideways to give the chat more or less room. The panel
 * follows the finger; the list (a full rebuild) and the open conversation reflow on release. */
static void on_grip(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSING) {
        int x = ui_panel_x_for(p.x);
        if (x == s_panel_x) return;
        s_panel_x = x;
        place_panel();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        settings_set_u8("ui.panel", (uint8_t)ui_panel_units(s_panel_x));
        ui_panel_moved();     /* ui.c: list width */
        ui_sheet_reflow();    /* bubbles and buttons at the new width */
    }
}

void ui_panel_init(void)
{
    ui_panel_x(); /* the list may have read it first */
    s_panel = plain(lv_layer_top()); /* above the list: list rebuilds never touch it */
    lv_timer_create(drafts_watch, 1000, NULL);
    s_grip = plain(lv_layer_top()); /* 36 px wide touch strip over the divider */
    lv_obj_set_size(s_grip, 36, BOARD_H);
    lv_obj_add_flag(s_grip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_grip, on_grip, LV_EVENT_ALL, NULL);
    lv_obj_t *pill = plain(s_grip); /* the visible handle, mid-height */
    lv_obj_set_size(pill, 6, 56);
    lv_obj_set_style_radius(pill, 3, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(T_SEPARATOR), 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(T_TEXT_2), LV_STATE_PRESSED);
    lv_obj_add_flag(pill, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_center(pill);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(T_SURFACE), 0);
    lv_obj_set_style_border_side(s_panel, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(s_panel, 1, 0);
    lv_obj_set_style_border_color(s_panel, lv_color_hex(T_SEPARATOR), 0);
    lv_obj_t *hint = s_hint = label(s_panel, &inter_17, T_SUPPORT, "Toque num agente para ver a conversa");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    place_panel();
    lv_obj_center(hint);
    lv_obj_move_foreground(s_grip);
}

static void sent(bool ok);

static void ack_watch(lv_timer_t *t)
{
    (void)t;
    if (s_waiting && sheet_ack_expired(s_sent_ms, lv_tick_get())) sent(false);
    if (s_reflow_pending && !s_waiting) {
        ui_sheet_reflow();
        return; /* the panel was rebuilt: this timer belonged to the old one */
    }
    if (!s_chat_in && lv_tick_elaps(s_chat_ask_ms) >= 4000) { /* lost, or asked while offline */
        s_chat_ask_ms = lv_tick_get();
        desk_request_chat(s_agent);
    }
}

void ui_sheet_close(void)
{
    if (s_ta) drafts_put(&s_drafts, s_agent, lv_textarea_get_text(s_ta)); /* kept while it is on its way */
    if (s_ack_timer) lv_timer_delete(s_ack_timer);
    s_ack_timer = NULL;
    s_waiting = false;
    s_sent_typed = s_sent_quick = false; /* the next panel's ack must not wipe its own text */
    if (s_kb) lv_obj_delete(s_kb);
    if (s_dim) lv_obj_delete(s_dim);
    s_dim = s_note = s_send = s_actions = s_kb = s_ta = s_card = s_msgs = NULL;
    s_id[0] = 0;
    s_has_item = false;
}

static void busy(const char *note)
{
    s_waiting = true;
    s_sent_typed = s_sent_quick = false; /* the reply paths set theirs right after */
    s_sent_ms = lv_tick_get();
    if (s_actions) lv_obj_add_state(s_actions, LV_STATE_DISABLED);
    if (s_actions) {
        for (uint32_t i = 0; i < lv_obj_get_child_count(s_actions); i++) {
            lv_obj_add_state(lv_obj_get_child(s_actions, i), LV_STATE_DISABLED);
        }
    }
    lv_label_set_text(s_note, note);
}

static void idle(void)
{
    if (s_actions) {
        for (uint32_t i = 0; i < lv_obj_get_child_count(s_actions); i++) {
            lv_obj_remove_state(lv_obj_get_child(s_actions, i), LV_STATE_DISABLED);
        }
    }
}

static int decision_for(const char *id)
{
    for (int i = 0; i < DECISIONS_MAX; i++)
        if (s_decisions[i].on && !strcmp(s_decisions[i].id, id)) return i;
    return -1;
}

static void track_decision(void)
{
    int k = decision_for(s_id); /* the item's own slot, a free one, else the oldest */
    for (int i = 0; k < 0 && i < DECISIONS_MAX; i++)
        if (!s_decisions[i].on) k = i;
    if (k < 0) {
        k = 0;
        for (int i = 1; i < DECISIONS_MAX; i++)
            if (s_decisions[i].ms - s_decisions[k].ms > 0x80000000u) k = i; /* older, wrap-safe */
    }
    snprintf(s_decisions[k].id, sizeof s_decisions[k].id, "%s", s_id);
    snprintf(s_decisions[k].agent, sizeof s_decisions[k].agent, "%s", s_agent);
    s_decisions[k].ms = lv_tick_get();
    s_decisions[k].on = true;
}

static void decision_failed(int i) /* only when its panel is gone: an open one shows its own note */
{
    s_decisions[i].on = false;
    if (s_dim && s_waiting && s_has_item && !strcmp(s_id, s_decisions[i].id)) return; /* its waiting panel says it */
    const desk_agent_t *a = ui_agent(s_decisions[i].agent);
    char t[96];
    snprintf(t, sizeof t, "Resposta para %s não foi enviada", a ? a->name : "um agente");
    ui_alert(t);
}

static void sent(bool ok)
{
    if (ok) return;
    s_waiting = false;
    if (s_sent_typed || s_sent_quick) {
        drafts_acked(&s_drafts, s_agent, false, lv_tick_get()); /* back as a draft */
        replied_ack(s_agent, false);                            /* the item was not answered */
    }
    int d = decision_for(s_id);
    if (d >= 0) s_decisions[d].on = false; /* this panel says it */
    s_sent_typed = s_sent_quick = false; /* a late ok must not wipe what is typed next */
    lv_label_set_text(s_note, S_FAILED);
    idle();
}

static void on_close(lv_event_t *e)
{
    (void)e;
    ui_sheet_close();
}

static void on_decide(lv_event_t *e)
{
    if (s_waiting) return; /* "Enviando…": a second tap must not send twice */
    bool accept = (bool)(uintptr_t)lv_event_get_user_data(e);
    busy("Enviando…");
    track_decision();
    sent(desk_send_decision(s_id, accept));
}

static bool all_answered(void)
{
    for (int q = 0; q < s_item.n_questions; q++) {
        bool any = false;
        for (int o = 0; o < s_item.questions[q].n_options; o++) any |= s_chosen[q][o];
        if (!any) return false;
    }
    return s_item.n_questions > 0;
}

static void send_answers(void)
{
    busy("Enviando…");
    track_decision();
    sent(desk_send_answer(s_id, &s_item, (const bool(*)[4])s_chosen));
}

static void on_option(lv_event_t *e)
{
    if (s_waiting) return; /* "Enviando…": a second tap must not send twice */
    uintptr_t code = (uintptr_t)lv_event_get_user_data(e);
    int q = code / DESK_MAX_OPTIONS, o = code % DESK_MAX_OPTIONS;
    if (!s_item.questions[q].multi) {
        for (int k = 0; k < s_item.questions[q].n_options; k++) {
            s_chosen[q][k] = false;
            lv_obj_remove_state(s_opt_btn[q][k], LV_STATE_CHECKED);
        }
    }
    s_chosen[q][o] = !s_chosen[q][o];
    if (s_chosen[q][o]) lv_obj_add_state(s_opt_btn[q][o], LV_STATE_CHECKED);
    else lv_obj_remove_state(s_opt_btn[q][o], LV_STATE_CHECKED);
    bool simple = s_item.n_questions == 1 && !s_item.questions[0].multi;
    if (simple && all_answered()) {
        send_answers();
        return;
    }
    if (s_send) {
        if (all_answered()) lv_obj_remove_state(s_send, LV_STATE_DISABLED);
        else lv_obj_add_state(s_send, LV_STATE_DISABLED);
    }
}

static void on_send_answers(lv_event_t *e)
{
    if (s_waiting) return; /* "Enviando…": a second tap must not send twice */
    (void)e;
    if (all_answered()) send_answers();
}

static void on_quick(lv_event_t *e)
{
    if (s_waiting) return; /* "Enviando…": a second tap must not send twice */
    const char *text = lv_event_get_user_data(e);
    busy("Enviando…");
    replied_track();
    s_sent_quick = true;
    drafts_quick_sent(&s_drafts, s_agent, lv_tick_get());
    sent(desk_send_reply(s_agent, text));
}

static void on_later(lv_event_t *e)
{
    (void)e;
    ui_dismiss(s_id);
    ui_sheet_close();
}

/* The keyboard spans the screen bottom; the panel shrinks above it. */
static void keyboard_shown(bool shown)
{
    if (shown) {
        lv_obj_remove_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_actions, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(s_card, BOARD_H - KB_H);
        lv_obj_update_layout(s_card);
        lv_obj_scroll_to_view(s_ta, LV_ANIM_OFF);
    } else {
        lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_actions, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(s_card, BOARD_H);
    }
}

static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        const char *k = lv_buttonmatrix_get_button_text(s_kb, lv_buttonmatrix_get_selected_button(s_kb));
        if (k && !strcmp(k, KB_ACCENT_KEY)) lv_keyboard_set_mode(s_kb, LV_KEYBOARD_MODE_USER_1);
        else lv_keyboard_def_event_cb(e);
    } else if (code == LV_EVENT_READY) {
        if (s_waiting) return;
        const char *t = lv_textarea_get_text(s_ta);
        if (t && t[0]) {
            busy("Enviando…");
            replied_track();
            s_sent_typed = true;
            drafts_sent(&s_drafts, s_agent, t, lv_tick_get());
            sent(desk_send_reply(s_agent, t));
        }
        keyboard_shown(false);
    } else if (code == LV_EVENT_CANCEL) {
        keyboard_shown(false);
    }
}

static void on_write(lv_event_t *e)
{
    (void)e;
    if (!s_ta || s_waiting) return; /* the ack clears the sent text: typing now would be wiped */
    lv_obj_remove_flag(s_ta, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(s_kb, s_ta);
    keyboard_shown(true);
}

static void bubble(lv_obj_t *parent, const char *text, bool me)
{
    lv_obj_t *wrap = plain(parent);
    lv_obj_set_size(wrap, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_t *b = plain(wrap);
    lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    int max = PANEL_W - 28 - 28;
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_set_style_pad_ver(b, 8, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, me ? lv_color_mix(lv_color_hex(s_own_color), lv_color_hex(T_SURFACE), 90)
                                    : lv_color_hex(T_CONTROL_ACTIVE), 0);
    lv_obj_t *t = label(b, &inter_17, T_TEXT, text);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_width(t, max - 24, 0);
    lv_obj_set_width(t, LV_SIZE_CONTENT);
    lv_obj_align(b, me ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);
}

void ui_sheet_chat(const desk_chat_t *c)
{
    if (!s_msgs || strcmp(c->agent, s_agent)) return;
    s_chat_in = true;
    lv_obj_clean(s_msgs);
    for (int i = 0; i < c->n; i++) bubble(s_msgs, c->messages[i].text, c->messages[i].me);
    if (!c->n) lv_obj_set_style_text_color(label(s_msgs, &inter_17, T_SUPPORT, "Nenhuma mensagem ainda"), lv_color_hex(T_SUPPORT), 0);
    lv_obj_update_layout(s_card);
    bool typing = s_kb && !lv_obj_has_flag(s_kb, LV_OBJ_FLAG_HIDDEN); /* the actions hide under the keyboard */
    lv_obj_scroll_to_view(typing ? s_ta : s_actions, LV_ANIM_OFF); /* newest message and where the owner acts */
}

static void composer(lv_obj_t *card)
{
    for (size_t i = 0; i < sizeof QUICK / sizeof QUICK[0]; i++) {
        lv_obj_t *b = button(s_actions, QUICK[i], false, on_quick, (void *)QUICK[i]);
        lv_obj_set_width(b, LV_PCT(100));
    }
    lv_obj_set_width(button(s_actions, "Escrever…", true, on_write, NULL), LV_PCT(100));
    if (s_has_item) {
        lv_obj_t *later = button(s_actions, S_LATER, false, on_later, NULL);
        lv_obj_set_width(later, LV_PCT(100));
        lv_obj_set_style_bg_opa(later, LV_OPA_TRANSP, 0);
    }
    s_ta = lv_textarea_create(card);
    lv_obj_set_width(s_ta, LV_PCT(100));
    lv_textarea_set_one_line(s_ta, false);
    lv_textarea_set_max_length(s_ta, 400);
    lv_textarea_set_placeholder_text(s_ta, S_MESSAGE);
    lv_obj_set_style_text_font(s_ta, &inter_17, 0);
    lv_obj_set_style_bg_color(s_ta, lv_color_hex(T_SHEET), 0);
    lv_obj_set_style_text_color(s_ta, lv_color_hex(T_TEXT), 0);
    lv_obj_set_style_border_color(s_ta, lv_color_hex(T_SEPARATOR), 0);
    lv_obj_set_style_radius(s_ta, R_BLOCK, 0);
    lv_obj_add_flag(s_ta, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_ta, on_write, LV_EVENT_CLICKED, NULL); /* tapping a kept draft brings the keyboard back */
    s_kb = lv_keyboard_create(lv_layer_top());
    lv_obj_set_size(s_kb, BOARD_W, KB_H);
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
    lv_obj_remove_event_cb(s_kb, lv_keyboard_def_event_cb); /* on_kb_event intercepts the accent key */
    lv_obj_add_event_cb(s_kb, on_kb_event, LV_EVENT_ALL, NULL);
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
}

/* item NULL: the agent's conversation with the composer. */
static bool s_reflowing;

static void slide_x(void *obj, int32_t v) { lv_obj_set_style_translate_x(obj, v, 0); }

/* The conversation comes in from the right in 180 ms: only the panel's area redraws. */
static void slide_in(lv_obj_t *o)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, slide_x);
    lv_anim_set_values(&a, 48, 0);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void ui_sheet_show(const desk_item_t *item, const desk_agent_t *agent)
{
    if (!agent) return;
    if (s_dim && !strcmp(s_agent, agent->id) && s_has_item == (item != NULL) && (!item || !strcmp(item->id, s_id)))
        return;
    ui_sheet_close();
    s_chat_in = false;
    s_chat_ask_ms = lv_tick_get();
    s_has_item = item != NULL;
    if (item) s_item = *item;
    s_ack_timer = lv_timer_create(ack_watch, 500, NULL);
    snprintf(s_id, sizeof s_id, "%s", item ? item->id : "");
    snprintf(s_agent, sizeof s_agent, "%s", agent->id);
    s_own_color = agent->color;
    memset(s_chosen, 0, sizeof s_chosen);

    s_dim = plain(s_panel);
    lv_obj_set_size(s_dim, LV_PCT(100), LV_PCT(100));
    if (!s_reflowing) slide_in(s_dim); /* a reflow keeps the panel still */
    lv_obj_set_style_bg_opa(s_dim, LV_OPA_COVER, 0); /* covers the empty-panel hint */
    lv_obj_set_style_bg_color(s_dim, lv_color_hex(T_SURFACE), 0);
    lv_obj_t *card = s_card = plain(s_dim);
    lv_obj_set_size(card, LV_PCT(100), BOARD_H);
    lv_obj_add_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(card, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(card, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *who = plain(card);
    lv_obj_set_size(who, LV_PCT(100), 64);
    lv_obj_t *face = ui_mascot_sheet(who, agent, 64, item ? "notify" : "");
    lv_obj_align(face, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *x = plain(who); /* ghost close */
    lv_obj_set_size(x, 44, 44);
    lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(x, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(x, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(x, on_close, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(x, &inter_20_semibold, T_MUTED, LV_SYMBOL_CLOSE));
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_t *n = label(card, &inter_20_semibold, T_TEXT, agent->name); /* full width, up to two lines */
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(n, LV_PCT(100));
    lv_obj_set_style_max_height(n, 2 * lv_font_get_line_height(&inter_20_semibold), 0);
    if (agent->title[0]) {
        lv_obj_t *sub = label(card, &inter_17, T_SUPPORT, agent->title);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(sub, LV_PCT(100), lv_font_get_line_height(&inter_17));
        lv_obj_set_style_margin_top(sub, -8, 0);
    }

    s_msgs = plain(card); /* the conversation; the bridge answers "open" with the latest messages */
    lv_obj_set_size(s_msgs, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_msgs, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_msgs, 8, 0);
    if (item && item->kind == DESK_REPLY) {
        for (int i = 0; i < item->n_messages; i++) bubble(s_msgs, item->messages[i].text, item->messages[i].me);
    }
    desk_request_chat(agent->id);

    if (item && item->kind != DESK_REPLY) {
        const char *title = item->title[0] ? item->title : "Pergunta";
        if (item->kind == DESK_APPROVAL) {
            title = !strcmp(item->approval_kind, "command")       ? S_APPROVAL_COMMAND
                    : !strcmp(item->approval_kind, "file-change") ? S_APPROVAL_FILES
                    : !strcmp(item->approval_kind, "permissions") ? S_APPROVAL_PERMISSIONS
                    : item->title[0]                              ? item->title
                                                                  : "Aprovação";
        }
        lv_obj_t *t = label(card, &inter_20_semibold, T_WARNING, title);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(t, LV_PCT(100));
        if (item->kind == DESK_APPROVAL && item->detail[0]) {
            lv_obj_t *block = plain(card);
            lv_obj_set_size(block, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_style_radius(block, R_BLOCK, 0);
            lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(block, lv_color_hex(T_SHEET), 0);
            lv_obj_set_style_pad_all(block, 12, 0);
            lv_obj_t *d = label(block, &inter_17, T_TEXT_2, item->detail);
            lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(d, LV_PCT(100));
        }
    }

    s_note = label(card, &inter_17, T_MUTED, "");
    lv_label_set_long_mode(s_note, LV_LABEL_LONG_MODE_WRAP); /* "Sua resposta não foi enviada…" fits */
    lv_obj_set_width(s_note, LV_PCT(100));
    s_actions = plain(card);
    lv_obj_set_size(s_actions, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_actions, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_actions, 8, 0);

    if (item && item->kind == DESK_APPROVAL) { /* two equal buttons, primary on the right */
        lv_obj_set_flex_flow(s_actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(s_actions, 8, 0);
        lv_obj_set_flex_grow(button(s_actions, "Negar", false, on_decide, (void *)(uintptr_t)false), 1);
        lv_obj_set_flex_grow(button(s_actions, "Permitir", true, on_decide, (void *)(uintptr_t)true), 1);
    } else if (item && item->kind == DESK_QUESTION) {
        bool answerable = item->n_questions > 0 && !item->truncated; /* free text or cut: the computer */
        for (int q = 0; q < item->n_questions; q++) answerable &= item->questions[q].n_options > 0;
        for (int q = 0; q < item->n_questions && answerable; q++) {
            lv_obj_t *qt = label(s_actions, &inter_17, T_TEXT_2, item->questions[q].text);
            lv_label_set_long_mode(qt, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(qt, LV_PCT(100));
            for (int o = 0; o < item->questions[q].n_options; o++) {
                s_opt_btn[q][o] = button(s_actions, item->questions[q].options[o], false, on_option,
                                         (void *)(uintptr_t)(q * DESK_MAX_OPTIONS + o));
                lv_obj_set_width(s_opt_btn[q][o], LV_PCT(100));
            }
        }
        if (answerable && !(item->n_questions == 1 && !item->questions[0].multi)) {
            s_send = button(s_actions, "Enviar", true, on_send_answers, NULL);
            lv_obj_set_width(s_send, LV_PCT(100));
            lv_obj_add_state(s_send, LV_STATE_DISABLED);
        }
        if (!answerable) {
            for (int q = 0; q < item->n_questions; q++) { /* still show what is asked */
                lv_obj_t *qt = label(s_actions, &inter_17, T_TEXT_2, item->questions[q].text);
                lv_label_set_long_mode(qt, LV_LABEL_LONG_MODE_WRAP);
                lv_obj_set_width(qt, LV_PCT(100));
            }
            lv_label_set_text(s_note, "Responda esta pergunta no computador.");
            lv_obj_t *later = button(s_actions, S_LATER, false, on_later, NULL);
            lv_obj_set_width(later, LV_PCT(100));
            lv_obj_set_style_bg_opa(later, LV_OPA_TRANSP, 0);
        }
    } else {
        composer(card);
        bool failed = false;
        const char *draft = drafts_get(&s_drafts, agent->id, lv_tick_get(), &failed);
        if (draft) {
            lv_textarea_set_text(s_ta, draft);
            lv_obj_remove_flag(s_ta, LV_OBJ_FLAG_HIDDEN);
            if (failed) lv_label_set_text(s_note, "Sua resposta não foi enviada. Tente de novo.");
        }
    }
}

/* A reply to `agent` failed: back into its open composer, or a notice naming it. */
static void reply_failed(const char *agent)
{
    bool here = s_dim && s_ta && !strcmp(agent, s_agent);
    if (!here) {
        ui_reply_failed(agent);
        return;
    }
    bool failed = false;
    const char *draft = drafts_get(&s_drafts, agent, lv_tick_get(), &failed);
    if (draft && !lv_textarea_get_text(s_ta)[0]) { /* the panel opened while it was on its way */
        lv_textarea_set_text(s_ta, draft);
        lv_obj_remove_flag(s_ta, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(s_note, "Sua resposta não foi enviada. Tente de novo.");
}

static void drafts_watch(lv_timer_t *t) /* replies whose ack never came, even with no panel open */
{
    (void)t;
    char gone[DRAFTS_MAX][64];
    int n = drafts_tick(&s_drafts, lv_tick_get(), gone);
    for (int i = 0; i < n; i++) {
        if (s_waiting && !strcmp(gone[i], s_agent)) continue; /* ack_watch tells this panel itself */
        reply_failed(gone[i]);
    }
    for (int i = 0; i < DECISIONS_MAX; i++)
        if (s_decisions[i].on && sheet_ack_expired(s_decisions[i].ms, lv_tick_get()) &&
            !(s_waiting && s_has_item && !strcmp(s_id, s_decisions[i].id)))
            decision_failed(i);
}

void ui_sheet_ack(const char *item_id, bool ok)
{
    /* a typed reply is tracked even after its panel moved on: a failure brings it back as a draft */
    if (drafts_acked(&s_drafts, item_id, ok, lv_tick_get())) reply_failed(item_id);
    replied_ack(item_id, ok); /* a reply acks by agent id */
    int dk = decision_for(item_id); /* a decision acks by its item id */
    if (dk >= 0) {
        if (ok) s_decisions[dk].on = false;
        else decision_failed(dk);
    }
    if (!ui_sheet_open(NULL)) return;
    /* a decision or answer is acked by its item id; a reply (typed or quick) by the agent id */
    bool mine = s_has_item && s_item.kind != DESK_REPLY ? !strcmp(item_id, s_id) : !strcmp(item_id, s_agent);
    if (!mine) return;
    bool typed = s_sent_typed;
    s_sent_typed = false;
    s_waiting = false;
    ui_sent(ok); /* score, confetti, or a shake */
    if (ok) {
        lv_label_set_text(s_note, "Enviado.");
        ui_sheet_face_wink(); /* the agent's mascot acknowledges it */
        if (!s_has_item || s_item.kind == DESK_REPLY) idle(); /* a sent decision or answer stays locked */
        if (s_ta && typed) lv_textarea_set_text(s_ta, ""); /* a quick reply leaves the draft alone */
        desk_request_chat(s_agent); /* show what was sent */
        return;
    }
    /* ok=false also means the OpenBot call failed: never claim it was answered elsewhere */
    lv_label_set_text(s_note, "Não foi possível enviar. Tente de novo.");
    idle();
}

void ui_sheet_keyboard_away(void)
{
    if (s_kb && !lv_obj_has_flag(s_kb, LV_OBJ_FLAG_HIDDEN)) keyboard_shown(false); /* the draft stays */
}

bool ui_sheet_has_draft(void)
{
    return (s_ta && lv_textarea_get_text(s_ta)[0]) || drafts_any(&s_drafts, lv_tick_get());
}

void ui_sheet_reflow(void)
{
    if (!s_dim) return;
    if (s_waiting) { /* a rebuild would re-enable the buttons of a send still on its way */
        s_reflow_pending = true;
        return;
    }
    s_reflow_pending = false;
    static desk_item_t item; /* ui_sheet_show copies it; static: off the LVGL stack */
    char agent[64];
    bool has = s_has_item;
    if (has) item = s_item;
    snprintf(agent, sizeof agent, "%s", s_agent);
    const desk_agent_t *a = ui_agent(agent);
    ui_sheet_close(); /* keeps the draft */
    s_reflowing = true;
    if (a) ui_sheet_show(has ? &item : NULL, a);
    s_reflowing = false;
}

bool ui_sheet_busy(void)
{
    return s_waiting || (s_kb && !lv_obj_has_flag(s_kb, LV_OBJ_FLAG_HIDDEN));
}
