

async def test_fake_source_n_items():
    from bridge_openbot.source import FakeSource
    assert (await FakeSource(0).snapshot())["pending"] == []
    six = (await FakeSource(6).snapshot())["pending"]
    assert len(six) == 6 and len({p["id"] for p in six}) == 6
    assert len((await FakeSource().snapshot())["pending"]) == 3


async def test_fake_cycle_flips_working_agents(monkeypatch):
    import time
    from bridge_openbot.source import FakeSource
    src = FakeSource(cycle_s=10)
    now = [1000.0]
    monkeypatch.setattr(time, "monotonic", lambda: now[0])
    a = {x["id"]: x["state"] for x in (await src.snapshot())["agents"]}
    now[0] += 10
    b = {x["id"]: x["state"] for x in (await src.snapshot())["agents"]}
    flipped = [k for k in a if a[k] != b[k]]
    assert flipped and {a[flipped[0]], b[flipped[0]]} == {"working", "idle"}
