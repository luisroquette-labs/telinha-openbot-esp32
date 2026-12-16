#include "timeutil.h"

#include <stdio.h>

void age_label(int64_t now, int64_t created, char *out, size_t n)
{
    if (!created) {
        out[0] = 0;
        return;
    }
    int64_t min = (now - created) / 60;
    if (min < 1) snprintf(out, n, "agora");
    else if (min < 60) snprintf(out, n, "há %d min", (int)min);
    else if (min < 24 * 60) snprintf(out, n, "há %d h", (int)(min / 60));
    else snprintf(out, n, "há %d d", (int)(min / (24 * 60)));
}

bool sheet_ack_expired(uint32_t started_ms, uint32_t now_ms)
{
    return (uint32_t)(now_ms - started_ms) >= SHEET_ACK_TIMEOUT_MS;
}

bool frame_stale(uint32_t queued_ms, uint32_t now_ms)
{
    return (uint32_t)(now_ms - queued_ms) >= FRAME_TTL_MS;
}
