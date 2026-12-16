import asyncio
import json
import time
import ssl

import pytest
import websockets

from bridge_openbot import certs
from bridge_openbot.desk_server import DeskServer
from bridge_openbot.source import FakeSource

TOKEN = "t" * 43


def fake_render(specs, size):
    return [bytes([i % 256]) * (size * size * 4) for i, _ in enumerate(specs)]


@pytest.fixture
async def server(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    src = FakeSource()
    srv = DeskServer(src, "127.0.0.1", 0, crt, key, TOKEN, render=fake_render, poll_s=0.05)
    await srv.start()
    ctx = ssl.create_default_context(cafile=str(ca))
    yield srv, src, ctx
    await srv.stop()


def url(srv):
    return f"wss://127.0.0.1:{srv.port}/"


async def connect(srv, ctx, token=TOKEN):
    return await websockets.connect(url(srv), ssl=ctx, server_hostname="127.0.0.1",
                                    additional_headers={"Authorization": f"Bearer {token}"})


SIDE = {"status", "tick"}


async def recv_frame(ws, timeout=2):
    """Next frame, skipping the v3 side channel (status/tick)."""
    while True:
        m = await asyncio.wait_for(ws.recv(), timeout)
        if isinstance(m, bytes) or json.loads(m).get("t") not in SIDE:
            return m


async def recv_json(ws):
    return json.loads(await recv_frame(ws))


async def test_rejects_bad_bearer(server):
    srv, _, ctx = server
    with pytest.raises(websockets.InvalidStatus) as e:
        await connect(srv, ctx, token="wrong")
    assert e.value.response.status_code == 401


async def test_hello_gets_snapshot(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello", "fw": "0.1.0", "w": 1024, "h": 600}))
        snap = await recv_json(ws)
        assert snap["t"] == "snapshot" and len(snap["agents"]) == 3 and snap["rev"] >= 1
        # the cached snapshot's "now" can be hours old; the Desk needs the true time at once
        tick = json.loads(await asyncio.wait_for(ws.recv(), 2))  # recv_json skips ticks: read it raw
        assert tick["t"] == "tick" and abs(tick["now"] - time.time()) < 5


async def test_hello_is_logged_with_the_desk_memory(server, caplog):
    # the Desk reports its version and free memory; the log is how mascot sizes get decided
    srv, _, ctx = server
    caplog.set_level("INFO", logger="desk")
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello", "fw": "0.4.1", "rst": 3, "psram_free": 2100000,
                                  "psram_big": 1900000, "int_free": 130000}))
        await recv_json(ws)
    assert any("hello fw=0.4.1" in r.getMessage() and "psram_free=2100000" in r.getMessage() for r in caplog.records)


