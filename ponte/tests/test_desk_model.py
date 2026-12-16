from datetime import datetime, timezone

from bridge_openbot.desk_model import build_snapshot, truncate_utf8

NOW = datetime(2026, 12, 1, 18, 0, tzinfo=timezone.utc)


def agent(i, folder="Diretoria", **kw):
    a = {
        "id": f"a{i}", "name": f"Agente {i}", "title": "CEO", "folder": folder,
        "state": "idle", "unread": 0, "preview": "ok", "ts": "18:41",
        "color": "#31cf76", "avatar_spec": {"seed": f"a{i}"},
    }
    a.update(kw)
    return a


def crew(agents, pending=()):
    return {"agents": list(agents), "pending": list(pending)}


def test_snapshot_matches_protocol_keys():
    s = build_snapshot(crew([agent(1)], [{"id": "p1", "agent_id": "a1", "kind": "approval",
                                          "title": "Executar um comando", "detail": "ls", "created": None}]), 1, NOW)
    assert set(s) == {"t", "rev", "now", "folders", "agents", "attention", "pending_total"}
    assert s["t"] == "snapshot" and s["rev"] == 1
    assert set(s["agents"][0]) == {"id", "name", "title", "state", "unread", "preview", "ts", "color", "avatar"}
    assert len(s["agents"][0]["avatar"]) == 8
    assert s["attention"] == [{"id": "p1", "agent": "a1", "kind": "approval", "title": "Executar um comando",
                               "detail": "ls", "created": None}]


def test_utf8_truncate():
    out = truncate_utf8("ação", 4)
    assert len(out.encode()) <= 4
    assert out == "a…"
    assert truncate_utf8("curto", 160) == "curto"
    long = "ç" * 200
    cut = truncate_utf8(long, 160)
    assert len(cut.encode()) <= 160 and cut.endswith("…")
    cut.encode().decode()


def test_caps_40_agents_8_pending():
    s = build_snapshot(crew([agent(i) for i in range(60)],
                            [{"id": f"p{i}", "agent_id": "a1", "kind": "approval", "title": "t", "detail": "d",
                              "created": None} for i in range(20)]), 1, NOW)
    assert len(s["agents"]) == 40
    assert len(s["attention"]) == 8


def test_pending_total_counts_beyond_the_8_sent():
    s = build_snapshot(crew([agent(i) for i in range(3)],
                            [{"id": f"p{i}", "agent_id": "a1", "kind": "approval", "title": "t", "detail": "d",
                              "created": None} for i in range(11)]), 1, NOW)
    assert len(s["attention"]) == 8 and s["pending_total"] == 11


def test_agents_with_pending_items_are_never_cut():
    # an approval from agent #45 was counted but its agent was not among the 40 sent
    pend = [{"id": "p45", "agent_id": "a45", "kind": "approval", "title": "t", "detail": "d", "created": None}]
    s = build_snapshot(crew([agent(i) for i in range(60)], pend), 1, NOW)
    ids = [a["id"] for a in s["agents"]]
    assert len(ids) == 40 and "a45" in ids
    assert ids.index("a45") > ids.index("a0")  # original order kept
    assert s["attention"][0]["agent"] == "a45"


def test_folders_preserve_order():
    s = build_snapshot(crew([agent(1, "Diretoria"), agent(2, "Geral"), agent(3, "Diretoria"), agent(4, "Produto")]), 1)
    assert s["folders"] == [
        {"name": "Diretoria", "agents": ["a1", "a3"]},
        {"name": "Geral", "agents": ["a2"]},
        {"name": "Produto", "agents": ["a4"]},
    ]


def test_long_fields_truncated():
    s = build_snapshot(crew([agent(1, name="N" * 100, preview="p" * 400)]), 1)
    assert len(s["agents"][0]["name"].encode()) <= 48
    assert len(s["agents"][0]["preview"].encode()) <= 160


def test_rev_only_changes_when_content_changes():
    from bridge_openbot.desk_model import SnapshotTracker
    t = SnapshotTracker()
    a = t.update(crew([agent(1)]))
    b = t.update(crew([agent(1)]))
    c = t.update(crew([agent(1, unread=2)]))
    assert a["rev"] == 1 and b is None and c["rev"] == 2


def test_attention_order_kind_then_oldest():
    items = [
        {"id": "r1", "agent_id": "a1", "kind": "reply", "title": "Nova resposta", "detail": "x",
         "created": "2026-12-01T17:50:00Z", "messages": [{"me": True, "text": "oi"}]},
        {"id": "r0", "agent_id": "a1", "kind": "reply", "title": "Nova resposta", "detail": "y",
         "created": "2026-12-01T16:00:00Z", "messages": []},
        {"id": "q1", "agent_id": "a1", "kind": "question", "title": "Deploy", "detail": "Qual?", "created": None,
         "questions": [{"id": "q", "text": "Qual?", "options": ["A", "B", "C", "D", "E"], "multi": False}]},
        {"id": "p1", "agent_id": "a1", "kind": "approval", "title": "Cmd", "detail": "ls", "created": None},
    ]
    s = build_snapshot(crew([agent(1)], items), 1, NOW)
    assert [i["id"] for i in s["attention"]] == ["p1", "q1", "r0", "r1"]
    assert s["attention"][1]["questions"][0]["options"] == ["A", "B", "C", "D"]
    assert s["attention"][2]["created"] < s["attention"][3]["created"]
    assert s["attention"][3]["messages"] == [{"me": True, "text": "oi"}]


def test_bad_created_never_breaks_snapshot():
    # review finding 6: one malformed createdAt froze every refresh
    raw = {"agents": [{"id": "a1", "name": "A", "folder": "", "avatar_spec": {"seed": "a1"}}],
           "pending": [{"id": "r", "agent_id": "a1", "kind": "reply", "title": "t", "detail": "d",
                        "created": "ontem", "messages": []},
                       {"id": "s", "agent_id": "a1", "kind": "reply", "title": "t", "detail": "d",
                        "created": 1764612000000, "messages": []}]}
    s = build_snapshot(raw, 1)
    assert [i["created"] for i in s["attention"]] == [None, None]


def test_previews_lose_markdown_and_newlines():
    from bridge_openbot.desk_model import plain_text
    assert plain_text("## Diagnóstico da **loja**\n\n- item `x`") == "Diagnóstico da loja · item x"
    assert plain_text("**HOJE · Pagamentos.**  Às 21h09") == "HOJE · Pagamentos. Às 21h09"
    assert plain_text("") == ""


def test_previews_drop_glyphs_the_desk_cannot_draw():
    from bridge_openbot.desk_model import plain_text
    assert plain_text("📌 HOJE — ação ✅ ok…") == "HOJE — ação ok…"


def test_message_text_keeps_paragraphs_without_markdown():
    from bridge_openbot.desk_model import plain_paragraphs
    assert plain_paragraphs("**Site** no ar\n\n- prioridade `x`") == "Site no ar\nprioridade x"
