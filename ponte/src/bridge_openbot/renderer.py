import asyncio
import logging
import time

log = logging.getLogger("renderer")


class Renderer:
    """Serialized, deduplicated mascot rendering with a cooldown after failures.

    One render runs at a time (one headless Chrome), concurrent requests for the
    same key share one task, and after a failure nothing renders for `cooldown_s`
    so a missing Chrome cannot cause a respawn loop.
    """

    def __init__(self, render_fn, cooldown_s: float = 60.0) -> None:
        self._render = render_fn
        self._cooldown_s = cooldown_s
        self._sem = asyncio.Semaphore(1)
        self._tasks: dict[tuple, asyncio.Task] = {}
        self._failed_until = 0.0
        self.cached: dict[tuple, list[bytes]] = {}

    async def get(self, key: tuple, specs: list[dict], size: int) -> list[bytes] | None:
        if key in self.cached:
            return self.cached[key]
        if time.monotonic() < self._failed_until:
            return None
        task = self._tasks.get(key)
        if task is None:
            task = asyncio.create_task(self._run(key, specs, size))
            self._tasks[key] = task
        return await asyncio.shield(task)

    async def _run(self, key: tuple, specs: list[dict], size: int) -> list[bytes] | None:
        try:
            async with self._sem:
                if time.monotonic() < self._failed_until:
                    return None
                out = await asyncio.to_thread(self._render, specs, size)
            self.cached[key] = out
            return out
        except Exception:
            log.exception("render failed; pausing renders for %ss", self._cooldown_s)
            self._failed_until = time.monotonic() + self._cooldown_s
            return None
        finally:
            self._tasks.pop(key, None)

    def prune(self, keep: set) -> None:
        for key in list(self.cached):
            if key not in keep:
                del self.cached[key]
