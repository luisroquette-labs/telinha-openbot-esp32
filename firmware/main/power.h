#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DESK_TZ_OFFSET_S (-3 * 3600) /* pt-BR, no DST */
#ifdef DESK_TEST_IDLE
#define POWER_IDLE_S 10
#else
#define POWER_IDLE_S 600
#endif

typedef enum { POWER_ON, POWER_NIGHT, POWER_OFF } power_t;

/* now_local: epoch s shifted to local time. Night 22:00-07:00 dims; with nothing
 * waiting and no touch for POWER_IDLE_S the backlight goes off. */
/* night: the night palette setting; sleep: the screen-off-when-idle setting. */
power_t power_tick(int64_t now_local, uint32_t idle_s, int n_items, bool night, bool sleep);
