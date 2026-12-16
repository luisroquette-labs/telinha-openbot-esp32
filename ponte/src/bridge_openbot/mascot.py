"""Mascots for the Desk.

Each agent gets a stable look drawn from a SHA-256 of its seed, so a face may differ
from the one in the OpenBot app. Rendering uses @norbert_bodziony/bloub (MIT) in
headless Chrome (mascot/render.mjs).
"""
import hashlib
import json
import os
import signal
import subprocess
from pathlib import Path

RENDER = Path(__file__).resolve().parents[2] / "mascot" / "render.mjs"

# Names accepted by @norbert_bodziony/bloub@0.7.0.
SHAPES = ("cercle", "galet", "squircle", "capsule", "triangle", "hexagone", "nuage", "carre",
          "losange", "pentagone", "fantome", "meduse", "poulpe")
EXPRESSIONS = ("neutre", "attentif", "heureux", "curieux", "fier", "timide")
COLORS = ("#d9534f", "#e08e3c", "#d6b13a", "#4fb07a", "#3aa6a0", "#4a86d8", "#8a68d0", "#cf6aa5")


def mascot_look(seed: str, color: str | None = None) -> dict:
    h = hashlib.sha256(seed.encode()).digest()
    return {"style": "plush", "shape": SHAPES[h[0] % len(SHAPES)],
            "expression": EXPRESSIONS[h[1] % len(EXPRESSIONS)], "color": color or COLORS[h[2] % len(COLORS)]}


def run_renderer(cmd: list[str], payload: bytes, timeout: float) -> bytes:
    """Run the renderer in its own process group; on timeout kill the whole group
    (node and the Chrome it started), so nothing is left orphaned."""
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         start_new_session=True)
    try:
        out, err = p.communicate(payload, timeout=timeout)
    except subprocess.TimeoutExpired:
        os.killpg(p.pid, signal.SIGKILL)
        p.communicate()
        raise TimeoutError(f"renderer exceeded {timeout}s")
    if p.returncode:
        raise RuntimeError(f"renderer exit {p.returncode}: {err.decode(errors='replace')[-300:]}")
    return out


def _render_rgba(specs: list[dict], size: int) -> list[bytes]:
    n = size * size * 4
    out = run_renderer(["node", str(RENDER)], json.dumps({"specs": specs, "size": size}).encode(),
                       timeout=60 + 5 * len(specs))
    if len(out) != n * len(specs):
        raise ValueError(f"renderer returned {len(out)} bytes for {len(specs)} specs")
    return [out[k * n:(k + 1) * n] for k in range(len(specs))]


OVERSAMPLE = 2
MARGIN = 0.04
BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


def _alpha_bbox(img) -> tuple[int, int, int, int] | None:
    return img.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()


def _square(box) -> tuple[int, int, int, int]:
    x0, y0, x1, y1 = box
    side = int(max(x1 - x0, y1 - y0) * (1 + 2 * MARGIN)) or 1
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    left, top = int(round(cx - side / 2)), int(round(cy - side / 2))
    return left, top, left + side, top + side  # may reach past the frame: crop() pads with transparency


def _dither565(rgba: bytes, size: int) -> bytes:
    """4x4 ordered dither onto RGB565 levels: smooth plush gradients instead of bands."""
    out = bytearray(rgba)
    for y in range(size):
        row = BAYER4[y & 3]
        for x in range(size):
            i = (y * size + x) * 4
            t = (row[x & 3] + 0.5) / 16
            for c, step in ((0, 8), (1, 4), (2, 8)):
                v = min(255, max(0, int(out[i + c] + (t - 0.5) * step)))
                out[i + c] = v // step * step
    return bytes(out)


def _fit(frames: list[bytes], size: int, union: bool) -> list[bytes]:
    """Crop to the art (one shared box for an animation), area-downsample, dither."""
    from PIL import Image
    src = size * OVERSAMPLE
    imgs = [Image.frombytes("RGBA", (src, src), f) for f in frames]
    boxes = [_alpha_bbox(im) for im in imgs]
    if union:
        real = [b for b in boxes if b]
        u = (min(b[0] for b in real), min(b[1] for b in real), max(b[2] for b in real), max(b[3] for b in real)) if real else None
        boxes = [u] * len(imgs)
    out = []
    for im, box in zip(imgs, boxes):
        if box:
            im = im.crop(_square(box))
        out.append(_dither565(im.resize((size, size), Image.Resampling.LANCZOS).tobytes(), size))
    return out


def render_many(specs: list[dict], size: int = 64, retries: int = 2, union: bool | None = None) -> list[bytes]:
    """Render mascots; returns one LVGL ARGB8888 (B,G,R,A) buffer per spec, size x size, the art
    filling the frame. union: the specs are frames of one animation and share one crop.
    A fully transparent frame means Chrome captured before the plush art decoded: redo it."""
    if union is None:  # animation frames carry their time "t"; avatars do not
        union = bool(specs) and all("t" in sp for sp in specs)
    src = size * OVERSAMPLE
    frames = _render_rgba(specs, src)
    for _ in range(retries):
        blank = [k for k, f in enumerate(frames) if not any(f[3::4])]
        if not blank:
            break
        for k in blank:
            frames[k] = _render_rgba([specs[k]], src)[0]
    result = []
    for rgba in _fit(frames, size, union):
        bgra = bytearray(rgba)
        bgra[0::4], bgra[2::4] = rgba[2::4], rgba[0::4]
        result.append(bytes(bgra))
    return result


def to_rgb565a8(bgra: bytes, w: int, h: int) -> bytes:
    """LVGL RGB565A8: the RGB565 plane (little-endian) then the A8 plane. Lossless on the
    565-dithered renders, 3 bytes/px instead of 4."""
    n = w * h
    rgb = bytearray(n * 2)
    alpha = bytearray(n)
    for i in range(n):
        b, g, r, a = bgra[i * 4:i * 4 + 4]
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        rgb[i * 2] = v & 0xFF
        rgb[i * 2 + 1] = v >> 8
        alpha[i] = a
    return bytes(rgb) + bytes(alpha)
