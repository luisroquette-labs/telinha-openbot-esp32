#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "desk_model.h"
#include "../main/desk_model.c"
#include "../main/panel_logic.c"
#include "../main/finished.c"

static desk_model_t m;

static int fail(const char *what)
{
    fprintf(stderr, "FAIL: %s\n", what);
    return 1;
}

static const char *AGENT =
    "{\"id\":\"a%d\",\"name\":\"Agente %d\",\"title\":\"CEO\",\"state\":\"%s\",\"unread\":%d,"
    "\"preview\":\"ok\",\"ts\":\"18:41\",\"color\":\"#31cf76\",\"avatar\":\"0000000%d\"}";

static int valid(void)
{
    const char *j =
        "{\"t\":\"snapshot\",\"rev\":7,\"now\":1764612000,\"folders\":[{\"name\":\"Diretoria\",\"agents\":[\"a1\",\"a2\"]}],"
        "\"agents\":[{\"id\":\"a1\",\"name\":\"Vendas\",\"title\":\"Cuida das vendas\",\"state\":\"waiting\",\"unread\":3,"
        "\"preview\":\"Aprovação pendente\",\"ts\":\"18:39\",\"color\":\"#e8483f\",\"avatar\":\"1a2b3c4d\"},"
        "{\"id\":\"a2\",\"name\":\"B\",\"title\":\"\",\"state\":\"working\",\"unread\":0,\"preview\":\"\",\"ts\":\"\","
        "\"color\":\"#3ecf8e\",\"avatar\":\"deadbeef\"}],"
        "\"attention\":[{\"id\":\"req-1\",\"agent\":\"a1\",\"kind\":\"approval\",\"title\":\"Executar um comando\","
        "\"detail\":\"git push\",\"created\":null,\"approval_kind\":\"file-change\"},"
        "{\"id\":\"q-1\",\"agent\":\"a2\",\"kind\":\"question\",\"title\":\"Deploy\",\"detail\":\"Qual?\",\"age\":\"\","
        "\"questions\":[{\"id\":\"q1\",\"text\":\"Qual ambiente?\",\"options\":[\"Produção\",\"Preview\",\"C\",\"D\",\"E\"],\"multi\":true}]},"
        "{\"id\":\"reply:a1:m5\",\"agent\":\"a1\",\"kind\":\"reply\",\"title\":\"Nova resposta\",\"detail\":\"Posso?\","
        "\"created\":1764608400,\"messages\":[{\"me\":true,\"text\":\"Publica\"},{\"me\":false,\"text\":\"Posso?\"}]}]}";
    if (!desk_model_parse(j, &m)) return fail("parse");
    if (m.rev != 7 || m.n_agents != 2 || m.n_items != 3 || m.n_folders != 1) return fail("counts");
    const desk_agent_t *a = &m.agents[0];
    if (strcmp(a->name, "Vendas") || a->state != DESK_WAITING || a->unread != 3) return fail("agent");
    if (a->color != 0xe8483f || strcmp(a->avatar, "1a2b3c4d") || strcmp(a->preview, "Aprovação pendente")) return fail("fields");
    if (m.agents[1].state != DESK_WORKING) return fail("state");
    const desk_item_t *ap = &m.items[0], *q = &m.items[1], *r = &m.items[2];
    if (ap->kind != DESK_APPROVAL || strcmp(ap->agent, "a1") || strcmp(ap->detail, "git push")) return fail("approval");
    if (q->kind != DESK_QUESTION || q->n_questions != 1 || !q->questions[0].multi) return fail("question");
    if (q->questions[0].n_options != DESK_MAX_OPTIONS || strcmp(q->questions[0].options[0], "Produção")) return fail("options");
    if (strcmp(q->questions[0].id, "q1") || strcmp(q->questions[0].text, "Qual ambiente?")) return fail("qtext");
    if (r->kind != DESK_REPLY || r->n_messages != 2 || !r->messages[0].me || r->messages[1].me) return fail("reply");
    if (strcmp(r->messages[1].text, "Posso?") || r->created != 1764608400) return fail("reply text/created");
    if (m.now != 1764612000 || ap->created != 0 || strcmp(ap->approval_kind, "file-change")) return fail("now/kind");
    if (desk_model_working(&m) != 1) return fail("working count");
    return 0;
}

