"""Readers for the game's SSBH files: model (numdlb), material (numatb), mesh (numshb), effect list (nufxlb) and shader database (nushdb).

Layout: 'HBSS', then at +0x10 a four-letter kind and a u16.u16 version, the data from +0x18. Pointers are 64-bit and
relative to themselves; an array is a pointer and a count."""

import struct
from typing import Any


class Reader:
    def __init__(self, b: bytes, kind: bytes) -> None:
        if b[:4] != b"HBSS" or b[0x10:0x14] != kind:
            raise ValueError(f"not an SSBH {kind!r} file")
        self.b = b
        self.version: tuple[int, int] = struct.unpack_from("<HH", b, 0x14)

    def u32(self, o: int) -> int:
        return struct.unpack_from("<I", self.b, o)[0]

    def u64(self, o: int) -> int:
        return struct.unpack_from("<Q", self.b, o)[0]

    def ptr(self, o: int) -> int:
        v = self.u64(o)
        return o + v if v else 0

    def text(self, o: int) -> str:
        p = self.ptr(o)
        return self.b[p : self.b.index(b"\0", p)].decode("utf-8", "replace") if p else ""

    def array(self, o: int, stride: int) -> list[int]:
        p, n = self.ptr(o), self.u64(o + 8)
        return [p + i * stride for i in range(n)] if p else []


def model(b: bytes) -> list[tuple[str, int, str]]:
    r = Reader(b, b"LDOM")
    return [(r.text(o), r.u64(o + 8), r.text(o + 16)) for o in r.array(0x48, 24)]


BLEND = 280  # parameter id BlendState0


def materials(b: bytes) -> list[tuple[str, str, tuple[int, ...] | None, tuple[int, ...] | None]]:
    """(material label, shader label, BlendState0 words, RasterizerState0 words)"""
    r = Reader(b, b"LTAM")
    if r.version != (1, 6):
        raise ValueError(f"material version {r.version}")
    out = []
    for o in r.array(0x18, 32):
        blend = raster = None
        for a in r.array(o + 8, 24):
            pid, at, typ = r.u64(a), r.ptr(a + 8), r.u64(a + 16)
            if typ == 0x11 and at:
                if pid != BLEND:
                    raise ValueError(f"second blend state {pid}")
                blend = struct.unpack_from("<8I", b, at)
            elif typ == 0x12 and at:
                raster = struct.unpack_from("<3I", b, at)
        out.append((r.text(o), r.text(o + 24), blend, raster))
    return out


def mesh(b: bytes) -> list[dict[str, Any]]:
    r = Reader(b, b"HSEM")
    out = []
    if r.version not in ((1, 10), (1, 8), (1, 9)):
        raise ValueError(f"mesh version {r.version}")
    v10 = r.version == (1, 10)
    for o in r.array(0x18 + 8 + 100 + 4, 0xD0):
        w = struct.unpack_from("<17I", b, o + 24)
        out.append(
            {
                "name": r.text(o),
                "sub": r.u64(o + 8),
                "strides": w[7:11],
                "attrs": [
                    (r.u32(a), r.u32(a + 4), r.u32(a + 8), r.u32(a + 12), r.u64(a + 16), r.text(a + 24), [r.text(x) for x in r.array(a + 32, 8)])
                    for a in r.array(o + 24 + 68 + 100, 48)
                ]
                if v10
                else [(*struct.unpack_from("<4I", b, a), r.u32(a + 16), "", [""]) for a in r.array(o + 24 + 68 + 100, 20)],
            }
        )
    return out


def effects(b: bytes) -> list[dict[str, Any]]:
    r = Reader(b, b"XFUN")
    v11 = r.version[1] >= 1
    out = []
    for o in r.array(0x18, 0x60 if v11 else 0x50):
        attrs: list[tuple[str, str]] = []
        if v11:
            attrs = [(r.text(a), r.text(a + 8)) for a in r.array(o + 64, 16)]
        out.append(
            {
                "name": r.text(o),
                "shaders": [r.text(o + 16 + 8 * i) for i in range(6)],  # vertex, tess control, tess eval, geometry, pixel, compute
                "attrs": attrs,
            }
        )
    return out


def shaders(b: bytes) -> list[tuple[str, int, bytes]]:
    """(name, stage, GLSLC output) of a shader database"""
    r = Reader(b, b"RDHS")
    out = []
    for o in r.array(0x18, 0x38):
        at, size = r.ptr(o + 16), r.u64(o + 24)
        out.append((r.text(o), r.u32(o + 8), b[at : at + size]))
    return out
