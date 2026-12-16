#include "fw_version.h"

#include <stdio.h>

static bool parse(const char *v, unsigned out[3])
{
    int end = -1;
    return sscanf(v, "%u.%u.%u%n", &out[0], &out[1], &out[2], &end) == 3 && end > 0 && v[end] == 0;
}

bool fw_version_newer(const char *cur, const char *cand)
{
    unsigned a[3], b[3];
    if (!parse(cur, a) || !parse(cand, b)) return false;
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return b[i] > a[i];
    }
    return false;
}

bool ota_can_restart(uint32_t idle_ms, bool busy, bool screen_off)
{
    return !busy && (screen_off || idle_ms >= 60000);
}
