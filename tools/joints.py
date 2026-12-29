"""Do figures hold together in the in-between pictures? tools/joints.py <dump> [engine folder] -> exit 1 when a joint comes apart, 2 when there is nothing to judge: a recording without a moving figure (a menu), or with none whose skeleton is known

<dump>: what DM_IB_DUMP=<first frame>:<frames>:<path> wrote: the bones the game gave its figures at each step. The player's own code (ib_blend of nvn_inbetween.inc, compiled here) sets every step halfway,
in three ways: as the player does; "plain", without the skeletons; and "rows", the first way, number by number, which must fail. Measured with the game's own skeletons:
  apart: how far a joint's two bones come apart that are together in the steps before and after (in the game's units; a fighter is about 15 tall)
  short: how much shorter or longer a bone (the way from one joint to the next) is halfway than in both steps, in hundredths
  size: how much larger or smaller a bone is halfway than in both steps (1: a whole size; a hidden fighter, shrunk to a hundredth, once showed at a quarter)
  off its bone: how much further a part that rides on a bone (a crown, a club in a hand) is from that bone, as the picture is drawn, than in both steps
PASS: no joint more than 0.05 apart, no limb more than 5 in a hundred off (a limb that is stretched while it turns is a little), no bone more than a tenth of a size off, nothing more than 0.05 off its bone."""
import ctypes
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from ib_read import Rec, read

ROOT = Path(__file__).resolve().parents[1]
Joint = tuple[np.ndarray, np.ndarray, np.ndarray]


def build(engine: Path, to: Path) -> Path:
    """The player's code as a library. It keeps the address of every palette it sets halfway until the next frame() (hang() writes there): whoever calls blend() must keep that array until then"""
    src = (engine / 'dm/gfx/nvn/nvn_inbetween.inc').read_text()
    part = src[src.index('static inline int ib_float('):src.index('static ubq_slot *ibq_slot(')]
    c = to / 'part.c'
    c.write_text('#include <math.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#define MLOG(...) (fprintf(stderr, __VA_ARGS__), fputc(10, stderr))\n' + part +
                 '\nuint32_t blend(const uint32_t *a, const uint32_t *b, uint32_t *o, uint32_t n) { return ib_blend(a, b, o, n); }\nvoid frame(void) { bn_frame(); }\nvoid hang(void) { bn_hang(); }\nvoid note(const uint32_t *a, const uint32_t *b, uint32_t rows) { bn_note(a, b, rows); }\nint far_apart(const uint32_t *a, const uint32_t *b, uint32_t n) { ib_sort is; static uint8_t kind[1 << 16]; return ib_far(a, b, n, &is, kind); }\n'
                 'int which(const uint32_t *a, const uint32_t *b) { bn_load(); bn_skel *s = bn_find(b[0], a + 4, b + 4); return s ? (int)(s - BN.s) : -1; }\n')
    lib = to / 'part.dylib'
    subprocess.run(['/usr/bin/clang', '-O2', '-Wall', '-Wno-unused-function', '-shared', '-I', str(engine / 'dm/gfx/nvn'), '-o', str(lib), str(c)], check=True)
    return lib


def table(path: Path) -> list[Joint]:
    b = path.read_bytes()
    n, total = np.frombuffer(b, '<u4', 2, 8)
    head = np.frombuffer(b, '<u4', 2 * n, 16).reshape(-1, 2)
    at = 16 + 8 * int(n)
    par = np.frombuffer(b, '<i2', total, at)
    rest = np.frombuffer(b, '<f4', 12 * total, at + 4 * int(total)).reshape(-1, 4, 3)
    whole = np.concatenate([rest, np.tile(np.array([0, 0, 0, 1.0]).reshape(1, 4, 1), (len(rest), 1, 1))], 2)
    return [(par[f:f + k], rest[f:f + k, 3], whole[f:f + k]) for k, f in head if 0 < k <= 512]


def posed(words: np.ndarray, count: int) -> np.ndarray:
    return words[4:4 + 16 * count].view('<f4').reshape(count, 4, 4)[:, :, :3].astype(float)


def loose(bone: np.ndarray, part: np.ndarray) -> float:
    d = np.abs(bone - part)
    return float(d[:3, :3].max() * 5 + np.linalg.norm(d[3]))


