#pragma once
#include <stdbool.h>

#include "desk_model.h"
#include "lvgl.h"

/* All ui_* calls must hold board_lock(). */
void ui_init(void);
void ui_status(const char *text);           /* centred message before the first snapshot */
void ui_link(bool connected);               /* "Sem conexão" pill */
void ui_render(const desk_model_t *m);      /* attention section + crew + island */
void ui_avatar_ready(const char *sha);      /* swap the colour placeholder for the mascot */
void ui_anim_ready(const char *sha, const char *state);
void ui_ack(const char *item_id, bool ok);

/* Mascot of an agent: animated when `state` has a strip (notify/thinking), else static.
 * Tapping it plays "wink" once. Used by ui.c and ui_sheet.c. */
lv_obj_t *ui_mascot(lv_obj_t *parent, const desk_agent_t *a, int size, const char *state);
lv_obj_t *ui_mascot_sheet(lv_obj_t *parent, const desk_agent_t *a, int size, const char *state);

/* Sheet for one attention item (ui_sheet.c). */
void ui_sheet_show(const desk_item_t *item, const desk_agent_t *agent);
bool ui_sheet_open(const char *item_id);    /* NULL: any sheet open */
void ui_sheet_close(void);
void ui_sheet_ack(const char *item_id, bool ok);
void ui_panel_init(void);                  /* the right-quarter chat panel */
void ui_sheet_chat(const desk_chat_t *c);  /* bridge "chat": the selected agent's messages */
const char *ui_sheet_agent(void);          /* agent shown in the panel, NULL when empty */
const char *ui_sheet_item(void);           /* item shown, "" for the plain conversation */
bool ui_screen_off(void);                    /* backlight off for idleness */
void ui_sheet_keyboard_away(void);          /* hide an idle keyboard; the draft is kept */
bool ui_sheet_has_draft(void);              /* a half-typed reply exists */
bool ui_sheet_busy(void);                  /* typing or waiting for an ack: keep the panel as is */
void ui_sheet_rebind(const desk_agent_t *a); /* the model moved: repoint the panel's mascot */
bool desk_request_chat(const char *agent_id); /* main.c: {"t":"open"} */
bool ui_dismissed(const char *item_id);     /* "Ver depois" (local, until a newer message) */
void ui_dismiss(const char *item_id);
void ui_render_failed(const char *sha, const char *state);
const desk_agent_t *ui_agent(const char *id); /* the shown model's agent, NULL if gone */
void ui_bridge_alive(void);               /* a tick arrived on a live link */
void ui_boot_dark(void);                  /* any reboot but power-on: start dark until touched or needed */
void ui_panel_dim(bool dim);
int ui_panel_x(void);                     /* ui_sheet.c: left edge of the chat panel */
void ui_panel_moved(void);                /* ui.c: the divider moved, reflow the list */
void ui_sheet_reflow(void);               /* ui_sheet.c: rebuild the open conversation at the new width */              /* ui_sheet.c: night dims the panel like the list */
void ui_sent(bool ok);                   /* a send from the panel was acked: score or shake */
void ui_sheet_face_wink(void);            /* the panel mascot winks (a sent reply) */
void ui_reply_failed(const char *agent_id); /* a typed reply to an agent not on screen failed */
void ui_alert(const char *text);        /* the same capsule, in the warning color */
void ui_notice(const char *text);       /* bottom capsule, 6 s */
void ui_invalidate(void); /* something not in the model changed (e.g. a card dismissed) */
void ui_status_banner(bool degraded, const char *detail);
bool desk_clock_live(void); /* main.c: the clock came from a tick, not a stale snapshot */
int64_t desk_now(void); /* bridge clock (epoch s), advanced locally between snapshots; main.c */

/* Implemented in main.c: protocol messages to the bridge. */
bool desk_send_decision(const char *item_id, bool accept);
bool desk_send_answer(const char *item_id, const desk_item_t *item, const bool chosen[][4]);
bool desk_send_reply(const char *agent_id, const char *text);
bool desk_request_avatar(const char *sha);
bool desk_request_anim(const char *sha, const char *state);
