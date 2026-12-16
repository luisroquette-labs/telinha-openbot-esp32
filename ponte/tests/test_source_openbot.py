import json
import sqlite3
from datetime import datetime, timezone

import httpx
import pytest

from bridge_openbot.mascot import mascot_look
from bridge_openbot.source_openbot import LocalOpenBotSource, SchemaMismatch

NOW = datetime(2026, 12, 1, 18, 0, tzinfo=timezone.utc)


def make_userdata(tmp_path, *, automation=True):
    db = sqlite3.connect(tmp_path / "openbot.db")
    db.executescript("""
        create table projection_agents(agent_id text, thread_id text, model text, updated_at text,
                                       sort_order int, agent_json text, last_event_sequence int);
        create table projection_threads(thread_id text, agent_id text, title text, active_turn_id text,
                                        created_at text, updated_at text, last_event_sequence int);
        create table projection_thread_reads(thread_id text, member_id text, through_message_id text, updated_at text);
        create table projection_thread_messages(thread_id text, message_id text, turn_id text, author text,
                                                status text, item_type text, created_at text, ordinal int,
                                                message_json text, last_event_sequence int, group_start int,
                                                group_first int, group_id text, turn_rank int);
    """)
    agents = [
        ("a1", "t1", 2, {"id": "a1", "name": "Vendas", "title": "Cuida das vendas", "preview": "Próxima ação",
                         "updatedAt": "2026-12-01T17:39:00.000Z", "avatarColor": "#e8483f"}),
        ("a2", "t2", 1, {"id": "a2", "name": "Secretária", "title": "", "preview": "Conferi",
                         "updatedAt": "2026-11-29T10:00:00.000Z", "avatarColor": None}),
        ("a3", "t3", 3, {"id": "a3", "name": "Solto", "title": "", "preview": "",
                         "updatedAt": "2026-12-01T12:00:00.000Z"}),
    ]
    for aid, tid, order, j in agents:
        db.execute("insert into projection_agents values (?,?,?,?,?,?,0)", (aid, tid, "m", "", order, json.dumps(j)))
    db.execute("insert into projection_threads values ('t1','a1','',NULL,'','',0)")
    db.execute("insert into projection_threads values ('t2','a2','','turn-9','','',0)")
    db.execute("insert into projection_threads values ('t3','a3','',NULL,'','',0)")
    msgs = [("user", None, "Faz o deploy"), ("assistant", "final_answer", "Feito o build"),
            ("assistant", "commentary", "rodando testes"), ("assistant", "final_answer", "Testes ok"),
            ("user", None, "Publica"), ("assistant", "final_answer", "Posso publicar em produção?")]
    for i, (author, kind, text) in enumerate(msgs):
        body = json.dumps({"text": text, "createdAt": f"2026-12-01T17:{10 + i}:00.000Z"})
        db.execute("insert into projection_thread_messages (thread_id,message_id,author,item_type,ordinal,message_json) "
                   "values ('t1',?,?,?,?,?)", (f"m{i}", author, kind, i, body))
    db.execute("insert into projection_thread_reads values ('t1','member-a','m2','2026-12-01T17:20:00Z')")
    db.execute("insert into projection_thread_reads values ('t1','other-viewer','m5','2026-11-01T09:00:00Z')")
    db.commit()
    db.close()
    (tmp_path / "openbot-sidebar-layout-v1.json").write_text(json.dumps({
        "version": 1, "revision": 3, "sections": [{"id": "s-dir", "name": "Diretoria"}, {"id": "s-ger", "name": "Geral"}],
        "order": ["people", "s-ger", "s-dir"], "agentAssignments": {"a1": "s-dir", "a2": "s-ger"}, "agentOrder": [],
    }))
    if automation:
        (tmp_path / "automation").mkdir()
        (tmp_path / "automation" / "url").write_text("http://127.0.0.1:5555")
        (tmp_path / "automation" / "token").write_text("secret-token")
    return tmp_path


