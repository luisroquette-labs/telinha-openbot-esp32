import copy
from typing import Protocol

RawCrew = dict


class RateLimited(Exception):
    """OpenBot's automation API refused because of its per-agent hourly limit."""


class OpenBotSource(Protocol):
    async def snapshot(self) -> RawCrew: ...

    async def respond(self, agent_id: str, request_id: str, accept: bool) -> bool: ...

    def status(self) -> tuple[str, str]: ...

    async def answer(self, agent_id: str, request_id: str, answers: dict[str, list[str]]) -> bool: ...

    async def send_message(self, agent_id: str, text: str) -> bool: ...


_FAKE = {
    "agents": [
        {"id": "a1", "name": "Redes Sociais", "title": "Conteúdo", "folder": "Diretoria",
         "state": "working", "unread": 0, "preview": "Separando as ideias da semana",
         "ts": "18:41", "color": "#3ecf8e", "avatar_spec": {"shape": "poulpe", "color": "vert", "expression": "attentif"}},
        {"id": "a2", "name": "Vendas", "title": "Cuida das vendas", "folder": "Diretoria",
         "state": "waiting", "unread": 1, "preview": "A próxima ação fica concluída quando você aprovar",
         "ts": "18:39", "color": "#e8483f", "avatar_spec": {"shape": "fantome", "color": "rouge", "expression": "curieux"}},
        {"id": "a3", "name": "Secretária", "title": "", "folder": "Geral",
         "state": "idle", "unread": 2, "preview": "Conferi os 12 pedidos: todos com endereço…",
         "ts": "16:03", "color": "#a3a3a3", "avatar_spec": {"shape": "galet", "color": "gris", "expression": "neutre"}},
    ],
    "pending": [
        {"id": "req-1", "agent_id": "a2", "kind": "approval", "title": "Executar um comando",
         "detail": "git push origin main", "created": None},
        {"id": "q-1", "agent_id": "a1", "kind": "question", "title": "Deploy", "detail": "Qual ambiente?",
         "created": None, "questions": [{"id": "q1", "text": "Qual ambiente?", "options": ["Produção", "Preview"],
                                         "multi": False}]},
        {"id": "reply:a3:m1", "agent_id": "a3", "kind": "reply", "title": "Nova resposta",
         "detail": "Conferi os 12 pedidos.", "created": "2026-12-01T16:03:00.000Z",
         "messages": [{"me": True, "text": "Confere os pedidos?"}, {"me": False, "text": "Conferi os 12 pedidos."}]},
    ],
}


class FakeSource:
    """Deterministic crew for tests and for bring-up without OpenBot."""

    def __init__(self, n_items: int | None = None, cycle_s: float | None = None) -> None:
        self._crew = copy.deepcopy(_FAKE)
        self._cycle_s = cycle_s  # bring-up: working agents go idle and back every cycle_s
        self._working = [a["id"] for a in self._crew["agents"] if a.get("state") == "working"]
        if n_items is not None:  # bring-up of the home layouts: calm, 1, 3, 6...
            base, agents = self._crew["pending"], self._crew["agents"]
            self._crew["pending"] = [{**base[k % len(base)], "id": f"{base[k % len(base)]['id']}-{k}",
                                      "agent_id": agents[k % len(agents)]["id"]} for k in range(n_items)]
        self.answered: list = []
        self.sent: list = []
        self.rate_limited = False

    def status(self) -> tuple[str, str]:
        return "ok", ""

    async def answer(self, agent_id: str, request_id: str, answers: dict) -> bool:
        before = len(self._crew["pending"])
        self._crew["pending"] = [p for p in self._crew["pending"] if p["id"] != request_id]
        if len(self._crew["pending"]) < before:
            self.answered.append((agent_id, request_id, answers))
            return True
        return False

    async def send_message(self, agent_id: str, text: str) -> bool:
        if self.rate_limited:
            raise RateLimited()
        self.sent.append((agent_id, text))
        return True

    async def snapshot(self) -> RawCrew:
        crew = copy.deepcopy(self._crew)
        if self._cycle_s:
            import time
            idle = int(time.monotonic() // self._cycle_s) % 2 == 1
            for a in crew["agents"]:
                if a["id"] in self._working:
                    a["state"] = "idle" if idle else "working"
        return crew

    async def chat(self, agent_id: str, limit: int = 8) -> list[dict]:
        msgs = [m for p in self._crew["pending"] if p["agent_id"] == agent_id for m in p.get("messages", [])]
        return [{**m, "ts": "12:00"} for m in msgs][-limit:]

    async def respond(self, agent_id: str, request_id: str, accept: bool) -> bool:
        before = len(self._crew["pending"])
        self._crew["pending"] = [p for p in self._crew["pending"]
                                 if not (p["id"] == request_id and p["agent_id"] == agent_id)]
        return len(self._crew["pending"]) < before


class DegradedSource:
    """Stands in when OpenBot's data cannot be read (e.g. its DB schema changed):
    the Desk stays connected and says why instead of showing "Sem conexão"."""

    def __init__(self, detail: str) -> None:
        self.detail = detail

    def status(self) -> tuple[str, str]:
        return "degraded", self.detail

    async def snapshot(self) -> RawCrew:
        return {"agents": [], "pending": []}

    async def chat(self, agent_id: str, limit: int = 8) -> list[dict]:
        return []

    async def respond(self, agent_id: str, request_id: str, accept: bool) -> bool:
        return False

    async def answer(self, agent_id: str, request_id: str, answers: dict) -> bool:
        return False

    async def send_message(self, agent_id: str, text: str) -> bool:
        return False
