"""Rows of the material shaders (SHDR): every mesh object x every material it can wear x the passes that draw it.

What the files say:
  numdlb: mesh object -> material label.  numatb (all in the folder: model, dark_model, light_model, metamon_model):
  label -> shader label and BlendState0.  numshb: the object's vertex attributes.  nufxlb: shader label -> vertex and
  pixel shader, and which mesh attribute feeds TextureCoordinate0-3 and Color0-4.  nushdb: shader name -> shader."""

from collections import defaultdict
from collections.abc import Iterable, Iterator
from typing import Any, NamedTuple

import arcfs
import programs
import ssbh
from rows import Attr, Blend, Layout, Row

HDR, LDR, SRGB, SPLIT = (90, 260), (70, 260), (71, 260), (90, 252)
EXTS = {arcfs.hash40(e): e for e in ("numdlb", "nusrcmdlb", "numatb", "numshb", "nufxlb", "nushdb")}
# mesh data type -> NVN vertex format; version 1.8 files number them differently
TYPES = {0: 0x22, 5: 0x29, 8: 0x11, 2: 0x25, 820: 0x22, 1077: 0x29, 1079: 0x11, 1024: 0x25}
# The engine swaps in programs whose name has these bits set as well, when the list holds one
SWAPS = (0, 0x20 << 48, 0x4000 << 32, 0x204000 << 32)
WORLD = {arcfs.hash40(n) for n in ("stage", "item", "assist", "pokemon", "boss", "enemy", "camera", "common")}
STAGE = arcfs.hash40("stage")
FACTORS = (1, 2, 5, 7, 3, 9, 6, 8, 4, 10, 11)  # nutexlib BlendFactor -> NVN: zero, one, As, Ad, Cs, Cd, 1-As, 1-Ad, 1-Cs, 1-Cd, saturate

Signature = tuple[tuple[tuple[int, int, int, int, int, str], ...], tuple[int, ...]]


class Use(NamedTuple):
    mesh: Signature
    shader: str
    blend: tuple[int, ...]
    owner: int  # hash of the first folder of its path, 0 for fighters
    merged: bool
    was: str = ""  # an eye swapped in at run time: the shader of the eye the mesh object names itself


class Library(NamedTuple):
    programs: dict[str, dict[str, Any]]
    keys: dict[str, str]
    facts: dict[str, programs.Shader]


def parse(b: bytes) -> tuple[str, Any]:
    kind = b[0x10:0x14]
    if kind == b"LDOM":
        return "model", ssbh.model(b)
    if kind == b"LTAM":
        return "material", ssbh.materials(b)
    if kind == b"HSEM":
        return "mesh", {
            (o["name"], o["sub"]): (tuple((*a[:5], a[6][0]) for a in o["attrs"]), tuple(o["strides"])) for o in ssbh.mesh(b)
        }
    if kind == b"XFUN":
        return "effects", ssbh.effects(b)
    if kind == b"RDHS":
        return "shaders", programs.database(b)
    raise ValueError(kind)


def load(files: list[arcfs.File]) -> tuple[Library, dict[int, tuple[str, Any]], list[arcfs.File]]:
    want = [f for f in files if f.ext in EXTS]
    data = dict(arcfs.each(parse, want))
    progs: dict[str, dict[str, Any]] = {}
    keys: dict[str, str] = {}
    facts: dict[str, programs.Shader] = {}
    for at in sorted(data):
        kind, value = data[at]
        if kind == "effects":
            for p in value:
                progs[p["name"]] = p
        elif kind == "shaders":
            for name, key, fact in value:
                if keys.setdefault(name, key) != key:
                    raise ValueError(f"two shaders named {name}")
                facts[key] = fact
    return Library(progs, keys, facts), data, want


def uses(data: dict[int, tuple[str, Any]], files: list[arcfs.File], roots: dict[int, int]) -> set[Use]:
    folders: dict[int, dict[str, set[int]]] = defaultdict(lambda: defaultdict(set))
    for f in files:
        folders[f.parent][data[f.at][0]].add(f.at)
    out: set[Use] = set()
    done = set()
    for parent, kinds in sorted(folders.items()):
        owner = roots.get(parent, 0)
        same = (owner, *(tuple(sorted(kinds[k])) for k in ("mesh", "model", "material")))
        if same in done or not kinds["mesh"]:
            continue
        done.add(same)
        mats: dict[str, set[tuple[str, tuple[int, ...]]]] = defaultdict(set)
        for at in kinds["material"]:
            for label, shader, blend, _ in data[at][1]:
                mats[label].add((shader, blend))
        entries = {e for at in kinds["model"] for e in data[at][1]}
        # Materials no mesh object names are swapped in at run time (the eyes of other expressions and of the metal and dark
        # forms, mostly). Nothing says onto which mesh, so each goes on every one of its model
        named = set(entries)
        for label in set(mats) - {e[2] for e in named}:
            entries |= {(e[0], e[1], label) for e in named}
            if label.startswith("Eye"):  # and on an eye it also comes with only the inputs the eye's own shader reads (material_rows)
                for name, sub, own in named:
                    if own.startswith("Eye"):
                        eyes = [data[at][1][name, sub] for at in kinds["mesh"] if (name, sub) in data[at][1]]
                        out |= {Use(m, s, b, owner, False, was) for m in eyes for s, b in mats[label] for was, _ in mats.get(own, ())}
        for name, sub, label in entries:
            # The stage builder makes its own mesh from these: both vertex buffers joined into one
            merges = (False, True) if "StageEdit" in label or "gearRail" in label else (False,)
            for at in kinds["mesh"]:
                mesh = data[at][1].get((name, sub))
                if mesh:
                    out |= {Use(mesh, s, b, owner, m) for s, b in mats.get(label, ()) for m in merges}
    return out


