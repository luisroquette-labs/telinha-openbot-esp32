/* Home screen in OpenBot's visual language (design brief): "Precisa de você"
 * on top, the crew below by folder, and the island for live work. */
#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "anim_cache.h"
#include "avatar_cache.h"
#include "board.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "idset.h"
#include "timeutil.h"
#include "finished.h"
#include "settings.h"
#include "ui_settings.h"
#include "panel_logic.h"
#include "reqset.h"
#include "power.h"
#include "ui_layout.h"
#include "ui_strings.h"
#include "ui_tokens.h"

#define PAD 16
#define COL_W ((BOARD_W - 3 * PAD) / 2)
#define ROW_H 80 /* iPhone row ≥ 68 pt, ×1.1 */
#define AV 64 /* strips arrive at 64 px: shown 1:1 */
#define CARD_H 120
#define ISLAND_H 56
#define STRIP_H 72
#define STRIP_AV 48
#define NOTIFY_MS 60000 /* a new item's mascot plays "notify" this long, then rests */
#define MAX_FACES (DESK_MAX_AGENTS * 2 + DESK_MAX_ITEMS)
#define MAX_ANIMATED 8
#define T_REPLY 0x42a0ff

typedef struct {
    lv_obj_t *box; /* NULL once LVGL deleted it */
    const desk_agent_t *agent;
    char state[12];
    char pin_sha[9], pin_state[12]; /* cache entry this face holds; pin_state "" = avatar */
    bool pinned;
    int size;
    uint32_t notify_until; /* lv_tick ms; 0 = no timed animation */
    uint8_t waits;         /* refill ticks spent waiting for this face's render */
} face_t;

static lv_obj_t *s_list, *s_island, *s_status, *s_link, *s_boot_gear;
static desk_model_t s_model EXT_RAM_BSS_ATTR;
static face_t s_faces[MAX_FACES];
static int s_n_faces, s_n_animated;
static reqset_t s_req EXT_RAM_BSS_ATTR; /* what was asked of the bridge */
static lv_obj_t *s_wake; /* eats the touch that wakes a dark screen */
static power_t s_power = POWER_ON;
static lv_obj_t *s_ages[DESK_MAX_ITEMS];
static int64_t s_age_created[DESK_MAX_ITEMS];
static int s_n_ages;
static lv_obj_t *s_banner;
static int64_t s_last_snapshot; /* desk_now() at the last snapshot */
static bool s_online = true;
static face_t *s_wink_face;
static face_t s_sheet_face; /* the open sheet's mascot: outlives list rebuilds */
static desk_model_t s_pending EXT_RAM_BSS_ATTR;
static bool s_has_pending, s_rendered, s_rendered_once;
static desk_model_t s_last_seen EXT_RAM_BSS_ATTR; /* last snapshot compared for "terminou" */
static bool s_seen_any;
static lv_obj_t *s_notice;
static lv_timer_t *s_notice_timer;
static uint32_t s_hash; /* desk_model_view_hash of what is on screen; 0 forces a rebuild */
static lv_obj_t *s_fade;
#define SEEN_MAX (DESK_MAX_ITEMS * 4)
static struct {
    char id[128];
    uint32_t ms;
} s_seen[SEEN_MAX] EXT_RAM_BSS_ATTR; /* when each item first appeared (lv_tick); window + recent */
static int s_n_seen, s_n_seen_window; /* window: the first entries, items of the last snapshot */

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE); /* a badge or capsule must not swallow the tap under it */
    return o;
}

/* Single line, cut with "…": a wrapped line would run into the row below. */
static void one_line(lv_obj_t *l, int width)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, width);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, 0)));
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

static bool once(const char *sha, const char *state) { return reqset_once(&s_req, sha, state); }
static void forget(const char *sha, const char *state) { reqset_forget(&s_req, sha, state); }

static void unpin(face_t *f)
{
    if (!f->pinned) return;
    if (f->pin_state[0]) anim_cache_pin(f->pin_sha, f->pin_state, false);
    else avatar_cache_pin(f->pin_sha, false);
    f->pinned = false;
}

static void pin(face_t *f, const char *sha, const char *state)
{
    unpin(f);
    snprintf(f->pin_sha, sizeof f->pin_sha, "%s", sha);
    snprintf(f->pin_state, sizeof f->pin_state, "%s", state);
    if (state[0]) anim_cache_pin(sha, state, true);
    else avatar_cache_pin(sha, true);
    f->pinned = true;
}

static void face_still(face_t *f) /* drop the animated state and give its slot back */
{
    if (f->state[0] && s_n_animated > 0) s_n_animated--;
    f->state[0] = 0;
}

static void face_deleted(lv_event_t *e)
{
    face_t *f = lv_event_get_user_data(e);
    unpin(f);
    f->box = NULL;
    face_still(f); /* list and sheet faces give their slot back */
    if (s_wink_face == f) s_wink_face = NULL;
}

static void ui_forget(const char *sha, const char *state)
{
    forget(sha, state);
}

static void wink_done(lv_anim_t *a);

static void wink_deleted(lv_event_t *e) /* done or deleted with its face: release the strip */
{
    char *sha = lv_event_get_user_data(e);
    if (!sha) return;
    anim_cache_pin(sha, "wink", false);
    lv_free(sha);
}

static void play_wink(face_t *f)
{
    if (!f->box) return;
    const anim_t *w = anim_cache_get(f->agent->avatar, "wink");
    if (!w) {
        s_wink_face = f; /* only the tapped face plays it when the strip arrives */
        forget(f->agent->avatar, "wink");
        if (once(f->agent->avatar, "wink") && !desk_request_anim(f->agent->avatar, "wink"))
            forget(f->agent->avatar, "wink");
        return;
    }
    lv_obj_t *old = lv_obj_get_child(f->box, 0);
    lv_obj_t *img = lv_animimg_create(f->box);
    lv_animimg_set_src(img, (const void **)w->srcs, ANIM_FRAMES);
    lv_animimg_set_duration(img, ANIM_FRAMES * ANIM_MS);
    lv_animimg_set_repeat_count(img, 1);
    lv_obj_set_size(img, f->size, f->size);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_center(img);
    lv_obj_move_to_index(img, 0);
    lv_animimg_set_completed_cb(img, wink_done);
    char *sha = lv_strdup(f->agent->avatar);
    if (sha) { /* its pixels must outlive the playback; wink_deleted releases them */
        anim_cache_pin(sha, "wink", true);
        lv_obj_add_event_cb(img, wink_deleted, LV_EVENT_DELETE, sha);
    }
    lv_animimg_start(img);
    if (old) lv_obj_add_flag(old, LV_OBJ_FLAG_HIDDEN);
}

