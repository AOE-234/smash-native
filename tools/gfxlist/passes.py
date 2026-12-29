"""Rows of the passes the engine draws itself: shadows, outlines and other re-draws of the models, the Mii faces, and the
full-screen passes (blur, glare, final colour, photo filters).

The files give the shaders, what each vertex shader reads and each mesh's layout. Targets and blending of these passes
are written in the program's code, so each group below covers every combination its passes were ever seen to use."""

import re
from collections import defaultdict
from collections.abc import Iterable
from typing import Any

import programs
from models import Library, Use
from rows import Attr, Blend, Layout, Row

ONE, OVER, PLUS = (2, 1), (2, 6), (2, 2)  # colour factors: replace, blend over (premultiplied), add
KEEP, HIDE = (1, 1), (1, 2)  # write nothing over it; leave the target


def b(color: tuple[int, int], alpha: tuple[int, int], eq: int = 1, eqa: int = 1) -> Blend:
    return (*color, *alpha, eq, eqa)


REPLACE = b((2, 1), (2, 1))
MIX_KEEP, MIX_ZERO, MIX_ADD = b((5, 6), (1, 2)), b((5, 6), (1, 6)), b((5, 6), (2, 6))
GLOW, FILL = b((5, 2), (1, 2)), b((2, 5), (1, 2))
SOLID = b((2, 1), (1, 1))

# Full-screen passes: target (colour, depth) -> blend states
SCREEN: dict[tuple[int, int], tuple[Blend | None, ...]] = {
    (70, 0): (None, REPLACE, FILL, GLOW, MIX_ZERO, b(OVER, (1, 6))),
    (90, 0): (None, REPLACE, FILL),
    (71, 0): (None, REPLACE, SOLID, b((9, 1), (2, 1))),
    (92, 0): (None, REPLACE, FILL),
    (10, 0): (None, REPLACE, b((2, 2), (2, 1))),
    (40, 0): (None,),
    (60, 0): (None,),
    (65, 252): (None, REPLACE),
    (70, 260): (None, REPLACE, SOLID, GLOW, b(OVER, (1, 2)), MIX_KEEP, MIX_ZERO, b((5, 8), (1, 6)), FILL),
    (90, 260): (SOLID, GLOW, b(OVER, (1, 2)), MIX_KEEP, MIX_ZERO, FILL),
    (71, 260): (None, SOLID, GLOW, b((1, 3), (1, 2)), MIX_KEEP, MIX_ZERO, b((5, 6), (2, 1))),
}
TWO_TARGETS = ((55, 72), (70, 10))  # the two passes that write two pictures at once

QUAD: tuple[tuple[Attr, ...], int] = ((0, 0x22, 0, 0), (1, 0x22, 0xC, 0), (2, 0x16, 0x18, 0), (8, 0x2E, 0x20, 0), (9, 0x2E, 0x30, 0)), 0x40
MAIN_QUAD: tuple[tuple[Attr, ...], int] = ((0, 0x22, 0, 0), (2, 0x16, 0xC, 0), (8, 0x2E, 0x14, 0), (9, 0x2E, 0x14, 0)), 0x24
MII: tuple[Attr, ...] = (0, 0x29, 0, 0), (1, 0x11, 0, 1), (2, 0x69, 0, 2)
MII_STRIDES = (8, 4, 4)
MII_POSITIONS: Layout = ((0, 0x29, 0, 0),), ((0, 8, 0),)


def quad(kind: tuple[tuple[Attr, ...], int], inputs: int) -> Layout:
    return tuple(a for a in kind[0] if inputs >> a[0] & 1), ((0, kind[1], 0),)


def mesh_layouts(found: Iterable[Use], names: dict[int, tuple[str, tuple[int, int]]]) -> set[Layout]:
    """The layouts of all meshes for a vertex shader reading the named attributes; an attribute the mesh lacks is left out"""
    types = {0: 0x22, 5: 0x29, 8: 0x11, 2: 0x25}
    old = {820: 0x22, 1077: 0x29, 1079: 0x11, 1024: 0x25}
    out: set[Layout] = set()
    for use in found:
        have = {a[5] or (a[0], a[4]): a for a in use.mesh[0]}
        attrs, streams = [], {}
        s0, s1 = use.mesh[1][:2]
        for loc, (name, number) in names.items():
            a = have.get(name) or have.get(number)
            if a is None:
                continue
            fmt = types[a[1]] if a[5] else old[a[1]]
            buf, off, stride = a[2], a[3], use.mesh[1][a[2]]
            if use.merged:
                buf, off, stride = 0, off + (s0 if buf else 0), s0 + s1
            attrs.append((loc, fmt, off, buf))
            streams[buf] = stride
        out.add((tuple(attrs), tuple((s, n, 0) for s, n in sorted(streams.items()))))
    return out


POSITION, NORMAL, UV = ("Position0", (0, 0)), ("Normal0", (1, 0)), ("map1", (4, 0))
COLOR = ("colorSet1", (5, 0))


