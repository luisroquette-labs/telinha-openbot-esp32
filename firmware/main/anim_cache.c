#include "anim_cache.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define ANIM_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define ANIM_FREE(p) heap_caps_free(p)
#else
#include <stdlib.h>
#define ANIM_ALLOC(n) malloc(n)
#define ANIM_FREE(p) free(p)
#endif

static anim_t s_anims[ANIM_CACHE_SLOTS];
static uint32_t s_anim_clock;
static cache_evict_cb s_anim_evict;

void anim_cache_on_evict(cache_evict_cb cb) { s_anim_evict = cb; }

static anim_t *anim_find(const char *sha, const char *state)
{
    for (int i = 0; i < ANIM_CACHE_SLOTS; i++) {
        anim_t *a = &s_anims[i];
        if (a->px && !strcmp(a->sha, sha) && !strcmp(a->state, state)) return a;
    }
    return NULL;
}

int anim_cache_put(const char *sha, const char *state, const uint8_t *px, size_t len)
{
    if (len != ANIM_BYTES || strlen(sha) != 8 || strlen(state) >= sizeof s_anims[0].state) return -1;
    anim_t *slot = anim_find(sha, state);
    if (!slot) {
        for (int i = 0; i < ANIM_CACHE_SLOTS; i++) {
            anim_t *c = &s_anims[i];
            if (!c->px) {
                slot = c;
                break;
            }
            if (!c->pins && (!slot || c->used < slot->used)) slot = c;
        }
        if (!slot) return -2; /* every strip is on screen */
        if (slot->px && s_anim_evict) s_anim_evict(slot->sha, slot->state);
        slot->pins = 0;
        if (!slot->px) {
            slot->px = ANIM_ALLOC(ANIM_BYTES);
            if (!slot->px) return -1;
        }
        memcpy(slot->sha, sha, sizeof slot->sha);
        strcpy(slot->state, state);
    }
    memcpy(slot->px, px, ANIM_BYTES);
    slot->used = ++s_anim_clock;
    for (int f = 0; f < ANIM_FRAMES; f++) {
        slot->frames[f] = (lv_image_dsc_t){
            .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8,
                       .w = ANIM_PX, .h = ANIM_PX, .stride = ANIM_PX * 2},
            .data_size = ANIM_FRAME_BYTES,
            .data = slot->px + f * ANIM_FRAME_BYTES,
        };
        slot->srcs[f] = &slot->frames[f];
    }
    return 0;
}

const anim_t *anim_cache_get(const char *sha, const char *state)
{
    anim_t *a = anim_find(sha, state);
    if (a) a->used = ++s_anim_clock;
    return a;
}

void anim_cache_pin(const char *sha, const char *state, bool on)
{
    anim_t *a = anim_find(sha, state);
    if (!a) return;
    if (on) a->pins++;
    else if (a->pins) a->pins--;
}

void anim_cache_reset(void)
{
    for (int i = 0; i < ANIM_CACHE_SLOTS; i++) ANIM_FREE(s_anims[i].px);
    memset(s_anims, 0, sizeof s_anims);
    s_anim_clock = 0;
}
