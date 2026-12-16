#include "ws_frame.h"

#include <string.h>

int ws_asm_feed(ws_asm_t *a, uint8_t op, bool fin, const uint8_t *d, size_t n)
{
    if (op == 1 || op == 2) { /* a new message starts */
        a->op = op;
        a->len = 0;
        a->skipping = false;
    } else if (op != 0) {
        return WS_MORE; /* control frames are handled by the client */
    }
    int result = WS_MORE;
    if (!a->skipping) {
        if (a->len + n > a->cap) {
            a->skipping = true;
            result = WS_DROPPED;
        } else {
            memcpy(a->buf + a->len, d, n);
            a->len += n;
        }
    }
    if (fin) {
        bool done = !a->skipping;
        a->skipping = false;
        if (done) return a->op == 2 ? WS_MSG_BINARY : WS_MSG_TEXT;
    }
    return result;
}
