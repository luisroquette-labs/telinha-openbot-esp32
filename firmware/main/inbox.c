#include "inbox.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#define IN_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define IN_FREE(p) heap_caps_free(p)
static SemaphoreHandle_t s_mu;
void inbox_init(void) { s_mu = xSemaphoreCreateMutex(); }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
#define DROP_LOG() ESP_LOGW("inbox", "drop")
#else
#define IN_ALLOC(n) malloc(n)
#define IN_FREE(p) free(p)
void inbox_init(void) {}
static void lock(void) {}
static void unlock(void) {}
#define DROP_LOG() ((void)0)
#endif

static inbox_msg_t s_q[INBOX_DEPTH];
static int s_head, s_count;
static bool s_dropped; /* the next queued message follows a drop */

static bool head_has(const char *json, size_t len, const char *tag) /* the "t" value sits up front */
{
    size_t n = len < 32 ? len : 32, k = strlen(tag);
    for (size_t i = 0; i + k <= n; i++) {
        if (!memcmp(json + i, tag, k)) return true;
    }
    return false;
}

static bool is_media(inbox_kind_t k) { return k == INBOX_MEDIA || k == INBOX_BINARY; }

static void remove_at(int i) /* i: position from the head; caller holds the lock */
{
    IN_FREE(s_q[(s_head + i) % INBOX_DEPTH].data);
    for (int k = i; k + 1 < s_count; k++) s_q[(s_head + k) % INBOX_DEPTH] = s_q[(s_head + k + 1) % INBOX_DEPTH];
    s_count--;
}

static bool post(inbox_kind_t kind, const uint8_t *d, size_t n)
{
    uint8_t *copy = IN_ALLOC(n + 1);
    if (!copy) {
        lock();
        s_dropped = true;
        unlock();
        DROP_LOG();
        return false;
    }
    memcpy(copy, d, n);
    copy[n] = 0;
    lock();
    if (kind == INBOX_SNAPSHOT) {
        for (int i = 0; i < s_count; i++) {
            inbox_msg_t *m = &s_q[(s_head + i) % INBOX_DEPTH];
            if (m->kind == INBOX_SNAPSHOT) {
                IN_FREE(m->data);
                m->data = copy;
                m->len = n;
                unlock();
                return true;
            }
        }
    }
    if (s_count == INBOX_DEPTH && !is_media(kind)) { /* acks, snapshots and link news beat a picture */
        for (int i = 0; i < s_count; i++) {
            inbox_kind_t k = s_q[(s_head + i) % INBOX_DEPTH].kind;
            if (!is_media(k)) continue;
            bool pair = k == INBOX_MEDIA && i + 1 < s_count && s_q[(s_head + i + 1) % INBOX_DEPTH].kind == INBOX_BINARY;
            if (pair) remove_at(i + 1);
            remove_at(i); /* the whole pair: an orphan header would just take the slot back */
            s_dropped = true;
            break;
        }
    }
    if (s_count == INBOX_DEPTH) {
        s_dropped = true;
        unlock();
        IN_FREE(copy);
        DROP_LOG();
        return false;
    }
    s_q[(s_head + s_count) % INBOX_DEPTH] = (inbox_msg_t){.kind = kind, .data = copy, .len = n, .after_drop = s_dropped};
    s_dropped = false;
    s_count++;
    unlock();
    return true;
}

bool inbox_post_text(const char *json, size_t len)
{
    inbox_kind_t k = head_has(json, len, "\"snapshot\"")                                       ? INBOX_SNAPSHOT
                     : head_has(json, len, "\"avatar\"") || head_has(json, len, "\"anim\"") ? INBOX_MEDIA
                                                                                          : INBOX_TEXT;
    return post(k, (const uint8_t *)json, len);
}

bool inbox_post_binary(const uint8_t *d, size_t n)
{
    return post(INBOX_BINARY, d, n);
}

bool inbox_next(inbox_msg_t *out)
{
    lock();
    if (!s_count) {
        unlock();
        return false;
    }
    *out = s_q[s_head];
    s_head = (s_head + 1) % INBOX_DEPTH;
    s_count--;
    unlock();
    return true;
}

void inbox_free(inbox_msg_t *m)
{
    IN_FREE(m->data);
    m->data = NULL;
}

void inbox_reset(void)
{
    inbox_msg_t m;
    while (inbox_next(&m)) inbox_free(&m);
    s_head = 0;
    s_dropped = false;
}