static void wink_done(lv_anim_t *a)
{
    lv_obj_t *img = a->var;
    lv_obj_t *parent = lv_obj_get_parent(img);
    lv_obj_t *prev = lv_obj_get_child(parent, 1);
    if (prev) lv_obj_remove_flag(prev, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(img);
}

void ui_sheet_face_wink(void)
{
    if (s_sheet_face.box && s_sheet_face.agent) play_wink(&s_sheet_face);
}

static void hop_y(void *obj, int32_t v) { lv_obj_set_style_translate_y(obj, v, 0); }

/* A small jump: up 8 px and back, after delay_ms. Deleting the face deletes the anim. */
static void hop(lv_obj_t *box, uint32_t delay_ms)
{
    if (!box) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, box);
    lv_anim_set_exec_cb(&a, hop_y);
    lv_anim_set_values(&a, 0, -8);
    lv_anim_set_duration(&a, 160);
    lv_anim_set_reverse_duration(&a, 220);
    lv_anim_set_delay(&a, delay_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void face_tapped(lv_event_t *e)
{
    face_t *f = lv_event_get_user_data(e);
    if (!f || !f->agent) return;
    play_wink(f);
    hop(f->box, 0);
}

/* Nothing waits for the owner any more: the crew jumps in a wave, the open conversation winks. */
static void spin_r(void *obj, int32_t v) { lv_obj_set_style_transform_rotation(obj, v, 0); }

static void spin_done(lv_anim_t *a)
{
    lv_obj_set_style_transform_rotation(a->var, 0, 0); /* back to plain drawing, no transform layer */
}

/* One full turn in 600 ms around the face's center. */
static void spin(lv_obj_t *box)
{
    if (!box) return;
    lv_obj_set_style_transform_pivot_x(box, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(box, lv_pct(50), 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, box);
    lv_anim_set_exec_cb(&a, spin_r);
    lv_anim_set_values(&a, 0, 3600);
    lv_anim_set_duration(&a, 600);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_completed_cb(&a, spin_done);
    lv_anim_start(&a);
}

static void row_long_pressed(lv_event_t *e)
{
    spin(lv_event_get_user_data(e));
}

/* Now and then a resting face winks and jumps on its own, while nobody uses the Desk by day. */
static void alive_tick(lv_timer_t *t)
{
    (void)t;
    if (s_power != POWER_ON || board_touch_idle_ms() < 15000 || s_n_faces == 0 || lv_rand(0, 1)) return;
    face_t *f = &s_faces[lv_rand(0, (uint32_t)(s_n_faces < 12 ? s_n_faces : 12) - 1)];
    if (!f->box || !f->agent || f->state[0]) return; /* animated faces are busy already */
    if (anim_cache_get(f->agent->avatar, "wink")) play_wink(f); /* only a cached strip: no 192 KB fetch */
    hop(f->box, 0);
}

static void wave(void)
{
    for (int i = 0; i < s_n_faces && i < 12; i++) hop(s_faces[i].box, (uint32_t)i * 70);
}

static void confetti_y(void *obj, int32_t v) { lv_obj_set_y(obj, v); }

static void confetti_done(lv_anim_t *a)
{
    lv_obj_delete_async(a->var);
}

/* 24 small pieces fall across the screen in about 1.5 s, then delete themselves. */
static void confetti(void)
{
    static const uint32_t colors[] = {0xFF5A5F, 0xFFC145, 0x3DDC97, 0x4D9DE0, 0xB28DFF, 0xFF8FB1};
    for (int i = 0; i < 24; i++) {
        lv_obj_t *p = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(p);
        lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(p, 6 + (int32_t)lv_rand(0, 4), 10 + (int32_t)lv_rand(0, 6));
        lv_obj_set_style_radius(p, 2, 0);
        lv_obj_set_style_bg_color(p, lv_color_hex(colors[i % 6]), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_set_x(p, (int32_t)lv_rand(0, BOARD_W - 12));
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, p);
        lv_anim_set_exec_cb(&a, confetti_y);
        lv_anim_set_values(&a, -20, BOARD_H + 20);
        lv_anim_set_duration(&a, 1100 + lv_rand(0, 600));
        lv_anim_set_delay(&a, lv_rand(0, 350));
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_completed_cb(&a, confetti_done);
        lv_anim_start(&a);
    }
}

static void shake_x(void *obj, int32_t v) { lv_obj_set_style_translate_x(obj, v, 0); }

static void shake_done(lv_anim_t *a)
{
    lv_obj_set_style_translate_x(a->var, 0, 0);
}

/* A "no": quick wiggles sideways, ending centred. */
static void shake(lv_obj_t *box)
{
    if (!box) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, box);
    lv_anim_set_exec_cb(&a, shake_x);
    lv_anim_set_values(&a, 0, 6);
    lv_anim_set_duration(&a, 70);
    lv_anim_set_reverse_duration(&a, 70);
    lv_anim_set_repeat_count(&a, 3);
    lv_anim_set_completed_cb(&a, shake_done);
    lv_anim_start(&a);
}

/* Local calendar day (pt-BR), or -1 before the bridge clock is known. */
static int32_t local_day(void)
{
    int64_t now = desk_now();
    return now ? (int32_t)((now + DESK_TZ_OFFSET_S) / 86400) : -1;
}

/* A reply, decision or answer from the panel was acked. Sends today count toward a small
 * score: 5, 10, then every 10 throw confetti. A failure makes the agent shake its head. */
void ui_sent(bool ok)
{
    static int32_t s_day = -1;
    static int s_score;
    if (!ok) {
        shake(s_sheet_face.box);
        return;
    }
    int32_t day = local_day();
    if (day != s_day) {
        s_day = day;
        s_score = 0;
    }
    s_score++;
    if (s_score == 5 || (s_score >= 10 && s_score % 10 == 0)) {
        char msg[40];
        snprintf(msg, sizeof msg, "%d respostas hoje!", s_score);
        ui_notice(msg);
        confetti();
    }
}

static void celebrate(void)
{
    wave();
    confetti();
    ui_sheet_face_wink();
}

#define MAX_ASLEEP 3 /* each strip is 192 KB of PSRAM, and the night is when the OTA needs 2 MB */
static int s_n_asleep; /* asleep faces in the list being built */

/* What a resting agent shows: asleep at night (the first few), still by day. */
static const char *rest_state(const desk_agent_t *a)
{
    if (a->state == DESK_WORKING) return "thinking";
    if (s_power != POWER_NIGHT || s_n_asleep >= MAX_ASLEEP) return "";
    s_n_asleep++;
    return "asleep";
}

static void fill_face(face_t *f)
{
    if (!f->box) return;
    lv_obj_clean(f->box);
    unpin(f);
    const anim_t *anim = f->state[0] ? anim_cache_get(f->agent->avatar, f->state) : NULL;
    if (anim) {
        pin(f, f->agent->avatar, f->state);
        lv_obj_t *img = lv_animimg_create(f->box);
        lv_animimg_set_src(img, (const void **)anim->srcs, ANIM_FRAMES);
        lv_animimg_set_duration(img, ANIM_FRAMES * ANIM_MS);
        lv_animimg_set_repeat_count(img, LV_ANIM_REPEAT_INFINITE);
        lv_obj_set_size(img, f->size, f->size);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_center(img);
        lv_animimg_start(img);
        return;
    }
    if (f->state[0] && once(f->agent->avatar, f->state) && !desk_request_anim(f->agent->avatar, f->state))
        forget(f->agent->avatar, f->state); /* queue full or link down: ask again next time */
    const avatar_t *still = avatar_cache_get(f->agent->avatar);
    if (still) {
        pin(f, f->agent->avatar, "");
        lv_obj_t *img = lv_image_create(f->box);
        lv_image_set_src(img, &still->dsc);
        lv_obj_set_size(img, f->size, f->size);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_center(img);
        return;
    }
    if (once(f->agent->avatar, "") && !desk_request_avatar(f->agent->avatar)) forget(f->agent->avatar, "");
    lv_obj_t *dot = box(f->box); /* the agent's initial until the render arrives */
    lv_obj_set_size(dot, f->size * 3 / 4, f->size * 3 / 4);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(T_RAISED), 0);
    lv_obj_center(dot);
    const char *name = f->agent->name;
    unsigned char c = (unsigned char)name[0];
    int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : c ? 1 : 0;
    char initial[5] = {0};
    memcpy(initial, name, n);
    lv_obj_t *l = text(dot, &inter_20_semibold, T_TEXT_2, initial);
    lv_obj_center(l);
}

static lv_obj_t *mascot_in(face_t *f, lv_obj_t *parent, const desk_agent_t *a, int size, const char *state);

lv_obj_t *ui_mascot(lv_obj_t *parent, const desk_agent_t *a, int size, const char *state)
{
    if (!a || s_n_faces == MAX_FACES) return mascot_in(NULL, parent, a, size, state);
    return mascot_in(&s_faces[s_n_faces++], parent, a, size, state);
}

lv_obj_t *ui_mascot_sheet(lv_obj_t *parent, const desk_agent_t *a, int size, const char *state)
{
    if (s_sheet_face.box) lv_obj_delete(s_sheet_face.box);
    return mascot_in(a ? &s_sheet_face : NULL, parent, a, size, state);
}

static lv_obj_t *mascot_in(face_t *f, lv_obj_t *parent, const desk_agent_t *a, int size, const char *state)
{
    lv_obj_t *b = box(parent);
    lv_obj_set_size(b, size, size);
    lv_obj_add_flag(b, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (!f) return b;
    *f = (face_t){.box = b, .agent = a, .size = size};
    lv_obj_add_event_cb(b, face_deleted, LV_EVENT_DELETE, f);
    if (state && state[0] && s_n_animated < MAX_ANIMATED) { /* 8 + panel + wink fit the 10 strip slots */
        snprintf(f->state, sizeof f->state, "%s", state);
        s_n_animated++;
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, face_tapped, LV_EVENT_CLICKED, f);
    fill_face(f);
    return b;
}

void ui_avatar_ready(const char *sha)
{
    for (int i = -1; i < s_n_faces; i++) {
        face_t *f = i < 0 ? &s_sheet_face : &s_faces[i];
        if (f->box && !strcmp(f->agent->avatar, sha) && !anim_cache_get(sha, f->state)) fill_face(f);
    }
}

void ui_anim_ready(const char *sha, const char *state)
{
    if (!strcmp(state, "wink")) {
        if (s_wink_face && s_wink_face->box && !strcmp(s_wink_face->agent->avatar, sha)) play_wink(s_wink_face);
        s_wink_face = NULL;
        return;
    }
    for (int i = -1; i < s_n_faces; i++) {
        face_t *f = i < 0 ? &s_sheet_face : &s_faces[i];
        if (f->box && !strcmp(f->agent->avatar, sha) && !strcmp(f->state, state)) fill_face(f);
    }
}

/* Beside the mascot, not inside it: fill_face() clears the mascot box when the render arrives. */
static void badge(lv_obj_t *face, uint32_t top, uint32_t bottom, const char *label)
{
    lv_obj_t *b = box(lv_obj_get_parent(face));
    lv_obj_set_size(b, label[0] && label[1] ? 36 : 28, 28);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(top), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(bottom), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(T_CANVAS), 0);
    lv_obj_update_layout(face);
    lv_obj_align_to(b, face, LV_ALIGN_BOTTOM_RIGHT, 6, 4);
    lv_obj_t *l = text(b, &inter_17, T_CREAM, label);
    lv_obj_center(l);
}

static const desk_item_t *first_item_for(const char *agent)
{
    return panel_item_for(&s_model, agent, ui_dismissed);
}

static face_t *face_of(lv_obj_t *b)
{
    for (int i = 0; i < s_n_faces; i++) {
        if (s_faces[i].box == b) return &s_faces[i];
    }
    return NULL;
}

/* An explicit tap reaches an approval or question set aside with "Mais tarde": the chat
 * alone has no Permitir/Negar. Automatic navigation still skips it. */
static const desk_item_t *tapped_item_for(const char *agent)
{
    const desk_item_t *it = first_item_for(agent);
    if (it) return it;
    for (int i = 0; i < s_model.n_items; i++)
        if (!strcmp(s_model.items[i].agent, agent) && s_model.items[i].kind != DESK_REPLY) return &s_model.items[i];
    return NULL;
}

static void row_clicked(lv_event_t *e)
{
    const desk_agent_t *a = lv_event_get_user_data(e);
    ui_sheet_show(tapped_item_for(a->id), a); /* the conversation opens in the panel */
}

static uint32_t seen_ms(const char *id)
{
    for (int i = 0; i < s_n_seen; i++) {
        if (!strcmp(s_seen[i].id, id)) return s_seen[i].ms;
    }
    return 0;
}

/* The bridge names a reply item after the agent's latest message ("reply:<agent>:<msg>"):
 * a newer message is the same conversation still waiting, not a new item. */
static uint32_t reply_seen_ms(const desk_item_t *it)
{
    if (it->kind != DESK_REPLY) return 0;
    char prefix[80];
    int n = snprintf(prefix, sizeof prefix, "reply:%s:", it->agent);
    if (n <= 0 || n >= (int)sizeof prefix) return 0;
    for (int i = 0; i < s_n_seen_window; i++) /* only a conversation the last snapshot still showed */
        if (!strncmp(s_seen[i].id, prefix, (size_t)n) && !ui_dismissed(s_seen[i].id)) return s_seen[i].ms;
    return 0;
}

static int open_items(void)
{
    int n = 0;
    for (int i = 0; i < s_model.n_items; i++) n += !ui_dismissed(s_model.items[i].id);
    return n;
}

#define MARGIN 24
#define PANEL_X ui_panel_x() /* the chat panel's left edge, moved by its divider (ui_sheet.c) */
#define ROW_W (PANEL_X - MARGIN - 16)
#define ROW_AV 64   /* native mascot size (iPhone row avatar 60 pt) */
#define PIN_AV 64   /* native mascot size (iPhone pinned 70 pt) */
#define PIN_W 104
#define PIN_MAX ((ROW_W + 8) / (PIN_W + 8)) /* 6: the pinned row does not scroll sideways */
#define TEXT_X (ROW_AV + 16)

static void render_list(int32_t keep_y);

static void pinned_clicked(lv_event_t *e)
{
    const desk_agent_t *a = lv_event_get_user_data(e);
    ui_sheet_show(tapped_item_for(a->id), a);
}

static void gear_clicked(lv_event_t *e)
{
    (void)e;
    ui_settings_open();
}

static lv_obj_t *gear_button(lv_obj_t *p) /* Configurações */
{
    lv_obj_t *gear = box(p);
    lv_obj_set_size(gear, 48, 48);
    lv_obj_set_style_radius(gear, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(gear, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(gear, lv_color_hex(T_SURFACE), 0);
    lv_obj_set_style_bg_color(gear, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
    lv_obj_add_flag(gear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gear, gear_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_center(text(gear, &inter_20_semibold, T_TEXT_2, LV_SYMBOL_SETTINGS));
    return gear;
}

/* Big title like the iPhone Home, with the one thing the Desk is for on the right. */
static int header(lv_obj_t *p, int y, int open)
{
    lv_obj_t *t = text(p, &inter_34_bold, T_TEXT, "Agentes");
    lv_obj_set_pos(t, 0, y);
    char line[40];
    if (open) snprintf(line, sizeof line, open == 1 ? "1 precisa de você" : "%d precisam de você", open);
    else snprintf(line, sizeof line, "Tudo em dia");
    lv_obj_t *gear = gear_button(p);
    lv_obj_align(gear, LV_ALIGN_TOP_RIGHT, 0, y);
    lv_obj_t *r = text(p, &inter_20_semibold, open ? T_WARNING : T_SUCCESS, line);
    lv_obj_align_to(r, gear, LV_ALIGN_OUT_LEFT_MID, -16, 0);
    return y + 58;
}

/* The iPhone's pinned agents, used for what the Desk exists for: who is waiting on you. */
static int open_for(const char *agent) /* items waiting on the owner, without "Mais tarde" */
{
    int n = 0;
    for (int i = 0; i < s_model.n_items; i++)
        n += !strcmp(s_model.items[i].agent, agent) && !ui_dismissed(s_model.items[i].id);
    return n;
}

static int pinned(lv_obj_t *p, int y)
{
    const char *seen_agents[DESK_MAX_ITEMS];
    int n = 0;
    for (int i = 0; i < s_model.n_items && n < PIN_MAX; i++) { /* more would fall off the list */
        const desk_item_t *it = &s_model.items[i];
        if (ui_dismissed(it->id)) continue;
        bool dup = false;
        for (int k = 0; k < n; k++) dup |= !strcmp(seen_agents[k], it->agent);
        const desk_agent_t *a = desk_model_agent(&s_model, it->agent);
        if (dup || !a) continue;
        seen_agents[n] = it->agent;
        lv_obj_t *col = box(p);
        lv_obj_set_pos(col, n * (PIN_W + 8), y);
        lv_obj_set_size(col, PIN_W, PIN_AV + 34);
        lv_obj_set_style_radius(col, 14, 0);
        lv_obj_set_style_bg_color(col, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(col, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(col, pinned_clicked, LV_EVENT_CLICKED, (void *)a);
        bool fresh = lv_tick_elaps(seen_ms(it->id)) < NOTIFY_MS;
        lv_obj_t *face = ui_mascot(col, a, PIN_AV, fresh ? "notify" : "");
        lv_obj_align(face, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_remove_flag(face, LV_OBJ_FLAG_CLICKABLE);
        face_t *f = face_of(face);
        if (f && fresh) f->notify_until = seen_ms(it->id) + NOTIFY_MS;
        if (f && lv_tick_elaps(seen_ms(it->id)) < 3000) hop(f->box, 300); /* just arrived: its agent jumps */
        char count[12];
        int c = open_for(a->id);
        snprintf(count, sizeof count, "%d", c > 9 ? 9 : c);
        badge(face, T_AMBER_TOP, T_AMBER_BOTTOM, count);
        lv_obj_t *name = text(col, &inter_17, T_TEXT_2, a->name);
        one_line(name, PIN_W);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(name, LV_ALIGN_BOTTOM_MID, 0, 0);
        n++;
    }
    return n ? y + PIN_AV + 34 + 8 : y;
}

/* iPhone Home chat row: mascot, name + title, last message; inset hairline below. */
static void agent_row(lv_obj_t *parent, const desk_agent_t *a, int x, int y)
{
    lv_obj_t *row = box(parent);
    lv_obj_set_pos(row, x, y);
    lv_obj_set_size(row, ROW_W, ROW_H);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(T_CONTROL_ACTIVE), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, row_clicked, LV_EVENT_CLICKED, (void *)a);

    lv_obj_t *face = ui_mascot(row, a, ROW_AV, rest_state(a));
    lv_obj_align(face, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_remove_flag(face, LV_OBJ_FLAG_CLICKABLE); /* the row opens the item or winks */
    lv_obj_add_event_cb(row, row_long_pressed, LV_EVENT_LONG_PRESSED, face); /* deleted with the row */
    if (open_for(a->id)) {
        badge(face, T_AMBER_TOP, T_AMBER_BOTTOM, "!");
    } else if (a->unread) {
        char n[8];
        snprintf(n, sizeof n, "%u", a->unread > 99 ? 99 : a->unread);
        badge(face, T_PLUM_TOP, T_PLUM_BOTTOM, n);
    }
    lv_obj_t *ts = text(row, &inter_17, T_MUTED, a->ts);
    lv_obj_align(ts, LV_ALIGN_TOP_RIGHT, -4, 14);
    lv_obj_t *name = text(row, &inter_20_semibold, T_TEXT, a->name);
    int line_w = ROW_W - TEXT_X - 64;
    lv_obj_update_layout(name);
    one_line(name, LV_MIN(lv_obj_get_width(name), line_w));
    lv_obj_set_pos(name, TEXT_X, 12);
    lv_obj_update_layout(name);
    int room = line_w - lv_obj_get_width(name) - 8; /* the title takes what the name leaves */
    if (a->title[0] && room >= 64) {
        lv_obj_t *title = text(row, &inter_17, T_SUPPORT, a->title);
        lv_obj_update_layout(title);
        one_line(title, LV_MIN(lv_obj_get_width(title), room));
        lv_obj_align_to(title, name, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -2);
    }
    char working[sizeof a->preview + 32];
    snprintf(working, sizeof working, a->preview[0] ? S_WORKING_FMT : "Trabalhando…", a->preview);
    bool busy = a->state == DESK_WORKING;
    lv_obj_t *preview = text(row, &inter_17, busy ? T_LILAC : T_MUTED, busy ? working : a->preview);
    one_line(preview, ROW_W - TEXT_X - 8);
    lv_obj_set_pos(preview, TEXT_X, 44);
    lv_obj_t *sep = box(row);
    lv_obj_set_size(sep, ROW_W - TEXT_X, 1);
    lv_obj_set_pos(sep, TEXT_X, ROW_H - 1);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sep, lv_color_hex(T_SEPARATOR), 0);
}

static void island_clicked(lv_event_t *e)
{
    (void)e;
}

static void render_island(void)
{
    lv_obj_add_flag(s_island, LV_OBJ_FLAG_HIDDEN); /* v2 follows the iPhone Home: no notch island */
}

/* Folder sections in normal case, rows in two columns. */
static int grid(lv_obj_t *parent, int y)
{
    int folder = 0, sections = 0;
    for (int i = 0; i < s_model.n_agents;) {
        int end = s_model.n_agents;
        const char *title = NULL;
        if (folder < s_model.n_folders && s_model.folders[folder].first == i) {
            const desk_folder_t *f = &s_model.folders[folder++];
            title = f->name[0] ? f->name : NULL;
            end = f->first + f->count;
        } else if (folder < s_model.n_folders) {
            end = s_model.folders[folder].first;
        }
        if (!title && sections) title = "Outros"; /* loose agents after a folder are not its members */
        if (title) {
            y += sections ? 30 : 8; /* iPhone: 30 above a section, none below the title */
            lv_obj_t *fh = text(parent, &inter_20_semibold, T_TEXT_2, title);
            lv_obj_set_pos(fh, 0, y);
            y += 30;
        }
        sections++;
        for (; i < end; i++) {
            agent_row(parent, &s_model.agents[i], 0, y);
            y += ROW_H;
        }
    }
    return y;
}

static void update_fade(void)
{
    if (lv_obj_get_scroll_bottom(s_list) > 0) lv_obj_remove_flag(s_fade, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_fade, LV_OBJ_FLAG_HIDDEN);
}

static void list_scrolled(lv_event_t *e)
{
    (void)e;
    update_fade();
}

static void render_list(int32_t keep_y)
{
    lv_obj_clean(s_list);
    int beyond = s_model.pending_total > s_model.n_items ? s_model.pending_total - s_model.n_items : 0;
    int y = header(s_list, 8, open_items() + beyond); /* items past the 8 sent still wait */
    y = pinned(s_list, y);
    y = grid(s_list, y);
    lv_obj_t *spacer = box(s_list);
    lv_obj_set_size(spacer, 1, MARGIN + 24);
    lv_obj_set_pos(spacer, 0, y);
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, keep_y, LV_ANIM_OFF);
    update_fade();
}

bool ui_screen_off(void) { return s_power == POWER_OFF; }

static bool s_boot_dark; /* started by a software reset (OTA at night): stay dark until touched */

void ui_boot_dark(void) /* the backlight was never switched on: wait dark until touched or needed */
{
    s_boot_dark = true;
    s_power = POWER_OFF;
    lv_obj_remove_flag(s_wake, LV_OBJ_FLAG_HIDDEN);
}

static lv_opa_t list_opacity(void) /* night dims, offline greys: one rule for both callers */
{
    return s_power == POWER_NIGHT ? LV_OPA_50 : s_online ? LV_OPA_COVER : LV_OPA_40;
}

void ui_panel_moved(void)
{
    lv_obj_set_size(s_list, PANEL_X - MARGIN - 16, BOARD_H - 12);
    lv_obj_set_size(s_fade, PANEL_X, 40);
    lv_obj_align(s_fade, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    if (s_boot_gear) lv_obj_set_pos(s_boot_gear, PANEL_X - MARGIN - 48, MARGIN); /* stays left of the panel */
    ui_invalidate(); /* rows are built at the list width: rebuild once the owner lets go */
}

static void power_timer(lv_timer_t *t)
{
    (void)t;
    int64_t now = desk_now();
    board_backlight_retry(); /* a switch lost on the shared I2C bus is sent again */
    static uint32_t s_last_inactive;
    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (inactive < s_last_inactive) s_boot_dark = false; /* someone touched the screen */
    s_last_inactive = inactive;
    uint32_t idle = inactive / 1000;
    if (s_boot_dark) idle += POWER_IDLE_S; /* the reboot was not a touch: count as long idle */
    /* real touches only: a new item's wake-up is not someone typing or in Settings */
    if (board_touch_idle_ms() >= 60000) ui_sheet_keyboard_away(); /* a keyboard left open must not freeze updates */
    if (board_touch_idle_ms() >= 120000) ui_settings_idle();
    if (s_boot_dark && !desk_clock_live()) return; /* a resent snapshot's time may say day at night */
    power_t p = power_tick(now ? now + DESK_TZ_OFFSET_S : 12 * 3600, idle, open_items(), settings_get("ui.night", true),
                           settings_get("ui.sleep", true));
    if (p == s_power) return;
    bool was_off = s_power == POWER_OFF, flips_night = (s_power == POWER_NIGHT) != (p == POWER_NIGHT);
    bool was_resting = was_off || s_power == POWER_NIGHT;
    s_power = p;
    if (p == POWER_ON && was_resting && board_touch_idle_ms() < 3000) {
        wave(); /* the owner is back: hello */
        static int32_t s_greeted = -1;
        int64_t now = desk_now();
        int hour = now ? (int)(((now + DESK_TZ_OFFSET_S) % 86400) / 3600) : -1;
        if (hour >= 5 && hour < 12 && local_day() != s_greeted) { /* the first wake of the morning */
            s_greeted = local_day();
            ui_notice("Bom dia!");
        }
    }
    if (flips_night) ui_invalidate(); /* the crew falls asleep, or wakes up */
    ESP_LOGI("ui", "power %s (idle %lus)", p == POWER_OFF ? "off" : p == POWER_NIGHT ? "night" : "on", (unsigned long)idle);
    if (p == POWER_OFF) {
        lv_obj_remove_flag(s_wake, LV_OBJ_FLAG_HIDDEN);
        board_backlight(false);
        return;
    }
    if (was_off) {
        board_backlight(true);
        lv_obj_add_flag(s_wake, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *scr = lv_screen_active(); /* night: black canvas, everything dimmed */
    lv_obj_set_style_bg_color(scr, lv_color_hex(p == POWER_NIGHT ? 0x000000 : T_SHEET), 0);
    lv_obj_set_style_opa(s_list, list_opacity(), 0);
    ui_panel_dim(p == POWER_NIGHT); /* the panel would stay bright on a black night canvas */
    lv_opa_t night = p == POWER_NIGHT ? LV_OPA_50 : LV_OPA_COVER; /* and the bottom bar and pill */
    lv_obj_set_style_opa(s_banner, night, 0);
    lv_obj_set_style_opa(s_link, night, 0);
    lv_obj_set_style_opa(s_fade, p == POWER_NIGHT ? LV_OPA_TRANSP : LV_OPA_COVER, 0); /* grey band on black */
}

static void wake_tapped(lv_event_t *e)
{
    (void)e;
    s_boot_dark = false;
    lv_display_trigger_activity(NULL);
    power_timer(NULL);
}

/* Faces still waiting for their render ask again in small batches: the send queue holds 16,
 * and the first screen alone needs 40+ avatars. */
static void refill_tick(lv_timer_t *t)
{
    (void)t;
    int asked = 0;
    for (int i = -1; i < s_n_faces && asked < 6; i++) { /* -1: the panel's face */
        face_t *f = i < 0 ? &s_sheet_face : &s_faces[i];
        if (!f->box) continue;
        const char *sha = f->agent->avatar, *state; /* the still face first, then its strip */
        if (!avatar_cache_get(sha)) state = "";
        else if (f->state[0] && !anim_cache_get(sha, f->state)) state = f->state;
        else continue;
        if (once(sha, state)) {
            bool ok = state[0] ? desk_request_anim(sha, state) : desk_request_avatar(sha);
            if (!ok) forget(sha, state);
            f->waits = 0;
            asked++;
        } else if (++f->waits >= 5) { /* ~10 s with no answer: the request was lost, ask again */
            forget(sha, state);
            f->waits = 0;
        }
    }
}

static void motion_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    for (int i = 0; i < s_n_faces; i++) {
        face_t *f = &s_faces[i];
        if (!f->box || !f->notify_until || (int32_t)(now - f->notify_until) < 0) continue;
        f->notify_until = 0; /* notify played long enough: rest on the still frame */
        face_still(f);
        fill_face(f);
    }
}

static void minute_tick(lv_timer_t *t);
static void pending_tick(lv_timer_t *t);

void ui_init(void)
{
    anim_cache_on_evict(ui_forget);
    avatar_cache_on_evict(ui_forget);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(T_SHEET), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_list = box(scr);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE); /* drags on empty space still scroll */
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_size(s_list, PANEL_X - MARGIN - 16, BOARD_H - 12);
    lv_obj_set_pos(s_list, MARGIN, 12);
    lv_obj_add_event_cb(s_list, list_scrolled, LV_EVENT_SCROLL_END, NULL);

    s_fade = box(scr); /* hints that the list continues below */
    lv_obj_set_size(s_fade, PANEL_X, 40);
    lv_obj_align(s_fade, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(s_fade, lv_color_hex(T_SHEET), 0);
    lv_obj_set_style_bg_grad_color(s_fade, lv_color_hex(T_SHEET), 0);
    lv_obj_set_style_bg_main_opa(s_fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(s_fade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(s_fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(s_fade, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_fade, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_fade, LV_OBJ_FLAG_HIDDEN);

    lv_timer_create(motion_tick, 5000, NULL);
    lv_timer_create(alive_tick, 12000, NULL);
    lv_timer_create(refill_tick, 2000, NULL);
    s_wake = box(lv_layer_sys());
    lv_obj_set_size(s_wake, BOARD_W, BOARD_H);
    lv_obj_add_flag(s_wake, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_wake, wake_tapped, LV_EVENT_PRESSED, NULL);
    lv_obj_add_flag(s_wake, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(power_timer, 1000, NULL);
    lv_timer_create(pending_tick, 300, NULL);
    ui_panel_init();

    s_island = box(scr);
    lv_obj_set_style_bg_opa(s_island, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_island, lv_color_hex(T_NOTCH), 0);
    lv_obj_set_style_radius(s_island, R_ISLAND, 0);
    lv_obj_set_size(s_island, LV_SIZE_CONTENT, ISLAND_H + R_ISLAND);
    lv_obj_set_style_min_width(s_island, 280, 0);
    lv_obj_set_style_pad_top(s_island, R_ISLAND, 0);
    lv_obj_set_style_pad_hor(s_island, 28, 0);
    lv_obj_set_flex_flow(s_island, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_island, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_island, 12, 0);
    lv_obj_align(s_island, LV_ALIGN_TOP_MID, 0, -R_ISLAND); /* top corners off-screen: a notch */
    lv_obj_add_flag(s_island, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_island, island_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_island, LV_OBJ_FLAG_HIDDEN);

    s_status = text(scr, &inter_31_semibold, T_TEXT_2, "");
    lv_obj_center(s_status);
    s_boot_gear = gear_button(scr); /* Wi-Fi is fixable before the first snapshot, too */
    lv_obj_set_pos(s_boot_gear, PANEL_X - MARGIN - 48, MARGIN); /* left of the panel, which covers the right */

    s_link = box(scr);
    lv_obj_set_style_bg_opa(s_link, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_link, lv_color_hex(T_RAISED), 0);
    lv_obj_set_style_radius(s_link, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(s_link, 14, 0);
    lv_obj_set_style_pad_ver(s_link, 6, 0);
    lv_obj_set_size(s_link, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_t *l = text(s_link, &inter_20_semibold, T_WARNING, "Sem conexão");
    lv_obj_center(l);
    lv_obj_set_style_border_width(s_link, 1, 0);
    lv_obj_set_style_border_color(s_link, lv_color_hex(T_WARNING), 0);
    lv_timer_create(minute_tick, 60 * 1000, NULL);

    s_banner = box(scr); /* bridge status (degraded) across the bottom */
    lv_obj_set_size(s_banner, BOARD_W, 48);
    lv_obj_align(s_banner, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(s_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_banner, lv_color_hex(T_WARNING), 0);
    lv_obj_t *bl = text(s_banner, &inter_20_semibold, T_PRIMARY_BTN_TEXT, "");
    lv_obj_center(bl);
    lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_link, LV_ALIGN_BOTTOM_LEFT, PAD, -PAD);
    lv_obj_add_flag(s_link, LV_OBJ_FLAG_HIDDEN);
}

void ui_status(const char *s)
{
    lv_label_set_text(s_status, s);
    lv_obj_center(s_status);
}

void ui_bridge_alive(void) /* a tick on a live link: the data on screen is current */
{
    if (s_online && s_rendered) s_last_snapshot = desk_now();
}

static void refresh_link_pill(void)
{
    lv_obj_t *l = lv_obj_get_child(s_link, 0);
    char since[24], txt[64];
    age_label(desk_now(), s_last_snapshot, since, sizeof since);
    snprintf(txt, sizeof txt, since[0] ? "Sem conexão · atualizado %s" : "Sem conexão", since);
    lv_label_set_text(l, txt);
}

void ui_render_failed(const char *sha, const char *state)
{
    /* the key stays asked: refill_tick asks again after ~10 s, never every 2 s */
    (void)sha;
    (void)state;
}

void ui_link(bool connected)
{
    s_online = connected;
    if (connected) reqset_clear(&s_req); /* requests lost with the old link are asked again */
    lv_obj_set_style_opa(s_list, list_opacity(), 0);
    if (connected) {
        lv_obj_add_flag(s_link, LV_OBJ_FLAG_HIDDEN);
    } else {
        refresh_link_pill();
        lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN); /* the bridge's hint is stale offline; it resends on hello */
        lv_obj_remove_flag(s_link, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_link);
    }
}

static void minute_tick(lv_timer_t *t)
{
    (void)t;
    char txt[24];
    for (int i = 0; i < s_n_ages; i++) {
        age_label(desk_now(), s_age_created[i], txt, sizeof txt);
        lv_label_set_text(s_ages[i], txt);
    }
    if (!s_online) refresh_link_pill();
}

void ui_status_banner(bool degraded, const char *detail)
{
    const char *msg = !strcmp(detail, "schema") ? "Bridge precisa de atualização"
                      : !strcmp(detail, "automation_off") ? "Ative Scripts locais no OpenBot"
                                                          : NULL;
    if (!degraded || !msg) {
        lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(lv_obj_get_child(s_banner, 0), msg);
    lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_banner);
}


/* Rebuilding the screen costs ~250 ms: never while the owner is touching it or reading a
 * sheet, and never when nothing visible changed. */
static void pending_tick(lv_timer_t *t)
{
    (void)t;
    if (s_has_pending) ui_render(&s_pending);
}

void ui_invalidate(void)
{
    s_hash = 0;
    if (!s_has_pending && s_rendered) {
        s_pending = s_model;
        s_has_pending = true; /* pending_tick rebuilds once the owner stops touching */
    }
}

static void notice_hide(lv_timer_t *t)
{
    (void)t;
    s_notice_timer = NULL;
    if (s_notice) lv_obj_add_flag(s_notice, LV_OBJ_FLAG_HIDDEN);
}

/* "Vendas terminou": a capsule over the bottom of the list for 6 s. */
const desk_agent_t *ui_agent(const char *id) { return desk_model_agent(&s_model, id); }

void ui_reply_failed(const char *agent_id)
{
    const desk_agent_t *a = ui_agent(agent_id);
    char t[96];
    snprintf(t, sizeof t, "Resposta para %s não foi enviada", a ? a->name : "um agente");
    ui_alert(t);
}

static void notice(const char *msg, uint32_t color);

void ui_notice(const char *msg) { notice(msg, T_SUCCESS); }
void ui_alert(const char *msg) { notice(msg, T_WARNING); }

static void notice(const char *msg, uint32_t color)
{
    if (!s_notice) {
        s_notice = box(lv_layer_top());
        lv_obj_set_size(s_notice, LV_SIZE_CONTENT, 52);
        lv_obj_set_style_pad_hor(s_notice, 22, 0);
        lv_obj_set_style_radius(s_notice, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s_notice, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_notice, lv_color_hex(T_RAISED), 0);
        lv_obj_set_style_border_width(s_notice, 1, 0);
        lv_obj_set_style_border_color(s_notice, lv_color_hex(T_SUCCESS), 0);
        lv_obj_set_flex_flow(s_notice, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_notice, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(s_notice, 10, 0);
        lv_obj_t *dot = box(s_notice);
        lv_obj_set_size(dot, 10, 10);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(T_SUCCESS), 0);
        lv_obj_t *l = text(s_notice, &inter_20_semibold, T_TEXT, "");
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(l, lv_font_get_line_height(&inter_20_semibold)); /* DOTS cuts only past the height */
    }
    /* the panel can move: widths follow it on every show */
    lv_obj_set_style_max_width(lv_obj_get_child(s_notice, 1), PANEL_X - 2 * MARGIN - 70, 0); /* long name: "…" */
    lv_obj_set_style_max_width(s_notice, PANEL_X - 2 * MARGIN, 0);
    lv_obj_set_style_border_color(s_notice, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(lv_obj_get_child(s_notice, 0), lv_color_hex(color), 0);
    lv_label_set_text(lv_obj_get_child(s_notice, 1), msg);
    lv_obj_remove_flag(s_notice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_notice); /* keyboards and Settings are created later on the same layer */
    lv_obj_set_style_opa(s_notice, s_power == POWER_NIGHT ? LV_OPA_50 : LV_OPA_COVER, 0); /* dim like the rest */
    lv_obj_update_layout(s_notice);
    int32_t bottom = BOARD_H; /* sit above an open keyboard (composer or Settings), never on its keys */
    lv_obj_t *top = lv_layer_top();
    for (uint32_t i = 0; i < lv_obj_get_child_count(top); i++) {
        lv_obj_t *c = lv_obj_get_child(top, i);
        if (lv_obj_check_type(c, &lv_keyboard_class) && !lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN))
            bottom = lv_obj_get_y(c);
    }
    int32_t x = (PANEL_X - lv_obj_get_width(s_notice)) / 2;
    lv_obj_set_pos(s_notice, x > 0 ? x : 0, bottom - 52 - 20);
    if (s_notice_timer) lv_timer_delete(s_notice_timer);
    s_notice_timer = lv_timer_create(notice_hide, 6000, NULL);
    lv_timer_set_repeat_count(s_notice_timer, 1);
}

/* Keep the panel in step with the snapshot (Review Focus 1) and show the first agent that
 * needs you when the panel is empty and something new arrives. */
static void panel_follow(int fresh) /* fresh: index of a just-arrived item, -1 none */
{
    const char *agent = ui_sheet_agent();
    if (agent) {
        char shown[64];
        snprintf(shown, sizeof shown, "%s", agent);
        const desk_agent_t *a = desk_model_agent(&s_model, shown);
        switch (panel_next(&s_model, shown, ui_sheet_item(), ui_dismissed)) {
        case PANEL_TO_ITEM: ui_sheet_show(first_item_for(shown), a); break;
        case PANEL_TO_AGENT: ui_sheet_show(NULL, a); break;
        case PANEL_CLOSE: ui_sheet_close(); break;
        default: ui_sheet_rebind(a); break; /* same agent, maybe another slot in the new model */
        }
        return;
    }
    if (fresh < 0 && s_rendered_once) return;
    s_rendered_once = true;
    if (fresh >= 0) { /* what just arrived, not an older item the owner closed */
        ui_sheet_show(&s_model.items[fresh], desk_model_agent(&s_model, s_model.items[fresh].agent));
        return;
    }
    for (int i = 0; i < s_model.n_items; i++) {
        if (ui_dismissed(s_model.items[i].id)) continue;
        ui_sheet_show(&s_model.items[i], desk_model_agent(&s_model, s_model.items[i].agent));
        return;
    }
}

void ui_render(const desk_model_t *m)
{
    if (m != &s_pending) { /* a new snapshot (not a deferred replay): did anyone finish? */
        s_last_snapshot = desk_now(); /* only the bridge refreshes "atualizado há", never a replay */
        char t[96];
        if (s_seen_any && finished_notice(&s_last_seen, m, t, sizeof t)) ui_notice(t);
        if (s_seen_any && failed_notice(&s_last_seen, m, t, sizeof t)) ui_alert(t); /* a failure outranks "terminou" */
        s_last_seen = *m;
        s_seen_any = true;
    }
    int open = 0; /* the agent grid shows when nothing waits or when the crew is expanded */
    for (int i = 0; i < m->n_items; i++) open += !ui_dismissed(m->items[i].id);
    (void)open;
    uint32_t hash = desk_model_view_hash(m, true); /* the agent list is always on screen */
    if (s_rendered && hash == s_hash) {
        if (m != &s_model) s_model = *m; /* same layout: cards keep pointing at the same slots */
        s_has_pending = false;
        return;
    }
    bool busy = lv_display_get_inactive_time(NULL) < 1500 || ui_sheet_busy(); /* typing survives snapshots */
    if (s_rendered && busy) {
        if (m != &s_pending) s_pending = *m;
        s_has_pending = true;
        return;
    }
    s_has_pending = false;
    bool first = !s_rendered; /* after a reboot every waiting item looks fresh */
    s_rendered = true;
    s_hash = hash;
    int32_t keep_y = lv_obj_get_scroll_y(s_list);
    int64_t prev_now = first ? 0 : s_model.now; /* the bridge's clock at the last screen */
    int prev_open = first ? 0 : open_items();
    s_model = *m;
    static typeof(s_seen) seen EXT_RAM_BSS_ATTR; /* 4 KB scratch: off the stack, out of internal RAM */
    int n_seen = 0;
    int fresh = -1;
    for (int i = 0; i < s_model.n_items; i++) {
        uint32_t ms = seen_ms(s_model.items[i].id);
        if (!ms) ms = reply_seen_ms(&s_model.items[i]); /* next message, same waiting conversation */
        if (!ms && prev_now && s_model.items[i].created && s_model.items[i].created < prev_now)
            ms = (lv_tick_get() - NOTIFY_MS - 1) | 1; /* existed before the last screen: already past notify */
        if (fresh < 0 && !ms && !ui_dismissed(s_model.items[i].id)) fresh = i;
        snprintf(seen[n_seen].id, sizeof seen[0].id, "%s", s_model.items[i].id);
        seen[n_seen++].ms = ms ? ms : lv_tick_get();
    }
    for (int i = 0; i < s_n_seen && n_seen < SEEN_MAX; i++) { /* absent ids keep their age for a while */
        bool here = false;
        for (int k = 0; k < s_model.n_items && !here; k++) here = !strcmp(s_seen[i].id, s_model.items[k].id);
        if (!here) seen[n_seen++] = s_seen[i];
    }
    int window = s_model.n_items;
    memcpy(s_seen, seen, sizeof seen);
    s_n_seen = n_seen;
    s_n_seen_window = window;
    s_n_ages = 0;
    if (s_boot_gear) { /* the list header has its own from now on */
        lv_obj_delete(s_boot_gear);
        s_boot_gear = NULL;
    }
    lv_obj_clean(s_list); /* faces of the old list unpin through LV_EVENT_DELETE */
    lv_obj_clean(s_island);
    s_n_faces = 0; /* list faces were deleted (and unpinned) above; the sheet face is separate */
    s_n_asleep = 0;
    ui_status("");
    render_island();
    render_list(keep_y);
    lv_obj_move_foreground(s_fade);
    lv_obj_move_foreground(s_banner); /* the bridge warning is never under the fade */
    lv_obj_move_foreground(s_island);
    lv_obj_move_foreground(s_link);
    if (fresh >= 0 && !first) lv_display_trigger_activity(NULL); /* a new item wakes the night, a reboot does not */
    panel_follow(fresh);
    if (prev_open > 0 && open_items() == 0) celebrate();
}

void ui_ack(const char *item_id, bool ok)
{
    ui_sheet_ack(item_id, ok);
}

void ui_sheet_rebind(const desk_agent_t *a)
{
    if (a && s_sheet_face.box) s_sheet_face.agent = a;
}
