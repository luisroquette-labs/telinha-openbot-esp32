#include "power.h"

power_t power_tick(int64_t now_local, uint32_t idle_s, int n_items, bool night, bool sleep)
{
    int64_t sec = now_local % 86400;
    if (sec < 0) sec += 86400;
    int hour = (int)(sec / 3600);
    bool dark_hours = hour >= 22 || hour < 7;
    /* at night the room sleeps even if replies wait (a new item wakes it); the palette is apart */
    if (sleep && (n_items == 0 || dark_hours) && idle_s >= POWER_IDLE_S) return POWER_OFF;
    return night && dark_hours ? POWER_NIGHT : POWER_ON;
}
