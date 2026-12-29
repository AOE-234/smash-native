"""The game's effect files (.eff: 'EFFN' around a 'VFXB' version 22 particle binary): every emitter, with the shader
variation it draws with, its blend fields, its named vertex inputs, and the primitive meshes of the file.

Sections: 0x20-byte headers {tag, size, first child, next, attributes, data, ?, child count}, offsets from the section.
Emitter data (from the section's data offset):
  +0x764 u8  draw path (which of the game's effect layers draws it; decides the target format)
  +0x89e u8  blend type: 0 normal, 1 add, 2 subtract
  +0x8c8 u64 primitive id of its particles (all ones: none)       +0x8c4 u32 particle shape
  +0x914 u32 shader variation in the file's BNSH: one variation per emitter, 41,829 of each in 13.0.5
  +0x924 u32 custom shader callback, +0x928 u32 its flags, +0x930 u32 its second flags
  +0x9f0 u64 primitive id for trimmed quads"""

import struct
from collections.abc import Iterable
from typing import Any, NamedTuple

import programs
from rows import Layout, Row

NONE = 0xFFFFFFFF
NEST = (b"ESTA", b"ESET", b"EMTR", b"GRSN", b"PRMA")


class Emitter(NamedTuple):
    vertex: str
    pixel: str
    inputs: tuple[tuple[int, str], ...]  # attribute location, name
    path: int
    blend: int
    custom: int
    flags: int
    flags2: int
    primitive: int


class Mesh(NamedTuple):
    slots: tuple[int, ...]  # index of position, normal, tangent, colour, uv0, uv1 in attrs, 255 = none
    attrs: tuple[tuple[str, int, int, int], ...]  # name, format, offset, buffer
    strides: tuple[int, ...]


def _u(b: bytes, o: int, f: str = "<Q") -> int:
    return struct.unpack_from(f, b, o)[0]


def sections(b: bytes, o: int, out: list[tuple[bytes, int, int, int]]) -> None:
    """(tag, offset, size, data offset) of the section at o, its children and those after it"""
    while True:
        tag = b[o : o + 4]
        size, child, after, _, data, _, count = struct.unpack_from("<7I", b, o + 4)
        out.append((tag, o, size, data))
        if tag in NEST and child != NONE and (count or tag == b"GRSN"):
            sections(b, o + child, out)
        if after == NONE:
            return
        o += after


def dictionary(b: bytes, base: int, p: int) -> list[str]:
    n = _u(b, base + p + 4, "<i")
    out = []
    for j in range(1, n + 1):
        q = base + _u(b, base + p + 8 + 16 * j + 8)
        out.append(b[q + 2 : q + 2 + _u(b, q, "<H")].decode())
    return out


def inputs(b: bytes, base: int) -> dict[int, tuple[tuple[int, str], ...]]:
    """variation -> (location, name) of each vertex input, from the BNSH's reflection"""
    count, first = struct.unpack_from("<IQ", b, base + 0x7C)
    out = {}
    for v in range(count):
        prog = _u(b, base + first + 0x40 * v + 0x10)
        refl = _u(b, base + prog + 0x78) if prog else 0
        stage = _u(b, base + refl) if refl else 0
        if not stage:
            continue
        dic = _u(b, base + stage)
        names = dictionary(b, base, dic) if dic else []
        slots = struct.unpack_from(f"<{len(names)}i", b, base + _u(b, base + stage + 0x38)) if names else ()
        out[v] = tuple(sorted((s, n) for s, n in zip(slots, names, strict=True) if s >= 0))
    return out


