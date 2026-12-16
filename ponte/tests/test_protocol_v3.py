import asyncio
import json
import ssl
from datetime import datetime, timezone

import pytest
import websockets

from bridge_openbot import certs
from bridge_openbot.desk_model import SnapshotTracker, build_snapshot
from bridge_openbot.desk_server import DeskServer
from bridge_openbot.source import DegradedSource, FakeSource

TOKEN = "t" * 43
NOW = datetime(2026, 12, 1, 18, 0, tzinfo=timezone.utc)
LONG = "Produção com rollback automático e aviso no canal #ops"  # > 40 bytes


def fake_render(specs, size):
    return [b"\0" * (size * size * 4) for _ in specs]


def crew(items):
    return {"agents": [{"id": "a1", "name": "A", "folder": "", "avatar_spec": {"seed": "a1"}}], "pending": items}


def test_snapshot_has_now_and_epoch_created():
    s = build_snapshot(crew([{"id": "r", "agent_id": "a1", "kind": "reply", "title": "t", "detail": "d",
                              "created": "2026-12-01T17:00:00Z", "messages": []}]), 1, NOW)
    assert s["now"] == int(NOW.timestamp())
    assert s["attention"][0]["created"] == int(datetime(2026, 12, 1, 17, tzinfo=timezone.utc).timestamp())
    assert "age" not in s["attention"][0]


def test_naive_timestamp_utc():
    s = build_snapshot(crew([{"id": "r", "agent_id": "a1", "kind": "reply", "title": "t", "detail": "d",
                              "created": "2026-12-01T17:00:00", "messages": []}]), 1, NOW)
    assert s["attention"][0]["created"] == int(datetime(2026, 12, 1, 17, tzinfo=timezone.utc).timestamp())


def test_approval_kind_passed_through():
    s = build_snapshot(crew([{"id": "p", "agent_id": "a1", "kind": "approval", "approval_kind": "file-change",
                              "title": "t", "detail": "d", "created": None}]), 1, NOW)
    assert s["attention"][0]["approval_kind"] == "file-change"


def test_rev_stable_across_minutes():
    t = SnapshotTracker()
    item = [{"id": "r", "agent_id": "a1", "kind": "reply", "title": "t", "detail": "d",
             "created": "2026-12-01T17:00:00Z", "messages": []}]
    assert t.update(crew(item), now=NOW)["rev"] == 1
    later = datetime(2026, 12, 1, 18, 5, tzinfo=timezone.utc)
    assert t.update(crew(item), now=later) is None


@pytest.fixture
async def bridge(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    src = FakeSource()
    src._crew["pending"].append({"id": "q-2", "agent_id": "a1", "kind": "question", "title": "Deploy",
                                 "detail": "?", "created": None,
                                 "questions": [{"id": "q", "text": "Qual?", "options": [LONG, "Preview"],
                                                "multi": False}]})
    srv = DeskServer(src, "127.0.0.1", 0, crt, key, TOKEN, render=fake_render, poll_s=0.05, tick_s=0.2)
    await srv.start()
    ctx = ssl.create_default_context(cafile=str(ca))
    ws = await websockets.connect(f"wss://127.0.0.1:{srv.port}/", ssl=ctx, server_hostname="127.0.0.1",
                                  additional_headers={"Authorization": f"Bearer {TOKEN}"})
    yield srv, src, ws
    await ws.close()
    await srv.stop()


async def until(ws, kind, n=30):
    for _ in range(n):
        m = json.loads(await asyncio.wait_for(ws.recv(), 2))
        if m.get("t") == kind:
            return m
    raise AssertionError(f"no {kind}")


async def test_answer_by_index_maps_full_label(bridge):
    srv, src, ws = bridge
    await ws.send(json.dumps({"t": "hello"}))
    await ws.send(json.dumps({"t": "answer", "item": "q-2", "answers": {"q": [0]}}))
    assert (await until(ws, "ack"))["ok"] is True
    assert src.answered[-1] == ("a1", "q-2", {"q": [LONG]})


async def test_answer_bad_index_rejected(bridge):
    srv, src, ws = bridge
    await ws.send(json.dumps({"t": "answer", "item": "q-2", "answers": {"q": [7]}}))
    assert (await until(ws, "ack"))["ok"] is False
    assert src.answered == []


async def test_answer_accepts_legacy_label(bridge):
    srv, src, ws = bridge
    await ws.send(json.dumps({"t": "answer", "item": "q-1", "answers": {"q1": ["Produção"]}}))
    assert (await until(ws, "ack"))["ok"] is True


async def test_respond_rejects_question_id(bridge):
    srv, src, ws = bridge
    await ws.send(json.dumps({"t": "respond", "pending": "q-1", "decision": "accept"}))
    assert (await until(ws, "ack"))["ok"] is False


async def test_tick_and_status_ok(bridge):
    srv, src, ws = bridge
    await ws.send(json.dumps({"t": "hello"}))
    assert (await until(ws, "status"))["state"] == "ok"
    assert isinstance((await until(ws, "tick"))["now"], int)


async def test_status_degraded_on_schema_mismatch(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    srv = DeskServer(DegradedSource("schema"), "127.0.0.1", 0, crt, key, TOKEN, render=fake_render, poll_s=0.05)
    await srv.start()
    try:
        ctx = ssl.create_default_context(cafile=str(ca))
        async with websockets.connect(f"wss://127.0.0.1:{srv.port}/", ssl=ctx, server_hostname="127.0.0.1",
                                      additional_headers={"Authorization": f"Bearer {TOKEN}"}) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            st = await until(ws, "status")
            assert st == {"t": "status", "state": "degraded", "detail": "schema"}
    finally:
        await srv.stop()


async def test_rate_limited_ack(bridge):
    srv, src, ws = bridge
    src.rate_limited = True
    await ws.send(json.dumps({"t": "reply", "agent": "a3", "text": "oi"}))
    ack = await until(ws, "ack")
    assert ack["ok"] is False and ack["error"] == "rate_limited"
