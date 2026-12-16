#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#define AVATAR_PX 64 /* bridge crops and dithers to 64: shown 1:1 */
#define AVATAR_BYTES (AVATAR_PX * AVATAR_PX * 3) /* RGB565A8 (gfx 2) */
#define AVATAR_CACHE_SLOTS 48

typedef struct {
    char sha[9];
    uint32_t used;
    uint8_t pins;
    uint8_t *px;
    lv_image_dsc_t dsc;
} avatar_t;

/* LRU of rendered mascots (ARGB8888, 96x96) keyed by the bridge's 8-hex sha. */
int avatar_cache_put(const char *sha, const uint8_t *px, size_t len);
const avatar_t *avatar_cache_get(const char *sha);
int avatar_cache_count(void);
void avatar_cache_reset(void);
void avatar_cache_pin(const char *sha, bool on);
void avatar_cache_on_evict(void (*cb)(const char *sha, const char *state));
