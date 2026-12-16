"""OpenBot on this Mac, read without writing anything.

- crew: openbot.db opened read-only + openbot-sidebar-layout-v1.json
- approvals: OpenBot's local Automation API (agents with "Scripts locais" on)
"""
import asyncio
import contextlib
import json
import logging
import sqlite3
import sys
import uuid
from datetime import datetime, timezone
from pathlib import Path
from urllib.parse import quote

import httpx

from .mascot import mascot_look
from .source import RateLimited

log = logging.getLogger("openbot")
def default_userdata(platform: str = sys.platform) -> Path:
    """OpenBot's data folder: the Mac app, or a self-hosted server (service user `openbot`)."""
    if platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "OpenBot"
    return Path("/var/lib/openbot/.config/OpenBot")


USERDATA = default_userdata()
REQUIRED_EXTRA = {"projection_thread_messages": {"item_type", "message_json"}}
REQUIRED = {
    "projection_agents": {"agent_id", "thread_id", "sort_order", "agent_json"},
    "projection_threads": {"thread_id", "active_turn_id"},
    "projection_thread_reads": {"thread_id", "member_id", "through_message_id", "updated_at"},
    "projection_thread_messages": {"thread_id", "message_id", "author", "ordinal"},
}
TITLES = {"command": "Executar um comando", "file-change": "Alterar arquivos", "permissions": "Conceder permissões"}

UNREAD_SQL = """
select count(*) from projection_thread_messages m
where m.thread_id = :t and m.author = 'assistant' and m.item_type in ('final_answer', 'question_prompt')
  and m.ordinal > coalesce((select max(r.ordinal) from projection_thread_messages r
                            join projection_thread_reads tr on tr.through_message_id = r.message_id
                            where tr.thread_id = :t and r.thread_id = :t and tr.member_id = :me), -1)
"""


LAST_MESSAGES_SQL = """
select author, message_id, message_json from projection_thread_messages
where thread_id = :t and ((author = 'user' and item_type is null)
                          or (author = 'assistant' and item_type in ('final_answer', 'question_prompt')))
order by ordinal desc limit 3
"""


# The Desk's owner: the member who read most recently (OpenBot stores reads per member).
ME_SQL = """
select member_id from projection_thread_reads group by member_id
order by max(updated_at) desc, count(*) desc limit 1
"""


def _q(x: str) -> str:
    return quote(x, safe="")


CHAT_SQL = """
select author, message_json from projection_thread_messages
where thread_id = :t and ((author = 'user' and item_type is null)
                          or (author = 'assistant' and item_type in ('final_answer', 'question_prompt')))
order by ordinal desc limit :n
"""


class SchemaMismatch(RuntimeError):
    pass