async def test_need_returns_avatar_header_then_binary(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        snap = await recv_json(ws)
        sha = snap["agents"][0]["avatar"]
        await ws.send(json.dumps({"t": "need", "sha": sha}))
        head = await recv_json(ws)
        assert head == {"t": "avatar", "sha": sha, "w": 64, "h": 64}
        body = await recv_frame(ws, 2)
        assert isinstance(body, bytes) and len(body) == 64 * 64 * 4


async def test_need_unknown_sha_is_ignored(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        await recv_json(ws)
        await ws.send(json.dumps({"t": "need", "sha": "deadbeef"}))
        with pytest.raises(asyncio.TimeoutError):
            await recv_frame(ws, 0.3)


async def test_respond_forwards_and_acks(server):
    srv, src, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        snap = await recv_json(ws)
        pid = next(i["id"] for i in snap["attention"] if i["kind"] == "approval")
        await ws.send(json.dumps({"t": "respond", "pending": pid, "decision": "accept"}))
        msgs = [await recv_json(ws), await recv_json(ws)]
        ack = next(m for m in msgs if m["t"] == "ack")
        assert ack == {"t": "ack", "pending": pid, "ok": True}
        newer = next(m for m in msgs if m["t"] == "snapshot")
        assert [i for i in newer["attention"] if i["kind"] == "approval"] == []


async def test_respond_inactive_returns_ack_false(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        await recv_json(ws)
        await ws.send(json.dumps({"t": "respond", "pending": "nope", "decision": "decline"}))
        ack = await recv_json(ws)
        assert ack["t"] == "ack" and ack["ok"] is False


async def test_snapshot_pushed_on_change_only(server):
    srv, src, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        first = await recv_json(ws)
        with pytest.raises(asyncio.TimeoutError):
            await recv_frame(ws, 0.3)
        src._crew["agents"][0]["unread"] = 5
        pushed = await recv_json(ws)
        assert pushed["rev"] == first["rev"] + 1


async def test_bad_json_does_not_kill_session(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send("{not json")
        await ws.send(json.dumps({"t": "hello"}))
        assert (await recv_json(ws))["t"] == "snapshot"


async def test_avatars_prerendered_in_one_batch(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    calls = []

    def counting_render(specs, size):
        calls.append(len(specs))
        return fake_render(specs, size)

    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=counting_render, poll_s=0.05)
    await srv.start()
    try:
        for _ in range(50):
            if calls:
                break
            await asyncio.sleep(0.02)
        assert calls == [3]
        ctx = ssl.create_default_context(cafile=str(ca))
        async with await connect(srv, ctx) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            sha = (await recv_json(ws))["agents"][1]["avatar"]
            await ws.send(json.dumps({"t": "need", "sha": sha}))
            await recv_json(ws)
            await recv_frame(ws, 2)
        assert calls == [3]
    finally:
        await srv.stop()


async def test_answer_forwards_and_acks(server):
    srv, src, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        await recv_json(ws)
        await ws.send(json.dumps({"t": "answer", "item": "q-1", "answers": {"q1": ["Produção"]}}))
        msgs = [await recv_json(ws), await recv_json(ws)]
        assert {"t": "ack", "item": "q-1", "ok": True} in msgs
        assert src.answered == [("a1", "q-1", {"q1": ["Produção"]})]


async def test_reply_sends_message_and_acks(server):
    srv, src, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        await recv_json(ws)
        await ws.send(json.dumps({"t": "reply", "agent": "a3", "text": "Pode seguir"}))
        ack = await recv_json(ws)
        assert ack == {"t": "ack", "item": "a3", "ok": True}
        assert src.sent == [("a3", "Pode seguir")]


async def test_reply_rejects_unknown_agent_and_empty_text(server):
    srv, src, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        await recv_json(ws)
        await ws.send(json.dumps({"t": "reply", "agent": "zzz", "text": "oi"}))
        assert (await recv_json(ws))["ok"] is False
        await ws.send(json.dumps({"t": "reply", "agent": "a3", "text": "  "}))
        assert (await recv_json(ws))["ok"] is False
        assert src.sent == []


async def test_need_anim_returns_strip(server):
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello"}))
        sha = (await recv_json(ws))["agents"][0]["avatar"]
        await ws.send(json.dumps({"t": "need_anim", "sha": sha, "state": "notify"}))
        head = await recv_json(ws)
        assert head == {"t": "anim", "sha": sha, "state": "notify", "w": 64, "h": 64, "frames": 10, "ms": 120}
        body = await recv_frame(ws, 2)
        assert len(body) == 10 * 64 * 64 * 4
        await ws.send(json.dumps({"t": "need_anim", "sha": sha, "state": "dance"}))
        with pytest.raises(asyncio.TimeoutError):
            await recv_frame(ws, 0.3)


async def test_gfx2_desk_gets_compact_mascots_and_16_frames(server):
    # a Desk that says gfx 2 gets RGB565A8 (3 bytes/px, lossless: the renders are dithered to 565)
    # and 16 frames at 75 ms; an older Desk keeps ARGB8888 and 10 frames
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello", "fw": "0.4.2", "gfx": 2}))
        sha = (await recv_json(ws))["agents"][0]["avatar"]
        await ws.send(json.dumps({"t": "need", "sha": sha}))
        head = await recv_json(ws)
        assert head == {"t": "avatar", "sha": sha, "w": 64, "h": 64, "fmt": "rgb565a8"}
        assert len(await recv_frame(ws, 2)) == 64 * 64 * 3
        await ws.send(json.dumps({"t": "need_anim", "sha": sha, "state": "notify"}))
        head = await recv_json(ws)
        assert head == {"t": "anim", "sha": sha, "state": "notify", "w": 64, "h": 64, "frames": 16, "ms": 75,
                        "fmt": "rgb565a8"}
        assert len(await recv_frame(ws, 2)) == 16 * 64 * 64 * 3
        assert (sha, "") in srv._g2 and (sha, "notify") in srv._g2  # converted once, then served from cache


def test_rgb565a8_is_planar_and_lossless_on_565_levels():
    from bridge_openbot.mascot import to_rgb565a8
    # one pixel B,G,R,A = (0x08, 0x0C, 0xF8, 0x80): r=0xF8>>3=31, g=0x0C>>2=3, b=0x08>>3=1
    out = to_rgb565a8(bytes([0x08, 0x0C, 0xF8, 0x80]) * 2, 2, 1)
    px = (31 << 11) | (3 << 5) | 1
    assert out == px.to_bytes(2, "little") * 2 + bytes([0x80, 0x80])


async def test_night_desk_gets_asleep_strips(server):
    # at night the Desk shows its resting crew asleep (plush state "asleep")
    srv, _, ctx = server
    async with await connect(srv, ctx) as ws:
        await ws.send(json.dumps({"t": "hello", "gfx": 2}))
        sha = (await recv_json(ws))["agents"][0]["avatar"]
        await ws.send(json.dumps({"t": "need_anim", "sha": sha, "state": "asleep"}))
        assert (await recv_json(ws))["state"] == "asleep"
        assert len(await recv_frame(ws, 2)) == 16 * 64 * 64 * 3


async def test_render_failure_keeps_socket_open(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])

    def boom(specs, size):
        raise RuntimeError("no chrome")

    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=boom, poll_s=0.05)
    await srv.start()
    try:
        ctx = ssl.create_default_context(cafile=str(ca))
        async with await connect(srv, ctx) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            snap = await recv_json(ws)
            await ws.send(json.dumps({"t": "need", "sha": snap["agents"][0]["avatar"]}))
            await ws.send(json.dumps({"t": "need_anim", "sha": snap["agents"][0]["avatar"], "state": "notify"}))
            failed = set()
            for _ in range(2):
                m = await recv_json(ws)
                assert m["t"] == "render_failed"  # review finding 5: the Desk can retry later
                failed.add(m.get("state", ""))
            assert failed == {"", "notify"}
            await ws.send(json.dumps({"t": "reply", "agent": "a3", "text": "ok"}))
            ack = await recv_json(ws)
            assert ack["t"] == "ack" and ack["ok"] is True
    finally:
        await srv.stop()


async def test_answer_not_blocked_by_render_queue(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])

    def slow(specs, size):
        import time as _t
        _t.sleep(3)
        return fake_render(specs, size)

    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=slow, poll_s=0.05)
    await srv.start()
    try:
        ctx = ssl.create_default_context(cafile=str(ca))
        async with await connect(srv, ctx) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            snap = await recv_json(ws)
            await ws.send(json.dumps({"t": "need_anim", "sha": snap["agents"][0]["avatar"], "state": "notify"}))
            t0 = asyncio.get_running_loop().time()
            await ws.send(json.dumps({"t": "answer", "item": "q-1", "answers": {"q1": ["Produção"]}}))
            while True:
                m = await recv_json(ws)
                if m["t"] == "ack":
                    break
            assert asyncio.get_running_loop().time() - t0 < 0.5
    finally:
        await srv.stop()


