import asyncio
import hashlib
import json
import ssl
import struct

import pytest

from bridge_openbot import certs, ota
from bridge_openbot.desk_server import DeskServer
from bridge_openbot.source import FakeSource

TOKEN = "t" * 43


def fake_image(version: str) -> bytes:
    """ESP-IDF app image: 24-byte header, 8-byte segment header, then esp_app_desc_t."""
    desc = struct.pack("<II8x32s", 0xABCD5432, 0, version.encode())
    return b"\xe9" + b"\0" * 31 + desc + bytes(range(256)) * 2048  # ~512 KB, bigger than socket buffers


def test_stage_reads_version_and_hash(tmp_path):
    img = tmp_path / "app.bin"
    img.write_bytes(fake_image("0.2.0"))
    meta = ota.stage(img, tmp_path / "data")
    assert meta == {"version": "0.2.0", "sha256": hashlib.sha256(img.read_bytes()).hexdigest()}
    assert (tmp_path / "data" / "fw" / f"{meta['sha256']}.bin").read_bytes() == img.read_bytes()
    assert ota.staged(tmp_path / "data") == meta


def test_stage_rejects_non_app_image(tmp_path):
    img = tmp_path / "x.bin"
    img.write_bytes(b"\0" * 300)
    with pytest.raises(ValueError):
        ota.stage(img, tmp_path / "data")


async def _get(port: int, path: str, token: str | None, ca) -> tuple[int, bytes]:
    ctx = ssl.create_default_context(cafile=str(ca))
    r, w = await asyncio.open_connection("127.0.0.1", port, ssl=ctx, server_hostname="127.0.0.1")
    auth = f"Authorization: Bearer {token}\r\n" if token else ""
    w.write(f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1\r\n{auth}Connection: close\r\n\r\n".encode())
    data = await r.read()
    w.close()
    head, _, body = data.partition(b"\r\n\r\n")
    return int(head.split()[1]), body


@pytest.fixture
async def served(tmp_path):
    ca, _ = certs.ensure_ca(tmp_path)
    crt, key = certs.issue_server_cert(tmp_path, ["127.0.0.1"], ["localhost"])
    img = tmp_path / "app.bin"
    img.write_bytes(fake_image("0.2.0"))
    meta = ota.stage(img, tmp_path)
    srv = DeskServer(FakeSource(), "127.0.0.1", 0, crt, key, TOKEN, render=lambda s, z: [], poll_s=60,
                     fw_dir=tmp_path, fw_port=0)
    await srv.start()
    yield srv, ca, meta, img.read_bytes()
    await srv.stop()


async def test_fw_served_with_auth(served):
    srv, ca, meta, body = served
    assert await _get(srv.fw_port, f"/fw/{meta['sha256']}.bin", TOKEN, ca) == (200, body)
    assert (await _get(srv.fw_port, f"/fw/{meta['sha256']}.bin", None, ca))[0] == 401
    assert srv._snapshot["fw"] == meta


async def test_fw_requests_are_logged(served, caplog):
    # the only way to see from here whether a Desk is fetching its update
    srv, ca, meta, _ = served
    caplog.set_level("INFO", logger="desk")
    await _get(srv.fw_port, f"/fw/{meta['sha256']}.bin", TOKEN, ca)
    await _get(srv.fw_port, "/fw/" + "0" * 64 + ".bin", TOKEN, ca)
    msgs = [r.getMessage() for r in caplog.records]
    assert any(f"fw get {meta['sha256'][:8]}" in m and "200" in m for m in msgs)
    assert any("fw get 00000000" in m and "404" in m for m in msgs)


async def test_fw_404_unknown_sha(served):
    srv, ca, meta, _ = served
    assert (await _get(srv.fw_port, "/fw/" + "0" * 64 + ".bin", TOKEN, ca))[0] == 404
    assert (await _get(srv.fw_port, "/fw/../config.json", TOKEN, ca))[0] == 404


async def test_fw_survives_a_slow_reader(served):
    # websockets aborted the /fw response after its 10 s
    # handshake window; the Desk got 311 KB of 1.6 MB. The firmware server streams with drain.
    srv, ca, meta, body = served
    ctx = ssl.create_default_context(cafile=str(ca))
    r, w = await asyncio.open_connection("127.0.0.1", srv.fw_port, ssl=ctx, server_hostname="127.0.0.1",
                                         limit=1024)
    w.write(f"GET /fw/{meta['sha256']}.bin HTTP/1.1\r\nAuthorization: Bearer {TOKEN}\r\n\r\n".encode())
    data = b""
    while chunk := await r.read(64):
        data += chunk
        await asyncio.sleep(0.001)
    w.close()
    assert data.partition(b"\r\n\r\n")[2] == body


async def test_fw_range_resume(served):
    # a dropped link mid-download resumes from the last byte instead of starting over
    srv, ca, meta, body = served
    ctx = ssl.create_default_context(cafile=str(ca))
    r, w = await asyncio.open_connection("127.0.0.1", srv.fw_port, ssl=ctx, server_hostname="127.0.0.1")
    w.write(f"GET /fw/{meta['sha256']}.bin HTTP/1.1\r\nAuthorization: Bearer {TOKEN}\r\n"
            f"Range: bytes=1000-\r\n\r\n".encode())
    data = await r.read()
    w.close()
    head, _, rest = data.partition(b"\r\n\r\n")
    assert head.startswith(b"HTTP/1.1 206") and f"bytes 1000-{len(body) - 1}/{len(body)}".encode() in head
    assert rest == body[1000:]
