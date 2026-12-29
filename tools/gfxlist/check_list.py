#!/usr/bin/env python3
"""Compare the worked-out pipeline list with the pipelines recorded in real play: every recorded one must be in the list.

  .venv/bin/python tools/gfxlist/check_list.py [--list list.tsv] [--recorded recorded.tsv] [--accept unexplained.tsv]

Prints, per family, how many recorded rows are covered and missing, and why the missing ones differ. Exit code 1 when a
row is missing. --accept names a file of rows (same columns as the recorded list, a reason in front) already looked into:
they are counted apart and do not fail the check. --write-missing FILE saves the missing rows in that form.
--encoder FILE.gz instead proves the row writer: every recorded row of that manifest, read and written again, must come
out byte for byte the same."""

import argparse
import gzip
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.dont_write_bytecode = True
from rows import SIZE, Row, decode, encode

ROOT = Path(__file__).resolve().parents[2]
LIST = ROOT / "build/gfxlist/list.tsv"
RECORDED = ROOT / "build/gfxlist/recorded.tsv"
MAP = ROOT / "build/step1/profile/01006A800016E000/shader_map.tsv"
FACTOR = ["-", "0", "1", "SC", "1-SC", "SA", "1-SA", "DA", "1-DA", "DC", "1-DC", "SAT"]
EQUATION = ["-", "add", "sub", "rsub", "min", "max"]


def number(words: str) -> list[tuple[int, int]]:
    return [(int(a), int(v, 16)) for a, v in (w.split(":") for w in words.split())]


def recorded_row(c: dict[str, str]) -> Row | None:
    """The recorded columns as a Row; None when it uses something no row of the list has"""
    if any(c[k] != "0" for k in ("merged", "logic", "border", "ero", "pmo", "bias")) or c["fz"] != "0:0:0" or c["samples"] != "1":
        return None
    if c["sfmt"] != ("260" if c["dfmt"] == "260" else "0"):
        return None
    colors = [0] * 8
    for w in c["cfmt"].split():
        i, f = w.split(":")
        colors[int(i)] = int(f)
    while colors and not colors[-1]:
        colors.pop()
    blend = None
    if c["blend"].strip():
        words = c["blend"].split()
        v = struct.unpack("<Q", bytes.fromhex(words[0]))[0]
        blend = (v >> 3 & 127, v >> 10 & 127, v >> 17 & 127, v >> 24 & 127, v >> 31 & 7, v >> 34 & 7)
        if any(int(w, 16) for w in words[1:]):
            return None
    if int(c["blend_en"]) != (blend is not None):
        return None
    attrs = tuple((i, v & 255, v >> 8 & 0x7FFFF, v >> 27) for i, v in number(c["attr"]))
    streams = tuple((i, v & 0xFFFFFFFF, v >> 32) for i, v in number(c["stream"]))
    return Row(
        c["vs"].removesuffix("_b"), c["fs"].removesuffix("_b"), tuple(colors), int(c["dfmt"]), blend, int(c["chmask"], 16),
        int(c["a2c"]), (attrs, streams), int(c["atest"]), int(c["sparse"]), int(c["sb"]),
    )  # fmt: skip


def table(path: Path) -> tuple[str, list[tuple[str, dict[str, str]]]]:
    lines = path.read_text().splitlines()
    names = lines[0].split("\t")
    return lines[0], [(x, dict(zip(names, x.split("\t"), strict=True))) for x in lines[1:]]


def blend_text(r: Row) -> str:
    b = r.blend
    return "off" if b is None else f"{FACTOR[b[0]]},{FACTOR[b[1]]}/{FACTOR[b[2]]},{FACTOR[b[3]]} {EQUATION[b[4]]}/{EQUATION[b[5]]}"


def layout_text(r: Row) -> str:
    a = " ".join(f"{i}:{f:#x}@{s}+{o:#x}" for i, f, o, s in r.layout[0])
    return f"{a} strides {' '.join(str(s[1]) for s in r.layout[1])}"


def state_text(r: Row) -> str:
    more = "".join(f" {n}" for n, v in (("coverage", r.a2c), ("alphatest", r.atest), ("sparse", r.sparse), ("checked", r.checked)) if v)
    return f"target {'+'.join(map(str, r.colors)) or 'none'}/{r.depth} blend {blend_text(r)} mask {r.mask:x}{more}"


