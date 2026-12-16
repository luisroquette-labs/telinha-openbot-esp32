#include "avatar_cache.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define CACHE_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define CACHE_FREE(p) heap_caps_free(p)
#else
#include <stdlib.h>
#define CACHE_ALLOC(n) malloc(n)
#define CACHE_FREE(p) free(p)
#endif

static avatar_t s_slots[AVATAR_CACHE_SLOTS];
static uint32_t s_clock;
static void (*s_evict)(const char *sha, const char *state);

void avatar_cache_on_evict(void (*cb)(const char *sha, const char *state)) { s_evict = cb; }

static avatar_t *find(const char *sha)
{
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) {
        if (s_slots[i].px && !strncmp(s_slots[i].sha, sha, sizeof s_slots[i].sha)) return &s_slots[i];
    }
    return NULL;
}

static avatar_t *victim(void)
{
    avatar_t *v = NULL;
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) {
        if (!s_slots[i].px) return &s_slots[i];
        if (!s_slots[i].pins && (!v || s_slots[i].used < v->used)) v = &s_slots[i];
    }
    return v;
}

int avatar_cache_put(const char *sha, const uint8_t *px, size_t len)
{
    if (len != AVATAR_BYTES || strlen(sha) != 8) return -1;
    avatar_t *slot = find(sha);
    if (!slot) {
        slot = victim();
        if (!slot) return -2; /* every avatar is on screen */
        if (slot->px && s_evict) s_evict(slot->sha, "");
        slot->pins = 0;
        if (!slot->px) {
            slot->px = CACHE_ALLOC(AVATAR_BYTES);
            if (!slot->px) return -1;
        }
        memcpy(slot->sha, sha, sizeof slot->sha);
    }
    memcpy(slot->px, px, AVATAR_BYTES);
    slot->used = ++s_clock;
    slot->dsc = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8,
                   .w = AVATAR_PX, .h = AVATAR_PX, .stride = AVATAR_PX * 2},
        .data_size = AVATAR_BYTES,
        .data = slot->px,
    };
    return 0;
}

const avatar_t *avatar_cache_get(const char *sha)
{
    avatar_t *slot = find(sha);
    if (slot) slot->used = ++s_clock;
    return slot;
}

int avatar_cache_count(void)
{
    int n = 0;
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) n += s_slots[i].px != NULL;
    return n;
}

void avatar_cache_pin(const char *sha, bool on)
{
    avatar_t *a = find(sha);
    if (!a) return;
    if (on) a->pins++;
    else if (a->pins) a->pins--;
}

void avatar_cache_reset(void)
{
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) CACHE_FREE(s_slots[i].px);
    memset(s_slots, 0, sizeof s_slots);
    s_clock = 0;
}