def model_passes(lib: Library, found: set[Use]) -> set[Row]:
    out: set[Row] = set()
    positions = mesh_layouts(found, {0: POSITION}) | {MII_POSITIONS}
    cutouts = mesh_layouts(found, {0: POSITION, 2: UV}) | positions
    done = set()
    for name, prog in sorted(lib.programs.items()):
        if name.startswith("SFX_"):
            continue
        vs, ps = lib.keys.get(prog["shaders"][0], ""), lib.keys.get(prog["shaders"][4], "")
        if not vs or prog["shaders"][3] or (vs, ps) in done:  # the row format has no place for a geometry shader
            continue
        done.add((vs, ps))
        inputs = lib.facts[vs].inputs
        if not ps:
            out |= {Row(vs, "", (), 252, None, 0, 0, lay) for lay in positions}
        elif name.startswith("shadow_caster"):
            out |= {Row(vs, ps, (), 252, None, 0, 0, lay) for lay in cutouts}
        elif name.startswith("shadow_cast_with"):
            out |= {Row(vs, ps, (70,), 0, b(PLUS, (2, 2), 4, 4), 0xF, 0, lay) for lay in positions}
        elif name == "player_id":
            out |= {Row(vs, ps, (), 260, None, 0, 0, lay) for lay in positions}
        elif name.startswith("lensflare"):
            lays = mesh_layouts((u for u in found if any(a[5] == COLOR[0] for a in u.mesh[0])), {0: POSITION, 2: UV, 8: COLOR})
            out |= {Row(vs, ps, (c,), 0, b(PLUS, (1, 2)), 0xF, 0, lay) for c in (71, 90) for lay in lays}
        elif inputs == 1:  # models re-drawn in one colour: outlines, silhouettes, depth
            alphas = [b(c, (2, 2)) for c in (ONE, OVER, PLUS, HIDE)] + [b(HIDE, KEEP), b(HIDE, (1, 2))]
            out |= {
                Row(vs, ps, (c,), 260, blend, 0xF, a2c, lay)
                for c in (70, 90) for blend in alphas for a2c in (0, 1) for lay in positions
            }  # fmt: skip
        elif inputs == 7:  # the see-through (cloaked) models' refraction
            lays = mesh_layouts(found, {0: POSITION, 1: NORMAL, 2: UV}) | {(MII, tuple((s, n, 0) for s, n in enumerate(MII_STRIDES)))}
            pixels = {ps} | {k for n, k in lib.keys.items() if n.startswith(prog["shaders"][4])}
            out |= {
                Row(vs, p, (65,), 252, b(c, (2, 2)), 0xF, a2c, lay)
                for p in pixels for c in (ONE, OVER, PLUS) for a2c in (0, 1) for lay in lays
            }  # fmt: skip
    return out


def stem(name: str) -> str:
    return re.sub(r"_?(VS|PS)$", "", name, flags=re.IGNORECASE)


def screen_pairs(lib: Library, main_quad: str) -> set[tuple[str, str, Layout]]:
    """(vertex, pixel, layout) of the full-screen passes. Shaders of one pass share their name but for the ending; a pixel
    shader without such a partner goes with those sharing its name's start, and with the program's own quad."""
    used = {s for n, p in lib.programs.items() for s in p["shaders"] if n.startswith("SFX_")}
    for n, p in lib.programs.items():
        s = p["shaders"]
        drawn = s[0] and lib.facts[lib.keys[s[0]]].inputs & 0x100 == 0 and n != "DepthResolveSimple"
        if drawn or s[3]:  # drawn with models; the rest draw quads
            used |= {x for x in s if x}
    vertex, pixel = {}, {}
    for name, key in lib.keys.items():
        if name in used or name.startswith(("3d_final", "Mii", "mo_mii", "SFX_")):
            continue
        (vertex if lib.facts[key].stage == "vs" else pixel if lib.facts[key].stage == "ps" else {})[name] = key
    out = set()
    own = defaultdict(set)
    for p in lib.programs.values():
        own[p["shaders"][4]].add(p["shaders"][0])
    for name, ps in pixel.items():
        partners = {v for v in vertex if stem(v) == stem(name) or stem(v).startswith(stem(name) + "_")} | {v for v in own[name] if v in vertex}
        near = {v for v in vertex if len(common(stem(v), stem(name))) >= 8}
        for v in partners or near:
            out.add((vertex[v], ps, quad(QUAD, lib.facts[vertex[v]].inputs)))
        if not partners:
            out.add((main_quad, ps, quad(MAIN_QUAD, 0x105)))
    return out


def common(a: str, c: str) -> str:
    n = 0
    while n < min(len(a), len(c)) and a[n] == c[n]:
        n += 1
    return a[:n]


