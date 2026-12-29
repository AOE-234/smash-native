#!/usr/bin/env python3
"""Work out every graphics pipeline the game can ask for from its own files, and write build/gfxlist/list.tsv.

  .venv/bin/python tools/gfxlist/build_list.py [--out list.tsv]

  R<TAB>hex   a pipeline, byte for byte as the host writes its own (nvn_pso_skey.h)
  C<TAB>key   a compute shader
Next to it goes list.families.tsv: for each R row, in the same order, the family it belongs to. Of the recorded list only
the rows no rule explains are read (unexplained.tsv, a family of their own); check_list.py compares with all of it. Safe
to stop and run again: the files are replaced only when complete."""

import argparse
import json
import os
import sqlite3
import sys
import time
from collections import Counter
from pathlib import Path
from typing import Any

sys.dont_write_bytecode = True
import zstandard

import arcfs
import effects
import models
import passes
import programs
import ui
from check_list import recorded_row, table
from rows import Row, encode

OUT = arcfs.ROOT / "build/gfxlist/list.tsv"
UNEXPLAINED = arcfs.ROOT / "build/gfxlist/unexplained.tsv"
CACHE = arcfs.ROOT / "build/step1/shader/cache"
MAP = arcfs.ROOT / "build/step1/profile/01006A800016E000/shader_map.tsv"


def bounded() -> set[str]:
    """Vertex and pixel shaders that test the length of a storage buffer (from the translated shaders' reflection): the host
    compiles those pipelines with the test on or off, by where the buffer lies when it draws"""
    out: set[str] = set()
    for db in sorted(CACHE.glob("cas-*.db")):
        con = sqlite3.connect(db.as_uri() + "?mode=ro&immutable=1", uri=True)
        rows = con.execute("select e.name, b.codec, b.payload from entry e join blob b on b.id = e.blob where e.name like 'shader/%.json'")
        for name, codec, payload in rows:
            text = zstandard.ZstdDecompressor().decompress(payload, allow_extra_data=False) if codec else payload
            if b'"sblen"' in text:
                j: dict[str, Any] = json.loads(text)
                if j["stage"] in ("vs", "ps") and any(x["kind"] == "sblen" for x in j["bindings"]):
                    out.add(name.rsplit("/", 1)[1].split("_b.json")[0])
        con.close()
    if not out:
        raise SystemExit(f"no translated shaders in {CACHE}: build the shaders first")
    return out


def tested(found: set[Row], keys: set[str]) -> set[Row]:
    more = {r._replace(sparse=s, checked=c) for r in found if r.vertex in keys or r.pixel in keys for s in (0, 1) for c in (0, 1)}
    return found | more


def unexplained() -> set[Row]:
    """Recorded pipelines of this game version that no rule gives: added as they were recorded, in case they are not only old versions and changed skins"""
    found = [recorded_row(c) for _, c in table(UNEXPLAINED)[1]]
    rows = {r for r in found if r is not None}
    if not rows or len(rows) != len(found):
        raise SystemExit(f"{UNEXPLAINED}: {len(rows)} usable rows of {len(found)}")
    return rows


def families() -> tuple[dict[str, set[Row]], set[str]]:
    files = arcfs.paths()
    lib, data, want = models.load(files)
    uses = models.uses(data, want, arcfs.folder_roots())
    _, containers, loose = programs.main_programs()
    sarc = dict(arcfs.each(ui.read, [f for f in files if f.ext == arcfs.hash40("arc")]))
    eff = dict(arcfs.each(effects.read, [f for f in files if f.ext == arcfs.hash40("eff")]))
    quad = passes.main_quad(loose, {k for a in sarc.values() for k in a.facts})
    usual, rare = models.material_rows(lib, uses)
    out: dict[str, set[Row]] = {
        "effects": effects.rows(eff.values()),
        "materials": usual,
        "materials, rare draws": rare,
        **ui.rows(sarc, containers),
        "model passes": passes.model_passes(lib, uses),
        "final colour": passes.final_color(lib, 71),
        "final colour, HDR target": passes.final_color(lib, 90),
        "screen passes": passes.screen_passes(lib, quad) | passes.distortion(lib) | passes.overlays(containers),
        "Mii": passes.mii(lib),
        "recorded, not explained": unexplained(),
    }
    facts = dict(lib.facts) | {k: f for k, f in loose.values()}
    for v in containers.values():
        facts |= {k: f for p in v.values() for k, f in p.values()}
    for x in (*sarc.values(),):
        facts |= x.facts
    for e in eff.values():
        facts |= e["facts"]
    known = {line.split("\t")[3] for line in MAP.read_text().splitlines() if line.count("\t") == 4}
    strange = {k for rows in out.values() for r in rows for k in (r.vertex, r.pixel) if k and k not in known}
    if strange:
        raise SystemExit(f"{len(strange)} shaders are not in {MAP}: the shader list is of another game version")
    keys = bounded()
    seen: set[Row] = set()
    for name, rows in out.items():  # a row counts for the first family that has it
        out[name] = tested(rows, keys) - seen
        seen |= out[name]
    return out, {k for k, f in facts.items() if f.stage == "cs"}


def replace(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + f".{os.getpid()}.part")
    part.write_text(text)
    part.replace(path)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=OUT)
    out: Path = ap.parse_args().out
    start = time.monotonic()
    found, compute = families()
    lines = sorted((encode(r), name) for name, rows in found.items() for r in rows)
    texts = [h for h, _ in lines]
    if len(set(texts)) != len(texts):
        raise SystemExit("two rows with the same bytes")
    replace(out.with_name(out.stem + ".families.tsv"), "".join(f"{name}\n" for _, name in lines))
    replace(out, "".join(f"R\t{h}\n" for h in texts) + "".join(f"C\t{k}_b\n" for k in sorted(compute)))
    for name, n in Counter(name for _, name in lines).most_common():
        print(f"{n:7}  {name}")
    print(f"{len(lines):7}  rows in all, {len(compute)} compute shaders, {time.monotonic() - start:.0f} s -> {out}")


if __name__ == "__main__":
    main()
