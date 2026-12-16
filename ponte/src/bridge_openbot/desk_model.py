import hashlib
import json
import re
from datetime import datetime, timezone

MAX_AGENTS = 40
MAX_PENDING = 8
NAME_BYTES = 48
TEXT_BYTES = 160
ELLIPSIS = "…"
KIND_RANK = {"approval": 0, "question": 1, "reply": 2}
MAX_QUESTIONS = 3
MAX_OPTIONS = 4
OPTION_BYTES = 40


def to_epoch(iso: str | None) -> int | None:
    """ISO 8601 (with or without zone; naive = UTC) -> epoch seconds."""
    if not iso:
        return None
    try:
        t = datetime.fromisoformat(iso.replace("Z", "+00:00"))
    except (ValueError, TypeError, AttributeError):
        return None  # one odd timestamp must not freeze the whole snapshot
    if t.tzinfo is None:
        t = t.replace(tzinfo=timezone.utc)
    return int(t.timestamp())


def _item(p: dict) -> dict:
    out = {"id": p["id"], "agent": p["agent_id"], "kind": p.get("kind", "approval"),
           "title": truncate_utf8(p.get("title") or "", NAME_BYTES * 2),
           "detail": truncate_utf8(plain_text(p.get("detail") or ""), TEXT_BYTES),
           "created": to_epoch(p.get("created"))}
    if out["kind"] == "approval" and p.get("approval_kind"):
        out["approval_kind"] = p["approval_kind"]
    if out["kind"] == "question":
        out["questions"] = [{"id": q["id"], "text": truncate_utf8(q.get("text") or "", TEXT_BYTES),
                             "options": [truncate_utf8(o, OPTION_BYTES) for o in q.get("options", [])[:MAX_OPTIONS]],
                             "multi": bool(q.get("multi"))} for q in p.get("questions", [])[:MAX_QUESTIONS]]
    if out["kind"] == "reply":
        out["messages"] = [{"me": bool(m.get("me")), "text": truncate_utf8(plain_paragraphs(m.get("text") or ""), TEXT_BYTES)}
                           for m in p.get("messages", [])[-3:]]
    return out


def truncate_utf8(s: str, max_bytes: int) -> str:
    if len(s.encode()) <= max_bytes:
        return s
    budget = max_bytes - len(ELLIPSIS.encode())
    out = s.encode()[:max(budget, 0)].decode(errors="ignore")
    return out + ELLIPSIS


def avatar_sha(spec: dict) -> str:
    return hashlib.sha256(json.dumps(spec, sort_keys=True, separators=(",", ":")).encode()).hexdigest()[:8]


_MD_INLINE = re.compile(r"\*\*|__|`+|~~")
_MD_LINE = re.compile(r"^\s{0,3}(#{1,6}\s+|[-*+]\s+|\d+[.)]\s+|>\s?)")


def _drawable(c: str) -> bool:
    """Glyphs in the Desk's Inter tables (Latin-1, dashes/quotes/ellipsis, up/down arrows)."""
    o = ord(c)
    return o < 0x100 or 0x2010 <= o <= 0x2027 or o in (0x2191, 0x2193)


def plain_paragraphs(md: str) -> str:
    """Chat bubbles: markdown markers gone, one line per paragraph, no blank lines."""
    md = "".join(c for c in md if _drawable(c))
    lines = [_MD_LINE.sub("", _MD_INLINE.sub("", line)).strip() for line in md.splitlines()]
    return "\n".join(re.sub(r"\s+", " ", l) for l in lines if l)


def plain_text(md: str) -> str:
    """One line for a small screen: no markdown markers, lines joined with ' · '."""
    md = "".join(c for c in md if _drawable(c))
    lines = [_MD_LINE.sub("", _MD_INLINE.sub("", line)).strip() for line in md.splitlines()]
    return re.sub(r"\s+", " ", " · ".join(l for l in lines if l))


def _agent(a: dict) -> dict:
    return {
        "id": a["id"],
        "name": truncate_utf8(a["name"], NAME_BYTES),
        "title": truncate_utf8(a.get("title") or "", NAME_BYTES),
        "state": a.get("state", "idle"),
        "unread": int(a.get("unread", 0)),
        "preview": truncate_utf8(plain_text(a.get("preview") or ""), TEXT_BYTES),
        "ts": a.get("ts") or "",
        "color": a.get("color") or "#979797",
        "avatar": avatar_sha(a.get("avatar_spec") or {"seed": a["id"]}),
    }


def build_snapshot(raw: dict, rev: int, now: datetime | None = None) -> dict:
    now = now or datetime.now(timezone.utc)
    pending = sorted(raw["pending"], key=lambda p: (KIND_RANK.get(p.get("kind"), 9), str(p.get("created") or "")))
    attention = pending[:MAX_PENDING]
    # An agent whose item is sent is always sent too (the Desk drops items of unknown agents);
    # the rest fill up to MAX_AGENTS in OpenBot's order.
    needed = {p.get("agent_id") for p in attention}
    room = MAX_AGENTS - sum(1 for a in raw["agents"] if a["id"] in needed)
    agents = []
    for a in raw["agents"]:
        if a["id"] in needed:
            agents.append(a)
        elif room > 0:
            agents.append(a)
            room -= 1
    folders: dict[str, list[str]] = {}
    for a in agents:
        folders.setdefault(a.get("folder") or "", []).append(a["id"])
    out = {
        "t": "snapshot",
        "rev": rev,
        "now": int(now.timestamp()),
        "folders": [{"name": name, "agents": ids} for name, ids in folders.items()],
        "agents": [_agent(a) for a in agents],
        "attention": [_item(p) for p in attention],
        "pending_total": len(pending),  # the Desk shows 8; it still knows how many wait
    }
    if raw.get("fw"):
        out["fw"] = raw["fw"]
    return out


class SnapshotTracker:
    """Hands out a new rev only when the device-visible content changed."""

    def __init__(self) -> None:
        self.rev = 0
        self._last: str | None = None

    def update(self, raw: dict, now: datetime | None = None) -> dict | None:
        body = build_snapshot(raw, 0, now)
        key = json.dumps({k: v for k, v in body.items() if k != "now"}, sort_keys=True)
        if key == self._last:
            return None
        self._last = key
        self.rev += 1
        body["rev"] = self.rev
        return body