def screen_passes(lib: Library, main_quad: str) -> set[Row]:
    out = set()
    for vs, ps, lay in screen_pairs(lib, main_quad):
        targets = lib.facts[ps].targets
        if targets > 0xF:
            out |= {Row(vs, ps, t, 0, None, 0xFF, 0, lay) for t in TWO_TARGETS}
            continue
        if not targets:  # writes depth only; its colour target, if one is bound, keeps its content
            out.add(Row(vs, ps, (), 260, None, 0, 0, lay))
        for (color, depth), blends in SCREEN.items():
            out |= {Row(vs, ps, (color,), depth, blend, 0xF, 0, lay) for blend in blends}
        out.add(Row(vs, ps, (71,), 0, None, 0xF, 1, lay))  # the last model's alpha to coverage, still on for the copy to the screen
    return out


def final_color(lib: Library, color: int) -> set[Row]:
    vs = lib.keys["3d_final_VS"]
    lay = quad(QUAD, lib.facts[vs].inputs)
    found = [k for n, k in lib.keys.items() if re.fullmatch(r"3d_final_[0-9A-Fa-f]{8}_PS", n)]
    return {Row(vs, ps, (color,), 0, None, 0xF, 0, lay) for ps in found}


def mii(lib: Library) -> set[Row]:
    """The Mii heads, whose meshes the program makes: half-float positions, texture coordinates and packed normals, one buffer each"""
    out = set()
    streams = tuple((s, n, 0) for s, n in enumerate(MII_STRIDES))
    full: Layout = (MII, streams)
    names = {n: k for n, k in lib.keys.items() if n.startswith("Mii")}
    blends = ((None, 0), (MIX_ADD, 0), (b(HIDE, (1, 2)), 1), (None, 1), (b(HIDE, (1, 2)), 0))
    for n, ps in names.items():
        if lib.facts[ps].stage != "ps":
            continue
        if "MaskShader" in n:
            out |= {Row(names["MiiMaskShaderVS"], ps, (70,), 260, x, 0xF, 0, full) for x in (None, MIX_ADD)}
            continue
        vs = names["Mii" + ("Metamon" if "Metamon" in n else "") + ("Proj" if "Proj" in n else "") + "VS"]
        out |= {Row(vs, ps, (c,), d, x, 0xF, a, full) for c, d in ((90, 260), (70, 260), (90, 252)) for x, a in blends}
    solid, clear = (tuple(lib.keys[f"mo_mii_{k}_{s}"] for s in ("VS", "PS")) for k in ("opaque", "transpalency"))
    both: Layout = ((0, 0x29, 0, 0), (2, 0x11, 0, 1)), ((0, 8, 0), (1, 4, 0))
    for (vs, ps), lay in ((solid, MII_POSITIONS), (clear, both)):
        out |= {Row(vs, ps, (70,), 260, b(c, (2, 2)), 0xF, 0, lay) for c in (ONE, OVER, PLUS)}
    return out


def distortion(lib: Library) -> set[Row]:
    p = lib.programs["Distortion"]["shaders"]
    lay: Layout = ((0, 0x16, 0, 0), (2, 0x16, 8, 0)), ((0, 0x10, 0),)
    return {Row(lib.keys[p[0]], lib.keys[p[4]], (c,), 0, None, 0xF, 0, lay) for c in (70, 71, 90)}


def overlays(containers: dict[int, Any]) -> set[Row]:
    """The program's two one-shader containers: a 2D picture renderer and a movie-style one"""
    out = set()
    fade = b((5, 6), (2, 2), 1, 5)
    for v in containers.values():
        if len(v) != 1:
            continue
        (vs, vf), (ps, _) = v[0]["vs"], v[0]["ps"]
        if vf.inputs == 3:
            lay: Layout = ((0, 0x29, 0, 0), (1, 0x11, 0, 1)), ((0, 8, 0), (1, 4, 0))
            for blend in (b((2, 1), (1, 1)), b((2, 1), (2, 2), 1, 5), b((8, 7), (2, 2)), fade):
                out |= {Row(vs, ps, (70,), 0, blend, mask, 0, lay) for mask in (0xF, 8)}
        elif vf.inputs == 0xF:
            lay = ((0, 0x29, 0, 0), (1, 0x69, 0, 1), (2, 0x11, 0, 2), (3, 0x26, 0, 3)), ((0, 8, 0), (1, 4, 0), (2, 4, 0), (3, 4, 0))
            out |= {Row(vs, ps, (71,), 250, blend, 0xF, 0, lay) for blend in (None, fade)}
        else:
            raise ValueError("unknown shader container in the program")
    return out


def main_quad(loose: dict[int, tuple[str, programs.Shader]], taken: set[str]) -> str:
    """The program's own full-screen vertex shader: reads position, texture coordinate and colour, and is the last such one before
    the pixel shaders that have none of their own"""
    found = [(at, k) for at, (k, f) in sorted(loose.items()) if f.stage == "vs" and f.inputs == 0x105 and k not in taken]
    return found[-1][1]
