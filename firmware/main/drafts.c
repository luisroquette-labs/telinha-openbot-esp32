#include "drafts.h"

#include <stdio.h>
#include <string.h>

#include "timeutil.h"

static draft_t *draft_find(drafts_t *s, const char *agent)
{
    for (int i = 0; i < DRAFTS_MAX; i++)
        if (s->d[i].agent[0] && !strcmp(s->d[i].agent, agent)) return &s->d[i];
    return NULL;
}

static bool in_flight(const draft_t *d) { return d->sending || d->quick; }

static draft_t *draft_slot(drafts_t *s, const char *agent) /* the agent's, a free one, or the oldest not in flight */
{
    draft_t *d = draft_find(s, agent), *oldest = NULL;
    for (int i = 0; !d && i < DRAFTS_MAX; i++) {
        if (!s->d[i].agent[0]) d = &s->d[i];
        else if (!in_flight(&s->d[i]) && (!oldest || s->d[i].used < oldest->used)) oldest = &s->d[i];
    }
    if (!d) d = oldest;
    if (d && strcmp(d->agent, agent)) memset(d, 0, sizeof *d);
    if (d) {
        snprintf(d->agent, sizeof d->agent, "%s", agent);
        d->used = ++s->clock;
    }
    return d;
}

static void drop_if_empty(draft_t *d)
{
    if (!d->text[0] && !in_flight(d) && !d->notify) memset(d, 0, sizeof *d);
}

/* The typed reply did not go: back into an empty composer, otherwise the owner's newer text stays. */
static void typed_failed(draft_t *d)
{
    d->sending = false;
    if (!d->text[0]) {
        snprintf(d->text, sizeof d->text, "%s", d->sent);
        d->failed = true;
    }
}

static void draft_expire(drafts_t *s, uint32_t now_ms) /* no ack in time: the reply did not go */
{
    for (int i = 0; i < DRAFTS_MAX; i++) {
        draft_t *d = &s->d[i];
        if (!d->agent[0]) continue;
        if (d->sending && sheet_ack_expired(d->sent_ms, now_ms)) {
            typed_failed(d);
            d->notify = true;
        }
        if (d->quick && sheet_ack_expired(d->quick_ms, now_ms)) {
            d->quick = false;
            d->notify = true;
        }
    }
}

void drafts_put(drafts_t *s, const char *agent, const char *text)
{
    draft_t *d = draft_find(s, agent);
    if (d && d->sending && !strcmp(text, d->sent)) return;  /* the composer still shows what is on its way */
    if (d && d->failed && !strcmp(text, d->text)) return;    /* unchanged: still "não foi enviada" */
    if (!text[0]) {
        if (d) {
            d->text[0] = 0;
            d->failed = false;
            drop_if_empty(d);
        }
        return;
    }
    if (!(d = draft_slot(s, agent))) return;
    snprintf(d->text, sizeof d->text, "%s", text);
    d->failed = false;
}

const char *drafts_get(drafts_t *s, const char *agent, uint32_t now_ms, bool *failed)
{
    draft_expire(s, now_ms);
    draft_t *d = draft_find(s, agent);
    if (!d || !d->text[0]) return NULL;
    *failed = d->failed;
    return d->text;
}

void drafts_sent(drafts_t *s, const char *agent, const char *text, uint32_t now_ms)
{
    draft_t *d = draft_slot(s, agent);
    if (!d) return;
    snprintf(d->sent, sizeof d->sent, "%s", text);
    d->sending = true;
    d->sent_ms = now_ms;
    d->text[0] = 0; /* the composer's text is what went; anything kept before is older */
    d->failed = false;
}

void drafts_quick_sent(drafts_t *s, const char *agent, uint32_t now_ms)
{
    draft_t *d = draft_slot(s, agent);
    if (d) {
        d->quick = true;
        d->quick_ms = now_ms;
    }
}

bool drafts_acked(drafts_t *s, const char *agent, bool ok, uint32_t now_ms)
{
    draft_expire(s, now_ms);
    draft_t *d = draft_find(s, agent);
    if (!d) return false;
    bool news = false;
    if (d->sending) { /* the typed reply */
        if (ok) d->sending = false;
        else {
            typed_failed(d);
            news = true;
        }
    } else if (d->quick) {
        d->quick = false;
        news = !ok;
    } else if (ok && d->failed && !strcmp(d->text, d->sent)) { /* a late ok: the typed reply arrived after all */
        d->text[0] = 0;
        d->failed = false;
    }
    if (news || ok) d->notify = false; /* announced by the caller now, or it arrived after all */
    drop_if_empty(d);
    return news;
}

bool drafts_any(drafts_t *s, uint32_t now_ms)
{
    draft_expire(s, now_ms);
    for (int i = 0; i < DRAFTS_MAX; i++)
        if (s->d[i].agent[0] && (s->d[i].text[0] || s->d[i].sending)) return true;
    return false;
}

int drafts_tick(drafts_t *s, uint32_t now_ms, char out[DRAFTS_MAX][64])
{
    draft_expire(s, now_ms);
    int n = 0;
    for (int i = 0; i < DRAFTS_MAX; i++) {
        draft_t *d = &s->d[i];
        if (!d->agent[0] || !d->notify) continue;
        snprintf(out[n++], 64, "%s", d->agent);
        d->notify = false;
        drop_if_empty(d);
    }
    return n;
}
