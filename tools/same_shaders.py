"""Whether the app's shader library is the build's own one without what the game never uses: tools/same_shaders.py <image in the app> <image of the build> [<folder of the finished pipelines>]
(tools/check_app.sh and tools/make_app.sh call it) -> exit 1 when it is not

The build's library also holds the text each shader was made from, two reports of the build, and for each vertex shader a stand-in (_bp) that nothing in Smash draws with, but for the one of the thick lines
(LINES in tools/finish_pipelines.py). tools/make_app.sh packs an image without them (docs/verify.md, "The shader library"). This compares every other file by name, size and bytes. Exactly those may be gone,
and nothing else may be there.
With the folder: each archive holds the shader libraries it was made from. Every one has to be in the app too, byte for byte, in the image or among the shaders with their switches written in (baked.bin)."""

import hashlib
import os
import re
import struct
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "engine/dm/tools"))
import romfs  # type: ignore

REPORTS = ("_b_build.json", "_b_cas.txt")
STAND_IN = "_bp.metallib"
PART = 1024


def table(image: "romfs.Image") -> dict[str, tuple[int, int]]:
    """name -> (place, size) of every file"""
    return {name: image.entry(k)[:2] for name, k in image.children(0)}


def thick_lines() -> str:
    """The one stand-in that is drawn with. (Read, not imported: finish_pipelines.py loads the whole pipeline builder.)"""
    if not (m := re.search(r"^LINES = '([0-9a-f]{16}_b)'", (ROOT / "tools/finish_pipelines.py").read_text(), re.MULTILINE)):
        raise ValueError("tools/finish_pipelines.py does not name the shader of the thick lines (LINES)")
    return f"{m[1]}p.metallib"


def sums(file: Path, places: list[tuple[int, int]]) -> set[bytes]:
    with file.open("rb") as f:
        return {hashlib.sha256(os.pread(f.fileno(), size, at)).digest() for at, size in places}


def made_from(archive: Path) -> list[tuple[int, int]]:
    """(place, size) of each shader library in an archive, by its own table: 16 bytes of a sum, place, size, 0"""
    with archive.open("rb") as f:
        magic, _, _, _, count, length = struct.unpack("<6I", f.read(24))
        head, at = f.read(8 + length) if magic == 0xFEEDFACF else b"", 8
        for _ in range(count if head else 0):
            kind, size = struct.unpack_from("<2I", head, at)
            if kind == 0x31 and head[at + 8 : at + 24].rstrip(b"\0") == b"AIR_METALLIB":
                f.seek(struct.unpack_from("<Q", head, at + 24)[0])
                first, n = struct.unpack("<2Q", f.read(16))
                f.seek(first)
                places = [(a, s) for _, _, a, s, _ in struct.iter_unpack("<5Q", f.read(40 * n))]
                if places and all(os.pread(f.fileno(), 4, a) == b"MTLB" for a, _ in places):
                    return places
            at += size
    raise ValueError(f"{archive.name} does not say which shaders it was made from")


def ingredients(folder: Path, image: Path, files: dict[str, tuple[int, int]]) -> str:
    """Every library the archives were made from is in the image or in baked.bin"""
    archives, baked = sorted(folder.glob("*.mtl4a")), folder / "baked.bin"
    if not archives:
        raise ValueError(f"no finished pipelines in {folder}")
    with baked.open("rb") as f:
        magic, count = struct.unpack("<8sQ", f.read(16))
        written = [(a, s) for _, a, s in struct.iter_unpack("<3Q", f.read(24 * count))]
    if magic != b"DMBAKED1":
        raise ValueError("baked.bin is not one")
    libs = [p for n, p in files.items() if n.endswith(".metallib")]
    with ThreadPoolExecutor(8) as pool:
        there = set().union(*pool.map(lambda i: sums(image, libs[i : i + PART]), range(0, len(libs), PART)), sums(baked, written))
        used = list(pool.map(lambda p: sums(p, made_from(p)), archives))
    lost = {p.name: len(u - there) for p, u in zip(archives, used, strict=True) if u - there}
    if lost:
        raise ValueError(f"{len(set().union(*used) - there)} libraries the finished pipelines were made from are not in the app: {', '.join(f'{n} of {a}' for a, n in list(lost.items())[:4])}")
    return f"; all {len(set().union(*used)):,} libraries that the {len(archives)} archives were made from are there"


def main() -> int:
    paths = [Path(a) for a in sys.argv[1:3]]
    small, full = (table(romfs.Image(p)) for p in paths)
    lines = thick_lines()
    text = {n for n in full if n.endswith(".metal") or n in REPORTS}
    unused = {n for n in full if n.endswith(STAND_IN) and n != lines}
    gone = text | unused
    want = sorted((n for n in full if n not in gone), key=lambda n: full[n])
    wrong = [f"{n} is missing" for n in want if n not in small] + [f"{n} does not belong there" for n in small if n not in full or n in gone]
    if lines not in full:
        wrong.insert(0, f"the build has no {lines}, which draws the thick lines")
    if not want or not text or wrong:
        print(f"FAIL shader library: {len(wrong)} wrong: {'; '.join(wrong[:4]) or 'the build has no shaders, or no text'}")
        return 1
    with paths[0].open("rb") as a, paths[1].open("rb") as b:

        def differ(names: list[str]) -> list[str]:
            return [n for n in names if small[n][1] != full[n][1] or os.pread(a.fileno(), small[n][1], small[n][0]) != os.pread(b.fileno(), full[n][1], full[n][0])]

        with ThreadPoolExecutor(8) as pool:
            wrong = [n for some in pool.map(differ, [want[i : i + PART] for i in range(0, len(want), PART)]) for n in some]
    if wrong:
        print(f"FAIL shader library: {len(wrong)} files differ from the build's: {', '.join(wrong[:4])}")
        return 1
    more = ingredients(Path(sys.argv[3]), paths[0], small) if len(sys.argv) > 3 else ""
    print(f"PASS shader library: all {len(want):,} files the game can ask for as in the build's, {sum(full[n][1] for n in want):,} bytes compared; gone are {len(text):,} of text and {len(unused):,} stand-ins, the one of the thick lines is there{more}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, IndexError, struct.error) as e:
        print(f"FAIL shader library: could not be compared: {e}")
        sys.exit(1)