static int caps_and_orders(void)
{
    static char j[40000];
    int n = snprintf(j, sizeof j, "{\"t\":\"snapshot\",\"rev\":1,\"folders\":[{\"name\":\"Geral\",\"agents\":[\"a3\"]},"
                                  "{\"name\":\"Diretoria\",\"agents\":[\"a1\",\"a2\"]}],\"agents\":[");
    for (int i = 0; i < 45; i++) {
        n += snprintf(j + n, sizeof j - n, i ? "," : "");
        n += snprintf(j + n, sizeof j - n, AGENT, i, i, i % 2 ? "working" : "idle", 0, i % 10);
    }
    snprintf(j + n, sizeof j - n, "],\"attention\":[]}");
    if (!desk_model_parse(j, &m)) return fail("parse");
    if (m.n_agents != DESK_MAX_AGENTS) return fail("cap");
    /* folder order first: a3 (Geral), a1, a2 (Diretoria), then the rest in snapshot order */
    if (strcmp(m.agents[0].id, "a3") || strcmp(m.agents[1].id, "a1") || strcmp(m.agents[2].id, "a2")) return fail("order");
    if (strcmp(m.agents[3].id, "a0")) return fail("rest order");
    if (m.folders[0].first != 0 || m.folders[0].count != 1 || m.folders[1].first != 1 || m.folders[1].count != 2) return fail("folders");
    return 0;
}

static int rejects(void)
{
    if (desk_model_parse("{\"rev\":1,\"agents\":[]}", &m)) return fail("missing t");
    if (desk_model_parse("{\"t\":\"ack\"}", &m)) return fail("not snapshot");
    if (desk_model_parse("not json", &m)) return fail("garbage");
    return 0;
}

static int utf8(void)
{
    char preview[400] = "";
    for (int i = 0; i < 150; i++) strcat(preview, "ç");
    char j[1200];
    snprintf(j, sizeof j, "{\"t\":\"snapshot\",\"rev\":1,\"folders\":[],\"agents\":[{\"id\":\"a\",\"name\":\"n\",\"title\":\"\","
                          "\"state\":\"idle\",\"unread\":0,\"preview\":\"%s\",\"ts\":\"\",\"color\":\"#000000\",\"avatar\":\"00000000\"}],"
                          "\"attention\":[]}", preview);
    if (!desk_model_parse(j, &m)) return fail("parse");
    const unsigned char *p = (const unsigned char *)m.agents[0].preview;
    size_t len = strlen((const char *)p);
    if (len == 0 || len >= sizeof m.agents[0].preview) return fail("len");
    if ((p[len - 1] & 0xC0) == 0xC0 || ((p[len - 1] & 0xC0) == 0x80 && (p[len - 2] & 0xE0) != 0xC0)) return fail("cut mid-sequence");
    return 0;
}

static int status(void)
{
    desk_status_t st;
    if (!desk_status_parse("{\"t\":\"status\",\"state\":\"degraded\",\"detail\":\"schema\"}", &st)) return fail("parse");
    if (!st.degraded || strcmp(st.detail, "schema")) return fail("fields");
    if (desk_status_parse("{\"t\":\"ack\"}", &st)) return fail("not status");
    return 0;
}

static int view_hash(void)
{
    /* the screen rebuilds only when something it shows changed (not on every snapshot rev) */
    static desk_model_t a, b;
    const char *j1 = "{\"t\":\"snapshot\",\"rev\":1,\"now\":100,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                     "\"title\":\"\",\"state\":\"idle\",\"unread\":0,\"preview\":\"x\",\"ts\":\"10:00\",\"color\":\"#fff\","
                     "\"avatar\":\"00000001\"}],\"attention\":[]}";
    const char *j2 = "{\"t\":\"snapshot\",\"rev\":2,\"now\":160,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                     "\"title\":\"\",\"state\":\"idle\",\"unread\":0,\"preview\":\"x\",\"ts\":\"10:00\",\"color\":\"#fff\","
                     "\"avatar\":\"00000001\"}],\"attention\":[]}";
    const char *j3 = "{\"t\":\"snapshot\",\"rev\":3,\"now\":160,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                     "\"title\":\"\",\"state\":\"working\",\"unread\":0,\"preview\":\"x\",\"ts\":\"10:00\",\"color\":\"#fff\","
                     "\"avatar\":\"00000001\"}],\"attention\":[]}";
    if (!desk_model_parse(j1, &a) || !desk_model_parse(j2, &b)) return fail("parse");
    if (desk_model_view_hash(&a, true) != desk_model_view_hash(&b, true)) return fail("rev/now must not change the view");
    if (!desk_model_parse(j3, &b)) return fail("parse3");
    if (desk_model_view_hash(&a, false) == desk_model_view_hash(&b, false)) return fail("state change must");
    desk_model_t c = a;
    strcpy(c.agents[0].preview, "outra coisa");
    strcpy(c.agents[0].ts, "10:05");
    if (desk_model_view_hash(&a, false) != desk_model_view_hash(&c, false)) return fail("grid hidden: preview/ts ignored");
    if (desk_model_view_hash(&a, true) == desk_model_view_hash(&c, true)) return fail("grid shown: preview counts");
    return 0;
}

