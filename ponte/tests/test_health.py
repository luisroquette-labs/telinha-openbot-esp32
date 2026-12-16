import asyncio
import json

from bridge_openbot import certs
from bridge_openbot.desk_server import DeskServer
from bridge_openbot.source import FakeSource

TOKEN = "t" * 43


async def _healthz(port: int) -> dict:
    r, w = await asyncio.open_connection("127.0.0.1", port)
    w.write(b"GET /healthz HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    data = await r.read()
    w.close()
    return json.loads(data.partition(b"\r\n\r\n")[2])


async def _server(tmp_path, **kw):
    certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=lambda s, z: [], health_port=0, **kw)
    await srv.start()
    return srv


async def test_healthz_reports_last_refresh(tmp_path):
    srv = await _server(tmp_path, poll_s=0.05)
    try:
        await asyncio.sleep(0.2)
        h = await _healthz(srv.health_port)
        assert h["ok"] is True and h["clients"] == 0 and h["status"] == "ok"
        assert 0 <= h["last_refresh_s"] < 1
    finally:
        await srv.stop()


async def test_healthz_not_ok_when_refresh_stalls(tmp_path):
    srv = await _server(tmp_path, poll_s=3600)
    try:
        srv._last_refresh -= 120
        assert (await _healthz(srv.health_port))["ok"] is False
    finally:
        await srv.stop()


async def test_healthz_loopback_only(tmp_path):
    srv = await _server(tmp_path, poll_s=3600)
    try:
        hosts = {s.getsockname()[0] for s in srv._health.sockets}
        assert hosts == {"127.0.0.1"}
    finally:
        await srv.stop()
