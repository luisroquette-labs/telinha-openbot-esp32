#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#define ANIM_PX 64
#define ANIM_FRAMES 16 /* gfx 2: 16 frames at ANIM_MS, the same 1.2 s loop, smoother */
#define ANIM_MS 75
#define ANIM_FRAME_BYTES (ANIM_PX * ANIM_PX * 3) /* RGB565A8: 565 plane + alpha plane */
#define ANIM_BYTES (ANIM_FRAMES * ANIM_FRAME_BYTES)
#define ANIM_CACHE_SLOTS 10

typedef struct {
    char sha[9], state[12];
    uint32_t used;
    uint8_t pins; /* faces showing this strip; pinned slots are never reused */
    uint8_t *px;
    lv_image_dsc_t frames[ANIM_FRAMES];
    const void *srcs[ANIM_FRAMES]; /* for lv_animimg_set_src() */
} anim_t;

/* LRU of mascot animation strips (bloub state, 16 x 64x64 RGB565A8) in PSRAM. */
int anim_cache_put(const char *sha, const char *state, const uint8_t *px, size_t len);
const anim_t *anim_cache_get(const char *sha, const char *state);
void anim_cache_reset(void);
void anim_cache_pin(const char *sha, const char *state, bool on);
typedef void (*cache_evict_cb)(const char *sha, const char *state);
void anim_cache_on_evict(cache_evict_cb cb); /* also called for avatars (state "") */
