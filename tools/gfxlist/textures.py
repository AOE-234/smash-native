"""Every small copy the game's textures need: tools/gfxlist/textures.py <out>

macOS's graphics driver makes a small program for each kind of copy from memory into a texture up to 32 by 32 blocks, the first time one comes. Which kinds the game needs is in its files: each texture's
format, size and mip levels. Written, one a line: Metal format, texture type (2 plain, 3 array, 5 cube, 7 solid), width, height, depth, mip levels, level. tools/copy_kinds.sh keeps those that need a program."""

import struct
import sys
from pathlib import Path

import arcfs

NUTEXB = {0x0100: 10, 0x0400: 70, 0x0405: 71, 0x0434: 125, 0x0450: 80, 0x0455: 81, 0x0480: 130, 0x0485: 131, 0x0490: 132, 0x0495: 133, 0x04A0: 134, 0x04A5: 135, 0x0180: 140, 0x0185: 141, 0x0280: 142, 0x0285: 143,
          0x04D7: 151, 0x04D8: 150, 0x04E0: 152, 0x04E5: 153}
# a bntx format is <layout><1 plain, 2 signed, 5 float, 6 sRGB, 10 float without a sign>
BNTX = {0x0201: 10, 0x0202: 12, 0x0301: 42, 0x0401: 43, 0x0501: 43, 0x0601: 41, 0x0701: 40, 0x0801: 40, 0x0901: 30, 0x0902: 32, 0x0A01: 20, 0x0A05: 25, 0x0B01: 70, 0x0B06: 71, 0x0C01: 80, 0x0C06: 81, 0x0E01: 90, 0x0F05: 92, 0x1205: 65,
        0x1405: 55, 0x1505: 115, 0x1A01: 130, 0x1A06: 131, 0x1B01: 132, 0x1B06: 133, 0x1C01: 134, 0x1C06: 135, 0x1D01: 140, 0x1D02: 141, 0x1E01: 142, 0x1E02: 143, 0x1F05: 150, 0x1F0A: 151, 0x2001: 152, 0x2006: 153}
Kind = tuple[int, int, int, int, int, int]  # Metal format, type, width, height, depth, levels


def bntx(b: bytes) -> set[Kind]:
    out: set[Kind] = set()
    at = 0
    while (at := b.find(b"BRTI", at)) >= 0:
        dim, levels = b[at + 0x10 + 1], struct.unpack_from("<H", b, at + 0x16)[0]
        fmt, _, w, h, d, layers = struct.unpack_from("<IIiiii", b, at + 0x1C)
        if 0 < w <= 16384 and 0 < h <= 16384 and 0 < levels <= 16:
            kind = 7 if dim == 3 or d > 1 else 5 if layers == 6 else 3 if layers > 1 else 2
            out.add((BNTX.get(fmt, -fmt), kind, w, h, max(1, d), levels))
        at += 4
    return out


def texture(b: bytes) -> set[Kind] | None:
    if b[-8:-4] == b" XET" and b[-0x70:-0x6C] == b" XNT":
        w, h, d = struct.unpack_from("<3I", b, len(b) - 0x70 + 0x44)
        fmt = struct.unpack_from("<H", b, len(b) - 0x70 + 0x50)[0]
        levels, _, layers = struct.unpack_from("<3I", b, len(b) - 0x70 + 0x58)
        return {(NUTEXB.get(fmt, -fmt), 7 if d > 1 else 5 if layers == 6 else 3 if layers > 1 else 2, w, h, max(1, d), levels)}
    return bntx(b) or None


def main() -> None:
    exts = {arcfs.hash40(e) for e in ("nutexb", "bntx", "arc", "eff")}
    kinds: set[Kind] = set()
    files = 0
    for _, k in arcfs.each(texture, [f for f in arcfs.paths() if f.ext in exts]):
        files += 1
        kinds |= k
    odd = sorted({-k[0] for k in kinds if k[0] <= 0})
    if odd:
        print("formats without a name:", [hex(f) for f in odd])
    copies = set()
    for f, t, w, h, d, levels in kinds:
        n = 4 if f >= 130 else 1
        for level in range(levels):
            x, y = max(1, w >> level), max(1, h >> level)
            if f > 0 and (x + n - 1) // n <= 33 and (y + n - 1) // n <= 33:
                copies.add((f, t, w, h, d, levels, level))
    Path(sys.argv[1]).write_text("".join("\t".join(map(str, c)) + "\n" for c in sorted(copies)))
    print(f"{files} files with textures, {len(kinds)} different shapes, {len(copies)} small copies")


if __name__ == "__main__":
    main()