static int real_ids(void)
{
    /* OpenBot agent ids are "agent-" + uuid (42 chars); id[40] cut them and every
     * quick reply went to an unknown agent ("Não funcionou"). */
    static desk_model_t r;
    const char *j = "{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[{\"id\":"
                    "\"agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a\",\"name\":\"A\",\"title\":\"\",\"state\":\"idle\","
                    "\"unread\":1,\"preview\":\"\",\"ts\":\"\",\"color\":\"#fff\",\"avatar\":\"00000001\"}],"
                    "\"attention\":[{\"id\":\"reply:agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a:msg_0388b53a0388b53a0388b53a\","
                    "\"agent\":\"agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a\",\"kind\":\"reply\",\"title\":\"t\","
                    "\"detail\":\"d\",\"created\":null,\"messages\":[]}]}";
    if (!desk_model_parse(j, &r)) return fail("parse");
    if (strcmp(r.agents[0].id, "agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a")) return fail("agent id cut");
    if (strcmp(r.items[0].agent, r.agents[0].id)) return fail("item agent cut");
    if (strcmp(r.items[0].id, "reply:agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a:msg_0388b53a0388b53a0388b53a"))
        return fail("item id cut");
    if (!desk_model_agent(&r, r.items[0].agent)) return fail("lookup");
    return 0;
}

static int chat_parse(void)
{
    static desk_chat_t c;
    const char *j = "{\"t\":\"chat\",\"agent\":\"agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a\",\"extra\":1,\"messages\":["
                    "{\"me\":true,\"text\":\"Faz o deploy\",\"ts\":\"17:10\"},"
                    "{\"me\":false,\"text\":\"Feito: produção no ar ✓ às 17h12 com rollback automático e aviso no canal de operações, "
                    "monitorando os erros pelos próximos trinta minutos antes de liberar o tráfego total para todos os usuários da plataforma\",\"ts\":\"17:12\"}]}";
    if (!desk_chat_parse(j, &c)) return fail("parse");
    if (strcmp(c.agent, "agent-bda2ec9d-2787-43b7-9eb4-a5d40a7eeb1a") || c.n != 2) return fail("fields");
    if (!c.messages[0].me || c.messages[1].me || strcmp(c.messages[0].ts, "17:10")) return fail("messages");
    if (strlen(c.messages[1].text) >= sizeof c.messages[1].text) return fail("cut");
    if (desk_chat_parse("{\"t\":\"snapshot\"}", &c)) return fail("other type");
    return 0;
}

static int orphan_cases(void)
{
    /* an item of an agent beyond the 40 sent was counted but never shown */
    static desk_model_t m;
    const char *j = "{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                    "\"title\":\"\",\"state\":\"idle\",\"unread\":0,\"preview\":\"\",\"ts\":\"\",\"color\":\"#fff\","
                    "\"avatar\":\"00000001\"}],\"attention\":[{\"id\":\"q-1\",\"agent\":\"a41\",\"kind\":\"approval\","
                    "\"title\":\"t\",\"detail\":\"d\",\"created\":null},{\"id\":\"q-2\",\"agent\":\"a1\",\"kind\":\"reply\","
                    "\"title\":\"t2\",\"detail\":\"d2\",\"created\":null}]}";
    if (!desk_model_parse(j, &m)) return fail("parse");
    if (m.n_items != 1 || strcmp(m.items[0].id, "q-2")) return fail("only items of listed agents");
    if (m.items[0].kind != DESK_REPLY || m.items[0].n_questions) return fail("kept item intact");
    return 0;
}

