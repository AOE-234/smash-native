"""One pipeline row, and its bytes exactly as the host writes them (engine/dm/gfx/nvn/nvn_pso_skey.h, pso_skey_from / pso_skey_hex)."""

import struct
from typing import NamedTuple

Attr = tuple[int, int, int, int]  # location, NVN vertex format, offset, stream
Layout = tuple[tuple[Attr, ...], tuple[tuple[int, int, int], ...]]  # attributes; (stream, stride, divisor)
Blend = tuple[int, int, int, int, int, int]  # NVN: source, target, source alpha, target alpha, equation, alpha equation


class Row(NamedTuple):
    vertex: str
    pixel: str  # '' for a depth-only draw
    colors: tuple[int, ...]  # Metal formats of targets 0, 1, ...
    depth: int  # Metal format, 0 for none; 260 holds stencil too
    blend: Blend | None  # of target 0; None: blending off
    mask: int  # channel write mask of all targets, 4 bits each
    a2c: int
    layout: Layout
    atest: int = 0
    sparse: int = 0
    checked: int = 0


# pso_skey: vs[24] fs[24] vs_stage fs_stage merged fz, fz_desc 34, 2 pad, then pso_key
HEAD = struct.Struct("<24s24s4B34s2x")
# pso_key: vs fs; cfmt[8] dfmt sfmt samples blend_en chmask a2c, 0 pad; blend[8]; attr[16]; stream[16]; lmap[8]; fsfn; atest logic; attr_hi[16]; 8 flag bytes
KEY = struct.Struct("<QQ14I8Q16I32I8sQII64s8B")
SIZE = HEAD.size + KEY.size


def blend_word(b: Blend) -> int:
    return b[0] << 3 | b[1] << 10 | b[2] << 17 | b[3] << 24 | b[4] << 31 | b[5] << 34


def encode(r: Row) -> str:
    """The row's hex. Applies pso_key_norm's rules: no blend or mask bits for absent targets, no blend state when blending is off."""
    colors = (*r.colors, *[0] * (8 - len(r.colors)))
    mask = 0
    for i, c in enumerate(colors):
        if c:
            mask |= r.mask & 0xF << 4 * i
    on = r.blend is not None and colors[0] != 0
    attrs, streams = [0] * 16, [0] * 32
    for loc, fmt, off, st in r.layout[0]:
        attrs[loc] = fmt | off << 8 | st << 27
    for st, stride, div in r.layout[1]:
        streams[2 * st], streams[2 * st + 1] = stride, div
    head = HEAD.pack(
        (r.vertex + "_b").encode(), (r.pixel + "_b").encode() if r.pixel else b"", 0, 1 if r.pixel else 0, 0, 0, bytes(34)
    )
    stencil = 260 if r.depth == 260 else 0
    key = KEY.pack(
        0, 0, *colors, r.depth, stencil, 1, int(on), mask, r.a2c,
        blend_word(r.blend) if r.blend is not None and colors[0] else 0, *[0] * 7,
        *attrs, *streams, bytes(8), 0, r.atest, 0, bytes(64),
        0, r.checked, 0, 0, 0, 0, r.sparse, 0,
    )  # fmt: skip
    return (head + key).hex()


def decode(text: str) -> Row:
    raw = bytes.fromhex(text)
    if len(raw) != SIZE:
        raise ValueError(f"row of {len(raw)} bytes, expected {SIZE}")
    h, k = HEAD.unpack_from(raw), KEY.unpack_from(raw, HEAD.size)
    colors = k[2:10]
    while colors and not colors[-1]:
        colors = colors[:-1]
    b = k[16]
    blend = tuple(b >> s & m for s, m in ((3, 127), (10, 127), (17, 127), (24, 127), (31, 7), (34, 7)))
    attrs = tuple((i, a & 255, a >> 8 & 0x7FFFF, a >> 27) for i, a in enumerate(k[24:40]) if a)
    streams = tuple((i, k[40 + 2 * i], k[41 + 2 * i]) for i in range(16) if k[40 + 2 * i] or k[41 + 2 * i])
    return Row(
        h[0].rstrip(b"\0").decode()[:16], h[1].rstrip(b"\0").decode()[:16], colors, k[10],
        blend if k[13] & 1 else None, k[14], k[15], (attrs, streams), k[74], k[83], k[78],
    )  # fmt: skip
