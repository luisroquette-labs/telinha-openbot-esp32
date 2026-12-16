#pragma once
#include <stdint.h>

/* Reconnect delay: 1 s doubling to a 15 s cap; prev = 0 starts over. */
uint32_t backoff_next_ms(uint32_t prev);