static int unfiled_cases(void)
{
    /* the bridge sends loose agents as a folder named "", and
     * the Desk drew them, with no header, inside the folder above */
    static desk_model_t m;
    const char *j = "{\"t\":\"snapshot\",\"rev\":1,\"now\":1,"
                    "\"folders\":[{\"name\":\"Diretoria\",\"agents\":[\"a1\"]},{\"name\":\"\",\"agents\":[\"a2\"]},"
                    "{\"name\":\"Geral\",\"agents\":[\"a3\"]}],\"agents\":["
                    "{\"id\":\"a1\",\"name\":\"A1\",\"state\":\"idle\",\"avatar\":\"00000001\"},"
                    "{\"id\":\"a2\",\"name\":\"Sec\",\"state\":\"idle\",\"avatar\":\"00000002\"},"
                    "{\"id\":\"a3\",\"name\":\"A3\",\"state\":\"idle\",\"avatar\":\"00000003\"}],\"attention\":[]}";
    if (!desk_model_parse(j, &m)) return fail("parse");
    if (m.n_folders != 2 || strcmp(m.folders[0].name, "Diretoria") || strcmp(m.folders[1].name, "Geral"))
        return fail("the untitled group is not a folder");
    if (m.n_agents != 3 || strcmp(m.agents[2].id, "a2")) return fail("loose agents come after the folders");
    return 0;
}

static int total_cases(void)
{
    /* the bridge sends 8 items; pending_total says how many wait in all */
    static desk_model_t m;
    if (!desk_model_parse("{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[],\"attention\":[],"
                          "\"pending_total\":11}", &m)) return fail("parse");
    if (m.pending_total != 11) return fail("total read");
    if (!desk_model_parse("{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[],\"attention\":[]}", &m))
        return fail("parse old");
    if (m.pending_total != 0) return fail("an old bridge sends no total");
    uint32_t h = desk_model_view_hash(&m, true);
    m.pending_total = 12;
    if (desk_model_view_hash(&m, true) == h) return fail("a new total redraws the header count");
    return 0;
}

static int truncated_cases(void)
{
    /* 4 questions or 5 options were cut and still answered on the Desk */
    static desk_model_t m;
    const char *j = "{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                    "\"state\":\"idle\",\"avatar\":\"00000001\"}],\"attention\":["
                    "{\"id\":\"q-1\",\"agent\":\"a1\",\"kind\":\"question\",\"title\":\"t\",\"questions\":["
                    "{\"id\":\"x\",\"text\":\"?\",\"options\":[\"1\",\"2\",\"3\",\"4\",\"5\"]}]},"
                    "{\"id\":\"q-2\",\"agent\":\"a1\",\"kind\":\"question\",\"title\":\"t\",\"questions\":["
                    "{\"id\":\"a\",\"text\":\"?\",\"options\":[\"1\"]},{\"id\":\"b\",\"text\":\"?\",\"options\":[\"1\"]},"
                    "{\"id\":\"c\",\"text\":\"?\",\"options\":[\"1\"]},{\"id\":\"d\",\"text\":\"?\",\"options\":[\"1\"]}]},"
                    "{\"id\":\"q-3\",\"agent\":\"a1\",\"kind\":\"question\",\"title\":\"t\",\"questions\":["
                    "{\"id\":\"a\",\"text\":\"?\",\"options\":[\"1\",\"2\"]}]}]}";
    if (!desk_model_parse(j, &m) || m.n_items != 3) return fail("parse");
    if (!m.items[0].truncated) return fail("5 options: truncated");
    if (!m.items[1].truncated) return fail("4 questions: truncated");
    if (m.items[2].truncated) return fail("fits: not truncated");
    return 0;
}

static bool dismiss_q9(const char *id) { return !strcmp(id, "q-9"); }

