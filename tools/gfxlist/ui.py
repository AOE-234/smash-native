"""Rows of the menu and in-match screen layouts (SARC archives of bflyt layouts with their own BNSH), and of the shaders
the program itself carries for layouts and text.

A layout material (section mat1) says how it blends and whether it has an alpha test:
  +0x1c u32 flags: textures (2 bits), texture matrices (2), coordinate generators (2), combiner stages (3), 9 alpha test,
  10 blend, 12 separate alpha blend; then those blocks in that order."""

import struct
from collections import defaultdict
from typing import Any, NamedTuple

import programs
from rows import Blend, Layout, Row

FACTORS = (1, 2, 9, 10, 5, 6, 7, 8, 3, 4)  # layout blend factor -> NVN
NORMAL, ADD = (5, 6, 5, 6, 1, 1), (5, 2, 5, 2, 1, 1)
SCREEN = (71, 260)
OTHER = ((70, 0), (40, 0), (90, 260), (92, 260))  # pictures of a layout drawn into a texture
# Overlays the program draws with states of its own on top of the layouts' (read off the recorded games)
EXTRA: tuple[Blend, ...] = ((5, 6, 2, 2, 1, 5), (1, 2, 2, 2, 1, 4), (1, 2, 2, 2, 1, 1), (7, 2, 5, 6, 1, 1))

State = tuple[Blend | None, int]  # blend, alpha test


class Archive(NamedTuple):
    states: tuple[State, ...]
    pairs: tuple[tuple[str, str, int], ...]  # vertex, pixel, vertex inputs
    facts: dict[str, programs.Shader]


def layout_states(b: bytes) -> set[State]:
    out: set[State] = set()
    o = 0x14
    for _ in range(struct.unpack_from("<H", b, 16)[0]):
        tag, size = struct.unpack_from("<4sI", b, o)
        if tag == b"mat1":
            count = struct.unpack_from("<I", b, o + 8)[0]
            for q in struct.unpack_from(f"<{count}I", b, o + 12):
                m = o + q
                f = struct.unpack_from("<I", b, m + 0x1C)[0]
                p = m + 0x2C + 4 * (f & 3) + 20 * (f >> 2 & 3) + 16 * (f >> 4 & 3) + 4 * (f >> 6 & 7)
                test = 0
                color = alpha = (1, 4, 5, 0)
                if f >> 9 & 1:
                    test = int(struct.unpack_from("<I", b, p)[0] != 7)  # 7: always passes
                    p += 8
                if f >> 10 & 1:
                    color = alpha = struct.unpack_from("4B", b, p)
                    p += 4
                if f >> 12 & 1 and b[p]:
                    alpha = struct.unpack_from("4B", b, p)
                blend = (FACTORS[color[1]], FACTORS[color[2]], FACTORS[alpha[1]], FACTORS[alpha[2]], color[0], alpha[0])
                out.add((blend if color[0] else None, test))
        o += size
    return out


def pairs(variations: dict[int, dict[str, tuple[str, programs.Shader]]]) -> set[tuple[str, str, int]]:
    return {(p["vs"][0], p["ps"][0], p["vs"][1].inputs) for p in variations.values() if "vs" in p and "ps" in p}


def read(b: bytes) -> Archive:
    states: set[State] = set()
    found: set[tuple[str, str, int]] = set()
    facts: dict[str, programs.Shader] = {}
    for name, raw in programs.split.sarc_members(b):
        if name.endswith(".bflyt"):
            states |= layout_states(bytes(raw))
            continue
        d = bytes(raw)
        at = d.find(b"BNSH\0\0\0\0")
        while at >= 0:
            if d[at + 0x60 : at + 0x64] == b"grsc":
                v = programs.bnsh(d, at)
                found |= pairs(v)
                facts |= {k: f for p in v.values() for k, f in p.values()}
            at = d.find(b"BNSH\0\0\0\0", at + 8)
    return Archive(tuple(sorted(states, key=str)), tuple(sorted(found)), facts)


def quad(inputs: int) -> Layout:
    """A layout pane's four corners: positions alone, or positions and texture coordinates"""
    if inputs == 1:
        return ((0, 0x16, 0, 0),), ((0, 8, 0),)
    if inputs == 3:
        return ((0, 0x22, 0, 0), (1, 0x16, 0xC, 0)), ((0, 0x14, 0),)
    raise ValueError(f"layout vertex shader reads {inputs:#x}")


TEXT: Layout = (((0, 0x22, 0, 0),), ((0, 0x1C, 0),))


def pane(vs: str, ps: str, target: tuple[int, int], state: State, lay: Layout) -> Row:
    return Row(vs, ps, (target[0],), target[1], state[0], 0xF, 0, lay, atest=state[1])


def rows(archives: dict[int, Archive], containers: dict[int, Any]) -> dict[str, set[Row]]:
    out: dict[str, set[Row]] = defaultdict(set)
    every: set[State] = {(b, t) for b in (*EXTRA, None) for t in (0, 1)}
    for a in archives.values():
        every |= {(blend, test) for blend, _ in a.states for test in (0, 1)}
        # An archive's shaders were built for its own materials, but which goes with which is not kept
        for vs, ps, inputs in a.pairs:
            lay = quad(inputs)
            out["UI archives"] |= {pane(vs, ps, SCREEN, s, lay) for s in a.states}
            out["UI archives, other targets"] |= {pane(vs, ps, t, (NORMAL, 0), lay) for t in ((90, 260), (70, 0))}
    for v in containers.values():
        found = pairs(v)
        if len(v) == 1:
            continue  # two overlay renderers with formats of their own: passes.py
        text = len(v) == 6
        for vs, ps, inputs in found:
            lay = TEXT if text else quad(inputs)
            out["UI program"] |= {pane(vs, ps, SCREEN, s, lay) for s in every}
            out["UI program"] |= {pane(vs, ps, t, (b, 0), lay) for t in OTHER for b in (NORMAL, ADD)}
    return out


__all__ = ["Archive", "read", "rows"]