class FakeAutomation:
    def __init__(self):
        self.calls = []
        self.answered = set()

    def __call__(self, request: httpx.Request) -> httpx.Response:
        self.calls.append(request)
        assert request.headers["authorization"] == "Bearer secret-token"
        assert request.headers["host"] == "127.0.0.1:5555"
        assert "origin" not in request.headers
        path = request.url.path
        if path == "/v1/agents":
            return httpx.Response(200, json=[{"id": "a1", "name": "Vendas", "routines": []}])
        if path == "/v1/agents/a1/pending":
            approvals = [] if "req-1" in self.answered else [
                {"requestId": "req-1", "agentId": "a1", "kind": "command", "command": "git push origin main",
                 "cwd": "/repo", "reason": None}]
            prompts = [] if "q-1" in self.answered else [
                {"requestId": "q-1", "requiresOpenBot": False, "questions": [
                    {"id": "q1", "header": "Deploy", "question": "Qual ambiente?",
                     "options": [{"label": "Produção", "description": ""}, {"label": "Preview", "description": ""}],
                     "multiSelect": False}]},
                {"requestId": "q-2", "requiresOpenBot": True, "questions": []}]
            return httpx.Response(200, json={"prompts": prompts, "approvals": approvals, "browserTakeovers": []})
        if path == "/v1/agents/a1/prompts/q-1/answer":
            if "q-1" in self.answered:
                return httpx.Response(409, json={"error": "inactive"})
            assert json.loads(request.content) == {"answers": {"q1": ["Produção"]}}
            self.answered.add("q-1")
            return httpx.Response(200, json={"ok": True})
        if path == "/v1/agents/a1/messages":
            body = json.loads(request.content)
            assert body["text"] == "Pode seguir" and body["clientMessageId"]
            return httpx.Response(202, json={"deliveryId": "d1"})
        if path == "/v1/agents/a1/approvals/req-1/respond":
            if "req-1" in self.answered:
                return httpx.Response(409, json={"error": "inactive"})
            assert json.loads(request.content) == {"decision": "accept"}
            self.answered.add("req-1")
            return httpx.Response(200, json={"ok": True})
        return httpx.Response(404, json={"error": "not found"})


def source(tmp_path, api=None, **kw):
    ud = make_userdata(tmp_path, **kw)
    transport = httpx.MockTransport(api or FakeAutomation())
    return LocalOpenBotSource(ud, transport=transport, now=lambda: NOW)


async def test_agents_ordered_by_sidebar_with_profiles(tmp_path):
    raw = await source(tmp_path).snapshot()
    assert [a["id"] for a in raw["agents"]] == ["a2", "a1", "a3"]
    a1 = next(a for a in raw["agents"] if a["id"] == "a1")
    assert a1["folder"] == "Diretoria" and a1["title"] == "Cuida das vendas" and a1["preview"] == "Próxima ação"
    assert a1["avatar_spec"] == mascot_look("a1", "#e8483f")
    assert a1["color"] == "#e8483f"
    a2 = next(a for a in raw["agents"] if a["id"] == "a2")
    assert a2["folder"] == "Geral" and a2["avatar_spec"] == mascot_look("a2")
    assert next(a for a in raw["agents"] if a["id"] == "a3")["folder"] == ""


async def test_states_unread_and_time(tmp_path):
    raw = await source(tmp_path).snapshot()
    by = {a["id"]: a for a in raw["agents"]}
    assert by["a2"]["state"] == "working"
    assert by["a1"]["state"] == "waiting"            # has a pending approval
    assert by["a3"]["state"] == "idle"
    assert by["a1"]["unread"] == 2                   # final answers after the latest read (m2): m3, m5
    assert by["a1"]["ts"] == datetime(2026, 12, 1, 17, 39, tzinfo=timezone.utc).astimezone().strftime("%H:%M")
    assert by["a2"]["ts"] == "29/11"


async def test_pending_maps_kind_to_openbot_title(tmp_path):
    raw = await source(tmp_path).snapshot()
    approvals = [p for p in raw["pending"] if p["kind"] == "approval"]
    assert approvals == [{"id": "req-1", "agent_id": "a1", "kind": "approval", "approval_kind": "command",
                          "title": "Executar um comando", "detail": "git push origin main", "created": None}]


async def test_questions_skip_requires_openbot(tmp_path):
    raw = await source(tmp_path).snapshot()
    qs = [p for p in raw["pending"] if p["kind"] == "question"]
    assert len(qs) == 1
    q = qs[0]
    assert q["id"] == "q-1" and q["agent_id"] == "a1" and q["title"] == "Deploy"
    assert q["questions"] == [{"id": "q1", "text": "Qual ambiente?", "options": ["Produção", "Preview"], "multi": False}]


async def test_reply_item_for_unread_with_last_messages(tmp_path):
    raw = await source(tmp_path).snapshot()
    [r] = [p for p in raw["pending"] if p["kind"] == "reply"]
    assert r["agent_id"] == "a1" and r["id"] == "reply:a1:m5"
    assert r["detail"] == "Posso publicar em produção?"
    assert r["created"] == "2026-12-01T17:15:00.000Z"
    assert r["messages"] == [{"me": False, "text": "Testes ok"}, {"me": True, "text": "Publica"},
                             {"me": False, "text": "Posso publicar em produção?"}]


async def test_answer_and_send_message(tmp_path):
    src = source(tmp_path)
    assert await src.answer("a1", "q-1", {"q1": ["Produção"]}) is True
    assert await src.answer("a1", "q-1", {"q1": ["Produção"]}) is False
    assert await src.send_message("a1", "Pode seguir") is True


async def test_respond_accept_then_inactive(tmp_path):
    src = source(tmp_path)
    assert await src.respond("a1", "req-1", True) is True
    assert await src.respond("a1", "req-1", True) is False
    assert [p for p in (await src.snapshot())["pending"] if p["kind"] == "approval"] == []