static int panel_cases(void)
{
    /* Review Focus 1: an item answered elsewhere leaves the panel on its agent, without actions */
    static desk_model_t m;
    const char *j = "{\"t\":\"snapshot\",\"rev\":1,\"now\":1,\"folders\":[],\"agents\":[{\"id\":\"a1\",\"name\":\"A\","
                    "\"title\":\"\",\"state\":\"idle\",\"unread\":0,\"preview\":\"\",\"ts\":\"\",\"color\":\"#fff\","
                    "\"avatar\":\"00000001\"}],\"attention\":[{\"id\":\"q-9\",\"agent\":\"a1\",\"kind\":\"approval\","
                    "\"title\":\"t\",\"detail\":\"d\",\"created\":null}]}";
    if (!desk_model_parse(j, &m)) return fail("parse");
    /* an item set aside with "Mais tarde" must not pull the panel back to it */
    if (panel_next(&m, "a1", "", dismiss_q9) != PANEL_KEEP) return fail("dismissed item keeps the conversation");
    if (panel_item_for(&m, "a1", dismiss_q9)) return fail("dismissed item is not the agent's item");
    /* the item just answered is dismissed but still shown with "Enviado.": keep it */
    if (panel_next(&m, "a1", "q-9", dismiss_q9) != PANEL_KEEP) return fail("answered item stays until it leaves");
    if (panel_item_for(&m, "a1", NULL) != &m.items[0]) return fail("no filter finds the item");
    if (panel_next(&m, "a1", "q-9", NULL) != PANEL_KEEP) return fail("item still there");
    if (panel_next(&m, "a1", "", NULL) != PANEL_TO_ITEM) return fail("agent gained an item");
    if (panel_next(&m, "a1", "q-old", NULL) != PANEL_TO_ITEM) return fail("item replaced");
    m.n_items = 0;
    if (panel_next(&m, "a1", "q-9", NULL) != PANEL_TO_AGENT) return fail("item gone -> agent view");
    if (panel_next(&m, "a1", "", NULL) != PANEL_KEEP) return fail("agent view stays");
    m.n_agents = 0;
    if (panel_next(&m, "a1", "", NULL) != PANEL_CLOSE) return fail("agent gone -> close");
    return 0;
}

static void agent(desk_model_t *m, int i, const char *id, const char *name, uint8_t state)
{
    snprintf(m->agents[i].id, sizeof m->agents[i].id, "%s", id);
    snprintf(m->agents[i].name, sizeof m->agents[i].name, "%s", name);
    m->agents[i].state = state;
    if (m->n_agents <= i) m->n_agents = i + 1;
}

static int finished_cases(void)
{
    static desk_model_t prev, next;
    char text[96];
    agent(&prev, 0, "a1", "Vendas", DESK_WORKING);
    agent(&prev, 1, "a2", "Grok", DESK_WORKING);
    agent(&prev, 2, "a3", "Sec", DESK_WORKING);
    next = prev;
    if (finished_notice(&prev, &next, text, sizeof text)) return fail("nothing finished");
    next.agents[0].state = DESK_IDLE;
    if (finished_notice(&prev, &next, text, sizeof text) != 1 || strcmp(text, "Vendas terminou")) return fail("one");
    next.agents[1].state = DESK_WAITING;
    next.agents[2].state = DESK_IDLE;
    if (finished_notice(&prev, &next, text, sizeof text) != 3 || strcmp(text, "Vendas e mais 2 terminaram"))
        return fail("many -> one notice");
    static desk_model_t empty;
    if (finished_notice(&empty, &next, text, sizeof text)) return fail("first snapshot");
    /* a failed run is not "terminou" */
    next = prev;
    next.agents[0].state = DESK_FAILED;
    if (finished_notice(&prev, &next, text, sizeof text)) return fail("failed is not finished");
    /* a failed run is told, in its own words */
    if (failed_notice(&prev, &next, text, sizeof text) != 1 || strcmp(text, "Vendas falhou")) return fail("one failed");
    next.agents[1].state = DESK_FAILED;
    if (failed_notice(&prev, &next, text, sizeof text) != 2 || strcmp(text, "Vendas e mais 1 falharam"))
        return fail("many failed");
    next = prev;
    if (failed_notice(&prev, &next, text, sizeof text)) return fail("nothing failed");
    return 0;
}

int main(int argc, char **argv)
{
    const char *t = argc > 1 ? argv[1] : "";
    if (!strcmp(t, "valid")) return valid();
    if (!strcmp(t, "caps")) return caps_and_orders();
    if (!strcmp(t, "rejects")) return rejects();
    if (!strcmp(t, "utf8")) return utf8();
    if (!strcmp(t, "status")) return status();
    if (!strcmp(t, "view_hash")) return view_hash();
    if (!strcmp(t, "real_ids")) return real_ids();
    if (!strcmp(t, "chat_parse")) return chat_parse();
    if (!strcmp(t, "panel")) return panel_cases();
    if (!strcmp(t, "orphans")) return orphan_cases();
    if (!strcmp(t, "unfiled")) return unfiled_cases();
    if (!strcmp(t, "truncated")) return truncated_cases();
    if (!strcmp(t, "total")) return total_cases();
    if (!strcmp(t, "finished")) return finished_cases();
    return 3;
}