async def test_header_binary_pairs_never_interleave(tmp_path, monkeypatch):
    from websockets.asyncio.server import ServerConnection
    real_send = ServerConnection.send

    async def yielding_send(self, message, *args, **kwargs):
        await asyncio.sleep(0.01)  # a full send buffer makes send yield mid-pair
        return await real_send(self, message, *args, **kwargs)

    monkeypatch.setattr(ServerConnection, "send", yielding_send)
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])

    def slowish(specs, size):
        return fake_render(specs, size)

    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=slowish, poll_s=10)
    await srv.start()
    try:
        ctx = ssl.create_default_context(cafile=str(ca))
        async with await connect(srv, ctx) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            shas = [a["avatar"] for a in (await recv_json(ws))["agents"]]
            for sha in shas:
                for state in ("notify", "thinking", "wink"):
                    await ws.send(json.dumps({"t": "need_anim", "sha": sha, "state": state}))
            kinds = []
            for _ in range(2 * 3 * len(shas)):
                m = await recv_frame(ws, 10)
                kinds.append("bin" if isinstance(m, bytes) else "head")
            assert kinds == ["head", "bin"] * (3 * len(shas))
    finally:
        await srv.stop()



def test_tls_min_v12(tmp_path):
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"]) if certs.ensure_ca(tmp_path) else None
    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=fake_render)
    assert srv._ssl.minimum_version == ssl.TLSVersion.TLSv1_2


async def test_revs_never_go_backwards(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    src = FakeSource()
    srv = DeskServer(src, "127.0.0.1", 0, crt, key, TOKEN, render=fake_render, poll_s=60)
    await srv.start()
    try:
        ctx = ssl.create_default_context(cafile=str(ca))
        async with await connect(srv, ctx) as ws:
            await ws.send(json.dumps({"t": "hello"}))
            await recv_json(ws)
            real = src.snapshot
            n = 0

            async def varying():
                nonlocal n
                n += 1
                raw = await real()
                raw["agents"][0]["preview"] = f"v{n}"
                await asyncio.sleep(0.05 if n % 2 else 0)
                return raw

            src.snapshot = varying
            await asyncio.gather(*[srv.refresh() for _ in range(6)])
            revs = []
            while True:
                try:
                    m = json.loads(await recv_frame(ws, 0.5))
                except asyncio.TimeoutError:
                    break
                if m["t"] == "snapshot":
                    revs.append(m["rev"])
            assert revs == sorted(revs) and len(revs) == len(set(revs))
    finally:
        await srv.stop()