def layout(prog: dict[str, Any], mesh: Signature, mask: int, merged: bool) -> Layout | None:
    attrs = {a[5] or (a[0], a[4]): a for a in mesh[0]}
    sources: dict[int, Any] = {0: "Position0", 1: "Normal0", 2: "map1", 7: "Tangent0"}
    if any(not a[5] for a in mesh[0]):  # version 1.8 files have no names, only usage numbers
        sources = {0: (0, 0), 1: (1, 0), 7: (3, 0), 2: (4, 0), 8: (5, 0)}
    else:
        for semantic, name in prog["attrs"]:
            sources[(2 if semantic[0] == "T" else 8) + int(semantic[-1])] = name
    out: list[Attr] = []
    streams: dict[int, int] = {}
    for loc in range(32):
        if not mask >> loc & 1:
            continue
        name = sources.get(loc)
        if name == "ink_color_set":  # the ink layer keeps its colours in a buffer of its own
            buf = 1 if merged else 3
            out.append((loc, 0x2E, 0, buf))
            streams[buf] = 0x10
            continue
        a = attrs.get(name) if name is not None else None
        if a is None:  # the mesh has no such data: the engine leaves the attribute out
            if loc == 0:
                return None
            continue
        buf, off, stride = a[2], a[3], mesh[1][a[2]]
        if merged:
            off, buf, stride = off + (mesh[1][0] if buf else 0), 0, mesh[1][0] + mesh[1][1]
        out.append((loc, TYPES[a[1]], off, buf))
        streams[buf] = stride
    return tuple(out), tuple((s, n, 0) for s, n in sorted(streams.items()))


def blends(words: tuple[int, ...]) -> dict[str, Blend | None]:
    """The blend state in the ways the engine uses it. Colour factors come from the material, alpha factors from
    who draws: 'own' the material's, 'world' keeps the target's alpha, 'actor' adds to it (fighters and what they hold)."""
    src, _, dst, _, _, adst = words[:6]
    s, d = FACTORS[src], FACTORS[dst]
    opaque = words[:6] == (1, 0, 0, 1, 0, 0)
    return {
        "own": None if opaque else (s, d, 1, FACTORS[adst], 1, 1),
        "world": (s, d, 1, 1 if d in (1, 3) else 2, 1, 1),
        "actor": (s, d, 2, 2, 1, 1),
        "first": (s, d, 1, 1, 1, 1),  # a see-through material drawn among the solid ones
    }


def swapped(shader: str, progs: dict[str, dict[str, Any]]) -> Iterator[tuple[str, dict[str, Any]]]:
    if shader in progs:
        yield shader, progs[shader]
    if not shader.startswith("SFX_PBS_"):
        return
    bits, tail = int(shader[8:24], 16), shader[24:]
    for s in SWAPS[1:]:
        name = f"SFX_PBS_{bits | s:016x}{tail}"
        if name != shader and name in progs:
            yield name, progs[name]


def material_rows(lib: Library, found: Iterable[Use]) -> tuple[set[Row], set[Row]]:
    """(the usual rows, the rare ones)"""
    out: tuple[set[Row], set[Row]] = set(), set()
    for u in found:
        cutout = u.blend[6]
        state = blends(u.blend)
        clear = u.blend[2] != 0  # see-through: drawn over what is there
        for name, prog in swapped(u.shader, lib.programs):
            if not name.startswith("SFX_PBS_"):
                continue
            vs, ps = lib.keys[prog["shaders"][0]], lib.keys.get(prog["shaders"][4], "")
            reads = lib.facts[vs].inputs
            # The mesh is set up for the material it names. An eye swapped in later is drawn with that set-up: an input the
            # first shader does not read is not there. (Without was: the mesh gives the shader all it reads)
            masks = {reads & lib.facts[lib.keys[p["shaders"][0]]].inputs for n, p in swapped(u.was, lib.programs) if n.startswith("SFX_PBS_")}
            for lay in {layout(prog, u.mesh, m, u.merged) for m in (masks if u.was else {reads})}:
                if lay is None:
                    continue
                for how, targets, a2c, rare in draws(u.owner, clear, cutout):
                    out[rare].update(Row(vs, ps, (color,), depth, state[how], 0xF, a2c, lay) for color, depth in targets)
    return out


def draws(owner: int, clear: bool, cutout: int) -> Iterator[tuple[str, tuple[tuple[int, int], ...], int, bool]]:
    """(blend use, targets, alpha to coverage, rare). Which draw uses which is in the program, not in the files: read off
    the recorded games per kind of owner, then applied to every model of that kind. rare: seen for a handful of models
    without a sign in the files of which, so covering them all is insurance."""
    if owner == STAGE or owner in WORLD:
        yield "world", (HDR, LDR), cutout, False
        yield "actor", (HDR,) if owner == STAGE else (HDR, LDR), cutout, owner == STAGE
        if clear:
            yield "own", (HDR, LDR), cutout, False
    else:
        yield "actor", (HDR, LDR, SPLIT), cutout, False
        yield "world", (HDR, LDR), cutout, False
        yield "own", (HDR,), cutout, False
        if clear and not cutout:
            yield "actor", (HDR,), 1, False
    if owner != STAGE:
        yield "world", (SRGB,), cutout, True
    if clear:
        yield "first", (HDR,), cutout, True
