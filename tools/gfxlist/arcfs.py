"""Every path of the game's data.arc with its folder, file-name and extension hashes, and the bytes behind it.

engine/dm/gfx/tools/smash_arc.py lists each piece of data once; a model folder needs every path, because folders share
files. Paths exist only as hash40 values (length << 32 | CRC-32). Regional files give one entry per region."""

import mmap
import struct
import sys
import zlib
from collections.abc import Callable, Iterable, Iterator
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import Any, NamedTuple

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "engine/dm/gfx/tools"), str(ROOT / "engine/dm/tools")]
import romfs
import smash_arc

ARC = str(ROOT / "build/step1/extract/v2031616/RomFS.img") + "/data.arc"
WORKERS = 6


class File(NamedTuple):
    path: int
    ext: int
    parent: int
    name: int
    region: int  # -1: the same for every region
    at: int
    stored: int
    size: int


def hash40(text: str) -> int:
    return zlib.crc32(text.encode()) | len(text) << 32


def paths(arc: str = ARC) -> list[File]:
    with romfs.open(arc, "rb") as f:
        head = f.read(0x38)
        if head[:8] != smash_arc.MAGIC:
            raise SystemExit(f"{arc}: not the game's archive")
        file_off, fs_off = struct.unpack_from("<Q", head, 0x10)[0], struct.unpack_from("<Q", head, 0x20)[0]
        f.seek(fs_off)
        marker, size, stored, _ = struct.unpack("<4I", f.read(16))
        if marker != 0x10:
            raise SystemExit(f"{arc}: unknown table layout")
        fs = smash_arc.zstd_mod().decompress(f.read(stored))
    if len(fs) != size:
        raise SystemExit(f"{arc}: damaged table")
    n_paths, n_idx, n_dirs, n_off1, n_hfold, n_info, n_sub, n_data, n_off2, n_data2 = struct.unpack_from("<10I", fs, 4)
    _, extra_dirs, extra_files, _, _, extra_f2d = struct.unpack_from("<6I", fs, 0x3C)
    regions = fs[0x38]
    o = 0x58 + regions * 12
    qd, sh, sfi, soe = struct.unpack_from("<4I", fs, o)
    o += 16 + qd * 12 + sh * 20 + sfi * 4 + soe * 16
    groups, buckets = struct.unpack_from("<2I", fs, o)
    o += 8 + buckets * 8 + groups * 8
    p_at = o
    o += n_paths * 32
    idx_at = o
    o += n_idx * 8 + n_dirs * (8 + 0x34)
    do_at, n_do = o, n_off1 + n_off2 + extra_dirs
    o += n_do * 0x1C + n_hfold * 8
    fi_at, n_fi = o, n_info + n_data2 + extra_files
    o += n_fi * 16
    f2d_at, n_f2d = o, n_sub + n_data2 + extra_f2d
    o += n_f2d * 12
    fd_at, n_fd = o, n_data + n_data2 + extra_files
    out: list[File] = []
    for i in range(n_paths):
        w = struct.unpack_from("<8I", fs, p_at + 32 * i)
        k = w[1] >> 8
        if k >= n_idx:
            continue
        fii = struct.unpack_from("<I", fs, idx_at + 8 * k + 4)[0]
        if fii >= n_fi:
            continue
        first, flags = struct.unpack_from("<II", fs, fi_at + 16 * fii + 8)
        regional = bool(flags & 0x8000)
        h = [w[2 * j] | (w[2 * j + 1] & 0xFF) << 32 for j in range(4)]
        for r in range(regions if regional else 1):
            if first + r >= n_f2d:
                break
            doi, fdi = struct.unpack_from("<II", fs, f2d_at + 12 * (first + r))
            if doi >= n_do or fdi >= n_fd:
                continue
            off, csz, usz = struct.unpack_from("<3I", fs, fd_at + 16 * fdi)
            if csz and usz:
                at = file_off + struct.unpack_from("<Q", fs, do_at + 0x1C * doi)[0] + 4 * off
                out.append(File(h[0], h[1], h[2], h[3], r if regional else -1, at, csz, usz))
    return out


def _job(job: tuple[Callable[[bytes], Any], str, list[tuple[int, int, int]]]) -> list[tuple[int, Any]]:
    fn, arc, items = job
    out = []
    with romfs.open(arc, "rb") as f, romfs.mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        for at, stored, size in items:
            r = fn(smash_arc.read(d, (0, at, stored, size)))
            if r is not None:
                out.append((at, r))
    return out


def each(fn: Callable[[bytes], Any], files: Iterable[File], arc: str = ARC, parts: int = 96) -> Iterator[tuple[int, Any]]:
    """(data position, fn(bytes)) for each distinct piece of data among files; order is fixed."""
    items = sorted({(e.at, e.stored, e.size) for e in files})
    step = max(1, sum(i[1] for i in items) // parts)
    jobs: list[tuple[Callable[[bytes], Any], str, list[tuple[int, int, int]]]] = []
    cur: list[tuple[int, int, int]] = []
    size = 0
    for it in items:
        cur.append(it)
        size += it[1]
        if size >= step:
            jobs.append((fn, arc, cur))
            cur, size = [], 0
    if cur:
        jobs.append((fn, arc, cur))
    with ProcessPoolExecutor(WORKERS) as ex:
        for r in ex.map(_job, jobs):
            yield from r


def folder_roots(arc: str = ARC) -> dict[int, int]:
    """Folder path hash (with its closing slash, as File.parent) -> hash of the first folder of its path, for the folders
    the archive's directory table names. Fighter folders are not in it: the game reaches them through merged folders."""
    with romfs.open(arc, "rb") as f:
        f.seek(0x20)
        f.seek(struct.unpack("<Q", f.read(8))[0])
        _, _, stored, _ = struct.unpack("<4I", f.read(16))
        fs = smash_arc.zstd_mod().decompress(f.read(stored))
    n_paths, n_idx, n_dirs = struct.unpack_from("<3I", fs, 4)
    o = 0x58 + fs[0x38] * 12
    qd, sh, sfi, soe = struct.unpack_from("<4I", fs, o)
    o += 16 + qd * 12 + sh * 20 + sfi * 4 + soe * 16
    groups, buckets = struct.unpack_from("<2I", fs, o)
    o += 8 + buckets * 8 + groups * 8 + n_paths * 32 + n_idx * 8 + n_dirs * 8
    up = {}
    for i in range(n_dirs):
        w = struct.unpack_from("<6I", fs, o + 0x34 * i)
        up[w[0] | (w[1] & 0xFF) << 32] = w[4] | (w[5] & 0xFF) << 32
    out = {}
    for h in up:
        top = h
        while up.get(top):
            top = up[top]
        out[zlib.crc32(b"/", h & 0xFFFFFFFF) | (h >> 32) + 1 << 32] = top
    return out