def reason(r: Row, same: list[Row]) -> str:
    if not same:
        return "this vertex and pixel shader are never together in the list"
    if not any(x.layout == r.layout for x in same):
        return f"vertex layout {layout_text(r)}"
    if any(x._replace(layout=r.layout) == r for x in same):
        return f"state known, layout known, not together: {state_text(r)}"
    return state_text(r)


def encoder(path: Path) -> int:
    same = bad = 0
    with gzip.open(path, "rt") as f:
        for line in f:
            if line.startswith("R\t"):
                text = line.rstrip("\n").split("\t")[1].ljust(2 * SIZE, "0")  # older, shorter rows end in zeros
                if encode(decode(text)) == text:
                    same += 1
                else:
                    bad += 1
                    print(f"differs: shaders {decode(text).vertex} {decode(text).pixel}")
    print(f"row writer: {same} of {same + bad} recorded rows come out byte for byte the same")
    return 1 if bad or not same else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", type=Path, default=LIST)
    ap.add_argument("--recorded", type=Path, default=RECORDED)
    ap.add_argument("--accept", type=Path)
    ap.add_argument("--write-missing", type=Path)
    ap.add_argument("--reasons", type=int, default=40, help="most reasons to print per family")
    ap.add_argument("--encoder", type=Path)
    a = ap.parse_args()
    if a.encoder:
        return encoder(a.encoder)
    kinds = {}
    for line in MAP.read_text().splitlines():
        w = line.split("\t")
        if len(w) == 5 and w[0] != "package":
            kinds[w[3]] = {"EFFN": "effects", "SHDR": "materials and passes", "SARC": "UI archives"}.get(
                w[4].split("/")[2].split("#")[0] if w[4].startswith("/data.arc/") else "", "program"
            )
    listed: set[Row] = set()
    pairs: dict[tuple[str, str], list[Row]] = defaultdict(list)
    compute = 0
    for line in a.list.read_text().splitlines():
        kind, text = line.split("\t")
        if kind == "R":
            r = decode(text)
            listed.add(r)
            pairs[r.vertex, r.pixel].append(r)
        elif kind == "C":
            compute += 1
        else:
            raise SystemExit(f"{a.list}: unknown line {kind!r}")
    header, recorded = table(a.recorded)
    accepted = {x.split("\t", 1)[1] for x in a.accept.read_text().splitlines()[1:]} if a.accept else set()
    total, covered, known = Counter[str](), Counter[str](), Counter[str]()
    foreign = 0
    missing: list[tuple[str, str]] = []
    reasons: dict[str, Counter[str]] = defaultdict(Counter)
    for line, c in recorded:
        vs, fs = c["vs"].removesuffix("_b"), c["fs"].removesuffix("_b")
        if vs not in kinds or fs and fs not in kinds:
            foreign += 1
            continue
        family = kinds[fs or vs]
        total[family] += 1
        r = recorded_row(c)
        if r in listed:
            covered[family] += 1
            continue
        why = reason(r, pairs.get((vs, fs), [])) if r else "uses a field the list never sets"
        if line in accepted:
            known[family] += 1
        else:
            reasons[family][why] += 1
        missing.append((why, line))
    if not sum(total.values()):
        raise SystemExit("no recorded row of this game version: nothing was checked")
    print(f"list: {len(listed)} pipelines, {compute} compute shaders; recorded: {len(recorded)}, {foreign} of them of other game versions (left out)")
    for f in sorted(total):
        left = total[f] - covered[f] - known[f]
        print(f"{f:22} covered {covered[f]:6} of {total[f]:6}, missing {left}" + (f", accepted as unexplained {known[f]}" if known[f] else ""))
        for why, n in reasons[f].most_common(a.reasons):
            print(f"    {n:5}  {why}")
        if len(reasons[f]) > a.reasons:
            print(f"    ... and {len(reasons[f]) - a.reasons} more reasons")
    bad = sum(sum(c.values()) for c in reasons.values())
    print(f"all: covered {sum(covered.values())} of {sum(total.values())}, missing {bad}, accepted {sum(known.values())}")
    if a.write_missing:
        a.write_missing.write_text("\n".join([f"why\t{header}", *(f"{w}\t{x}" for w, x in missing)]) + "\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
