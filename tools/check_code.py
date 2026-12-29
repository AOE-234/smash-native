"""Whether the finished app holds what was built: tools/check_code.py <app> <engine's program> <embedded code> <finished pipelines> <archives> <pipelines>   (tools/check_app.sh calls it) -> exit 1 when it does not

  program    the app's program is the engine's, byte for byte, but for the signature
  game code  the game's main module in that program is the one of build/native/embed, and in it
             - the 11 places of the engine's 62 GB region hold the game's own code again (an iPhone's cut to 4 GB, ALIAS_CUTS in the engine's patches.py), and no module has such a place left to put back
             - Stage Builder's pen: its four places, two instructions each, are the 4K ones (group K there)
  pipelines  as many archives as asked for, none empty, each with the list of what is in it, together as many pipelines as asked for, none twice; and they and the tables beside them are those of the build
The places are written down here once more, on purpose: a build that lost one must not be judged by its own list."""

import filecmp
import struct
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import NamedTuple

REGION = (  # where in main, the game's own instruction
    (0x37C9A5C, "e11361b2"), (0x37C9A6C, "e97f7cb2"), (0x37C9A70, "0be4afd2"), (0x37C9A74, "09e4aff2"), (0x37C9A78, "eb01c0f2"), (0x37C9A9C, "e91361b2"),
    (0x37C9B98, "01e48f52"), (0x37C9B9C, "e101a072"), (0x37C9C50, "e91361b2"), (0x37CA3CC, "e81361b2"), (0x37CAF68, "e91361b2"),
)  # fmt: skip
PEN = {  # Stage Builder's four places: where in main, the instruction that puts 0 in the register
    "pointer to stage": ((0x3192054, "e103271e"), (0x3192070, "e303271e")),
    "stage to pointer": ((0x31928F0, "e003271e"), (0x3192910, "e103271e")),
    "the view's corner": ((0x31CA9C0, "e103271e"), (0x31CA9C8, "e003271e")),
    "the editor's half sizes": ((0x23BE264, "e003271e"), (0x23BE290, "e103271e")),
}


class Program(NamedTuple):
    data: bytes  # up to the signature, with the three numbers that signing changes set to 0
    uuid: str
    sections: dict[tuple[str, str], tuple[int, int]]  # (segment, section): where in the file, how long


def program(path: Path) -> Program:
    """A Mach-O file for arm64."""
    raw = bytearray(path.read_bytes())
    magic, cpu, _, _, count, _, _, _ = struct.unpack_from("<8I", raw, 0)
    if magic != 0xFEEDFACF or cpu != 0x0100000C:
        raise ValueError(f"{path.name} is not a program for arm64 alone")
    at, end, uuid, sections = 32, len(raw), "", {}
    for _ in range(count):
        kind, size = struct.unpack_from("<2I", raw, at)
        if kind == 0x19:  # a segment
            name = raw[at + 8 : at + 24].rstrip(b"\0").decode()
            if name == "__LINKEDIT":  # the signature is in it: its size in memory and in the file
                struct.pack_into("<Q", raw, at + 32, 0)
                struct.pack_into("<Q", raw, at + 48, 0)
            for i in range(struct.unpack_from("<I", raw, at + 64)[0]):
                s = at + 72 + 80 * i
                length, where = struct.unpack_from("<QI", raw, s + 40)
                sections[name, raw[s : s + 16].rstrip(b"\0").decode()] = (where, length)
        elif kind == 0x1B:
            uuid = raw[at + 8 : at + 24].hex()
        elif kind == 0x1D:  # the signature: everything before it counts
            end = struct.unpack_from("<I", raw, at + 8)[0]
            struct.pack_into("<I", raw, at + 12, 0)
        at += size
    return Program(bytes(raw[:end]), uuid, sections)


def check_program(app: Program, native: Program) -> str:
    if app.uuid != native.uuid or not app.uuid:
        raise ValueError(f"the app's program is another build (it is {app.uuid}, the engine's is {native.uuid})")
    if app.data != native.data:
        raise ValueError("the app's program is not the engine's, though they share a build id")
    return f"the engine's, byte for byte ({len(app.data):,} bytes, build {app.uuid})"


def check_main(app: Program, embed: Path) -> str:
    main = (embed / "main.patched.bin").read_bytes()
    at, bad = 0, []
    for key in (("__TEXT", "__dmmainx0"), ("__DMmainW", "__img"), ("__TEXT", "__dmmainx1")):
        where, length = app.sections[key]
        piece = main[at : at + length]
        got = app.data[where : where + length]
        if got[: len(piece)] != piece or got[len(piece) :].strip(b"\0"):
            bad.append(f"{key[0]},{key[1]} is not that of {embed.name}/main.patched.bin")
        at += length
    if at < len(main):
        bad.append(f"{len(main) - at} bytes of main are not in the program")
    where, length = app.sections["__TEXT", "__dmmainx0"]
    code = app.data[where : where + length]  # the app's own copy is what counts
    region = [f"{a:#x}" for a, own in REGION if not main[a : a + 4] == code[a : a + 4] == bytes.fromhex(own)]
    if region:
        bad.append(f"the 62 GB region is not the game's own at {', '.join(region)}")
    pen = [name for name, words in PEN.items() if any(not main[a : a + 4] == code[a : a + 4] == bytes.fromhex(new) for a, new in words)]
    if pen:
        bad.append(f"Stage Builder's pen is not the 4K one: {', '.join(pen)}")
    tables = sorted(embed.glob("*.fixups.tsv"))
    if not tables:
        bad.append(f"there are no tables of the modules in {embed}")
    if left := [t.name for t in tables if "ALIAS_CUT" in t.read_text()]:
        bad.append(f"places not put back in {', '.join(left)}")
    if bad:
        raise ValueError("; ".join(bad))
    return f"main is the one that was built; {len(REGION)} of {len(REGION)} places of the 62 GB region are the game's own, {len(PEN)} of {len(PEN)} places of Stage Builder's pen are there"


