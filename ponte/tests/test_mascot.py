from bridge_openbot.mascot import COLORS, EXPRESSIONS, SHAPES, mascot_look, render_many

FLAT = {"style": "flat", "shape": "fantome", "color": "#3ecf8e", "expression": "neutre"}
PLUSH = {"style": "plush", "shape": "poulpe", "color": "#3ecf8e", "expression": "attentif"}


def px(buf, size, x, y):
    i = (y * size + x) * 4
    return buf[i:i + 4]


def test_look_is_stable_valid_and_varied():
    looks = [mascot_look(f"agent-{i}") for i in range(60)]
    assert looks == [mascot_look(f"agent-{i}") for i in range(60)]
    assert all(x["shape"] in SHAPES and x["expression"] in EXPRESSIONS and x["color"] in COLORS for x in looks)
    assert len({(x["shape"], x["color"]) for x in looks}) > 20
    assert mascot_look("a", "#123456")["color"] == "#123456"


def test_render_size_and_alpha():
    [buf] = render_many([FLAT], 96)
    assert len(buf) == 96 * 96 * 4
    assert px(buf, 96, 0, 0)[3] == 0
    assert px(buf, 96, 48, 60)[3] == 255


def test_batch_is_deterministic_and_shapes_differ():
    a, b, c = render_many([FLAT, FLAT, {**FLAT, "shape": "carre"}], 64)
    assert a == b
    assert a != c


def test_bgra_order_green_body():
    [buf] = render_many([FLAT], 96)
    b, g, r, a = px(buf, 96, 48, 70)
    assert a == 255 and g > r and g > b


def test_plush_renders_opaque_body():
    [buf] = render_many([PLUSH], 96)
    assert px(buf, 96, 0, 0)[3] == 0
    assert px(buf, 96, 48, 52)[3] == 255


def test_blank_renders_are_redone(monkeypatch):
    # batch renders came back fully transparent for some agents
    # and the Desk showed empty faces. A blank output is redone.
    from bridge_openbot import mascot
    calls = []

    def fake(cmd, payload, timeout):
        import json as _j
        req = _j.loads(payload)
        specs, n = req["specs"], req["size"] * req["size"] * 4
        calls.append(len(specs))
        if len(calls) == 1:
            return b"\0" * n + b"\xff" * n  # first spec blank, second fine
        return b"\xff" * n * len(specs)

    monkeypatch.setattr(mascot, "run_renderer", fake)
    out = mascot.render_many([{"shape": "a"}, {"shape": "b"}], size=4)
    assert calls == [2, 1] and all(max(b[3::4]) for b in out)


def _frame(size, x0, y0, w, h, rgb=(200, 120, 40)):
    px = bytearray(size * size * 4)
    for y in range(y0, y0 + h):
        for x in range(x0, x0 + w):
            i = (y * size + x) * 4
            px[i:i + 4] = bytes((*rgb, 255))
    return bytes(px)


def _alpha_box(bgra, size):
    xs = [i // 4 % size for i in range(3, len(bgra), 4) if bgra[i] > 8]
    ys = [i // 4 // size for i in range(3, len(bgra), 4) if bgra[i] > 8]
    return min(xs), min(ys), max(xs), max(ys)


def test_render_fills_frame(monkeypatch):
    # the plush art sat in ~60% of the frame: crop to the art so it fills the Desk's 64 px
    from bridge_openbot import mascot
    monkeypatch.setattr(mascot, "_render_rgba", lambda specs, size: [_frame(size, 40, 44, 50, 40) for _ in specs])
    [out] = mascot.render_many([{"shape": "a"}], 64)
    x0, y0, x1, y1 = _alpha_box(out, 64)
    assert x1 - x0 + 1 >= 0.88 * 64


def test_dither_lands_on_rgb565_levels(monkeypatch):
    from bridge_openbot import mascot
    monkeypatch.setattr(mascot, "_render_rgba", lambda specs, size: [_frame(size, 0, 0, size, size, (123, 77, 201))])
    [out] = mascot.render_many([{"shape": "a"}], 64)
    assert all(out[i] % 8 == 0 and out[i + 1] % 4 == 0 and out[i + 2] % 8 == 0 for i in range(0, len(out), 4))


def test_animation_frames_share_one_crop(monkeypatch):
    # cropping each frame alone would make a moving mascot jump in size
    from bridge_openbot import mascot
    frames = [_frame(128, 30, 30, 40, 40), _frame(128, 60, 60, 40, 40)]
    monkeypatch.setattr(mascot, "_render_rgba", lambda specs, size: frames[:len(specs)])
    a, b = mascot.render_many([{"t": 0}, {"t": 1}], 64, union=True)
    ba, bb = _alpha_box(a, 64), _alpha_box(b, 64)
    assert ba[2] - ba[0] == bb[2] - bb[0] and ba != bb
