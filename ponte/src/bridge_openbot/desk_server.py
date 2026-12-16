import asyncio
import hmac
import json
import re
import logging
import ssl
from http import HTTPStatus
from pathlib import Path

import websockets
from websockets.asyncio.server import ServerConnection

import time

from .desk_model import OPTION_BYTES, SnapshotTracker, avatar_sha, plain_paragraphs, truncate_utf8
from .mascot import render_many, to_rgb565a8
from . import ota
from .renderer import Renderer
from .source import OpenBotSource, RateLimited

log = logging.getLogger("desk")
AVATAR_PX = 64  # shown 1:1 on the Desk
ANIM_PX = 64
ANIM_FRAMES = 10
ANIM_MS = 120
ANIM_STATES = {"notify", "thinking", "wink", "asleep"}  # asleep: the resting crew at night
GFX2_FRAMES = 16  # a Desk that says gfx 2: smoother loops (same 1.2 s) in RGB565A8
GFX2_MS = 75
REPLY_MAX = 2000


class DeskServer:
    def __init__(self, source: OpenBotSource, host: str, port: int, cert: Path, key: Path, token: str,
                 render=render_many, poll_s: float = 1.0, tick_s: float = 60.0, fw_dir: Path | None = None,
                 health_port: int | None = None, fw_port: int | None = None) -> None:
        self.source, self.host, self.port = source, host, port
        self.health_port = health_port
        self.fw_port = fw_port
        self._fw: asyncio.Server | None = None
        self._health: asyncio.Server | None = None
        self._last_refresh = time.monotonic()
        self._fw_dir = fw_dir
        self._token = token.encode()
        self._render, self._poll_s = render, poll_s
        self._ssl = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self._ssl.load_cert_chain(cert, key)
        self._ssl.minimum_version = ssl.TLSVersion.TLSv1_2
        self._tracker = SnapshotTracker()
        self._snapshot: dict | None = None
        self._specs: dict[str, dict] = {}
        self._items: dict[str, dict] = {}
        self._status: tuple[str, str] = ("ok", "")
        self._tick_s = tick_s
        self._ticker: asyncio.Task | None = None
        self._renderer = Renderer(render)
        self._bg: set[asyncio.Task] = set()
        self._pair_locks: dict[ServerConnection, asyncio.Lock] = {}
        self._agents: set[str] = set()
        self._clients: set[ServerConnection] = set()
        self._gfx: dict[ServerConnection, int] = {}  # what each Desk said it draws (hello "gfx")
        self._g2: dict[tuple[str, str], bytes] = {}  # RGB565A8 conversions, by (sha, state); "" = avatar
        self._server = None
        self._poller: asyncio.Task | None = None
        self._lock = asyncio.Lock()
        self._prerender: asyncio.Task | None = None

    async def start(self) -> None:
        await self.refresh()
        self._server = await websockets.serve(self._handle, self.host, self.port, ssl=self._ssl,
                                              process_request=self._auth, max_size=64 * 1024)
        self.port = self._server.sockets[0].getsockname()[1]
        if self.fw_port is not None and self._fw_dir:  # firmware: its own TLS port, streamed
            self._fw = await asyncio.start_server(self._fw_http, self.host, self.fw_port, ssl=self._ssl)
            self.fw_port = self._fw.sockets[0].getsockname()[1]
        if self.health_port is not None:  # loopback only: for the server's own healthcheck timer
            self._health = await asyncio.start_server(self._healthz, "127.0.0.1", self.health_port)
            self.health_port = self._health.sockets[0].getsockname()[1]
        self._poller = asyncio.create_task(self._poll())
        self._ticker = asyncio.create_task(self._tick())

    async def _healthz(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 5)
            age = time.monotonic() - self._last_refresh
            body = json.dumps({"ok": age < 60 and self._status[0] == "ok", "clients": len(self._clients),
                               "last_refresh_s": round(age, 1), "status": self._status[0]}).encode()
            writer.write(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                         + str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
            await writer.drain()
        except (asyncio.TimeoutError, asyncio.IncompleteReadError, ConnectionError):
            pass
        finally:
            writer.close()

    async def _fw_http(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        """GET /fw/<sha256>.bin with the Desk's bearer token. Not on the websocket port: websockets
        aborts plain HTTP responses after its 10 s handshake window, too short over the internet."""
        try:
            head = (await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)).decode("latin-1")
            lines = head.split("\r\n")
            parts = lines[0].split(" ")
            auth = next((l.split(":", 1)[1].strip() for l in lines[1:] if l.lower().startswith("authorization:")), "")
            given = auth[7:].encode() if auth.startswith("Bearer ") else b""
            p = ota.image_path(self._fw_dir, parts[1][4:]) if len(parts) > 1 and parts[1].startswith("/fw/") else None
            what = parts[1][4:12] if len(parts) > 1 and parts[1].startswith("/fw/") else "?"
            if not hmac.compare_digest(given, self._token):
                log.info("fw get %s 401", what)
                writer.write(b"HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            elif parts[0] != "GET" or p is None:
                log.info("fw get %s 404", what)
                writer.write(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            else:
                size = p.stat().st_size
                rng = next((l.split(":", 1)[1].strip() for l in lines[1:] if l.lower().startswith("range:")), "")
                m = re.fullmatch(r"bytes=(\d+)-", rng)
                start = int(m.group(1)) if m and int(m.group(1)) < size else 0  # resume after a dropped link
                log.info("fw get %s %s from byte %d of %d", what, 206 if start else 200, start, size)
                status = (b"206 Partial Content\r\nContent-Range: bytes %d-%d/%d" % (start, size - 1, size)
                          if start else b"200 OK")
                writer.write(b"HTTP/1.1 " + status + b"\r\nContent-Type: application/octet-stream\r\n"
                             b"Content-Length: " + str(size - start).encode() + b"\r\nConnection: close\r\n\r\n")
                with p.open("rb") as f:
                    f.seek(start)
                    while chunk := f.read(32 * 1024):
                        writer.write(chunk)
                        await asyncio.wait_for(writer.drain(), 60)
            await writer.drain()
        except (asyncio.TimeoutError, asyncio.IncompleteReadError, asyncio.LimitOverrunError, ConnectionError,
                UnicodeDecodeError, ssl.SSLError):
            pass
        finally:
            writer.close()

    async def stop(self) -> None:
        if self._fw:
            self._fw.close()
        if self._health:
            self._health.close()
        if self._poller:
            self._poller.cancel()
        if self._ticker:
            self._ticker.cancel()
        if self._prerender:
            self._prerender.cancel()
        for task in list(self._bg):
            task.cancel()
        if self._server:
            self._server.close()
            await self._server.wait_closed()

    def _auth(self, connection, request):
        header = request.headers.get("Authorization", "")
        given = header[7:].encode() if header.startswith("Bearer ") else b""
        if not hmac.compare_digest(given, self._token):
            return connection.respond(HTTPStatus.UNAUTHORIZED, "unauthorized\n")
        return None

    async def refresh(self) -> None:
        async with self._lock:
            try:
                raw = await self.source.snapshot()
            except Exception:
                self._publish_status()
                raise
            fw = ota.staged(self._fw_dir) if self._fw_dir else None
            if fw:
                raw = {**raw, "fw": fw}
            self._specs = {avatar_sha(a.get("avatar_spec") or {"seed": a["id"]}): a.get("avatar_spec") or {}
                           for a in raw["agents"]}
            self._items = {p["id"]: p for p in raw["pending"]}
            self._agents = {a["id"] for a in raw["agents"]}
            self._last_refresh = time.monotonic()
            changed = self._tracker.update(raw)
            if changed:
                self._snapshot = changed
                self._broadcast(json.dumps(changed))  # inside the lock: revs reach the Desk in order
            self._publish_status()
        self._g2 = {k: v for k, v in self._g2.items() if k[0] in self._specs}  # gone mascots free their bytes
        self._renderer.prune({(sha, "") for sha in self._specs} |
                             {(sha, st) for sha in self._specs for st in ANIM_STATES} |
                             {(sha, st + "@2") for sha in self._specs for st in ANIM_STATES})
        missing = [sha for sha in self._specs if (sha, "") not in self._renderer.cached]
        if missing and (self._prerender is None or self._prerender.done()):
            self._prerender = asyncio.create_task(self._render_batch(missing))

    async def _render_batch(self, shas: list[str]) -> None:
        bufs = await self._renderer.get(("batch", ",".join(shas)), [self._specs[s] for s in shas], AVATAR_PX)
        if bufs:
            for sha, buf in zip(shas, bufs):
                self._renderer.cached[(sha, "")] = [buf]
            self._renderer.cached.pop(("batch", ",".join(shas)), None)
            log.info("rendered %d mascots", len(shas))

    def _publish_status(self) -> None:
        status = self._source_status()
        if status != self._status:
            self._status = status
            self._broadcast(self._status_json())

    def _source_status(self) -> tuple[str, str]:
        status = getattr(self.source, "status", None)
        return status() if status else ("ok", "")

    def _status_json(self) -> str:
        return json.dumps({"t": "status", "state": self._status[0], "detail": self._status[1]})

    async def _tick(self) -> None:
        while True:
            await asyncio.sleep(self._tick_s)
            self._broadcast(json.dumps({"t": "tick", "now": int(time.time())}))

    async def _poll(self) -> None:
        while True:
            await asyncio.sleep(self._poll_s)
            try:
                await self.refresh()
            except Exception:
                log.exception("source refresh failed")

    def _broadcast(self, text: str) -> None:
        websockets.broadcast(self._clients, text)

    async def _avatar(self, sha: str) -> bytes | None:
        if (sha, "") not in self._renderer.cached and self._prerender and not self._prerender.done():
            await asyncio.shield(self._prerender)
        spec = self._specs.get(sha)
        if spec is None:
            return None
        out = await self._renderer.get((sha, ""), [spec], AVATAR_PX)
        return out[0] if out else None

    async def _send_pair(self, ws: ServerConnection, header: dict, body: bytes) -> None:
        """The Desk binds a binary frame to the header just before it: keep them adjacent."""
        lock = self._pair_locks.setdefault(ws, asyncio.Lock())
        async with lock:
            await ws.send(json.dumps(header))
            await ws.send(body)

    def _spawn(self, coro) -> None:
        """Run slow work (renders) beside the message loop so answers never wait."""
        task = asyncio.create_task(coro)
        self._bg.add(task)
        task.add_done_callback(self._bg.discard)

    async def _send_avatar(self, ws: ServerConnection, sha: str) -> None:
        try:
            buf = await self._avatar(sha)
            if buf is not None:
                head = {"t": "avatar", "sha": sha, "w": AVATAR_PX, "h": AVATAR_PX}
                if self._gfx.get(ws, 1) >= 2:
                    head["fmt"] = "rgb565a8"
                    if (sha, "") not in self._g2:  # a pure-Python pass: once per mascot, not per request
                        self._g2[(sha, "")] = to_rgb565a8(buf, AVATAR_PX, AVATAR_PX)
                    buf = self._g2[(sha, "")]
                await self._send_pair(ws, head, buf)
            elif sha in self._specs:  # render failed or cooling down: the Desk may ask again later
                await ws.send(json.dumps({"t": "render_failed", "sha": sha, "state": ""}))
        except websockets.ConnectionClosed:
            pass
        except Exception:
            log.exception("avatar %s failed", sha)

    async def _handle(self, ws: ServerConnection) -> None:
        self._clients.add(ws)
        try:
            async for frame in ws:
                try:
                    msg = json.loads(frame)
                    kind = msg["t"]
                except (ValueError, KeyError, TypeError):
                    continue
                try:
                    await self._dispatch(ws, kind, msg)
                except websockets.ConnectionClosed:
                    raise
                except Exception:
                    log.exception("message %s failed", kind)  # one bad message never closes the Desk
        finally:
            self._clients.discard(ws)
            self._pair_locks.pop(ws, None)
            self._gfx.pop(ws, None)

    async def _dispatch(self, ws: ServerConnection, kind: str, msg: dict) -> None:
        if kind == "hello":
            self._gfx[ws] = msg.get("gfx") if isinstance(msg.get("gfx"), int) else 1
            log.info("hello fw=%s rst=%s psram_free=%s psram_big=%s int_free=%s", msg.get("fw"), msg.get("rst"),
                     msg.get("psram_free"), msg.get("psram_big"), msg.get("int_free"))
            if self._snapshot:
                await ws.send(json.dumps(self._snapshot))
            # the cached snapshot's "now" is when its content last changed: give the true time now
            await ws.send(json.dumps({"t": "tick", "now": int(time.time())}))
            self._status = self._source_status()
            await ws.send(self._status_json())
        elif kind == "need":
            self._spawn(self._send_avatar(ws, str(msg.get("sha", ""))))
        elif kind == "need_anim":
            self._spawn(self._anim(ws, str(msg.get("sha", "")), str(msg.get("state", ""))))
        elif kind == "open":
            await self._chat(ws, str(msg.get("agent", "")))
        elif kind == "respond":
            await self._respond(ws, str(msg.get("pending", "")), msg.get("decision") == "accept")
        elif kind == "answer":
            await self._answer(ws, str(msg.get("item", "")), msg.get("answers"))
        elif kind == "reply":
            await self._reply(ws, str(msg.get("agent", "")), msg.get("text"))

    async def _strip(self, sha: str, state: str, gfx: int = 1) -> bytes | None:
        spec = self._specs.get(sha)
        if spec is None or state not in ANIM_STATES:
            return None
        frames, ms = (GFX2_FRAMES, GFX2_MS) if gfx >= 2 else (ANIM_FRAMES, ANIM_MS)
        specs = [{**spec, "state": state, "t": round(k * ms / 1000, 3)} for k in range(frames)]
        key = (sha, state) if gfx < 2 else (sha, state + "@2")
        out = await self._renderer.get(key, specs, ANIM_PX)
        if not out:
            return None
        if gfx < 2:
            return b"".join(out)
        if (sha, state) not in self._g2:
            self._g2[(sha, state)] = b"".join(to_rgb565a8(f, ANIM_PX, ANIM_PX) for f in out)
        return self._g2[(sha, state)]

    async def _anim(self, ws: ServerConnection, sha: str, state: str) -> None:
        try:
            gfx = self._gfx.get(ws, 1)
            strip = await self._strip(sha, state, gfx)
            if strip is None:
                if sha in self._specs and state in ANIM_STATES:
                    await ws.send(json.dumps({"t": "render_failed", "sha": sha, "state": state}))
                return
            head = {"t": "anim", "sha": sha, "state": state, "w": ANIM_PX, "h": ANIM_PX,
                    "frames": ANIM_FRAMES, "ms": ANIM_MS}
            if gfx >= 2:
                head.update(frames=GFX2_FRAMES, ms=GFX2_MS, fmt="rgb565a8")
            await self._send_pair(ws, head, strip)
        except websockets.ConnectionClosed:
            pass
        except Exception:
            log.exception("anim %s/%s failed", sha, state)

    async def _chat(self, ws: ServerConnection, agent: str) -> None:
        if agent not in self._agents:
            return
        msgs = await self.source.chat(agent)
        await ws.send(json.dumps({"t": "chat", "agent": agent, "messages": [
            {"me": bool(m.get("me")), "text": truncate_utf8(plain_paragraphs(m.get("text") or ""), 320), "ts": m.get("ts", "")}
            for m in msgs]}))

    def _labels(self, item: dict, answers) -> dict[str, list[str]] | None:
        """Device answers -> OpenBot labels. Indexes (v3) or labels as shown (v2, maybe
        truncated); anything else is rejected."""
        if not isinstance(answers, dict):
            return None
        questions = {q["id"]: q.get("options", []) for q in item.get("questions", [])}
        out: dict[str, list[str]] = {}
        for qid, picks in answers.items():
            options = questions.get(qid)
            if options is None or not isinstance(picks, list) or not picks:
                return None
            labels = []
            for pick in picks:
                if isinstance(pick, int) and not isinstance(pick, bool) and 0 <= pick < len(options):
                    labels.append(options[pick])
                elif isinstance(pick, str):
                    match = [o for o in options if pick in (o, truncate_utf8(o, OPTION_BYTES))]
                    if not match:
                        return None
                    labels.append(match[0])
                else:
                    return None
            out[qid] = labels
        return out

    async def _answer(self, ws: ServerConnection, item_id: str, answers) -> None:
        item = self._items.get(item_id)
        labels = self._labels(item, answers) if item and item.get("kind") == "question" else None
        ok = False
        if labels is not None:
            try:
                ok = await self.source.answer(item["agent_id"], item_id, labels)
            except Exception:
                log.exception("answer failed")
        log.info("answer %s ok=%s", item_id, ok)
        await ws.send(json.dumps({"t": "ack", "item": item_id, "ok": ok}))
        if ok:
            await self.refresh()

    async def _reply(self, ws: ServerConnection, agent: str, text) -> None:
        ok = False
        if agent in self._agents and isinstance(text, str) and text.strip() and len(text) <= REPLY_MAX:
            try:
                ok = await self.source.send_message(agent, text.strip())
            except RateLimited:
                log.info("reply to %s rate limited", agent)
                await ws.send(json.dumps({"t": "ack", "item": agent, "ok": False, "error": "rate_limited"}))
                return
            except Exception:
                log.exception("reply failed")
        log.info("reply to %s ok=%s", agent, ok)
        await ws.send(json.dumps({"t": "ack", "item": agent, "ok": ok}))

    async def _respond(self, ws: ServerConnection, pending_id: str, accept: bool) -> None:
        item = self._items.get(pending_id)
        agent = item["agent_id"] if item and item.get("kind", "approval") == "approval" else None
        ok = False
        if agent is not None:
            try:
                ok = await self.source.respond(agent, pending_id, accept)
            except Exception:
                log.exception("respond failed")
        log.info("respond %s %s ok=%s", pending_id, "accept" if accept else "decline", ok)
        await ws.send(json.dumps({"t": "ack", "pending": pending_id, "ok": ok}))
        if ok:
            await self.refresh()
