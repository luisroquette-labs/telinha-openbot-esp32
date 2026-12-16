#include <stdio.h>
#include <string.h>

#include "idset.h"
#include "timeutil.h"
#include "ws_frame.h"
#include "../main/idset.c"
#include "../main/timeutil.c"
#include "../main/ws_frame.c"

static int fail(const char *w)
{
    fprintf(stderr, "FAIL: %s\n", w);
    return 1;
}

int main(int argc, char **argv)
{
    const char *t = argc > 1 ? argv[1] : "";
    static uint8_t buf[16];
    ws_asm_t a = {.buf = buf, .cap = sizeof buf};
    if (!strcmp(t, "text")) {
        if (ws_asm_feed(&a, 1, true, (const uint8_t *)"{}", 2) != WS_MSG_TEXT || a.len != 2) return fail("single text");
        return 0;
    }
    if (!strcmp(t, "frag")) {
        if (ws_asm_feed(&a, 2, false, (const uint8_t *)"ab", 2) != WS_MORE) return fail("first");
        if (ws_asm_feed(&a, 0, false, (const uint8_t *)"cd", 2) != WS_MORE) return fail("mid");
        if (ws_asm_feed(&a, 0, true, (const uint8_t *)"ef", 2) != WS_MSG_BINARY) return fail("last");
        return a.len == 6 && !memcmp(buf, "abcdef", 6) ? 0 : fail("content");
    }
    if (!strcmp(t, "cont")) {
        ws_asm_feed(&a, 1, false, (const uint8_t *)"x", 1);
        if (ws_asm_feed(&a, 0, true, (const uint8_t *)"y", 1) != WS_MSG_TEXT || a.len != 2) return fail("continuation kept");
        return 0;
    }
    if (!strcmp(t, "oversize")) {
        uint8_t big[20] = {0};
        if (ws_asm_feed(&a, 2, false, big, sizeof big) != WS_DROPPED) return fail("drop");
        if (ws_asm_feed(&a, 0, true, big, 2) != WS_MORE) return fail("discard until fin");
        if (ws_asm_feed(&a, 1, true, (const uint8_t *)"ok", 2) != WS_MSG_TEXT) return fail("recovers");
        return 0;
    }
    if (!strcmp(t, "stale")) { /* review finding 1: a frame older than the sheet's patience is dropped */
        if (frame_stale(1000, 1000 + FRAME_TTL_MS - 1)) return fail("fresh");
        if (!frame_stale(1000, 1000 + FRAME_TTL_MS)) return fail("stale");
        if (!frame_stale(0xFFFFFF00u, 0xFFFFFF00u + FRAME_TTL_MS + 5)) return fail("wrap");
        if (FRAME_TTL_MS >= SHEET_ACK_TIMEOUT_MS) return fail("ttl must beat the ack timeout");
        return 0;
    }
    if (!strcmp(t, "age")) {
        char b[24];
        age_label(1000, 1000, b, sizeof b);
        if (strcmp(b, "agora")) return fail("agora");
        age_label(1000 + 59 * 60, 1000, b, sizeof b);
        if (strcmp(b, "há 59 min")) return fail("59 min");
        age_label(1000 + 2 * 3600 + 5, 1000, b, sizeof b);
        if (strcmp(b, "há 2 h")) return fail("2 h");
        age_label(1000 + 3 * 86400, 1000, b, sizeof b);
        if (strcmp(b, "há 3 d")) return fail("3 d");
        age_label(1000, 0, b, sizeof b);
        if (b[0]) return fail("no created");
        return 0;
    }
    if (!strcmp(t, "idset")) {
        idset_t s = {0};
        idset_add(&s, "a");
        idset_add(&s, "b");
        if (!idset_has(&s, "a") || !idset_has(&s, "b") || idset_has(&s, "c")) return fail("has");
        for (int i = 0; i < IDSET_MAX + 5; i++) {
            char id[8];
            snprintf(id, sizeof id, "x%d", i);
            idset_add(&s, id);
        }
        if (!idset_has(&s, "b") && s.n != IDSET_MAX) return fail("capacity");
        return 0;
    }
    if (!strcmp(t, "ack")) {
        /* 4 s send retry + the bridge's 5 s OpenBot call outlast a 5 s wait,
         * and "Não funcionou" then invites a second, duplicate reply */
        if (SHEET_ACK_TIMEOUT_MS < FRAME_TTL_MS + 5000 + 2000) return fail("ack wait covers send + bridge");
        if (sheet_ack_expired(1000, 1000 + SHEET_ACK_TIMEOUT_MS - 1)) return fail("just before");
        if (!sheet_ack_expired(1000, 1000 + SHEET_ACK_TIMEOUT_MS)) return fail("at timeout");
        if (!sheet_ack_expired(0xFFFFF000u, 0xFFFFF000u + SHEET_ACK_TIMEOUT_MS)) return fail("wrap");
        return 0;
    }
    return 3;
}
