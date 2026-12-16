#include "backoff.h"

uint32_t backoff_next_ms(uint32_t prev)
{
    if (prev == 0) return 1000;
    return prev >= 7500 ? 15000 : prev * 2;
}
