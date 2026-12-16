import asyncio
import json
import ssl

import pytest
import websockets

from bridge_openbot import certs
from bridge_openbot.desk_server import DeskServer
from bridge_openbot.source import FakeSource
from test_source_openbot import source

TOKEN = "t" * 43


async def test_source_chat_returns_newest_oldest_first(tmp_path):
    chat = await source(tmp_path).chat("a1", limit=4)
    # fixture t1: m0 user, m1 final, m3 final, m4 user, m5 final (commentary m2 excluded)
    assert [m["text"] for m in chat] == ["Feito o build", "Testes ok", "Publica", "Posso publicar em produção?"]
    assert [m["me"] for m in chat] == [False, False, True, False]
    assert all(len(m["ts"]) == 5 for m in chat)


async def test_source_chat_unknown_agent_empty(tmp_path):
    assert await source(tmp_path).chat("nobody") == []


@pytest.fixture
async def ws_bridge(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=lambda s, z: [], poll_s=60)
    await srv.start()
    ctx = ssl.create_default_context(cafile=str(ca))
    ws = await websockets.connect(f"wss://127.0.0.1:{srv.port}/", ssl=ctx, server_hostname="127.0.0.1",
                                  additional_headers={"Authorization": f"Bearer {TOKEN}"})
    yield ws
    await ws.close()
    await srv.stop()


async def _next(ws, kind):
    for _ in range(20):
        m = await asyncio.wait_for(ws.recv(), 3)
        if isinstance(m, str) and json.loads(m)["t"] == kind:
            return json.loads(m)
    raise AssertionError(kind)


async def test_open_returns_chat(ws_bridge):
    await ws_bridge.send(json.dumps({"t": "open", "agent": "a3"}))
    m = await _next(ws_bridge, "chat")
    assert m["agent"] == "a3" and m["messages"][-1]["text"] == "Conferi os 12 pedidos."


async def test_open_unknown_agent_ignored(ws_bridge):
    await ws_bridge.send(json.dumps({"t": "open", "agent": "zzz"}))
    await ws_bridge.send(json.dumps({"t": "open", "agent": "a3"}))
    assert (await _next(ws_bridge, "chat"))["agent"] == "a3"