def check_pipelines(app: Path, built: Path, archives: int, pipelines: int) -> str:
    here = app / "Contents/Resources/graphics"
    arcs, lists = sorted(here.glob("*.mtl4a")), sorted(here.glob("*.keys"))
    bad = []
    if len(arcs) != archives or [a.stem for a in arcs] != [k.stem for k in lists]:
        bad.append(f"{len(arcs)} archives and {len(lists)} lists, not {archives} of each")
    if empty := [p.name for p in arcs + lists if not p.stat().st_size]:
        bad.append(f"empty: {', '.join(empty)}")
    keys: list[int] = []
    for p in lists:
        b = p.read_bytes()
        if len(b) < 16 or b[:8] != b"DMPSOIX2":
            bad.append(f"{p.name} is no list of pipelines")
            continue
        whole, n = struct.unpack_from("<2I", b, 8)
        if whole != 1 or not n or len(b) != 16 + 8 * n:
            bad.append(f"{p.name} is cut short or not complete")
            continue
        keys += struct.unpack_from(f"<{n}Q", b, 16)
    if len(keys) != pipelines or len(set(keys)) != pipelines:
        bad.append(f"{len(keys)} pipelines, {len(set(keys))} different ones, not {pipelines}")
    said = dict(line.split("\t") for line in (built / "finished.tsv").read_text().splitlines())
    if (said.get("asked"), said.get("finished")) != (str(pipelines), str(pipelines)):
        bad.append(f"finished.tsv says {said.get('finished')} of {said.get('asked')}, not {pipelines} of {pipelines}")
    if gone := {p.name for p in built.glob("*-prewarm-*")} ^ {p.name for p in arcs + lists}:
        bad.append(f"not the same files as in the build: {', '.join(sorted(gone)[:5])}")
    final = built.parent
    pairs = [(p, built / p.name) for p in arcs + lists]
    pairs += [(here / "baked.bin", built / "baked.bin"), (here / "pipelines.tsv", final / "list-1.tsv"), (here / "player.bin", final / "host/player.bin")]
    pairs += [(here / n, final / n) for n in ("skeletons.bin", "copies.tsv")]
    with ThreadPoolExecutor(8) as ex:
        same = list(ex.map(lambda p: p[0].is_file() and p[1].is_file() and p[0].stat().st_size > 0 and filecmp.cmp(*p, shallow=False), pairs))
    if other := [a.name for (a, _), ok in zip(pairs, same, strict=True) if not ok]:
        bad.append(f"not what was built: {', '.join(other[:5])}{' and more' if len(other) > 5 else ''}")
    if bad:
        raise ValueError("; ".join(bad))
    return f"{len(arcs)} of {archives} archives with their lists, {len(keys):,} of {pipelines:,} pipelines, all as built"


def check_tables(app: Path, embed: Path) -> str:
    """The loader's tables of the game's code, beside the program."""
    here, built = app / "Contents/Resources/code", embed.parent / "code"
    names = {p.name for p in built.iterdir()}
    if not names or names != {p.name for p in here.iterdir()}:
        raise ValueError("the code's tables are not the files of the build")
    if other := [n for n in sorted(names) if not filecmp.cmp(here / n, built / n, shallow=False)]:
        raise ValueError(f"the code's tables are not what was built: {', '.join(other[:5])}")
    return f"{len(names)} tables, all as built"


def main() -> int:
    if len(sys.argv) != 7:
        print(__doc__)
        return 2
    app, native, embed, built = (Path(a) for a in sys.argv[1:5])
    archives, pipelines = int(sys.argv[5]), int(sys.argv[6])
    fail = 0
    with ThreadPoolExecutor(2) as ex:
        mine, theirs = ex.submit(program, app / "Contents/MacOS" / app.stem), ex.submit(program, native)
    for name, check in (
        ("program", lambda: check_program(mine.result(), theirs.result())),
        ("game code", lambda: check_main(mine.result(), embed)),
        ("code tables", lambda: check_tables(app, embed)),
        ("pipelines", lambda: check_pipelines(app, built, archives, pipelines)),
    ):
        try:
            print(f"PASS {name}: {check()}")
        except (OSError, ValueError, KeyError, struct.error) as e:  # one that cannot be judged has failed
            print(f"FAIL {name}: {e if isinstance(e, ValueError) else f'{type(e).__name__}: {e}'}")
            fail = 1
    return fail


if __name__ == "__main__":
    sys.exit(main())