class LocalOpenBotSource:
    def __init__(self, userdata: Path = USERDATA, transport: httpx.BaseTransport | None = None, now=None,
                 member: str | None = None) -> None:
        self.userdata = Path(userdata)
        self._member = member
        self._schema_broken = False
        self._transport = transport
        self._now = now or (lambda: datetime.now(timezone.utc))
        self._check_schema()

    def _db(self):
        return contextlib.closing(sqlite3.connect(f"file:{self.userdata / 'openbot.db'}?mode=ro", uri=True, timeout=1))

    def _check_schema(self) -> None:
        with self._db() as db:
            for table, cols in [*REQUIRED.items(), *REQUIRED_EXTRA.items()]:
                have = {row[1] for row in db.execute(f"pragma table_info({table})")}
                for col in sorted(cols - have):
                    raise SchemaMismatch(f"OpenBot DB changed: {table}.{col} missing; update source_openbot.py")

    def _layout(self) -> tuple[dict, list[str]]:
        try:
            d = json.loads((self.userdata / "openbot-sidebar-layout-v1.json").read_text())
        except (OSError, ValueError):
            return {}, []
        names = {s["id"]: s["name"] for s in d.get("sections", [])}
        folder_of = {agent: names.get(sec, "") for agent, sec in d.get("agentAssignments", {}).items()}
        order = [names[s] for s in d.get("order", []) if s in names]
        return folder_of, order

    def _ts(self, iso: str | None) -> str:
        if not iso:
            return ""
        t = datetime.fromisoformat(iso.replace("Z", "+00:00")).astimezone()
        now = self._now().astimezone()
        return t.strftime("%H:%M") if t.date() == now.date() else t.strftime("%d/%m")

    def _client(self) -> httpx.AsyncClient | None:
        d = self.userdata / "automation"
        try:
            url = (d / "url").read_text().strip()
            token = (d / "token").read_text().strip()
        except OSError:
            return None
        host = httpx.URL(url).netloc.decode()
        return httpx.AsyncClient(base_url=url, transport=self._transport, timeout=5,
                                 headers={"Authorization": f"Bearer {token}", "Host": host})

    async def _pending(self) -> list[dict]:
        client = self._client()
        if client is None:
            return []
        out = []
        async with client:
            try:
                agents = (await client.get("/v1/agents")).raise_for_status().json()
            except (httpx.HTTPError, ValueError):
                log.warning("automation API unavailable", exc_info=True)
                return []
            for agent in agents:
                try:
                    out += self._agent_pending(agent["id"], await client.get(f"/v1/agents/{_q(agent['id'])}/pending"))
                except (httpx.HTTPError, ValueError, KeyError, TypeError):
                    log.warning("pending for one agent unavailable", exc_info=True)
        return out

    @staticmethod
    def _agent_pending(agent_id: str, r: httpx.Response) -> list[dict]:
        if r.status_code != 200:
            return []
        body = r.json()
        out = []
        for ap in body.get("approvals", []):
            out.append({"id": ap["requestId"], "agent_id": agent_id, "kind": "approval",
                        "approval_kind": ap.get("kind"),
                        "title": TITLES.get(ap.get("kind"), "Aprovação"),
                        "detail": ap.get("command") or ap.get("reason") or ap.get("cwd") or "",
                        "created": None})
        for pr in body.get("prompts", []):
            qs = pr.get("questions", [])
            # A secret or a long form can only be answered in OpenBot itself.
            if pr.get("requiresOpenBot") or not qs or len(qs) > 3 or any(q.get("isSecret") for q in qs):
                continue
            out.append({"id": pr["requestId"], "agent_id": agent_id, "kind": "question",
                        "title": qs[0].get("header") or "Pergunta", "detail": qs[0].get("question", ""),
                        "created": None,
                        "questions": [{"id": q["id"], "text": q.get("question", ""),
                                       "options": [o["label"] for o in (q.get("options") or [])],
                                       "multi": bool(q.get("multiSelect"))} for q in qs]})
        return out

    def _read_db(self, waiting: set[str]) -> tuple[list[dict], list[dict]]:
        """Blocking sqlite work; runs in a thread so the Desk's messages never wait on it."""
        folder_of, _ = self._layout()
        agents, replies = [], []
        with self._db() as db:
            me = self._member
            if me is None:
                row = db.execute(ME_SQL).fetchone()
                me = row[0] if row else ""
            rows = db.execute("select a.agent_id, a.thread_id, a.sort_order, a.agent_json, t.active_turn_id "
                              "from projection_agents a left join projection_threads t on t.thread_id = a.thread_id "
                              "order by a.sort_order").fetchall()
            for agent_id, thread_id, _, raw, active in rows:
                j = json.loads(raw)
                spec = mascot_look(agent_id, j.get("avatarColor"))
                unread = db.execute(UNREAD_SQL, {"t": thread_id, "me": me}).fetchone()[0] if thread_id else 0
                if unread:
                    rows_m = db.execute(LAST_MESSAGES_SQL, {"t": thread_id}).fetchall()[::-1]
                    msgs = [(a, mid, json.loads(mj or "{}")) for a, mid, mj in rows_m]
                    last = next(((mid, m) for a, mid, m in reversed(msgs) if a == "assistant"), None)
                    if last:
                        replies.append({"id": f"reply:{agent_id}:{last[0]}", "agent_id": agent_id, "kind": "reply",
                                        "title": "Nova resposta", "detail": last[1].get("text", ""),
                                        "created": last[1].get("createdAt"),
                                        "messages": [{"me": a == "user", "text": m.get("text", "")} for a, _, m in msgs]})
                state = "waiting" if agent_id in waiting else "working" if active else "idle"
                agents.append({"id": agent_id, "name": j.get("name", ""), "title": j.get("title") or "",
                               "folder": folder_of.get(agent_id, ""), "state": state, "unread": unread,
                               "preview": j.get("preview") or "", "ts": self._ts(j.get("updatedAt")),
                               "color": spec["color"], "avatar_spec": spec})
        return agents, replies

    def _read_chat(self, agent_id: str, limit: int) -> list[dict]:
        with self._db() as db:
            row = db.execute("select thread_id from projection_agents where agent_id = ?", (agent_id,)).fetchone()
            if not row or not row[0]:
                return []
            rows = db.execute(CHAT_SQL, {"t": row[0], "n": limit}).fetchall()[::-1]
        out = []
        for author, mj in rows:
            m = json.loads(mj or "{}")
            out.append({"me": author == "user", "text": m.get("text", ""), "ts": self._ts(m.get("createdAt"))})
        return out

    async def chat(self, agent_id: str, limit: int = 8) -> list[dict]:
        """The agent's last messages, oldest first, for the Desk's chat panel."""
        return await asyncio.to_thread(self._read_chat, agent_id, limit)

    async def snapshot(self) -> dict:
        _, order = self._layout()
        pending = await self._pending()
        try:
            agents, replies = await asyncio.to_thread(self._read_db, {p["agent_id"] for p in pending})
        except sqlite3.OperationalError:
            self._schema_broken = True  # OpenBot migrated under us: say so on the Desk
            raise
        self._schema_broken = False
        rank = {name: i for i, name in enumerate(order)}
        agents.sort(key=lambda a: (rank.get(a["folder"], len(rank)) if a["folder"] else len(rank) + 1))
        return {"agents": agents, "pending": pending + replies}

    async def _post(self, path: str, body: dict) -> bool:
        client = self._client()
        if client is None:
            return False
        async with client:
            r = await client.post(path, json=body)
        if r.status_code == 429:
            raise RateLimited()
        return r.status_code in (200, 202)

    def status(self) -> tuple[str, str]:
        if self._schema_broken:
            return "degraded", "schema"
        if not (self.userdata / "automation" / "url").exists():
            return "degraded", "automation_off"
        return "ok", ""

    async def answer(self, agent_id: str, request_id: str, answers: dict[str, list[str]]) -> bool:
        return await self._post(f"/v1/agents/{_q(agent_id)}/prompts/{_q(request_id)}/answer", {"answers": answers})

    async def send_message(self, agent_id: str, text: str) -> bool:
        return await self._post(f"/v1/agents/{_q(agent_id)}/messages",
                                {"text": text, "clientMessageId": f"desk-{uuid.uuid4().hex[:12]}"})

    async def respond(self, agent_id: str, request_id: str, accept: bool) -> bool:
        client = self._client()
        if client is None:
            return False
        async with client:
            r = await client.post(f"/v1/agents/{_q(agent_id)}/approvals/{_q(request_id)}/respond",
                                  json={"decision": "accept" if accept else "decline"})
        return r.status_code == 200
