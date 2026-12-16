#include "desk_model.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define DESK_PSRAM EXT_RAM_BSS_ATTR
#else
#define DESK_PSRAM
#endif

static void copy_utf8(char *dst, size_t cap, const cJSON *item)
{
    const char *src = cJSON_IsString(item) ? item->valuestring : "";
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--; /* back off to a lead byte */
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static uint8_t parse_state(const cJSON *s)
{
    const char *v = cJSON_IsString(s) ? s->valuestring : "";
    if (!strcmp(v, "working")) return DESK_WORKING;
    if (!strcmp(v, "waiting")) return DESK_WAITING;
    if (!strcmp(v, "failed")) return DESK_FAILED;
    return DESK_IDLE;
}

static void parse_agent(const cJSON *j, desk_agent_t *a)
{
    copy_utf8(a->id, sizeof a->id, cJSON_GetObjectItem(j, "id"));
    copy_utf8(a->name, sizeof a->name, cJSON_GetObjectItem(j, "name"));
    copy_utf8(a->title, sizeof a->title, cJSON_GetObjectItem(j, "title"));
    copy_utf8(a->preview, sizeof a->preview, cJSON_GetObjectItem(j, "preview"));
    copy_utf8(a->ts, sizeof a->ts, cJSON_GetObjectItem(j, "ts"));
    copy_utf8(a->avatar, sizeof a->avatar, cJSON_GetObjectItem(j, "avatar"));
    const cJSON *c = cJSON_GetObjectItem(j, "color");
    a->color = cJSON_IsString(c) && c->valuestring[0] == '#' ? (uint32_t)strtoul(c->valuestring + 1, NULL, 16) : 0x979797;
    const cJSON *u = cJSON_GetObjectItem(j, "unread");
    a->unread = cJSON_IsNumber(u) && u->valueint > 0 ? (uint16_t)(u->valueint > 999 ? 999 : u->valueint) : 0;
    a->state = parse_state(cJSON_GetObjectItem(j, "state"));
}

bool desk_model_parse(const char *json, desk_model_t *out)
{
    cJSON *root = cJSON_Parse(json);
    bool ok = desk_model_from_json(root, out);
    cJSON_Delete(root);
    return ok;
}

bool desk_model_from_json(const cJSON *root, desk_model_t *out)
{
    const cJSON *t = cJSON_GetObjectItem(root, "t");
    if (!cJSON_IsString(t) || strcmp(t->valuestring, "snapshot")) return false;
    memset(out, 0, sizeof *out);
    const cJSON *rev = cJSON_GetObjectItem(root, "rev");
    out->rev = cJSON_IsNumber(rev) ? (uint32_t)rev->valuedouble : 0;
    const cJSON *now = cJSON_GetObjectItem(root, "now");
    out->now = cJSON_IsNumber(now) ? (int64_t)now->valuedouble : 0;
    const cJSON *total = cJSON_GetObjectItem(root, "pending_total");
    out->pending_total = cJSON_IsNumber(total) && total->valuedouble > 0 ? (uint16_t)total->valuedouble : 0;

    static desk_agent_t all[DESK_MAX_AGENTS] DESK_PSRAM;
    int n_all = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(root, "agents")) {
        if (n_all == DESK_MAX_AGENTS) break;
        parse_agent(item, &all[n_all++]);
    }
    bool taken[DESK_MAX_AGENTS] = {0};
    const cJSON *folder;
    cJSON_ArrayForEach(folder, cJSON_GetObjectItem(root, "folders")) {
        if (out->n_folders == DESK_MAX_FOLDERS) break;
        desk_folder_t *f = &out->folders[out->n_folders];
        copy_utf8(f->name, sizeof f->name, cJSON_GetObjectItem(folder, "name"));
        if (!f->name[0]) continue; /* the bridge's untitled group: its agents join the loose tail */
        f->first = out->n_agents;
        const cJSON *id;
        cJSON_ArrayForEach(id, cJSON_GetObjectItem(folder, "agents")) {
            for (int i = 0; i < n_all; i++) {
                if (!taken[i] && cJSON_IsString(id) && !strcmp(all[i].id, id->valuestring)) {
                    out->agents[out->n_agents++] = all[i];
                    taken[i] = true;
                    break;
                }
            }
        }
        f->count = out->n_agents - f->first;
        if (f->count) out->n_folders++;
    }
    for (int i = 0; i < n_all; i++) {
        if (!taken[i]) out->agents[out->n_agents++] = all[i];
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(root, "attention")) {
        if (out->n_items == DESK_MAX_ITEMS) break;
        desk_item_t *p = &out->items[out->n_items++];
        copy_utf8(p->id, sizeof p->id, cJSON_GetObjectItem(item, "id"));
        copy_utf8(p->agent, sizeof p->agent, cJSON_GetObjectItem(item, "agent"));
        if (!desk_model_agent(out, p->agent)) { /* its agent is past the 40 sent: it could never show */
            memset(p, 0, sizeof *p);
            out->n_items--;
            continue;
        }
        copy_utf8(p->title, sizeof p->title, cJSON_GetObjectItem(item, "title"));
        copy_utf8(p->detail, sizeof p->detail, cJSON_GetObjectItem(item, "detail"));
        copy_utf8(p->approval_kind, sizeof p->approval_kind, cJSON_GetObjectItem(item, "approval_kind"));
        const cJSON *cr = cJSON_GetObjectItem(item, "created");
        p->created = cJSON_IsNumber(cr) ? (int64_t)cr->valuedouble : 0;
        const cJSON *k = cJSON_GetObjectItem(item, "kind");
        const char *kind = cJSON_IsString(k) ? k->valuestring : "";
        p->kind = !strcmp(kind, "question") ? DESK_QUESTION : !strcmp(kind, "reply") ? DESK_REPLY : DESK_APPROVAL;
        const cJSON *q;
        cJSON_ArrayForEach(q, cJSON_GetObjectItem(item, "questions")) {
            if (p->n_questions == DESK_MAX_QUESTIONS) {
                p->truncated = true;
                break;
            }
            desk_question_t *dq = &p->questions[p->n_questions++];
            copy_utf8(dq->id, sizeof dq->id, cJSON_GetObjectItem(q, "id"));
            copy_utf8(dq->text, sizeof dq->text, cJSON_GetObjectItem(q, "text"));
            dq->multi = cJSON_IsTrue(cJSON_GetObjectItem(q, "multi"));
            const cJSON *o;
            cJSON_ArrayForEach(o, cJSON_GetObjectItem(q, "options")) {
                if (dq->n_options == DESK_MAX_OPTIONS) {
                    p->truncated = true;
                    break;
                }
                copy_utf8(dq->options[dq->n_options++], sizeof dq->options[0], o);
            }
        }
        const cJSON *msg;
        cJSON_ArrayForEach(msg, cJSON_GetObjectItem(item, "messages")) {
            if (p->n_messages == DESK_MAX_MESSAGES) break;
            desk_message_t *dm = &p->messages[p->n_messages++];
            copy_utf8(dm->text, sizeof dm->text, cJSON_GetObjectItem(msg, "text"));
            dm->me = cJSON_IsTrue(cJSON_GetObjectItem(msg, "me"));
        }
    }
    return true;
}

