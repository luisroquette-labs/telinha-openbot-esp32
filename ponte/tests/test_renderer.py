import asyncio
import os
import sys
import textwrap
import time

import pytest

from bridge_openbot.renderer import Renderer


def ok_render(specs, size):
    return [b"x" * 4 for _ in specs]


async def test_concurrent_need_renders_once():
    calls = []

    def slow(specs, size):
        calls.append(len(specs))
        time.sleep(0.2)
        return ok_render(specs, size)

    r = Renderer(slow)
    a, b = await asyncio.gather(r.get(("s", ""), [{}], 96), r.get(("s", ""), [{}], 96))
    assert a == b and calls == [1]


async def test_cooldown_after_failure():
    calls = []

    def boom(specs, size):
        calls.append(1)
        raise RuntimeError("chrome missing")

    r = Renderer(boom, cooldown_s=60)
    assert await r.get(("s", ""), [{}], 96) is None
    assert await r.get(("t", ""), [{}], 96) is None
    assert calls == [1]


async def test_prune_drops_unused_keys():
    r = Renderer(ok_render)
    await r.get(("a", ""), [{}], 96)
    await r.get(("b", ""), [{}], 96)
    r.prune({("a", "")})
    assert set(r.cached) == {("a", "")}


def test_timeout_kills_process_group(tmp_path):
    from bridge_openbot import mascot
    pidfile = tmp_path / "child.pid"
    script = tmp_path / "hang.mjs"
    script.write_text(textwrap.dedent(f"""
        import {{ spawn }} from "node:child_process";
        import {{ writeFileSync }} from "node:fs";
        const c = spawn("sleep", ["60"], {{ stdio: "ignore" }});
        writeFileSync({str(pidfile)!r}, String(c.pid));
        setInterval(() => {{}}, 1000);
    """))
    with pytest.raises(TimeoutError):
        mascot.run_renderer(["node", str(script)], b"{}", timeout=1.5)
    child = int(pidfile.read_text())
    time.sleep(0.2)
    with pytest.raises(ProcessLookupError):
        os.kill(child, 0)
