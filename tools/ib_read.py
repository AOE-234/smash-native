"""tools/ib_read.py <dump>: what the uniform buffers of a DM_IB_DUMP hold, by stage, slot and size: how many a frame, how many blended / unchanged / jumps, and examples of the jumps."""
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import NamedTuple

import numpy as np

HEAD = struct.Struct('<6Q6I')


class Rec(NamedTuple):
    frame: int
    vs: int
    ps: int
    cs: int
    mesh: int
    target: int
    stage: int
    slot: int
    count: int
    base: int
    size: int
    what: int
    data: bytes
    drawn: bytes = b''  # as the halfway picture drew it, when it was blended (recordings since 22 Dec 2026)


def read(path: str) -> list[Rec]:
    b = Path(path).read_bytes(); at = 0; out = []
    while at + HEAD.size <= len(b):
        h = HEAD.unpack_from(b, at); at += HEAD.size
        if at + h[10] > len(b): break
        d = b[at:at + h[10]]; at += h[10]
        if h[11] & 255 == 5: out[-1] = out[-1]._replace(drawn=d)
        else: out.append(Rec(*h, d))
    return out


def main() -> None:
    recs = read(sys.argv[1]); frames = sorted({r.frame for r in recs}); print(len(recs), 'buffers in', len(frames), 'frames', frames[0], '-', frames[-1])
    by = defaultdict(Counter)
    for r in recs: by[r.stage, r.slot, r.size if r.what & 255 != 4 else -(r.what >> 8)][r.what & 255] += 1
    n = len(frames); names = ['new', 'blend', 'same', 'jump', 'nosnap']
    for k, c in sorted(by.items(), key=lambda kv: -sum(kv[1].values()))[:40]:
        print(f'stage {k[0]} slot {k[1]} size {k[2]:6}: ' + '  '.join(f'{names[i]} {c[i] / n:6.1f}' for i in range(5)))
    last = {}; shown = Counter()
    for r in recs:
        key = (r.vs, r.ps, r.cs, r.mesh, r.count, r.base, r.target, r.stage, r.slot, r.size)
        if r.what == 3 and key in last and shown[r.stage, r.slot, r.size] < 2 and r.frame > frames[2]:
            shown[r.stage, r.slot, r.size] += 1
            a, b = (np.frombuffer(x, '<f4') for x in (last[key], r.data)); ia, ib = (np.frombuffer(x, '<u4') for x in (last[key], r.data)); d = np.nonzero(ia != ib)[0]
            print(f'jump f{r.frame} stage {r.stage} slot {r.slot} size {r.size} vs {r.vs} ps {r.ps} mesh {r.mesh:#x} count {r.count}: {len(d)} words changed')
            for i in d[:10]: print(f'    [{i}] {a[i]:.6g} -> {b[i]:.6g}  ({ia[i]:#x} -> {ib[i]:#x})')
        last[key] = r.data


if __name__ == '__main__': main()
