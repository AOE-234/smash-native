"""The table of joints the in-between pictures are posed with: tools/skeletons.py [out], default build/final/skeletons.bin

A figure's bone data tells the graphics chip where each bone is, but not which bone carries which, nor where the joints are. The game's own skeleton files (.nusktb) do. Read from the game's archive:
every different skeleton's parents and resting places. engine/dm/gfx/nvn/nvn_bones.inc reads the table: 8 bytes 'SKELETN1', u32 skeletons, u32 bones; for each skeleton u32 bones, u32 first bone, sorted by
bones; then for all bones i16 parent (-1: none), u16 the order to pose them in (a parent before its children), and 12 floats: the resting place, three rows of turn and stretch and one of position."""
import struct
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/gfxlist'))
import arcfs  # noqa: E402
import ssbh  # noqa: E402


def skeleton(b: bytes) -> tuple[bytes, bytes]:
    r = ssbh.Reader(b, b'LEKS')
    parents = np.array([struct.unpack_from('<h', b, o + 10)[0] for o in r.array(0x18, 16)], '<i2')
    rest = np.frombuffer(b''.join(b[o:o + 64] for o in r.array(0x28, 64)), '<f4').reshape(-1, 4, 4)
    if len(rest) != len(parents) or r.version != (1, 0) or not np.allclose(rest[:, :, 3], [0, 0, 0, 1], atol=1e-5):
        raise ValueError('unknown skeleton layout')
    return parents.tobytes(), rest[:, :, :3].astype('<f4').tobytes()


def order(parents: np.ndarray) -> list[int]:
    out: list[int] = []
    done = set()
    for i in range(len(parents)):
        chain = []
        while i >= 0 and i not in done and i not in chain:
            chain.append(i)
            i = int(parents[i])
        out += reversed(chain)
        done |= set(chain)
    return out


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build/final/skeletons.bin'
    ext = arcfs.hash40('nusktb')
    files = [f for f in arcfs.paths() if f.ext == ext]
    kinds = {}
    for _, (parents, rest) in arcfs.each(skeleton, files):
        kinds[parents, np.round(np.frombuffer(rest, '<f4'), 4).tobytes()] = (np.frombuffer(parents, '<i2'), rest)
    rows = sorted(kinds.values(), key=lambda k: (len(k[0]), k[0].tobytes(), k[1]))
    table, first = [], 0
    for parents, _ in rows:
        table.append(struct.pack('<2I', len(parents), first))
        first += len(parents)
    body = [b''.join(p.astype('<i2').tobytes() for p, _ in rows), b''.join(np.array(order(p), '<u2').tobytes() for p, _ in rows), b''.join(r for _, r in rows)]
    out.write_bytes(b'SKELETN1' + struct.pack('<2I', len(rows), first) + b''.join(table) + b''.join(body))
    print(f'{len(files)} skeleton files, {len(rows)} different skeletons, {first} bones: {out} ({out.stat().st_size} bytes)')


if __name__ == '__main__':
    main()