def meshes(b: bytes, table: int, res: int) -> dict[int, tuple[Mesh, ...]]:
    """primitive id -> the vertex layouts of its shapes, from the id table (G3NT) and the model file (FRES)"""
    ids = []
    o = table
    while True:
        ids.append((_u(b, o), tuple(b[o + 16 : o + 22])))
        step = _u(b, o + 8, "<I")
        if not step:
            break
        o += step
    models = []
    o = res + _u(b, res + 0x28)
    while b[o : o + 4] == b"FMDL":
        first, n = res + _u(b, o + 0x20), _u(b, o + 0x68, "<H")
        models.append([first + 0x58 * i for i in range(n)])
        o += 0x78
    if len(models) != len(ids):
        raise ValueError(f"{len(ids)} primitives, {len(models)} models")
    out: dict[int, tuple[Mesh, ...]] = {}
    for (pid, slots), o in ((i, o) for i, m in zip(ids, models, strict=True) for o in m):
        if b[o : o + 4] != b"FVTX":
            raise ValueError("vertex table")
        n, nbuf = b[o + 0x4C], b[o + 0x4D]
        at, st = res + _u(b, o + 8), res + _u(b, o + 0x38)
        attrs = []
        for i in range(n):
            q = res + _u(b, at + 16 * i)
            name = b[q + 2 : q + 2 + _u(b, q, "<H")].decode()
            fmt, _, off, buf = struct.unpack_from(">HHHH", b, at + 16 * i + 8)
            attrs.append((name, fmt, off >> 8 | (off & 255) << 8, buf >> 8 | (buf & 255) << 8))
        out[pid] = (*out.get(pid, ()), Mesh(slots, tuple(attrs), tuple(_u(b, st + 16 * i, "<I") for i in range(nbuf))))
    return out


def read(b: bytes) -> dict[str, Any] | None:
    base = b.find(b"VFXB")
    if base < 0:
        return None
    if _u(b, base + 10, "<H") != 22:
        raise ValueError("effect version")
    found: list[tuple[bytes, int, int, int]] = []
    sections(b, base + _u(b, base + 0x16, "<H"), found)
    prims: dict[int, tuple[Mesh, ...]] = {}
    shaders: dict[int, dict[str, tuple[str, programs.Shader]]] = {}
    names: dict[int, tuple[tuple[int, str], ...]] = {}
    compute: dict[int, dict[str, tuple[str, programs.Shader]]] = {}
    emitters = []
    for tag, o, size, data in found:
        if tag == b"G3PR" and size:
            child = o + _u(b, o + 8, "<I")
            prims = meshes(b, child + _u(b, child + 0x14, "<I"), o + data)
        elif tag == b"GRSN":
            shaders, names = programs.bnsh(b, o + data), inputs(b, o + data)
        elif tag == b"GRSC":
            compute = programs.bnsh(b, o + data)
    for tag, o, _, data in found:
        if tag != b"EMTR":
            continue
        e = o + data
        var = _u(b, e + 0x914, "<I")
        prog = shaders[var]
        emitters.append(
            Emitter(
                prog["vs"][0],
                prog["ps"][0] if "ps" in prog else "",
                names.get(var, ()),
                b[e + 0x764],
                b[e + 0x89E],
                _u(b, e + 0x924, "<I"),
                _u(b, e + 0x928, "<I"),
                _u(b, e + 0x930, "<I"),
                _u(b, e + 0x8C8),
            )
        )
    return {
        "emitters": emitters,
        "meshes": prims,
        "facts": {k: f for p in (*shaders.values(), *compute.values()) for k, f in p.values()},
    }


# ---- From an emitter to its pipeline rows ----

VERTEX = {"sysPosAttr": 0, "sysNormalAttr": 1, "sysTangentAttr": 2, "sysVertexColor0Attr": 3}  # -> Mesh.slots
FORMATS = {0x518: 0x22, 0x515: 0x29, 0x20E: 0x69, 0x10B: 0x25, 0x20B: 0x26}  # model file format -> NVN vertex format
UV = {0x512: 0x11, 0x112: 0x12, 0x212: 0x13, 0x109: 0x0D, 0x209: 0x0E, 0x517: 0x16}  # one texture coordinate
UV2 = {0x512: 0x29, 0x112: 0x2A, 0x212: 0x2B, 0x109: 0x25, 0x209: 0x26, 0x517: 0x2E}  # two, read as one attribute
INSTANCE = (0x10, 1)


