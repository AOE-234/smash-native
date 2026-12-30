#!/usr/bin/env python3
"""Whether the game's code in the finished app still holds something a Mac cannot run: check_modules.py [<the app's program>] [<rewritten code>] [<unpacked originals>] -> exit 1 when it does

Rule K10, and the past fault behind it: the rewriter finds register x18 through a disassembler (capstone) and steps over a word that one cannot read, without counting it (patch_nso.py, x18_words).
This check reads the bits of every word itself, without capstone. For each of the 101 modules in the app's program:
  left over    no x18, no system call, no thread register, no clock or cache-type read, no exclusive access without its ordering in the game's part; none of them in the added part either (reading
               tpidrro_el0 is how the added part finds its slots). What is left alone: the 0x78 bytes of a fighter's file header, which are no code, and code that a window's copy runs instead
  unexplained  every word that differs from the original stands in the rewriter's tables, and everything between the code and the added part is the original's
Needs numpy and lz4 (.venv). Only reads. About 3 s."""

import struct
import sys
from pathlib import Path

import numpy as np

sys.dont_write_bytecode = True
MODULES = 101
Words = np.ndarray


def names_x18(w: Words) -> Words:
    """Which of these instructions name x18 or w18, by the A64 encoding: which of the four places for a register hold one depends on the group. (Compared with capstone's reading of all 56 million
    words of the 101 originals and of random ones, 27 Dec 2026: it misses none.)"""

    def like(mask: int, value: int) -> Words:
        return (w & np.uint32(mask)) == value

    d, n, a, m = ((w >> s & 31) == 18 for s in (0, 5, 10, 16))
    wide = like(0x1F800000, 0x12800000)  # movz, movn, movk
    out = (like(0x1F000000, 0x10000000) | wide) & d  # and adr, adrp
    out |= like(0x1C000000, 0x10000000) & ~like(0x1F000000, 0x10000000) & ~wide & (d | n)  # add, sub, logical, bit field with a number
    out |= like(0x1F800000, 0x13800000) & m  # extr
    out |= (like(0x7C000000, 0x34000000) | like(0xFFC00000, 0xD5000000)) & d  # cbz, tbz; msr, mrs, sys
    out |= like(0xFE000000, 0xD6000000) & n  # br, blr, ret
    # loads and stores
    ls, vec, group = like(0x0A000000, 0x08000000), like(0x04000000, 0x04000000), w >> 28 & 3
    out |= ls & (group == 0) & np.where(vec, n | (like(0x00800000, 0x00800000) & m), d | n | a | m)  # exclusive, ordered, compare and swap; whole vectors
    out |= ls & (group == 1) & np.where(like(0x01000000, 0), ~vec & ~like(0xFF000000, 0xD8000000) & d, d | n | (like(0x00200000, 0) & ~like(0xC00, 0) & m))  # from beside the code; newer kinds
    out |= ls & (group == 2) & (n | (~vec & (d | a)))  # pairs
    hint = like(0xFFC00000, 0xF9800000) | like(0xFFE00C00, 0xF8A00800) | like(0xFFE00C00, 0xF8800000)  # prefetch: the first place is a kind, no register
    out |= ls & (group == 3) & (n | (~vec & ~hint & d) | (like(0x01200400, 0x00200000) & m))
    # between registers
    reg, high = like(0x0E000000, 0x0A000000), like(0x10000000, 0x10000000)
    test, three, one = high & like(0x01E00000, 0x00400000), high & like(0x01000000, 0x01000000), high & like(0x41E00000, 0x40C00000)  # ccmp; madd; rbit, clz
    out |= reg & (n | (~test & d) | (~one & ~(test & like(0x800, 0x800)) & m) | (three & a))
    # vectors: only what moves a value to or from a general register
    op = w >> 16 & 7
    fixed, whole = like(0x7F200000, 0x1E000000), like(0x7F20FC00, 0x1E200000)
    out |= fixed & (((op < 2) & d) | ((op > 1) & (op < 4) & n))
    out |= whole & ((np.isin(op, (0, 1, 4, 5, 6)) & d) | (np.isin(op, (2, 3, 7)) & n))
    lane = w >> 11 & 15
    out |= like(0xBFE08400, 0x0E000400) & ((np.isin(lane, (1, 3)) & n) | (np.isin(lane, (5, 7)) & d))  # dup, ins; smov, umov
    return out


BITS = {  # what else must not be there: (which bits, their value)
    "system call": (0xFFE0001F, 0xD4000001),
    "read of tpidr_el0": (0xFFFFFFE0, 0xD53BD040),
    "write of tpidr_el0": (0xFFFFFFE0, 0xD51BD040),
    "read of tpidrro_el0": (0xFFFFFFE0, 0xD53BD060),
    "read of the clock": (0xFFFFFFE0, 0xD53BE020),
    "read of the second clock": (0xFFFFFFE0, 0xD53BE040),
    "read of the cache type": (0xFFFFFFE0, 0xD53B0020),
    "exclusive access without its ordering": (0x3F808000, 0x08000000),
}


def forbidden(w: Words, added: bool) -> dict[str, Words]:
    """Where each kind stands. (A million words at a time: a sixth of the memory)"""
    found = {"x18": np.concatenate([np.flatnonzero(names_x18(w[o : o + 2**20])) + o for o in range(0, len(w), 2**20)] or [np.zeros(0, int)])}
    found |= {k: np.flatnonzero((w & np.uint32(mask)) == value) for k, (mask, value) in BITS.items() if not (added and k == "read of tpidrro_el0")}
    return {k: at for k, at in found.items() if len(at)}


def rows(p: Path) -> list[list[str]]:
    return [x.split("\t") for x in p.read_text().splitlines() if x and x[0] != "#"]


