"""tools/layers.py <dump> [...]: does the interface hold together in the halfway pictures? -> exit 1 when it does not

A fighter's name is drawn as two pieces, the letters and their dark outline, each with a uniform buffer of its own that holds the same place; a menu is hundreds of such pieces. <dump>: what
DM_IB_DUMP=<first frame>:<frames>:<path> wrote (or what engine/dm/gfx/tests/t_inbetween made of an older one). Counted:
  drawn elsewhere: pieces that stood still (of some width and height: others show nothing), at the very place where one of their kind was a step before (as many of them as there were), and that the halfway picture drew anywhere else
  came apart: pieces at one place, and together a step before too at the place one of them came from, that the halfway picture drew at different places (a glow that grows across a still panel is no layer of it). Kinds of which there are more or fewer than a step before are left out: one has just come or gone, and what is new has no way to go; so are panes that have shrunk to a point: two ornaments of different sizes that close in one step meet there and were never one thing
PASS: neither, and every pane (768 bytes) that was set halfway was recognised as one: until 22 Dec, 8:30 pm this check knew only the panes laid out on a page, 33 of 756 on Games & More, and passed a flickering menu.
A recording made before 22 Dec, 1 pm does not say where things were drawn, only which were set halfway; there, one set halfway beside one that was not counts as apart, and a piece that only changed its
colour is counted wrongly now and then."""
import sys
from collections import Counter, defaultdict

import numpy as np
from ib_read import Rec, read


def kind(r: Rec) -> tuple[int, ...]: return r.vs, r.ps, r.mesh, r.count, r.slot, r.size


def spot(data: bytes) -> np.ndarray | None:
    """two corners of a flat piece on the screen, in pixels of 1920x1080: a pane (its size is in row 33) or a line of letters (its place and scale); None for anything else.
    Laid out on a page, a piece's fourth row is 0 0 0 1. Behind a lens (most menus: Games & More) it is 0 0 -1 with the depth, and the pane's three rows place it in space, tilted or not"""
    m = np.frombuffer(data, '<f4')
    if m[2] or m[6] or m[8] or m[9] or m[12] or m[13]: return None
    lens, sized = m[14] == -1, len(m) >= 136 and bool(np.isfinite(m[132:136]).all())
    if not lens and (m[14] or m[15] != 1 or not 0 < np.abs(m[[0, 1, 4, 5]]).sum() < 0.05): return None
    if lens and sized and (m[15] or m[1] or m[3] or m[4] or m[7] or not (0 <= m[132] < 1e5 and 0 <= m[133] < 1e5) or tuple(m[28:32]) == (0, 0, 0, 1)): return None   # (0 0 0 1: a scene's camera follows its lens)
    if lens and not sized and (len(m) > 64 or not m[15] > 0): return None
    eye, at = m[:16].reshape(4, 4).astype(float), np.array([[0, 0, 0, 1], [1, 1, 0, 1]], float)
    if sized:
        at[:, :2] = [[m[134], m[135]], [m[134] + float(m[132]), m[135] - float(m[133])]]
        eye = eye @ np.vstack([m[16:28].reshape(3, 4), [0, 0, 0, 1]])
    c = at @ eye.T
    return (c[:, :2] / np.maximum(c[:, 3:], 1e-3) * (960, 540)).ravel()


def main() -> int:
    if len(sys.argv) < 2:
        print('FAIL: no recording was named, so nothing was judged')
        return 2
    bad = False
    for path in sys.argv[1:]:
        frames: dict[int, list[Rec]] = defaultdict(list)
        for r in read(path):
            if not r.stage and r.size >= 64 and r.what & 255 != 4: frames[r.frame].append(r)
        told = any(r.drawn for f in frames.values() for r in f); still = off = n = apart = seen = known = half = judged = 0; worst = 0.0; before: Counter = Counter(); was: Counter = Counter(); had: list[tuple[np.ndarray, Counter]] = []
        for f in sorted(frames):
            there = Counter(kind(r) for r in frames[f]); places: dict[bytes, list] = defaultdict(list); now: Counter = Counter(); moved: dict[tuple, list[float]] = defaultdict(list); lay: dict[bytes, Counter] = defaultdict(Counter)
            for r in frames[f]:
                at = spot(r.data); like = r.size == 768; seen += like; half += like and r.what & 255 == 1
                if at is None: continue
                known += like; judged += like and r.what & 255 == 1
                spots = at[:2].round(3).tobytes() + bytes([r.size >= 560]); lay[spots][kind(r)] += 1; here = (kind(r), at.tobytes()); now[here] += 1; way = np.zeros(4)
                if r.drawn: d = spot(r.drawn); way = d - at if d is not None else way + 1e4
                if here in was and (r.size != 768 or np.abs(at[2:] - at[:2]).min() > 0.01): moved[here].append(float(np.abs(way).max()))
                if r.what & 255 in (1, 3) and there[kind(r)] == before[kind(r)] and (r.size != 768 or np.abs(at[2:] - at[:2]).max() > 0.01): places[spots].append((way[:2], r.what & 255, kind(r)))
            for here, far in moved.items():   # as many as stood there a step before must be drawn there; one more came from somewhere and may be on its way (four bars of a gauge, one of them a step ahead)
                stay = min(was[here], len(far)); left = [w for w in sorted(far)[:stay] if w > 0.02]
                still += stay; off += len(left); worst = max([worst, *left])
            for s, p in places.items():
                if len(p) < 2: continue
                n += 1
                if not (np.ptp([w for w, _, _ in p], axis=0).max() > 0.05 if told else len({k for _, k, _ in p}) > 1): continue
                here = np.frombuffer(s[:-1]); came = [here + 2 * w for w, _, _ in p]; lot = Counter(k for _, _, k in p)   # where each would have come from: one of these places held them all
                apart += any(lot <= c and (not told or any(np.abs(a - b).max() < 0.05 for b in came)) for a, c in had)
            before, was, had = there, now, [(np.frombuffer(s[:-1]), c) for s, c in lay.items()]
        fail = bool(apart or off or not n or judged < half); bad |= fail
        print(f'{path}: {len(frames)} steps, {n} things of several layers that changed, {apart} came apart; {known} of {seen} panes recognised, {half - judged} of {half} set halfway not; ' + (f'{still} pieces stood still, {off} drawn elsewhere (at most {worst:.0f} pixels)' if told else 'an old recording: not known where things were drawn') + f': {"FAIL" if fail else "PASS"}')
    return bad


if __name__ == '__main__':
    sys.exit(main())
