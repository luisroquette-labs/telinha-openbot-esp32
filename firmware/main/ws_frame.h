#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { WS_MORE = 0, WS_MSG_TEXT = 1, WS_MSG_BINARY = 2, WS_DROPPED = -1 };

/* Reassembles WebSocket messages from frames (op 1 text, 2 binary, 0 continuation).
 * A message larger than `cap` is reported once as WS_DROPPED and discarded until fin. */
typedef struct {
    uint8_t *buf;
    size_t cap, len;
    uint8_t op;
    bool skipping;
} ws_asm_t;

int ws_asm_feed(ws_asm_t *a, uint8_t op, bool fin, const uint8_t *d, size_t n);
