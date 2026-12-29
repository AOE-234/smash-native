"""Every shader of the game with its host key, where it lives (all places, not one per key) and what it reads and writes.

Keys and containers are read with the engine's own shader_split.py, so a key here is the key the host looks up."""

import os
import struct
import sys
from typing import Any, NamedTuple

sys.dont_write_bytecode = True
os.environ.setdefault("DM_GAME", "01006A800016E000")
import shader_split as split

import arcfs
import ssbh

MAIN = str(arcfs.ROOT / "build/step1/extract/v2031616/ExeFS/main")


class Shader(NamedTuple):
    stage: str  # vs, ps, gs, cs
    inputs: int  # vertex: bit per attribute read
    targets: int  # pixel: 4 bits per colour target written


def facts(stage: str, code: bytes) -> Shader:
    """From the shader program header, 0x30 bytes into the code area"""
    if stage == "cs":
        return Shader(stage, 0, 0)
    w = struct.unpack_from("<20I", code, 0x30)
    if stage != "vs":
        return Shader(stage, 0, w[18] if stage == "ps" else 0)
    mask = 0
    for a in range(32):
        if w[6 + a // 8] >> (4 * (a % 8)) & 15:
            mask |= 1 << a
    return Shader(stage, mask, 0)


def database(b: bytes) -> list[tuple[str, str, Shader]]:
    """(name, key, facts) of each shader in a nushdb"""
    out = []
    for name, _, d in ssbh.shaders(b):
        found = split.glslc_shaders(d, "x", need=False)
        if len(found) != 1:
            raise ValueError(f"{name}: {len(found)} shaders")
        _, stage, ctl, code = found[0]
        out.append((name, split.skey(ctl, code), facts(stage, code)))
    return out


def bnsh(b: bytes, base: int) -> dict[int, dict[str, tuple[str, Shader]]]:
    """variation -> stage -> (key, facts)"""
    out: dict[int, dict[str, tuple[str, Shader]]] = {}
    for label, stage, ctl, code in split.bnsh_shaders(b, base, "x"):
        out.setdefault(int(label.rsplit("var", 1)[1]), {})[stage] = (split.skey(ctl, code), facts(stage, code))
    return out


def main_programs() -> tuple[bytes, dict[int, dict[int, dict[str, tuple[str, Shader]]]], dict[int, tuple[str, Shader]]]:
    """The program image, its BNSH containers by offset and its loose GLSLC shaders by offset"""
    img: Any = split.nso_image(MAIN)
    data = bytes(img if isinstance(img, bytes | bytearray) else img[0])
    containers = {}
    at = data.find(b"BNSH\0\0\0\0")
    while at >= 0:
        if data[at + 0x60 : at + 0x64] == b"grsc":
            containers[at] = bnsh(data, at)
        at = data.find(b"BNSH\0\0\0\0", at + 8)
    loose = {}
    for label, stage, ctl, code in split.glslc_shaders(data, "x", need=False):
        loose[int(label.split("@")[1], 16)] = (split.skey(ctl, code), facts(stage, code))
    return data, containers, loose