def riding(lib: ctypes.CDLL, recs: list[Rec], skeletons: list[Joint]) -> list[float]:
    """how far each part that rides on a bone in two steps is from that bone halfway, over what the game itself has it off in those two"""
    frames: dict[int, dict] = {}
    for r in recs:
        if (r.stage == 5 and r.size >= 144) or (r.stage == 0 and r.size >= 64):
            f = frames.setdefault(r.frame, {})
            k = (r.stage, r.slot, r.vs, r.ps, r.cs, r.mesh, r.count, r.base, r.target, r.size)
            f[(*k, sum(1 for x in f if x[:10] == k) if r.stage == 5 else f.setdefault((*k, 'n'), 0))] = np.frombuffer(r.data, '<u4').copy()
            if r.stage == 0:
                f[(*k, 'n')] += 1
    off: list[float] = []
    alive: list[np.ndarray] = []
    for t in sorted(frames):
        now, was = frames[t], frames.get(t - 1)
        if not was:
            continue
        lib.frame()
        alive.clear()   # (only now: the library has let go of the last frame's)
        posed_now, places = [], {}
        for k, b in now.items():
            a = was.get(k)
            if k[0] != 5 or not isinstance(b, np.ndarray) or not isinstance(a, np.ndarray) or not (0 < b[0] <= 512 and a[0] == b[0] and 4 + 32 * b[0] <= len(b)):
                continue
            s = lib.which(a.ctypes.data, b.ctypes.data)
            o = b.copy()
            alive.append(o)
            lib.blend(a.ctypes.data, b.ctypes.data, o.ctypes.data, len(b))
            if s >= 0 and (a != b).any():
                posed_now.append((s, int(b[0]), a, b, o))
        lib.hang()   # after it the palettes are as they are drawn
        bones = [[skeletons[s][2] @ w[4:4 + 16 * n].view('<f4').reshape(-1, 4, 4).astype(float) for w in ways] for s, n, *ways in posed_now]
        pairs = [(was[k], b) for k, b in now.items() if k[0] == 0 and isinstance(b, np.ndarray) and isinstance(was.get(k), np.ndarray)]
        for a, b in pairs:
            lib.note(a.ctypes.data, b.ctypes.data, len(b) // 4)
        for a, b in pairs:
            m = [w[:16].view('<f4').reshape(4, 4).astype(float) for w in (a, b)]
            if not (np.isfinite(m).all() and all(np.allclose(x[:, 3], [0, 0, 0, 1], atol=1e-4) and np.linalg.det(x) > 1e-6 for x in m)) or b[:16].tobytes() in places:
                continue
            o = b.copy()
            alive.append(o)
            lib.blend(a.ctypes.data, b.ctypes.data, o.ctypes.data, len(b))
            places[b[:16].tobytes()] = (*m, o[:16].view('<f4').reshape(4, 4).astype(float))
        for a, b, o in places.values():
            for fa, fb, fo in places.values():
                if fb is b or np.abs(fb[3] - b[3]).max() > 60 or np.allclose(a, b, atol=1e-3):
                    continue
                qa, qb = a @ np.linalg.inv(fa), b @ np.linalg.inv(fb)
                if np.abs(qb - np.eye(4)).max() < 0.01: continue   # where the figure itself is, as many a bone without use is: it rides on none of them
                for wa, wb, wo in bones:
                    on = np.nonzero((np.abs(wa[1:] - qa).max((1, 2)) < 0.01) & (np.abs(wb[1:] - qb).max((1, 2)) < 0.01))[0]
                    if len(on):
                        far = min(loose(wo[i + 1] @ fo, o) for i in on)
                        off.append(far if far <= 0.05 else min(max(0.0, loose(wo[i + 1] @ fo, o) - max(loose(wa[i + 1] @ fa, a), loose(wb[i + 1] @ fb, b))) for i in on))
    lib.frame()   # nothing of these arrays is used after them
    return off


def main() -> int:
    if len(sys.argv) < 2:
        print('FAIL: no recording was named, so nothing was judged')
        return 2
    engine = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / 'engine'
    os.environ['DM_SKELETONS'] = str(ROOT / 'build/final/skeletons.bin')
    skeletons = table(ROOT / 'build/final/skeletons.bin')
    steps = {}
    recs = read(sys.argv[1])
    for r in recs:
        if r.stage == 5 and r.size >= 144:
            steps.setdefault((r.cs, r.slot, r.size, r.count, r.base), {}).setdefault(r.frame, []).append(np.frombuffer(r.data, '<u4'))
    if not any(len(was := frames.get(f - 1, [])) == len(now) and any(0 < b[0] <= 512 and a[0] == b[0] and 4 + 32 * int(b[0]) <= len(b) and (a != b).any() for a, b in zip(was, now)) for frames in steps.values() for f, now in frames.items()):
        print(f'{len({r.frame for r in recs})} steps, 0 figures that moved (a menu without fighters has none): nothing to judge, so this says nothing about joints')
        return 2
    bad = {}
    for way in ('', 'plain', 'rows'):
        os.environ['DM_INBETWEEN_BONES'] = way
        with tempfile.TemporaryDirectory() as d:
            lib = ctypes.CDLL(str(build(engine, Path(d))))
        ptr = ctypes.c_void_p
        for f in (lib.blend, lib.far_apart):
            f.argtypes = [ptr, ptr, ptr, ctypes.c_uint32] if f is lib.blend else [ptr, ptr, ctypes.c_uint32]
        lib.which.argtypes = [ptr, ptr]
        lib.frame.argtypes, lib.note.argtypes = [], [ptr, ptr, ctypes.c_uint32]
        apart, short, grown, unknown, held, figures = [], [], [], 0, 0, 0
        for frames in steps.values():
            for f, now in frames.items():
                was = frames.get(f - 1)
                if not was or len(was) != len(now):
                    continue
                lib.frame()
                alive = []   # what the library points at until the next frame()
                for a, b in zip(was, now):
                    count = int(b[0])
                    if not (0 < count <= 512 and a[0] == count and 4 + 32 * count <= len(b)) or not (a != b).any():
                        continue
                    a, b = a.copy(), b.copy()
                    figures += 1
                    k = lib.which(a.ctypes.data, b.ctypes.data)
                    if k < 0:
                        unknown += 1
                        continue
                    held += lib.far_apart(a.ctypes.data, b.ctypes.data, len(b))
                    o = b.copy()
                    alive.append(o)
                    lib.blend(a.ctypes.data, b.ctypes.data, o.ctypes.data, len(b))
                    par, rest, _ = skeletons[k]
                    joint = par >= 0
                    p1 = np.concatenate([rest, np.ones((count, 1))], 1)
                    gap, long, size = [], [], []
                    for w in (a, b, o):
                        m = posed(w, count)
                        size.append(np.cbrt(np.abs(np.einsum('ij,ij->i', m[:, 0], np.cross(m[:, 1], m[:, 2])))))
                        own, carried = np.einsum('ij,ijk->ik', p1, m), np.einsum('ij,ijk->ik', p1, m[par])
                        gap.append(np.linalg.norm(own - carried, axis=1)[joint])
                        long.append(np.linalg.norm(own - own[par], axis=1)[joint])
                    grown.append(np.maximum(np.minimum(size[0], size[1]) - size[2], size[2] - np.maximum(size[0], size[1])).max(initial=0))
                    apart.append(np.where(np.maximum(gap[0], gap[1]) < 0.02, gap[2], 0).max(initial=0))
                    lo, hi = np.minimum(long[0], long[1]), np.maximum(long[0], long[1])
                    sound = np.maximum(gap[0], gap[1]) < 0.02
                    off = np.where(sound, np.maximum(lo - long[2], long[2] - hi) / np.maximum(hi, 1), 0)
                    if off.max(initial=0) > 0.05:   # a figure squeezed flat for a moment (an entrance, a hit) has no lengths to keep; in one squeezed a little a limb is as long as the way it points lets it be
                        for w in (a, b):
                            stretch = np.linalg.svd(posed(w, count)[:, :3], compute_uv=False)
                            sound &= ((stretch > 0.8) & (stretch < 1.25)).all(1)[par][joint]
                            give = (stretch[:, 0] / np.maximum(stretch[:, 2], 1e-9))[par][joint]
                            lo, hi = lo / give, hi * give
                        off = np.where(sound, np.maximum(lo - long[2], long[2] - hi) / np.maximum(hi, 1), 0)
                    short.append(off.max(initial=0) * 100)
        lib.frame()
        if not apart:
            print(f'{way or "as the player does"}: {figures} figures that moved, all of an unknown skeleton: nothing to judge')
            return 2
        ap, sh, gr = np.array(apart), np.array(short), np.array(grown)
        ride = np.array(riding(lib, recs, skeletons) or [0.0])
        over = int(((ap > 0.05) | (sh > 5) | (gr > 0.1)).sum()) + int((ride > 0.05).sum())
        bad[way] = over
        print(f'{way or "as the player does":18}: {figures} figures that moved, {unknown} of an unknown skeleton; {over} came apart, lost length or left their bone; apart: 99% {np.percentile(ap, 99):.3f}, most {ap.max():.3f}; '
              f'short: 99% {np.percentile(sh, 99):.1f}, most {sh.max():.1f}; size: most {gr.max():.2f} off; {len(ride)} times something rode on a bone, {int((ride > 0.05).sum())} times off it, most {ride.max():.3f}; {held} taken for something else')
    print('the first way fails, as it must' if bad['rows'] else 'THE CHECK IS WORTH NOTHING: the first way passes')
    ok = not bad[''] and bad['rows']
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
