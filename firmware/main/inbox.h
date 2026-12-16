#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define INBOX_DEPTH 8

/* MEDIA: an {"t":"avatar"|"anim"} header, paired with the BINARY after it; both are re-asked if lost */
typedef enum { INBOX_TEXT, INBOX_SNAPSHOT, INBOX_MEDIA, INBOX_BINARY } inbox_kind_t;

typedef struct {
    inbox_kind_t kind;
    uint8_t *data; /* NUL-terminated for text; owned by the receiver after inbox_next */
    size_t len;
    bool after_drop; /* an earlier message was dropped right before this one: pairings broke */
} inbox_msg_t;

/* Websocket task -> LVGL task hand-off. Copies the payload into PSRAM. A pending
 * snapshot is replaced in place by a newer one (latest wins, keeps its slot).
 * When full, a snapshot or control text evicts the oldest media pair (header + binary,
 * re-asked later); otherwise the new message is dropped and false returned (also when
 * out of memory). */
void inbox_init(void); /* once, before any task posts */
bool inbox_post_text(const char *json, size_t len);
bool inbox_post_binary(const uint8_t *d, size_t n);
bool inbox_next(inbox_msg_t *out);
void inbox_free(inbox_msg_t *m);
void inbox_reset(void);