def layout(e: Emitter, mesh: Mesh | None, mask: int, bare: bool = False) -> Layout:
    """bare: drawn without the engine's quad, as some are when they have no mesh of their own"""
    names = [n for _, n in e.inputs]
    plugin = any(n.startswith("sysEmitterPluginAttr") for n in names)
    attrs: list[tuple[int, int, int, int]] = []
    streams: dict[int, tuple[int, int]] = {}
    stream = 1 if plugin or "sysPosAttr" in names and not bare else 0
    for loc, name in e.inputs:
        at = (0, 0x2E, 0)
        if name.startswith("sysEmitterPluginAttr"):  # stripes: one 0x50-byte vertex
            at, stride = (0, 0x2E, 16 * int(name[-1])), (0x50, 0)
        elif name in VERTEX or name == "sysTexCoordAttr":
            if bare:
                continue
            if mesh is None:  # the engine's own quad
                at, stride = (0, 0x2E, 0x30 if name == "sysTexCoordAttr" else 0), (0x40, 0)
            else:
                slot = mesh.slots[VERTEX.get(name, 4)]
                if slot == 255:
                    continue
                _, fmt, off, buf = mesh.attrs[slot]
                table = FORMATS if name in VERTEX else UV if mesh.slots[5] == 255 else UV2
                at, stride = (buf, table[fmt], off), (mesh.strides[buf], 0)
        else:
            at, stride = (stream, 0x2E, 0), INSTANCE
            stream += 1
        if mask >> loc & 1:
            attrs.append((loc, at[1], at[2], at[0]))
            streams[at[0]] = stride
    return tuple(attrs), tuple((s, *v) for s, v in sorted(streams.items()))


# Draw path -> (colour format, depth format) pairs. Read off the recorded games path by path: the format is the target
# the path draws into, which no file states.
HDR, LDR = (90, 260), (70, 260)
PATHS: dict[int, tuple[tuple[int, int], ...]] = {
    **dict.fromkeys((0, 1, 2, 4, 5, 10, 11, 13, 18, 20, 21, 24, 25), (HDR, LDR)),
    **dict.fromkeys((3, 7, 8, 9, 14), ((71, 260),)),
    6: ((72, 260),),
    **dict.fromkeys((12, 16), ((65, 252),)),
    **dict.fromkeys((15, 19, 23), ((70, 0), LDR)),
}
KEEP_ALPHA = (2, 11, 12, 15, 16, 19, 21, 23)  # paths into targets whose alpha counts: alpha blends as the colour does

# NVN blend factors: 1 zero, 2 one, 5 source alpha, 6 one minus it, 7 target alpha, 8 one minus it; equations 1 add, 3 reverse subtract
Blend = tuple[int, int, int, int, int, int]


def blend(e: Emitter) -> Blend | None:
    """(source, target, source alpha, target alpha, equation, alpha equation), None for no blending"""
    if e.custom == 1:
        return None if e.blend == 0 else (5, 2, 5, 2, 1, 1)
    if e.custom == 6:
        return (2, 1, 2, 1, 1, 1)
    if e.custom == 7:
        return (8, 2 if e.flags2 & 1 else 7, 2, 2, 1, 1)
    if e.custom == 4 and e.flags & 0x40:
        return (2, 6, 1, 6, 1, 1)
    keep = e.path in KEEP_ALPHA
    alpha = 7 if not keep else 6 if e.blend == 0 else 2
    return (5, 6 if e.blend == 0 else 2, 1, alpha, 3 if e.blend == 2 else 1, 1)


def rows(files: Iterable[dict[str, Any]]) -> set[Row]:
    out: set[Row] = set()
    for x in files:
        for e in x["emitters"]:
            mask = x["facts"][e.vertex].inputs
            shapes = x["meshes"].get(e.primitive) or (None,)
            layouts = {layout(e, m, mask) for m in shapes}
            if shapes == (None,) and any(n == "sysPosAttr" for _, n in e.inputs):
                layouts.add(layout(e, None, mask, bare=True))
            state = blend(e)
            out |= {Row(e.vertex, e.pixel, (c,), d, state, 0xF, 0, lay) for c, d in PATHS[e.path] for lay in layouts}
    return out