int desk_model_working(const desk_model_t *m)
{
    int n = 0;
    for (int i = 0; i < m->n_agents; i++) n += m->agents[i].state == DESK_WORKING;
    return n;
}

const desk_agent_t *desk_model_agent(const desk_model_t *m, const char *id)
{
    for (int i = 0; i < m->n_agents; i++) {
        if (!strcmp(m->agents[i].id, id)) return &m->agents[i];
    }
    return NULL;
}

bool desk_status_parse(const char *json, desk_status_t *out)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *t = cJSON_GetObjectItem(root, "t");
    bool ok = cJSON_IsString(t) && !strcmp(t->valuestring, "status");
    if (ok) {
        const cJSON *st = cJSON_GetObjectItem(root, "state");
        out->degraded = cJSON_IsString(st) && !strcmp(st->valuestring, "degraded");
        copy_utf8(out->detail, sizeof out->detail, cJSON_GetObjectItem(root, "detail"));
    }
    cJSON_Delete(root);
    return ok;
}

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static uint32_t fnv_s(uint32_t h, const char *s)
{
    return fnv(h, s, strlen(s) + 1);
}

uint32_t desk_model_view_hash(const desk_model_t *m, bool details)
{
    uint32_t h = 2166136261u;
    h = fnv(h, &m->n_agents, 1);
    h = fnv(h, &m->n_items, 1);
    h = fnv(h, &m->pending_total, sizeof m->pending_total); /* the header counts past the 8 shown */
    h = fnv(h, &m->n_folders, 1);
    for (int i = 0; i < m->n_agents; i++) {
        const desk_agent_t *a = &m->agents[i];
        h = fnv_s(fnv_s(fnv_s(h, a->id), a->name), a->avatar);
        if (details) h = fnv_s(fnv_s(fnv_s(h, a->title), a->preview), a->ts);
        h = fnv(fnv(fnv(h, &a->color, sizeof a->color), &a->unread, sizeof a->unread), &a->state, 1);
    }
    for (int i = 0; i < m->n_items; i++) {
        const desk_item_t *it = &m->items[i];
        h = fnv_s(fnv_s(fnv_s(fnv_s(fnv_s(h, it->id), it->agent), it->title), it->detail), it->approval_kind);
        h = fnv(fnv(h, &it->created, sizeof it->created), &it->kind, 1);
        for (int q = 0; q < it->n_questions; q++) {
            h = fnv_s(h, it->questions[q].text);
            for (int o = 0; o < it->questions[q].n_options; o++) h = fnv_s(h, it->questions[q].options[o]);
        }
        for (int k = 0; k < it->n_messages; k++) h = fnv_s(h, it->messages[k].text);
    }
    for (int i = 0; details && i < m->n_folders; i++) {
        h = fnv_s(h, m->folders[i].name);
        h = fnv(fnv(h, &m->folders[i].first, 1), &m->folders[i].count, 1);
    }
    return h;
}

bool desk_chat_parse(const char *json, desk_chat_t *out)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *t = cJSON_GetObjectItem(root, "t");
    const cJSON *msgs = cJSON_GetObjectItem(root, "messages");
    bool ok = cJSON_IsString(t) && !strcmp(t->valuestring, "chat") && cJSON_IsArray(msgs);
    if (ok) {
        memset(out, 0, sizeof *out);
        copy_utf8(out->agent, sizeof out->agent, cJSON_GetObjectItem(root, "agent"));
        const cJSON *m;
        cJSON_ArrayForEach(m, msgs)
        {
            if (out->n == DESK_CHAT_MAX) break;
            desk_chat_msg_t *d = &out->messages[out->n++];
            copy_utf8(d->text, sizeof d->text, cJSON_GetObjectItem(m, "text"));
            copy_utf8(d->ts, sizeof d->ts, cJSON_GetObjectItem(m, "ts"));
            d->me = cJSON_IsTrue(cJSON_GetObjectItem(m, "me"));
        }
    }
    cJSON_Delete(root);
    return ok;
}