def explained(tables: Path, m: str, size: int, new: Words) -> tuple[Words, Words, list[str]]:
    """The words the tables speak of, those of them that lie in a window (its copy runs instead), and the cuts that do not hold what their table says"""
    known, window, bad = np.zeros(size, bool), np.zeros(size, bool), []
    for r in rows(tables / f"{m}.sites.tsv"):
        at = int(r[0], 16) // 4
        known[at] = True
        if r[1] == "W":
            for lo, hi in zip([r[0], *r[3::2]], r[2::2]):
                window[int(lo, 16) // 4 : int(hi, 16) // 4] = True
        elif r[1] == "S":
            known[[int(b, 16) // 4 for b in r[2].split(" ")]] = True
    for r in rows(tables / f"{m}.obs.tsv"):
        known[int(r[0], 16) // 4] = True
    put_back = {int(x.split("\t")[1], 16): x.split("\t")[2] for x in (tables / f"{m}.fixups.tsv").read_text().splitlines() if x.startswith("# ALIAS_CUT")}
    for at, _, code, *_ in rows(tables / f"{m}.cuts.tsv"):
        o, code = int(at, 16), put_back.get(int(at, 16), code)
        known[o // 4 : (o + len(code) // 2 + 3) // 4] = True
        if new[o // 4 : (o + len(code) // 2 + 3) // 4].tobytes()[: len(code) // 2] != bytes.fromhex(code):
            bad.append(f"{m}+{at} does not hold its cut")
    return known | window, window, bad


def module(m: str, code: bytes, rest: bytes, added: bytes, original: Path, tables: Path) -> tuple[list[str], int, int]:
    """What is wrong with one module, how many words were looked at, how many differ from the original"""
    game = nso.read(str(original))
    end = game.text_end // 4 * 4
    old, new = np.frombuffer(game.image, "<u4", end // 4), np.frombuffer(code, "<u4", end // 4)
    extra = np.frombuffer(added, "<u4", len(added) // 4)
    known, window, bad = explained(tables, m, len(new), new)
    no_code = window.copy()
    if m.startswith("nro"):
        no_code[2:0x20] = True
    for kind, at in forbidden(new, False).items():
        at = at[~no_code[at]]
        if len(at):
            bad.append(f"{m}: {len(at)} x {kind}, first at +{at[0] * 4:#x}")
    bad += [f"{m}: {len(at)} x {kind} in the added part, first at +{at[0] * 4:#x} of it" for kind, at in forbidden(extra, True).items()]
    differ = old != new
    mask, value = BITS["exclusive access without its ordering"]
    ordered = ((old & np.uint32(mask)) == value) & (new == old | 0x8000)
    strange = np.flatnonzero(differ & ~known & ~ordered)
    if len(strange):
        bad.append(f"{m}: {len(strange)} words differ from the game's and stand in no table, first at +{strange[0] * 4:#x}")
    whole, data = code + rest, bytes(game.image[end:])
    if whole[end : end + len(data)] != data or any(whole[end + len(data) :]):
        bad.append(f"{m}: what follows its code is not the game's own")
    return bad, len(new) + len(extra), int(differ.sum())


def pieces(app) -> dict[str, tuple[bytes, bytes, bytes]]:
    """{module: its code, what follows, the added part} out of the app's program (engine/dm/ios/tools/gen_embed.py put them there)"""

    def section(segment: str, name: str) -> bytes:
        at, size = app.sections[segment, name]
        return app.data[at : at + size]

    out = {m: (section("__TEXT", f"__dm{m}x0"), section(f"__DM{m}W", "__img"), section("__TEXT", f"__dm{m}x1")) for m in ("main", "sdk", "subsdk0")}
    parts = section("__TEXT", "__dm_nro_x0"), section("__DM_NRO_W", "__img"), section("__TEXT", "__dm_nro_x1")
    for name, *at in struct.iter_unpack("<32s6Q", section("__DATA", "__dm_nro_tab")):
        out[name.rstrip(b"\0").decode()] = tuple(p[o : o + n] for p, o, n in zip(parts, at[::2], at[1::2]))  # type: ignore
    return out


def main() -> int:
    given = [Path(x) for x in sys.argv[1:]]
    bundle = Path("app/Super Smash Bros. Ultimate.app")
    if not given and not bundle.exists():
        bundle = Path("app/Smash.app")
    program, tables, originals = given + [bundle / "Contents/MacOS/Smash", Path("build/engine/patched4k"), Path("build/step1")][len(given) :]
    try:
        found = pieces(check_code.program(program))
        bad, looked, differ = [], 0, 0
        for m, parts in found.items():
            original = originals / (f"nro_v2031616/{m}.nro" if m.startswith("nro") else f"extract/v2031616/ExeFS/{m}")
            b, words, changed = module(m, *parts, original, tables)
            bad, looked, differ = bad + b, looked + words, differ + changed
        if len(found) != MODULES or not differ:
            bad.append(f"{len(found)} modules, not {MODULES}, and {differ} changed words")
    except (OSError, ValueError, KeyError, IndexError, struct.error) as e:  # what cannot be judged has failed
        print(f"FAIL modules: {type(e).__name__}: {e}")
        return 1
    if bad:
        print(f"FAIL modules: {len(bad)} wrong: " + "; ".join(bad[:6]))
        return 1
    print(f"PASS modules: {len(found)} modules, {looked:,} words read: nothing left that a Mac cannot run, and each of the {differ:,} changed words stands in the rewriter's tables")
    return 0


if __name__ == "__main__":
    sys.path[:0] = [str(Path("tools").resolve()), str(Path("engine/dm/tools").resolve())]
    import check_code
    import nso  # type: ignore

    sys.exit(main())
