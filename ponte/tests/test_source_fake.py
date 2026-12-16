from bridge_openbot.desk_model import build_snapshot
from bridge_openbot.source import FakeSource


async def test_fake_source_shape():
    src = FakeSource()
    raw = await src.snapshot()
    assert len(raw["agents"]) == 3
    assert [p["kind"] for p in raw["pending"]] == ["approval", "question", "reply"]
    for a in raw["agents"]:
        assert {"id", "name", "title", "folder", "state", "unread", "preview", "ts", "color", "avatar_spec"} <= set(a)
    build_snapshot(raw, 1)


async def test_fake_respond_removes_pending_once():
    src = FakeSource()
    p = (await src.snapshot())["pending"][0]
    assert await src.respond(p["agent_id"], p["id"], True) is True
    assert await src.respond(p["agent_id"], p["id"], True) is False
    assert [p["kind"] for p in (await src.snapshot())["pending"]] == ["question", "reply"]
