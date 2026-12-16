#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DRAFTS_MAX 4
#define DRAFT_LEN (4 * 400 + 1) /* the textarea caps 400 characters, up to 4 bytes each */

/* Half-typed replies, one per agent (oldest evicted), and typed replies on their way:
 * a reply that fails or never gets its ack comes back as a draft marked failed. */
typedef struct {
    char agent[64];
    char text[DRAFT_LEN];  /* what the composer holds; "" none */
    bool failed;           /* text is a typed reply that did not go */
    bool sending;          /* a typed reply is on its way: sent[] */
    char sent[DRAFT_LEN];
    uint32_t sent_ms, used;
    uint32_t quick_ms;     /* when the quick reply on its way was sent */
    bool quick;            /* a quick reply is on its way */
    bool notify;           /* just failed: drafts_tick announces it once */
} draft_t;
typedef struct {
    draft_t d[DRAFTS_MAX];
    uint32_t clock;
} drafts_t;

void drafts_put(drafts_t *s, const char *agent, const char *text); /* "" forgets; a reply on its way is kept */
const char *drafts_get(drafts_t *s, const char *agent, uint32_t now_ms, bool *failed); /* NULL: none */
void drafts_sent(drafts_t *s, const char *agent, const char *text, uint32_t now_ms);
bool drafts_acked(drafts_t *s, const char *agent, bool ok, uint32_t now_ms); /* true: it just failed */
bool drafts_any(drafts_t *s, uint32_t now_ms);
void drafts_quick_sent(drafts_t *s, const char *agent, uint32_t now_ms); /* keeps the agent's draft */
int drafts_tick(drafts_t *s, uint32_t now_ms, char out[DRAFTS_MAX][64]); /* agents whose reply just failed */