async def test_without_automation_files_pending_is_empty(tmp_path):
    raw = await source(tmp_path, automation=False).snapshot()
    assert [p["kind"] for p in raw["pending"]] == ["reply"] and len(raw["agents"]) == 3


async def test_db_opened_read_only(tmp_path):
    src = source(tmp_path)
    await src.snapshot()
    with src._db() as db, pytest.raises(sqlite3.OperationalError):
        db.execute("create table x(y)")


def test_schema_mismatch_is_clear(tmp_path):
    ud = make_userdata(tmp_path)
    db = sqlite3.connect(ud / "openbot.db")
    db.execute("alter table projection_threads rename column active_turn_id to busy")
    db.commit()
    db.close()
    with pytest.raises(SchemaMismatch, match="projection_threads.active_turn_id"):
        LocalOpenBotSource(ud, transport=httpx.MockTransport(FakeAutomation()))


def test_status_automation_off_until_api_appears(tmp_path):
    ud = make_userdata(tmp_path, automation=False)
    src = LocalOpenBotSource(ud, transport=httpx.MockTransport(FakeAutomation()), now=lambda: NOW)
    assert src.status() == ("degraded", "automation_off")
    (ud / "automation").mkdir()
    (ud / "automation" / "url").write_text("http://127.0.0.1:5555")
    assert src.status() == ("ok", "")


async def test_skip_prompt_with_secret_question(tmp_path):
    class SecretApi(FakeAutomation):
        def __call__(self, request):
            if request.url.path == "/v1/agents/a1/pending":
                return httpx.Response(200, json={"approvals": [], "browserTakeovers": [], "prompts": [
                    {"requestId": "s-1", "requiresOpenBot": False, "questions": [
                        {"id": "u", "header": "Login", "question": "Usuário?", "options": None},
                        {"id": "p", "header": "Login", "question": "Senha?", "options": None, "isSecret": True}]}]})
            return super().__call__(request)

    raw = await source(tmp_path, api=SecretApi()).snapshot()
    assert [p for p in raw["pending"] if p["kind"] == "question"] == []


async def test_unread_scoped_to_member(tmp_path):
    ud = make_userdata(tmp_path)
    auto = LocalOpenBotSource(ud, transport=httpx.MockTransport(FakeAutomation()), now=lambda: NOW)
    assert {a["id"]: a["unread"] for a in (await auto.snapshot())["agents"]}["a1"] == 2  # member-a: most recent reads
    other = LocalOpenBotSource(ud, transport=httpx.MockTransport(FakeAutomation()), now=lambda: NOW, member="nobody")
    assert {a["id"]: a["unread"] for a in (await other.snapshot())["agents"]}["a1"] == 3  # m1, m3, m5


async def test_ids_url_encoded(tmp_path):
    seen = []

    class Api(FakeAutomation):
        def __call__(self, request):
            seen.append(request.url.raw_path.decode())
            if request.url.path == "/v1/agents":
                return httpx.Response(200, json=[{"id": "a/b"}])
            return httpx.Response(200, json={"approvals": [], "prompts": []})

    src = source(tmp_path, api=Api())
    await src.snapshot()
    await src.respond("a/b", "r?1", True)
    assert "/v1/agents/a%2Fb/pending" in seen
    assert "/v1/agents/a%2Fb/approvals/r%3F1/respond" in seen


async def test_one_bad_agent_keeps_others(tmp_path):
    class Api(FakeAutomation):
        def __call__(self, request):
            if request.url.path == "/v1/agents/a2/pending":
                return httpx.Response(200, content=b"not json")
            return super().__call__(request)

    raw = await source(tmp_path, api=Api()).snapshot()
    assert any(p["id"] == "req-1" for p in raw["pending"])


async def test_event_loop_not_blocked_by_db(tmp_path, monkeypatch):
    import asyncio
    import time as _t
    src = source(tmp_path)
    real = src._read_db

    def slow(*a, **kw):
        _t.sleep(0.5)
        return real(*a, **kw)

    monkeypatch.setattr(src, "_read_db", slow)
    task = asyncio.create_task(src.snapshot())
    t0 = _t.monotonic()
    await asyncio.sleep(0.01)
    assert _t.monotonic() - t0 < 0.1
    await task


async def test_schema_drift_at_runtime_reports_degraded(tmp_path):
    # review finding 3: a migration while running looped errors with status "ok"
    src = source(tmp_path)
    assert src.status() == ("ok", "")
    db = sqlite3.connect(tmp_path / "openbot.db")
    db.execute("alter table projection_threads rename column active_turn_id to turn")
    db.commit()
    db.close()
    with pytest.raises(sqlite3.OperationalError):
        await src.snapshot()
    assert src.status() == ("degraded", "schema")


def test_required_covers_member_resolution():
    from bridge_openbot.mascot import mascot_look
from bridge_openbot.source_openbot import REQUIRED
    assert "updated_at" in REQUIRED["projection_thread_reads"]
